#include "../kernel/drivers.h"
#include "io.h"
// Network drivers for two NICs: RTL8139 Fast Ethernet (QEMU -device rtl8139)
// and Intel 82540EM Gigabit Ethernet (VMware virtual e1000). Both use a common
// frame builder (ARP + UDP) and NTP poller; only the ring access differs.
static u32 iobase;      // RTL8139 I/O port base
static u32 mmio;        // e1000 MMIO base
static u8 mac[6], gwmac[6];
static u8 rxbuf[8192+32] __attribute__((aligned(16)));
static u8 txbuf[1600] __attribute__((aligned(16)));
static unsigned rx_off, ip_id, tx_desc;
static int card; // 0 = RTL8139, 1 = e1000

// ---- Intel 82540EM (VMware e1000) ---------------------------------------
static void tx_frame(const u8 *frame, unsigned len);
static void send_arp(void);
static void send_udp(const u8 dip[4], u16 sport, u16 dport, const u8 *data, unsigned dlen);
static int poll_rx(const u8 *want_ip, unsigned *epoch);
// Legacy 100/1000 Mb controller. 16-entry TX/RX rings of 16-byte descriptors
// are read by the card via DMA; TDH/RDH advance in hardware, TDT/RDT are ours.
struct rx_desc { u64 addr; u16 len; u16 chk; u8 st, err; u16 special; } __attribute__((packed));
struct tx_desc { u64 addr; u16 len; u8 cso, cmd; u8 st, css; u16 special; } __attribute__((packed));
static struct rx_desc rxr[16] __attribute__((aligned(16)));
static struct tx_desc txr[16] __attribute__((aligned(16)));
static u8 rxframe[16][2048] __attribute__((aligned(16)));
static unsigned rx_rdt, tx_next;
#define ER(o) (*(volatile u32*)(mmio+(o)))
#define EW(o,v) (*(volatile u32*)(mmio+(o))=(v))

static u32 pci_read(unsigned dev, unsigned fn, unsigned off) {
    outl(0xcf8, 0x80000000u | (dev << 11) | (fn << 8) | (off & 0xfc));
    return inl(0xcfc);
}
static void pci_write(unsigned dev, unsigned fn, unsigned off, u32 value) {
    outl(0xcf8, 0x80000000u | (dev << 11) | (fn << 8) | (off & 0xfc));
    outl(0xcfc, value);
}
static void copy_bytes(void *d, const void *s, unsigned n) {
    u8 *a = d; const u8 *b = s;
    while (n--) *a++ = *b++;
}
static void zero_bytes(void *d, unsigned n) {
    u8 *a = d;
    while (n--) *a++ = 0;
}
// Interrupts stay disabled here: raising the timer IRQ would let the scheduler
// switch away mid-sync. A busy wait is enough for slirp / VMware NAT to answer.
static void tick(void) {
    for (volatile unsigned i = 0; i < 100000; i++) {}
}

// Common per-frame parse: learn the gateway MAC from ARP, watch for our NTP
// reply. Returns 1 when this frame carries the requested NTP time.
static int frame_ntp(const u8 *pkt, unsigned len, const u8 *want_ip, unsigned *epoch) {
    unsigned et = ((unsigned)pkt[12] << 8) | pkt[13];
    if (et == 0x0806 && len >= 42) {
        if (((pkt[20] << 8) | pkt[21]) == 2 &&
            pkt[28] == 10 && pkt[29] == 0 && pkt[30] == 2 && pkt[31] == 2) {
            copy_bytes(gwmac, pkt + 22, 6);
        }
    } else if (want_ip && et == 0x0800 && len >= 42) {
        const u8 *ip = pkt + 14;
        unsigned ihl = (unsigned)(ip[0] & 15u) * 4u;
        if (ihl >= 20 && ip[9] == 17 && len >= 14 + ihl + 8 + 48 &&
            ip[12] == want_ip[0] && ip[13] == want_ip[1] &&
            ip[14] == want_ip[2] && ip[15] == want_ip[3]) {
            const u8 *udp = ip + ihl;
            unsigned sp = ((unsigned)udp[0] << 8) | udp[1];
            unsigned dp = ((unsigned)udp[2] << 8) | udp[3];
            if (sp == 123 && dp == 12345) {
                const u8 *ntp = udp + 8;
                u32 secs = ((u32)ntp[40] << 24) | ((u32)ntp[41] << 16) |
                           ((u32)ntp[42] << 8) | ntp[43];
                if (secs > 2208988800u) { *epoch = secs - 2208988800u; return 1; }
            }
        }
    }
    return 0;
}

