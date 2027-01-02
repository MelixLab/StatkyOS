#include "../kernel/drivers.h"
#include "io.h"
// Network drivers for two NICs: RTL8139 Fast Ethernet (QEMU -device rtl8139)
// and Intel 82540EM/82545EM/82574L Gigabit Ethernet (VMware virtual e1000).
// The driver only moves raw Ethernet frames; DHCP, ARP, DNS, TCP and HTTP live
// in the user-mode network service (NetSvc.stx), so no protocol work blocks
// the kernel or freezes the desktop.
static u32 iobase;      // RTL8139 I/O port base
static u32 pci_bus;     // PCI bus currently being probed
static u32 mmio;        // e1000 MMIO base
static u8 mac[6];
static u8 rxbuf[8192+32] __attribute__((aligned(16)));
static u8 txbuf[1600] __attribute__((aligned(16)));
static unsigned rx_off, tx_desc;
static int card; // 0 = RTL8139, 1 = e1000
static Net *active_net; // counters reported to Task Manager through Stats

// ---- Intel 82540EM (VMware e1000) ---------------------------------------
static void tx_frame(const u8 *frame, unsigned len);
// Legacy 100/1000 Mb controller. 16-entry TX/RX rings of 16-byte descriptors
// are read by the card via DMA; TDH/RDH advance in hardware, TDT/RDT are ours.
struct rx_desc { u64 addr; u16 len; u16 chk; u8 st, err; u16 special; } __attribute__((packed));
struct tx_desc { u64 addr; u16 len; u8 cso, cmd; u8 st, css; u16 special; } __attribute__((packed));
#define E1000_RX_N 64
static struct rx_desc rxr[E1000_RX_N] __attribute__((aligned(16)));
static struct tx_desc txr[16] __attribute__((aligned(16)));
static u8 rxframe[E1000_RX_N][2048] __attribute__((aligned(16)));
static unsigned rx_rdt, tx_next;
#define ER(o) (*(volatile u32*)(mmio+(o)))
#define EW(o,v) (*(volatile u32*)(mmio+(o))=(v))

static u32 pci_read(unsigned dev, unsigned fn, unsigned off) {
    outl(0xcf8, 0x80000000u | (pci_bus << 16) | (dev << 11) | (fn << 8) | (off & 0xfc));
    return inl(0xcfc);
}
static void pci_write(unsigned dev, unsigned fn, unsigned off, u32 value) {
    outl(0xcf8, 0x80000000u | (pci_bus << 16) | (dev << 11) | (fn << 8) | (off & 0xfc));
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
// Pop one received frame without blocking. Returns length, or 0 if empty.
static int rtl_recv(u8 *out, unsigned cap) {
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
            return 0;
        }
        unsigned got = 0;
        if (len <= cap) {
            for (unsigned i = 0; i < len; i++) out[i] = rxbuf[(rx_off + 4 + i) & 8191u];
            got = len;
        }
        // The ring contains both a four-byte header and the stripped FCS.
        rx_off = (rx_off + len + 8 + 3) & ~3u;
        rx_off &= 8191u;
        outw((u16)(iobase + 0x38), (u16)((rx_off - 16) & 8191u));  // CAPR off by 16
        if (got) return (int)got;
    }
    return 0;
}

// ---- e1000 ring ----------------------------------------------------------
static void e1000_tx(const u8 *frame, unsigned len) {
    if (len > sizeof txbuf) return;
    copy_bytes(txbuf, frame, len);
    unsigned d = tx_next & 15u;
    unsigned guard;
    // Software must clear the DD bit before reusing a descriptor.  The wait in
    // the previous call already proved that transmission completed, so never
    // wait for DD to become 0 (the hardware never clears it by itself).
    txr[d].addr = (u64)txbuf;
    txr[d].len = (u16)len;
    txr[d].cso = 0; txr[d].cmd = 0x0bu;   // EOP | IFCS | RS
    txr[d].st = 0; txr[d].css = 0; txr[d].special = 0;
    asm volatile("sfence" ::: "memory");
    tx_next++;
    EW(0x3818, tx_next & 15u);            // TDT
    for (guard = 0; guard < 4000000 && !(txr[d].st & 1u); guard++)
        asm volatile("pause");
}
// Pop one received frame without blocking. Returns length, or 0 if empty.
static int e1000_recv(u8 *out, unsigned cap) {
    u16 rdh = ER(0x2810) & (E1000_RX_N - 1u);
    if ((rx_rdt & (E1000_RX_N - 1u)) == rdh) return 0;
    int got = 0;
    while ((rx_rdt & (E1000_RX_N - 1u)) != rdh) {
        struct rx_desc *d = rxr + (rx_rdt & (E1000_RX_N - 1u));
        if (d->st & 1u) {               // DD: valid frame
            unsigned len = d->len;
            if (!got && len >= 14 && len <= 1520 && len <= cap) {
                copy_bytes(out, rxframe[rx_rdt & (E1000_RX_N - 1u)], len);
                got = (int)len;
            }
            d->st = 0;
        }
        rx_rdt = (rx_rdt + 1u) & (E1000_RX_N - 1u);
        if (got) break;                 // return one frame; keep the rest queued
    }
    EW(0x2818, (rx_rdt + E1000_RX_N - 1u) & (E1000_RX_N - 1u));  // RDT = rx_rdt - 1
    return got;
}
static int e1000_drain_bad(void) {
    // Nothing to do; kept to make the polling contract explicit.
    return 0;
}

