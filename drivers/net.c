#include "../kernel/drivers.h"
#include "io.h"
// RTL8139 Fast Ethernet driver. Detects the card on the PCI bus, initialises the
// RX ring and TX descriptors, reports link/speed, and fetches the current time
// from an Internet NTP server over UDP (polled once, right after boot).
static u32 iobase;
static u8 mac[6], gwmac[6];
static u8 rxbuf[8192+32] __attribute__((aligned(16)));
static u8 txbuf[1600] __attribute__((aligned(16)));
static unsigned rx_off, ip_id, tx_desc;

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
// switch away mid-sync. A busy wait is enough for slirp to answer.
static void tick(void) {
    for (volatile unsigned i = 0; i < 2000000; i++) {}
}
// The chip round-robins its four TX descriptors; the driver must too.
static void tx_frame(const u8 *frame, unsigned len) {
    if (len > sizeof txbuf) return;
    copy_bytes(txbuf, frame, len);
    unsigned d = tx_desc & 3u;
    tx_desc++;
    outl((u16)(iobase + 0x20 + d * 4), (u32)(u64)txbuf);   // TSAD[d]
    outl((u16)(iobase + 0x10 + d * 4), len);          // TSD[d]: start transmit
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

// Poll the RX ring: learn the gateway MAC from ARP, and watch for our NTP reply.
static int poll_rx(const u8 *want_ip, unsigned *epoch) {
    int want_ntp = want_ip != 0;
    int got = 0;
    for (;;) {
        u16 cbr = (u16)(inw((u16)(iobase + 0x3a)) & 8191u);
        if (cbr == rx_off) break;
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
        rx_off = (rx_off + len + 4 + 3) & ~3u;
        rx_off &= 8191u;
        outw((u16)(iobase + 0x38), (u16)((rx_off - 16) & 8191u));  // CAPR is off by 16
        unsigned et = ((unsigned)pkt[12] << 8) | pkt[13];
        if (et == 0x0806 && len >= 42) {
            if (((pkt[20] << 8) | pkt[21]) == 2 &&
                pkt[28] == 10 && pkt[29] == 0 && pkt[30] == 2 && pkt[31] == 2) {
                copy_bytes(gwmac, pkt + 22, 6);
            }
        } else if (want_ntp && et == 0x0800 && len >= 42) {
            u8 *ip = pkt + 14;
            unsigned ihl = (unsigned)(ip[0] & 15u) * 4u;
            if (ihl >= 20 && ip[9] == 17 && len >= 14 + ihl + 8 + 48 &&
                ip[12] == want_ip[0] && ip[13] == want_ip[1] &&
                ip[14] == want_ip[2] && ip[15] == want_ip[3]) {
                u8 *udp = ip + ihl;
                unsigned sp = ((unsigned)udp[0] << 8) | udp[1];
                unsigned dp = ((unsigned)udp[2] << 8) | udp[3];
                if (sp == 123 && dp == 12345) {
                    u8 *ntp = udp + 8;
                    u32 secs = ((u32)ntp[40] << 24) | ((u32)ntp[41] << 16) | ((u32)ntp[42] << 8) | ntp[43];
                    if (secs > 2208988800u) { *epoch = secs - 2208988800u; got = 1; }
                }
            }
        }
    }
    return got;
}

static int SYSV net_ntp(unsigned *utc) {
    static const u8 servers[2][4] = { { 216, 239, 35, 0 }, { 162, 159, 200, 1 } };
    int gw = 0;
    rx_off = 0;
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

int SYSV DriverEntry(Net *n) {
    n->present = 0;
    n->ntp = 0;
    rx_off = 0;
    tx_desc = 0;
    for (unsigned dev = 0; dev < 32; dev++) {
        for (unsigned fn = 0; fn < 8; fn++) {
            u32 id = pci_read(dev, fn, 0);
            if ((id & 0xffffu) != 0x10ecu || (id >> 16) != 0x8139u) continue;
            // Enable I/O space, memory space and bus mastering (DMA).
            pci_write(dev, fn, 4, pci_read(dev, fn, 4) | 7u);
            u32 bar0 = pci_read(dev, fn, 0x10);
            if (!(bar0 & 1u)) continue;
            iobase = bar0 & ~3u;

            // Soft reset; wait for the reset bit to clear itself.
            outb((u16)(iobase + 0x37), 0x10);
            for (unsigned i = 0; i < 10000 && (inb((u16)(iobase + 0x37)) & 0x10); i++) {}

            // MAC address lives at register 0..5.
            for (int i = 0; i < 6; i++) n->mac[i] = inb((u16)(iobase + i));
            copy_bytes(mac, n->mac, 6);

            // CONFIG1: clear the EEMODE bits (bit2/3) so the PHY runs normally.
            outb((u16)(iobase + 0x52), inb((u16)(iobase + 0x52)) & ~0x0cu);

            // MII PHY registers: BMCR at 0x62, BMSR at 0x64.
            u16 bmcr = inw((u16)(iobase + 0x62));
            u16 bmsr = inw((u16)(iobase + 0x64));
            // BMSR bit2 = Link Status; BMCR bit12 = speed select (1=100M).
            n->link = (bmsr & 0x0004u) ? 1u : 0u;
            n->speed = (bmcr & 0x1000u) ? 100u : 10u;
            n->rx = n->tx = 0;

            // RX ring: 8K with packet wrap, accept broadcast/multicast/physical.
            zero_bytes(rxbuf, sizeof rxbuf);
            outl((u16)(iobase + 0x30), (u32)(u64)rxbuf);            // RBSTART
            outl((u16)(iobase + 0x44), 0x0000008fu);           // RCR: AB|AM|AP|AAP|WRAP
            outw((u16)(iobase + 0x3c), 0);                     // IntrMask: polled
            outw((u16)(iobase + 0x3e), 0xffff);                // clear IntrStatus
            outb((u16)(iobase + 0x37), 0x0c);                  // ChipCmd: Rx+Tx enable
            outl((u16)(iobase + 0x40), 0x03000700u);           // TCR: IFG96 + max DMA burst
            outb((u16)(iobase + 0xec), 0x3c);                  // TxThresh

            n->present = 1;
            const char *nm = "RTL8139 Fast Ethernet";
            unsigned i2 = 0;
            for (; i2 + 1 < sizeof n->name && nm[i2]; i2++) n->name[i2] = nm[i2];
            for (; i2 < sizeof n->name; i2++) n->name[i2] = 0;
            n->ntp = net_ntp;
            return 1;
        }
    }
    return 0;
}