// ---- DNS: resolve an A record through the NAT gateway's resolver --------
// Only one lookup is outstanding at a time (the kernel serialises NETREQ), so
// a single static answer slot is enough. The UDP source port is fixed and the
// transaction id is echoed in the reply, which is what frame_dns matches on.
static const u8 dns_server[4] = { 10, 0, 2, 3 };
static u16 dns_sport = 53053;
static unsigned dns_txid, dns_answer;
static unsigned dns_skip_name(const u8 *b, unsigned len, unsigned pos) {
    for (unsigned g = 0; g < 64; g++) {
        if (pos >= len) return len;
        unsigned c = b[pos];
        if (!c) return pos + 1;
        if ((c & 0xc0u) == 0xc0u) return pos + 2;
        pos += 1 + c;
    }
    return len;
}
static int frame_dns(const u8 *pkt, unsigned len) {
    if (len < 42) return 0;
    unsigned et = ((unsigned)pkt[12] << 8) | pkt[13];
    if (et != 0x0800) return 0;
    const u8 *ip = pkt + 14;
    unsigned ihl = (unsigned)(ip[0] & 15u) * 4u;
    if (ihl < 20 || ip[9] != 17) return 0;
    unsigned base = 14 + ihl + 8;
    if (len < base + 12) return 0;
    const u8 *udp = ip + ihl;
    unsigned sp = ((unsigned)udp[0] << 8) | udp[1];
    unsigned dp = ((unsigned)udp[2] << 8) | udp[3];
    if (sp != 53 || dp != dns_sport) return 0;
    const u8 *d = udp + 8;
    unsigned dlen = len - base;
    unsigned id = ((unsigned)d[0] << 8) | d[1];
    if (id != (dns_txid & 0xffffu)) return 0;
    unsigned qd = ((unsigned)d[4] << 8) | d[5];
    unsigned an = ((unsigned)d[6] << 8) | d[7];
    unsigned pos = 12;
    for (unsigned i = 0; i < qd && pos < dlen; i++) {
        pos = dns_skip_name(d, dlen, pos);
        pos += 4;
    }
    for (unsigned i = 0; i < an && pos + 10 <= dlen; i++) {
        pos = dns_skip_name(d, dlen, pos);
        if (pos + 10 > dlen) break;
        unsigned type = ((unsigned)d[pos] << 8) | d[pos + 1];
        unsigned cls = ((unsigned)d[pos + 2] << 8) | d[pos + 3];
        unsigned rdlen = ((unsigned)d[pos + 8] << 8) | d[pos + 9];
        pos += 10;
        if (pos + rdlen > dlen) break;
        if (type == 1 && cls == 1 && rdlen == 4) {
            dns_answer = ((unsigned)d[pos] << 24) | ((unsigned)d[pos + 1] << 16) |
                         ((unsigned)d[pos + 2] << 8) | d[pos + 3];
            return 1;
        }
        pos += rdlen;
    }
    return 0;
}
static int SYSV net_dns(const char *name, unsigned *ip) {
    unsigned n = 0;
    while (name[n] && n < 60) n++;
    if (!n) return 0;
    int gw = 0;
    for (unsigned t = 0; t < 60 && !gw; t++) {
        if ((t % 15) == 0) send_arp();
        poll_rx(0, 0);
        gw = gwmac[0] | gwmac[1] | gwmac[2] | gwmac[3] | gwmac[4] | gwmac[5];
        if (!gw) tick();
    }
    if (!gw) return 0;
    u8 q[64];
    zero_bytes(q, sizeof q);
    static unsigned seq;
    unsigned txid = ++seq;
    q[0] = (u8)(txid >> 8); q[1] = (u8)txid;
    q[2] = 0x01; q[3] = 0x00;              // standard query, recursion desired
    q[4] = 0; q[5] = 1;                    // one question
    unsigned pos = 12, i = 0;
    while (i < n) {
        unsigned start = i;
        while (i < n && name[i] != '.') i++;
        unsigned lab = i - start;
        if (!lab || lab > 50 || pos + lab + 1 >= 60) return 0;
        q[pos++] = (u8)lab;
        for (unsigned k = 0; k < lab; k++) q[pos++] = (u8)name[start + k];
        if (i < n) i++;
    }
    q[pos++] = 0;
    q[pos++] = 0; q[pos++] = 1;            // QTYPE A
    q[pos++] = 0; q[pos++] = 1;            // QCLASS IN
    dns_txid = txid; dns_answer = 0;
    for (unsigned t = 0; t < 120 && !dns_answer; t++) {
        if ((t % 20) == 0) send_udp(dns_server, dns_sport, 53, q, pos);
        for (int k = 0; k < 16 && !dns_answer; k++) {
            poll_rx(0, 0);
            if (!dns_answer) tick();
        }
    }
    if (!dns_answer) return 0;
    *ip = dns_answer;
    return 1;
}

