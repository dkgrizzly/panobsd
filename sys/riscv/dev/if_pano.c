/*
 * Copyright (c) 1992, 1993
 *      The Regents of the University of California.  All rights reserved.
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 * 3. Neither the name of the University nor the names of its contributors
 *    may be used to endorse or promote products derived from this software
 *    without specific prior written permission.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/mbuf.h>
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <sys/errno.h>
#include <sys/kernel.h>

#include <net/if.h>
#include <net/if_types.h>

#ifdef INET
#include <netinet/in.h>
#include <netinet/in_var.h>
#include <netinet/if_ether.h>
#endif

#include <machine/machConst.h>
#include <machine/bootinfo.h>

#include "panoeth.h"

struct pano_softc {
    struct arpcom sc_ac;
    u_int32_t     sc_phy;
    int           sc_attached;
    int           sc_link_up;
    u_int16_t     sc_mbps;
};

static struct pano_softc pano_softc[NPANOETH];
static u_int8_t __attribute__((aligned(4))) pano_tx_buf[1536];
static u_int8_t __attribute__((aligned(4))) pano_rx_buf[1536];

static int  pano_ioctl __P((struct ifnet *, u_long, caddr_t));
static void pano_start __P((struct ifnet *));
static void pano_watchdog __P((int));
void        if_pano_intr __P((int));

static inline u_int32_t
rd32le(const u_int8_t *p)
{
    return (u_int32_t)p[0] | ((u_int32_t)p[1] << 8) |
           ((u_int32_t)p[2] << 16) | ((u_int32_t)p[3] << 24);
}

static inline void
wr32le(u_int8_t *p, u_int32_t v)
{
    p[0] = (u_int8_t)v;
    p[1] = (u_int8_t)(v >> 8);
    p[2] = (u_int8_t)(v >> 16);
    p[3] = (u_int8_t)(v >> 24);
}

static u_int16_t
mdio_read(u_int32_t phy, u_int32_t reg)
{
    u_int32_t w = 0;
    while ((PANO_ETH_STATUS & PANO_ETH_STAT_MDIO_BSY) && w++ < 100000u)
        ;
    if (w >= 100000u)
        return 0xFFFFu;
    PANO_ETH_MDIO_CMD = ((phy & 0x1Fu) << 5) | (reg & 0x1Fu) | PANO_ETH_MDIO_READ;
    w = 0;
    while ((PANO_ETH_STATUS & PANO_ETH_STAT_MDIO_BSY) && w++ < 100000u)
        ;
    if (w >= 100000u)
        return 0xFFFFu;
    return (u_int16_t)(PANO_ETH_MDIO_DATA & 0xFFFFu);
}

static void
mdio_write(u_int32_t phy, u_int32_t reg, u_int16_t val)
{
    u_int32_t w = 0;
    while ((PANO_ETH_STATUS & PANO_ETH_STAT_MDIO_BSY) && w++ < 100000u)
        ;
    if (w >= 100000u)
        return;
    PANO_ETH_MDIO_CMD = ((u_int32_t)val << 16) | ((phy & 0x1Fu) << 5) | (reg & 0x1Fu);
    w = 0;
    while ((PANO_ETH_STATUS & PANO_ETH_STAT_MDIO_BSY) && w++ < 100000u)
        ;
}

static void
pano_phy_probe(struct pano_softc *sc)
{
    u_int32_t a;
    u_int16_t bmcr;

    sc->sc_phy = 0;
    for (a = 1; a <= 32; a++) {
        u_int32_t p = a & 31u;
        u_int16_t id = mdio_read(p, 2u);
        if (id != 0xFFFFu && id != 0x0000u) {
            sc->sc_phy = p;
            break;
        }
    }
    bmcr = mdio_read(sc->sc_phy, 0u);
    if (bmcr != 0xFFFFu && (bmcr & 0x0C00u))
        mdio_write(sc->sc_phy, 0u, (u_int16_t)((bmcr & ~0x0C00u) | 0x1200u));
}

static void
pano_sync_link(struct pano_softc *sc)
{
    u_int16_t bmsr, id;
    u_int32_t ctrl = PANO_ETH_CTRL;
    int up;

    (void)mdio_read(sc->sc_phy, 1u);
    bmsr = mdio_read(sc->sc_phy, 1u);
    up = (bmsr != 0xFFFFu)
         ? ((bmsr & (1u << 2)) ? 1 : 0)
         : ((PANO_ETH_STATUS & PANO_ETH_STAT_PHY_LINK) ? 1 : 0);

    sc->sc_link_up = up;
    if (!up) {
        sc->sc_mbps = 0;
        return;
    }

    id = mdio_read(sc->sc_phy, 2u);
    if (PANO_IS_G1()) {
        ctrl &= ~PANO_ETH_CTRL_GMII;
        PANO_ETH_CTRL = ctrl;
        if (id == 0x0022u) {
            u_int16_t phyctrl = mdio_read(sc->sc_phy, 31u);
            u_int16_t opmode  = (u_int16_t)((phyctrl >> 2) & 7u);
            if (opmode == 1u || opmode == 5u)
                sc->sc_mbps = 10;
            else if (opmode == 2u || opmode == 6u)
                sc->sc_mbps = 100;
            else {
                u_int16_t anlpar = mdio_read(sc->sc_phy, 5u);
                sc->sc_mbps = (anlpar != 0xFFFFu && (anlpar & 0x0180u)) ? 100 : 10;
            }
        } else {
            sc->sc_mbps = 100;
        }
        return;
    }

    if (id == 0x0141u) {
        u_int16_t ssr = mdio_read(sc->sc_phy, 17u);
        u_int16_t spd = (u_int16_t)((ssr >> 14) & 3u);
        if (spd == 2u) {
            ctrl |= PANO_ETH_CTRL_GMII;
            sc->sc_mbps = 1000;
        } else {
            ctrl &= ~PANO_ETH_CTRL_GMII;
            sc->sc_mbps = (spd == 1u) ? 100 : 10;
        }
        PANO_ETH_CTRL = ctrl;
    } else {
        sc->sc_mbps = (ctrl & PANO_ETH_CTRL_GMII) ? 1000 : 100;
    }
}

static void
pano_init(struct pano_softc *sc)
{
    struct ifnet *ifp = &sc->sc_ac.ac_if;
    u_int32_t ctrl;
    int s = splimp();

    pano_sync_link(sc);
    while (PANO_ETH_STATUS & PANO_ETH_STAT_RX_AVAIL)
        PANO_ETH_RX_POP = 1u;
    ctrl = PANO_ETH_CTRL_RX_EN | PANO_ETH_CTRL_TX_EN | PANO_ETH_CTRL_IRQ_RX;
    if (!PANO_IS_G1() && (sc->sc_mbps == 1000 || sc->sc_mbps == 0))
        ctrl |= PANO_ETH_CTRL_GMII;
    PANO_ETH_CTRL = ctrl;
    PANO_IRQ_ENABLE |= PANO_IRQ_ETH;

    ifp->if_flags |= IFF_RUNNING;
    ifp->if_flags &= ~IFF_OACTIVE;
    pano_start(ifp);
    splx(s);
}

static void
pano_stop(struct pano_softc *sc)
{
    struct ifnet *ifp = &sc->sc_ac.ac_if;
    int s = splimp();

    PANO_ETH_CTRL &= ~(PANO_ETH_CTRL_RX_EN | PANO_ETH_CTRL_TX_EN | PANO_ETH_CTRL_IRQ_RX);
    ifp->if_flags &= ~(IFF_RUNNING | IFF_OACTIVE);
    splx(s);
}

static void
pano_tick(void *arg)
{
    struct pano_softc *sc = (struct pano_softc *)arg;
    int s = splimp();

    pano_sync_link(sc);
    if (sc->sc_ac.ac_if.if_flags & IFF_UP)
        if_pano_intr(0);
    splx(s);
    timeout(pano_tick, sc, hz);
}

void
if_pano_attach(int unit)
{
    struct pano_softc *sc = &pano_softc[unit];
    struct ifnet *ifp = &sc->sc_ac.ac_if;
    u_int8_t defmac[6] = { 0x02, 0x50, 0x42, 0x53, 0x44, 0x01 };
    int i;

    if (unit >= NPANOETH)
        return;

    bzero(sc, sizeof(*sc));
    if (bootinfo_valid && bootinfo.net_valid &&
        !(bootinfo.mac[0] & 1u) &&
        (bootinfo.mac[0] | bootinfo.mac[1] | bootinfo.mac[2] |
         bootinfo.mac[3] | bootinfo.mac[4] | bootinfo.mac[5]) != 0) {
        bcopy(bootinfo.mac, sc->sc_ac.ac_enaddr, 6);
    } else {
        bcopy(defmac, sc->sc_ac.ac_enaddr, 6);
    }

    pano_phy_probe(sc);
    pano_sync_link(sc);

    ifp->if_unit     = unit;
    ifp->if_name     = "pano";
    ifp->if_mtu      = ETHERMTU;
    ifp->if_flags    = IFF_BROADCAST | IFF_SIMPLEX | IFF_MULTICAST;
    ifp->if_ioctl    = pano_ioctl;
    ifp->if_output   = ether_output;
    ifp->if_start    = pano_start;
    ifp->if_watchdog = pano_watchdog;
    ifp->if_type     = IFT_ETHER;
    ifp->if_addrlen  = 6;
    ifp->if_hdrlen   = 14;
    ifp->if_snd.ifq_maxlen = IFQ_MAXLEN;

    if_attach(ifp);
    ether_ifattach(ifp);

    sc->sc_attached = 1;
    printf("pano%d at 0x%08x irq 4: mac ", unit, PANO_ETH_BASE);
    for (i = 0; i < 6; i++)
        printf("%s%02x", i ? ":" : "", sc->sc_ac.ac_enaddr[i]);
    if (sc->sc_link_up)
        printf(" (link up %uM)\n", sc->sc_mbps);
    else
        printf(" (no carrier)\n");

    timeout(pano_tick, sc, hz);
}

static void
pano_start(struct ifnet *ifp)
{
    struct pano_softc *sc = &pano_softc[ifp->if_unit];
    struct mbuf *m0, *m;

    if ((ifp->if_flags & (IFF_UP | IFF_RUNNING)) != (IFF_UP | IFF_RUNNING))
        return;

    while (ifp->if_snd.ifq_head != NULL) {
        u_int32_t len = 0, words, i, wait;
        volatile u_int32_t *dst;

        for (wait = 0; wait < 20000u; wait++) {
            if (PANO_ETH_STATUS & PANO_ETH_STAT_TX_READY)
                break;
        }
        if (!(PANO_ETH_STATUS & PANO_ETH_STAT_TX_READY)) {
            ifp->if_flags |= IFF_OACTIVE;
            break;
        }

        IF_DEQUEUE(&ifp->if_snd, m0);
        if (!m0)
            break;

        for (m = m0; m; m = m->m_next) {
            if (len + (u_int32_t)m->m_len > sizeof(pano_tx_buf)) {
                m_freem(m0);
                ifp->if_oerrors++;
                goto next_pkt;
            }
            bcopy(mtod(m, caddr_t), pano_tx_buf + len, (u_int)m->m_len);
            len += (u_int32_t)m->m_len;
        }
        m_freem(m0);

        if (len < 60u) {
            bzero(pano_tx_buf + len, 60u - len);
            len = 60u;
        }

        words = (len + 3u) >> 2;
        dst = PANO_ETH_BUF_PTR;
        for (i = 0; i < words; i++)
            dst[i] = rd32le(pano_tx_buf + i * 4u);
        PANO_ETH_TX_PUSH = len;
        ifp->if_opackets++;
next_pkt:
        ;
    }
    (void)sc;
}

void
if_pano_intr(int unit)
{
    struct pano_softc *sc = &pano_softc[unit];
    struct ifnet *ifp = &sc->sc_ac.ac_if;

    if (unit >= NPANOETH || !sc->sc_attached)
        return;

    while (PANO_ETH_STATUS & PANO_ETH_STAT_RX_AVAIL) {
        u_int32_t len = PANO_ETH_RX_LEN & 0x7FFu;
        u_int32_t words, i, pay_len;
        volatile u_int32_t *src;
        struct ether_header eh;
        struct mbuf *m, *top, **mp;
        u_int32_t off;

        if (len < sizeof(eh) + 1u || len > 1536u) {
            PANO_ETH_RX_POP = 1u;
            ifp->if_ierrors++;
            continue;
        }

        src = PANO_ETH_BUF_PTR;
        words = (len + 3u) >> 2;
        for (i = 0; i < words; i++)
            wr32le(pano_rx_buf + i * 4u, src[i]);
        PANO_ETH_RX_POP = 1u;

        bcopy(pano_rx_buf, &eh, sizeof(eh));
        eh.ether_type = ntohs(eh.ether_type);
        pay_len = len - sizeof(eh);

        MGETHDR(m, M_DONTWAIT, MT_DATA);
        if (!m) {
            ifp->if_ierrors++;
            continue;
        }
        m->m_pkthdr.rcvif = ifp;
        m->m_pkthdr.len = (int)pay_len;
        m->m_len = MHLEN;
        top = NULL;
        mp = &top;
        off = sizeof(eh);

        while (pay_len > 0) {
            u_int32_t chunk;
            if (top) {
                MGET(m, M_DONTWAIT, MT_DATA);
                if (!m) {
                    m_freem(top);
                    top = NULL;
                    break;
                }
                m->m_len = MLEN;
            }
            if (pay_len >= MINCLSIZE) {
                MCLGET(m, M_DONTWAIT);
                if (m->m_flags & M_EXT)
                    m->m_len = MCLBYTES;
            }
            chunk = (pay_len < (u_int32_t)m->m_len) ? pay_len : (u_int32_t)m->m_len;
            bcopy(pano_rx_buf + off, mtod(m, caddr_t), chunk);
            m->m_len = (int)chunk;
            *mp = m;
            mp = &m->m_next;
            off += chunk;
            pay_len -= chunk;
        }

        if (!top) {
            ifp->if_ierrors++;
            continue;
        }

        ifp->if_ipackets++;
        ether_input(ifp, &eh, top);
    }

    if (ifp->if_flags & IFF_OACTIVE) {
        ifp->if_flags &= ~IFF_OACTIVE;
        pano_start(ifp);
    }
}

static int
pano_ioctl(struct ifnet *ifp, u_long cmd, caddr_t data)
{
    struct pano_softc *sc = &pano_softc[ifp->if_unit];
    struct ifaddr *ifa = (struct ifaddr *)data;
    int s = splimp();
    int error = 0;

    switch (cmd) {
    case SIOCSIFADDR:
        ifp->if_flags |= IFF_UP;
        pano_init(sc);
        switch (ifa->ifa_addr->sa_family) {
#ifdef INET
        case AF_INET:
            sc->sc_ac.ac_ipaddr = IA_SIN(ifa)->sin_addr;
            arpwhohas(&sc->sc_ac, &IA_SIN(ifa)->sin_addr);
            break;
#endif
        default:
            break;
        }
        break;

    case SIOCSIFFLAGS:
        if ((ifp->if_flags & IFF_UP) == 0 && (ifp->if_flags & IFF_RUNNING))
            pano_stop(sc);
        else if ((ifp->if_flags & IFF_UP) && !(ifp->if_flags & IFF_RUNNING))
            pano_init(sc);
        break;

    case SIOCADDMULTI:
    case SIOCDELMULTI:
        error = 0;
        break;

    default:
        error = EINVAL;
        break;
    }

    splx(s);
    return error;
}

static void
pano_watchdog(int unit)
{
    struct pano_softc *sc = &pano_softc[unit];
    sc->sc_ac.ac_if.if_flags &= ~IFF_OACTIVE;
    pano_start(&sc->sc_ac.ac_if);
}