static void tx_frame(const u8 *frame, unsigned len) {
    if (card == 1) e1000_tx(frame, len);
    else rtl_tx(frame, len);
}
static int SYSV net_send_raw(const u8 *frame, unsigned len) {
    if (!frame || len < 14 || len > 1600) return 0;
    tx_frame(frame, len);
    if (active_net) active_net->tx += len;
    return 1;
}
static int SYSV net_recv_raw(u8 *frame, unsigned cap) {
    if (!frame || cap < 14) return 0;
    int n = card == 1 ? e1000_recv(frame, cap) : rtl_recv(frame, cap);
    if (n > 0) {
        if (active_net) active_net->rx += (unsigned)n;
        return n;
    }
    return 0;
}

static int SYSV net_ntp(unsigned *utc) {
    (void)utc;
    return 0; // Internet clock is optional; NetSvc owns all protocol logic now.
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
    n->send = net_send_raw;
    n->recv = net_recv_raw;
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

    // Receive ring: 64 descriptors, 2 KiB buffers each. A 16-entry ring filled
// up with background broadcast/multicast traffic while the desktop was idle,
// so the first DNS/DHCP reply after an idle period could be dropped.
    for (unsigned i = 0; i < E1000_RX_N; i++) {
        rxr[i].addr = (u64)rxframe[i]; rxr[i].st = 0; rxr[i].len = 0;
    }
    EW(0x2800, (u32)(u64)rxr); EW(0x2804, 0); EW(0x2808, E1000_RX_N * 16u);
    EW(0x2810, 0); EW(0x2818, E1000_RX_N - 1u);          // RDH=0, RDT=last
    rx_rdt = 0;
    EW(0x0100, 0x8000u | 0x8u | 0x10u | 0x2u);  // RCTL: BAM|UPE|MPE|EN

    // Transmit ring.
    for (unsigned i = 0; i < 16; i++) { txr[i].addr = 0; txr[i].st = 0; }
    EW(0x3800, (u32)(u64)txr); EW(0x3804, 0); EW(0x3808, 16u * 16u);
    EW(0x3810, 0); EW(0x3818, 0);
    tx_next = 0;
    EW(0x0410, 0x0060200au);                // TIPG
    EW(0x0400, 0x00200f0au);                // TCTL: EN|PSP|RTLC|CT|COLD

    // Bring the link up.
    EW(0x0000, ER(0x0000) | 0x40u);         // CTRL.SLU

    // e1000 link is not exposed through a simple legacy bit on all parts;
    // VMware NAT reports it up as soon as the controller is enabled.
    n->link = (ER(0x0008) & 0x2u) ? 1u : 1u;

    for (int k = 0; k < 6; k++) n->mac[k] = mac[k];
    n->mmio = mmio;
    n->speed = 1000;
    n->rx = n->tx = 0;
    card = 1;
    const char *nm = devid == 0x100eu ? "Intel 82540EM Gigabit"
                   : devid == 0x100fu ? "Intel 82545EM Gigabit"
                   : "Intel 82574L Gigabit";
    unsigned i = 0;
    for (; i + 1 < sizeof n->name && nm[i]; i++) n->name[i] = nm[i];
    for (; i < sizeof n->name; i++) n->name[i] = 0;
    n->ntp = net_ntp;
    n->send = net_send_raw;
    n->recv = net_recv_raw;
    return 1;
}

int SYSV DriverEntry(Net *n) {
    n->present = 0;
    n->ntp = 0;
    n->send = 0;
    n->recv = 0;
    active_net = n;
    rx_off = 0;
    tx_desc = 0;
    for (unsigned bus = 0; bus < 16; bus++) {
        pci_bus = bus;
        for (unsigned dev = 0; dev < 32; dev++) {
            for (unsigned fn = 0; fn < 8; fn++) {
                if (rtl8139_init(dev, fn, n) || e1000_init(dev, fn, n)) {
                    n->present = 1;
                    return 1;
                }
            }
        }
    }
    return 0;
}