// ---- RTL8139 ring --------------------------------------------------------
// The chip round-robins its four TX descriptors; the driver must too.
static void rtl_tx(const u8 *frame, unsigned len) {
    if (len > sizeof txbuf) return;
    copy_bytes(txbuf, frame, len);
    asm volatile("" ::: "memory"); // Publish the DMA buffer before starting TX.
    unsigned d = tx_desc & 3u;
    tx_desc++;
    outl((u16)(iobase + 0x20 + d * 4), (u32)(u64)txbuf);   // TSAD[d]
    outl((u16)(iobase + 0x10 + d * 4), len);          // TSD[d]: start transmit
}
static int rtl_poll(const u8 *want_ip, unsigned *epoch) {
    int got = 0;
    for (;;) {
        u16 cbr = (u16)(inw((u16)(iobase + 0x3a)) & 8191u);
        if (cbr == rx_off) break;
        asm volatile("" ::: "memory"); // Read DMA data after the producer index.
        u8 hdr[4];
        for (int i = 0; i < 4; i++) hdr[i] = rxbuf[(rx_off + i) & 8191u];
        u16 st = (u16)(hdr[0] | (hdr[1] << 8));
        u16 len = (u16)(((u16)hdr[2] | (hdr[3] << 8)) - 4);
        if (!(st & 0x01) || len < 14 || len > 1520) {
            rx_off = cbr;
            outw((u16)(iobase + 0x38), (u16)((rx_off - 16) & 8191u));
            break;
        }
        u8 pkt[1524];
        for (unsigned i = 0; i < len; i++) pkt[i] = rxbuf[(rx_off + 4 + i) & 8191u];
        // The ring contains both a four-byte header and the stripped FCS.
        rx_off = (rx_off + len + 8 + 3) & ~3u;
        rx_off &= 8191u;
        outw((u16)(iobase + 0x38), (u16)((rx_off - 16) & 8191u));  // CAPR off by 16
        if (frame_ntp(pkt, len, want_ip, epoch)) got = 1;
        frame_dns(pkt, len);
    }
    return got;
}

// ---- e1000 ring ----------------------------------------------------------
static void e1000_tx(const u8 *frame, unsigned len) {
    if (len > sizeof txbuf) return;
    copy_bytes(txbuf, frame, len);
    unsigned d = tx_next & 15u;
    unsigned guard;
    for (guard = 0; guard < 3000000 && (txr[d].st & 2u); guard++) {}
    if (guard >= 3000000) return;
    txr[d].addr = (u64)txbuf;
    txr[d].len = (u16)len;
    txr[d].cso = 0; txr[d].cmd = 0x19u;   // EOP | IFCS | RS
    txr[d].st = 0; txr[d].css = 0; txr[d].special = 0;
    asm volatile("sfence" ::: "memory");
    tx_next++;
    EW(0x3818, tx_next & 15u);            // TDT
    for (guard = 0; guard < 4000000 && !(txr[d].st & 2u); guard++)
        asm volatile("pause");
}
static int e1000_poll(const u8 *want_ip, unsigned *epoch) {
    int got = 0;
    for (;;) {
        u16 rdh = ER(0x2810) & 15u;        // hardware head
        if ((rx_rdt & 15u) == rdh) break;  // nothing new
        while ((rx_rdt & 15u) != rdh) {
            struct rx_desc *d = rxr + rx_rdt;
            if (d->st & 1u) {               // DD: valid frame
                unsigned len = d->len;
                if (len >= 14 && len <= 1520 &&
                    frame_ntp(rxframe[rx_rdt], len, want_ip, epoch)) got = 1;
                if (len >= 14 && len <= 1520) frame_dns(rxframe[rx_rdt], len);
                d->st = 0;
            }
            rx_rdt = (rx_rdt + 1u) & 15u;
        }
        EW(0x2818, (rx_rdt + 15u) & 15u);  // RDT = rx_rdt - 1
        if (got) break;
    }
    return got;
}

static u16 csum_finish(u32 sum) {
    while (sum >> 16) sum = (sum & 0xffff) + (sum >> 16);
    return (u16)~sum;
}
static u16 csum_bytes(const u8 *p, unsigned n) {
    u32 sum = 0;
    for (unsigned i = 0; i + 1 < n; i += 2) sum += ((u32)p[i] << 8) | p[i + 1];
    if (n & 1) sum += (u32)p[n - 1] << 8;
    return csum_finish(sum);
}
static void send_arp(void) {
    u8 f[42];
    zero_bytes(f, sizeof f);
    for (int i = 0; i < 6; i++) f[i] = 0xff;       // dst broadcast
    copy_bytes(f + 6, mac, 6);
    f[12] = 0x08; f[13] = 0x06;                    // ARP
    f[14] = 0x00; f[15] = 0x01;                    // Ethernet
    f[16] = 0x08; f[17] = 0x00;                    // IPv4
    f[18] = 6; f[19] = 4;
    f[20] = 0x00; f[21] = 0x01;                    // request
    copy_bytes(f + 22, mac, 6);
    f[28] = 10; f[29] = 0; f[30] = 2; f[31] = 15;  // sender 10.0.2.15
    f[38] = 10; f[39] = 0; f[40] = 2; f[41] = 2;   // target gateway 10.0.2.2
    tx_frame(f, sizeof f);
}
static const u8 my_ip[4] = { 10, 0, 2, 15 };
static void send_udp(const u8 dip[4], u16 sport, u16 dport, const u8 *data, unsigned dlen) {
    u8 payload[8 + 64];
    unsigned ulen = 8 + dlen;
    zero_bytes(payload, 8);
    payload[0] = (u8)(sport >> 8); payload[1] = (u8)sport;
    payload[2] = (u8)(dport >> 8); payload[3] = (u8)dport;
    payload[4] = (u8)(ulen >> 8); payload[5] = (u8)ulen;
    copy_bytes(payload + 8, data, dlen);

    u8 *p = txbuf;
    copy_bytes(p, gwmac, 6);
    copy_bytes(p + 6, mac, 6);
    p[12] = 0x08; p[13] = 0x00;
    u8 *ip = p + 14;
    zero_bytes(ip, 20);
    unsigned tl = 20 + ulen;
    ip[0] = 0x45; ip[1] = 0;
    ip[2] = (u8)(tl >> 8); ip[3] = (u8)tl;
    ip[4] = (u8)(ip_id >> 8); ip[5] = (u8)ip_id; ip_id++;
    ip[6] = 0x40; ip[7] = 0; ip[8] = 64; ip[9] = 17;
    copy_bytes(ip + 12, my_ip, 4);
    copy_bytes(ip + 16, dip, 4);
    u16 ck = csum_bytes(ip, 20);
    ip[10] = (u8)(ck >> 8); ip[11] = (u8)ck;
    copy_bytes(ip + 20, payload, ulen);
    tx_frame(txbuf, 14 + tl);
}
static void tx_frame(const u8 *frame, unsigned len) {
    if (card == 1) e1000_tx(frame, len);
    else rtl_tx(frame, len);
}
static int poll_rx(const u8 *want_ip, unsigned *epoch) {
    return card == 1 ? e1000_poll(want_ip, epoch) : rtl_poll(want_ip, epoch);
}

static int SYSV net_ntp(unsigned *utc) {
    static const u8 servers[2][4] = { { 216, 239, 35, 0 }, { 162, 159, 200, 1 } };
    int gw = 0;
    for (unsigned t = 0; t < 60 && !gw; t++) {
        if ((t % 15) == 0) send_arp();
        poll_rx(0, 0);
        gw = gwmac[0] | gwmac[1] | gwmac[2] | gwmac[3] | gwmac[4] | gwmac[5];
        if (!gw) tick();
    }
    if (!gw) return 0;
    u8 pkt[48];
    for (int s = 0; s < 2; s++) {
        unsigned ep = 0;
        for (unsigned t = 0; t < 60 && !ep; t++) {
            if ((t % 15) == 0) {
                zero_bytes(pkt, sizeof pkt);
                pkt[0] = 0x1b;                         // LI 0, VN 3, mode 3 (client)
                send_udp(servers[s], 12345, 123, pkt, sizeof pkt);
            }
            for (int k = 0; k < 8 && !ep; k++) { poll_rx(servers[s], &ep); if (!ep) tick(); }
        }
        if (ep) { *utc = ep; return 1; }
    }
    return 0;
}

static int rtl8139_init(unsigned dev, unsigned fn, Net *n) {
    u32 id = pci_read(dev, fn, 0);
    if ((id & 0xffffu) != 0x10ecu || (id >> 16) != 0x8139u) return 0;
    pci_write(dev, fn, 4, pci_read(dev, fn, 4) | 7u);
    u32 bar0 = pci_read(dev, fn, 0x10);
    if (!(bar0 & 1u)) return 0;
    iobase = bar0 & ~3u;

    outb((u16)(iobase + 0x37), 0x10);
    for (unsigned i = 0; i < 10000 && (inb((u16)(iobase + 0x37)) & 0x10); i++) {}
    for (int i = 0; i < 6; i++) n->mac[i] = inb((u16)(iobase + i));
    copy_bytes(mac, n->mac, 6);
    outb((u16)(iobase + 0x52), inb((u16)(iobase + 0x52)) & ~0x0cu);
    u16 bmcr = inw((u16)(iobase + 0x62));
    u16 bmsr = inw((u16)(iobase + 0x64));
    n->link = (bmsr & 0x0004u) ? 1u : 0u;
    n->speed = (bmcr & 0x1000u) ? 100u : 10u;
    n->rx = n->tx = 0;

    zero_bytes(rxbuf, sizeof rxbuf);
    outl((u16)(iobase + 0x30), (u32)(u64)rxbuf);            // RBSTART
    outl((u16)(iobase + 0x44), 0x0000000fu);           // RCR: AB|AM|AP|AAP, wrap at 8 KiB
    outw((u16)(iobase + 0x3c), 0);                     // IntrMask: polled
    outw((u16)(iobase + 0x3e), 0xffff);                // clear IntrStatus
    outb((u16)(iobase + 0x37), 0x0c);                  // ChipCmd: Rx+Tx enable
    outl((u16)(iobase + 0x40), 0x03000700u);           // TCR: IFG96 + max DMA burst
    outb((u16)(iobase + 0xec), 0x3c);                  // TxThresh

    card = 0;
    const char *nm = "RTL8139 Fast Ethernet";
    unsigned i = 0;
    for (; i + 1 < sizeof n->name && nm[i]; i++) n->name[i] = nm[i];
    for (; i < sizeof n->name; i++) n->name[i] = 0;
    n->ntp = net_ntp;
    n->dns = net_dns;
    return 1;
}

static int e1000_init(unsigned dev, unsigned fn, Net *n) {
    u32 id = pci_read(dev, fn, 0);
    if ((id & 0xffffu) != 0x8086u) return 0;
    u32 devid = id >> 16;
    if (devid != 0x100eu && devid != 0x10d3u && devid != 0x100fu) return 0;
    pci_write(dev, fn, 4, pci_read(dev, fn, 4) | 7u);
    u32 bar = pci_read(dev, fn, 0x10);
    if (bar & 1u) return 0;                 // need a memory (MMIO) BAR, not I/O
    mmio = bar & ~0xfu;

    // Soft reset, then wait for RST to clear.
    EW(0x0000, ER(0x0000) | (1u << 26));
    for (unsigned i = 0; i < 100000 && (ER(0x0000) & (1u << 26)); i++) {}

    // The controller loads RAL/RAH from the EEPROM on reset.
    u32 ral = ER(0x5400), rah = ER(0x5404);
    mac[0] = (u8)ral; mac[1] = (u8)(ral >> 8);
    mac[2] = (u8)(ral >> 16); mac[3] = (u8)(ral >> 24);
    mac[4] = (u8)rah; mac[5] = (u8)(rah >> 8);

    // Receive ring: 16 descriptors, 2 KiB buffers each.
    for (unsigned i = 0; i < 16; i++) {
        rxr[i].addr = (u64)rxframe[i]; rxr[i].st = 0; rxr[i].len = 0;
    }
    EW(0x2800, (u32)(u64)rxr); EW(0x2804, 0); EW(0x2808, 16u * 16u);
    EW(0x2810, 0); EW(0x2818, 15);          // RDH=0, RDT=15
    rx_rdt = 0;
    EW(0x0100, 0x8000u | 0x8u | 0x10u | 0x1u);  // RCTL: BAM|UPE|MPE|EN

    // Transmit ring.
    for (unsigned i = 0; i < 16; i++) { txr[i].addr = 0; txr[i].st = 0; }
    EW(0x3800, (u32)(u64)txr); EW(0x3804, 0); EW(0x3808, 16u * 16u);
    EW(0x3810, 0); EW(0x3818, 0);
    tx_next = 0;
    EW(0x0410, 0x0060200au);                // TIPG
    EW(0x0400, 0x00200f0au);                // TCTL: EN|PSP|RTLC|CT|COLD

    // Bring the link up.
    EW(0x0000, ER(0x0000) | 0x40u);         // CTRL.SLU

    for (int k = 0; k < 6; k++) n->mac[k] = mac[k];
    n->mmio = mmio;
    n->link = 1;
    n->speed = 100;
    n->rx = n->tx = 0;
    card = 1;
    const char *nm = devid == 0x100eu ? "Intel 82540EM Gigabit"
                   : devid == 0x100fu ? "Intel 82545EM Gigabit"
                   : "Intel 82574L Gigabit";
    unsigned i = 0;
    for (; i + 1 < sizeof n->name && nm[i]; i++) n->name[i] = nm[i];
    for (; i < sizeof n->name; i++) n->name[i] = 0;
    n->ntp = net_ntp;
    n->dns = net_dns;
    return 1;
}

int SYSV DriverEntry(Net *n) {
    n->present = 0;
    n->ntp = 0;
    n->dns = 0;
    rx_off = 0;
    tx_desc = 0;
    for (unsigned dev = 0; dev < 32; dev++) {
        for (unsigned fn = 0; fn < 8; fn++) {
            if (rtl8139_init(dev, fn, n) || e1000_init(dev, fn, n)) {
                n->present = 1;
                return 1;
            }
        }
    }
    return 0;
}
