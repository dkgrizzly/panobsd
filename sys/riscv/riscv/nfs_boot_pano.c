/*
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

#ifdef NFS_BOOT_HOST_TEST
#include <sys/types.h>
#include <arpa/inet.h>
#include <string.h>
#include <stdio.h>
#include "../include/nfs_boot.h"
#ifndef bzero
#define bzero(p, n) memset((p), 0, (n))
#endif
#ifndef bcopy
#define bcopy(s, d, n) memcpy((d), (s), (n))
#endif
#else
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/kernel.h>
#include <sys/proc.h>
#include <sys/mbuf.h>
#include <sys/socket.h>
#include <sys/socketvar.h>
#include <sys/uio.h>
#include <sys/mount.h>
#include <sys/errno.h>

#include <net/if.h>
#include <netinet/in.h>

#include <nfs/rpcv2.h>
#include <nfs/nfsproto.h>
#include <nfs/nfs.h>
#include <nfs/nfsdiskless.h>

#include <machine/bootinfo.h>
#include <machine/nfs_boot.h>
#endif

#ifndef PMAPPORT
#define PMAPPORT        111
#endif
#ifndef RPCPROG_PMAP
#define RPCPROG_PMAP    100000
#endif
#ifndef PMAPVERS
#define PMAPVERS        2
#endif
#ifndef PMAPPROC_GETPORT
#define PMAPPROC_GETPORT 3
#endif
#ifndef RPCMNT_VER3
#define RPCMNT_VER3     3
#endif
#ifndef NFS_VER2
#define NFS_VER2        2
#endif
#ifndef NFS_VER3
#define NFS_VER3        3
#endif

static int
tok_starts_with(const char *s, int slen, const char *prefix)
{
    int i = 0;

    while (prefix[i] != '\0') {
        if (i >= slen || s[i] != prefix[i])
            return 0;
        i++;
    }
    return 1;
}

static int
tok_equals(const char *s, int slen, const char *lit)
{
    int i = 0;

    while (lit[i] != '\0') {
        if (i >= slen || s[i] != lit[i])
            return 0;
        i++;
    }
    return (i == slen);
}

static int
parse_ipv4_span(const char *s, int maxlen, u_int32_t *out_nbo, int *consumed)
{
    u_int32_t ip_hbo = 0;
    int pos = 0;
    int oct;

    if (!s || !out_nbo || maxlen <= 0)
        return -1;

    for (oct = 0; oct < 4; oct++) {
        u_int32_t val = 0;
        int digits = 0;

        while (pos < maxlen && s[pos] >= '0' && s[pos] <= '9') {
            val = val * 10u + (u_int32_t)(s[pos] - '0');
            if (val > 255u)
                return -1;
            pos++;
            digits++;
        }
        if (digits == 0)
            return -1;
        ip_hbo = (ip_hbo << 8) | val;
        if (oct < 3) {
            if (pos >= maxlen || s[pos] != '.')
                return -1;
            pos++;
        }
    }

    *out_nbo = htonl(ip_hbo);
    if (consumed)
        *consumed = pos;
    return 0;
}

int
nfs_boot_parse_ipv4(const char *s, u_int32_t *out_nbo)
{
    int len = 0;
    int used = 0;

    if (!s || !out_nbo)
        return -1;
    while (s[len] != '\0')
        len++;
    if (parse_ipv4_span(s, len, out_nbo, &used) != 0)
        return -1;
    return (used == len) ? 0 : -1;
}

static int
parse_ip_arg(const char *val, int len, struct nfs_boot_cfg *cfg)
{
    /* Format: <client>[:<server>[:<gw>[:<netmask>]]] */
    u_int32_t *targets[4];
    int field = 0;
    int start = 0;
    int i;

    targets[0] = &cfg->client_ip_nbo;
    targets[1] = &cfg->server_ip_nbo;
    targets[2] = &cfg->gateway_nbo;
    targets[3] = &cfg->netmask_nbo;

    for (i = 0; i <= len && field < 4; i++) {
        if (i == len || val[i] == ':') {
            int flen = i - start;
            if (flen > 0) {
                u_int32_t ip_nbo = 0;
                int used = 0;
                if (parse_ipv4_span(val + start, flen, &ip_nbo, &used) != 0 ||
                    used != flen)
                    return -1;
                *(targets[field]) = ip_nbo;
            }
            field++;
            start = i + 1;
        }
    }
    return 0;
}

static int
parse_nfsroot_arg(const char *val, int len, struct nfs_boot_cfg *cfg)
{
    int comma = -1;
    int colon = -1;
    int path_start = 0;
    int path_end;
    int plen;
    int i;

    for (i = 0; i < len; i++) {
        if (val[i] == ',') {
            comma = i;
            break;
        }
    }
    path_end = (comma >= 0) ? comma : len;

    for (i = 0; i < path_end; i++) {
        if (val[i] == ':') {
            colon = i;
            break;
        }
    }

    if (colon >= 0) {
        u_int32_t srv_nbo = 0;
        int used = 0;
        if (colon == 0 ||
            parse_ipv4_span(val, colon, &srv_nbo, &used) != 0 ||
            used != colon)
            return -1;
        cfg->server_ip_nbo = srv_nbo;
        path_start = colon + 1;
    }

    plen = path_end - path_start;
    if (plen <= 0 || plen >= NFS_BOOT_PATH_MAX)
        return -1;
    if (val[path_start] != '/')
        return -1;

    bcopy(val + path_start, cfg->path, (size_t)plen);
    cfg->path[plen] = '\0';

    if (comma >= 0) {
        int pos = comma + 1;
        while (pos <= len) {
            int next = pos;
            int olen;
            while (next < len && val[next] != ',')
                next++;
            olen = next - pos;
            if (tok_equals(val + pos, olen, "v2") ||
                tok_equals(val + pos, olen, "vers=2") ||
                tok_equals(val + pos, olen, "nfsv2")) {
                cfg->force_version = 2;
                cfg->want_v3 = 0;
            } else if (tok_equals(val + pos, olen, "v3") ||
                       tok_equals(val + pos, olen, "vers=3") ||
                       tok_equals(val + pos, olen, "nfsv3")) {
                cfg->force_version = 3;
                cfg->want_v3 = 1;
            } else if (tok_equals(val + pos, olen, "ro")) {
                cfg->rdonly = 1;
            } else if (tok_equals(val + pos, olen, "rw")) {
                cfg->rdonly = 0;
            }
            pos = next + 1;
        }
    }

    return 0;
}

int
nfs_boot_parse_args(const char *bootargs,
                    u_int32_t boot_ip_hbo, u_int32_t boot_mask_hbo,
                    u_int32_t boot_gw_hbo, u_int32_t boot_srv_hbo,
                    int net_valid, struct nfs_boot_cfg *cfg)
{
    const char *p;
    int has_root_nfs = 0;

    if (!cfg)
        return -1;
    bzero(cfg, sizeof(*cfg));
    cfg->want_v3 = 1;

    if (!bootargs)
        return -1;

    p = bootargs;
    while (*p != '\0') {
        const char *tok;
        int tlen = 0;

        while (*p == ' ' || *p == '\t')
            p++;
        if (*p == '\0')
            break;
        tok = p;
        while (*p != '\0' && *p != ' ' && *p != '\t') {
            p++;
            tlen++;
        }

        if (tok_equals(tok, tlen, "root=nfs")) {
            has_root_nfs = 1;
        } else if (tok_equals(tok, tlen, "ro")) {
            cfg->rdonly = 1;
        } else if (tok_equals(tok, tlen, "rw")) {
            cfg->rdonly = 0;
        } else if (tok_starts_with(tok, tlen, "nfsroot=")) {
            if (parse_nfsroot_arg(tok + 8, tlen - 8, cfg) != 0)
                return -1;
        } else if (tok_starts_with(tok, tlen, "ip=")) {
            if (parse_ip_arg(tok + 3, tlen - 3, cfg) != 0)
                return -1;
        }
    }

    if (!has_root_nfs || cfg->path[0] != '/')
        return -1;

    if (net_valid) {
        if (cfg->client_ip_nbo == 0 && boot_ip_hbo != 0)
            cfg->client_ip_nbo = htonl(boot_ip_hbo);
        if (cfg->netmask_nbo == 0 && boot_mask_hbo != 0)
            cfg->netmask_nbo = htonl(boot_mask_hbo);
        if (cfg->gateway_nbo == 0 && boot_gw_hbo != 0)
            cfg->gateway_nbo = htonl(boot_gw_hbo);
        if (cfg->server_ip_nbo == 0 && boot_srv_hbo != 0)
            cfg->server_ip_nbo = htonl(boot_srv_hbo);
    }

    if (cfg->netmask_nbo == 0 && cfg->client_ip_nbo != 0)
        cfg->netmask_nbo = htonl(0xFFFFFF00u);

    if (cfg->client_ip_nbo == 0 || cfg->server_ip_nbo == 0)
        return -1;

    cfg->enabled = 1;
    return 0;
}

int
nfs_xdr_encode_string(u_int32_t *buf, int max_words, const char *str)
{
    int len = 0;
    int words;
    u_int8_t *dst;

    if (!buf || !str)
        return -1;
    while (str[len] != '\0')
        len++;
    words = 1 + ((len + 3) / 4);
    if (words > max_words)
        return -1;

    bzero(buf, (size_t)words * 4u);
    buf[0] = htonl((u_int32_t)len);
    dst = (u_int8_t *)&buf[1];
    bcopy(str, dst, (size_t)len);
    return words;
}

int
nfs_rpc_build_call(u_int32_t *buf, int max_words, u_int32_t xid,
                   u_int32_t prog, u_int32_t vers, u_int32_t proc,
                   int use_unix_auth, const u_int32_t *args, int arg_words)
{
    int w = 0;
    int auth_words = use_unix_auth ? 10 : 2;
    int total;

    if (!buf || arg_words < 0)
        return -1;
    total = 6 + auth_words + 2 + arg_words;
    if (total > max_words)
        return -1;

    buf[w++] = htonl(xid);
    buf[w++] = htonl(0u); /* RPC_CALL */
    buf[w++] = htonl(2u); /* RPC_VER2 */
    buf[w++] = htonl(prog);
    buf[w++] = htonl(vers);
    buf[w++] = htonl(proc);

    if (use_unix_auth) {
        u_int8_t *mbytes;
        buf[w++] = htonl(1u);  /* RPCAUTH_UNIX */
        buf[w++] = htonl(32u); /* 8 words = 32 bytes body */
        buf[w++] = htonl(0u);  /* stamp */
        buf[w++] = htonl(7u);  /* machine name len */
        buf[w]     = 0;
        buf[w + 1] = 0;
        mbytes = (u_int8_t *)&buf[w];
        bcopy("panobsd", mbytes, 7);
        w += 2;
        buf[w++] = htonl(0u);  /* uid = 0 */
        buf[w++] = htonl(0u);  /* gid = 0 */
        buf[w++] = htonl(1u);  /* ngids = 1 */
        buf[w++] = htonl(0u);  /* gids[0] = 0 */
    } else {
        buf[w++] = htonl(0u); /* RPCAUTH_NULL */
        buf[w++] = htonl(0u);
    }

    /* Verifier: AUTH_NULL */
    buf[w++] = htonl(0u);
    buf[w++] = htonl(0u);

    if (arg_words > 0 && args != NULL) {
        bcopy(args, &buf[w], (size_t)arg_words * 4u);
        w += arg_words;
    }

    return w * 4;
}

int
nfs_rpc_parse_reply(const u_int32_t *buf, int nwords, u_int32_t expect_xid,
                    int *accept_stat_out, const u_int32_t **body_out,
                    int *body_words_out)
{
    u_int32_t verf_len;
    int verf_words;
    int hdr_words;

    if (!buf || nwords < 6)
        return -1;
    if (ntohl(buf[0]) != expect_xid || ntohl(buf[1]) != 1u)
        return -1;
    if (ntohl(buf[2]) != 0u) { /* !RPC_MSGACCEPTED */
        if (accept_stat_out)
            *accept_stat_out = -1;
        return -1;
    }

    verf_len = ntohl(buf[4]);
    if (verf_len > 400u)
        return -1;
    verf_words = (int)((verf_len + 3u) >> 2);
    hdr_words = 6 + verf_words;
    if (hdr_words > nwords)
        return -1;

    if (accept_stat_out)
        *accept_stat_out = (int)ntohl(buf[5 + verf_words]);
    if (body_out)
        *body_out = &buf[hdr_words];
    if (body_words_out)
        *body_words_out = nwords - hdr_words;
    return 0;
}

int
nfs_mnt_parse_reply(const u_int32_t *body, int body_words, int mnt_vers,
                    u_char *fh_out, int *fhsize_out, u_int32_t *mnt_stat_out)
{
    u_int32_t stat;

    if (!body || body_words < 1 || !fh_out || !fhsize_out)
        return -1;

    stat = ntohl(body[0]);
    if (mnt_stat_out)
        *mnt_stat_out = stat;
    if (stat != 0u)
        return -2;

    if (mnt_vers == 3) {
        u_int32_t fhlen;
        int fhwords;
        if (body_words < 2)
            return -1;
        fhlen = ntohl(body[1]);
        if (fhlen < 1u || fhlen > NFS_BOOT_FH_MAX)
            return -1;
        fhwords = (int)((fhlen + 3u) >> 2);
        if (2 + fhwords > body_words)
            return -1;
        bcopy(&body[2], fh_out, (size_t)fhlen);
        *fhsize_out = (int)fhlen;
        return 0;
    }

    if (1 + 8 > body_words)
        return -1;
    bcopy(&body[1], fh_out, 32u);
    *fhsize_out = 32;
    return 0;
}

#ifdef KERNEL
extern int nfs_diskless_valid;
static struct nfs_boot_cfg g_nfs_boot_cfg;
static u_int32_t           g_rpc_xid = 0x4E465301u;

int
nfs_boot_configure(void)
{
    if (!bootinfo_valid || bootinfo.bootargs[0] == '\0')
        return -1;

    if (nfs_boot_parse_args(bootinfo.bootargs,
                            bootinfo.ip_addr, bootinfo.netmask,
                            bootinfo.gateway, bootinfo.tftp_server,
                            bootinfo.net_valid, &g_nfs_boot_cfg) != 0)
        return -1;

    return 0;
}

int
nfs_boot_is_rdonly(void)
{
    return g_nfs_boot_cfg.rdonly;
}

void
nfs_boot_format_spec(char *buf, int bufsz)
{
    char pbuf[NFS_BOOT_PATH_MAX];
    u_int32_t ip;
    int maxp;

    if (!buf || bufsz < 24)
        return;
    maxp = bufsz - 20;
    if (maxp >= (int)sizeof(pbuf))
        maxp = (int)sizeof(pbuf) - 1;
    strncpy(pbuf, g_nfs_boot_cfg.path, (size_t)maxp);
    pbuf[maxp] = '\0';
    ip = ntohl(g_nfs_boot_cfg.server_ip_nbo);
    sprintf(buf, "%lu.%lu.%lu.%lu:%s",
        (unsigned long)((ip >> 24) & 0xffu),
        (unsigned long)((ip >> 16) & 0xffu),
        (unsigned long)((ip >> 8) & 0xffu),
        (unsigned long)(ip & 0xffu),
        pbuf);
}

int
nfs_boot_init_net(struct nfsv3_diskless *nd)
{
    struct sockaddr_in *sin;
    u_int32_t bcast_nbo;

    if (!nd || !g_nfs_boot_cfg.enabled)
        return EINVAL;

    bzero(nd, sizeof(*nd));
    bcopy("pano0", nd->myif.ifra_name, 6);

    sin = (struct sockaddr_in *)&nd->myif.ifra_addr;
    sin->sin_len         = sizeof(*sin);
    sin->sin_family      = AF_INET;
    sin->sin_addr.s_addr = g_nfs_boot_cfg.client_ip_nbo;

    sin = (struct sockaddr_in *)&nd->myif.ifra_mask;
    sin->sin_len         = sizeof(*sin);
    sin->sin_family      = AF_INET;
    sin->sin_addr.s_addr = g_nfs_boot_cfg.netmask_nbo;

    bcast_nbo = (g_nfs_boot_cfg.client_ip_nbo & g_nfs_boot_cfg.netmask_nbo) |
                ~g_nfs_boot_cfg.netmask_nbo;
    sin = (struct sockaddr_in *)&nd->myif.ifra_broadaddr;
    sin->sin_len         = sizeof(*sin);
    sin->sin_family      = AF_INET;
    sin->sin_addr.s_addr = bcast_nbo;

    if (g_nfs_boot_cfg.gateway_nbo != 0) {
        nd->mygateway.sin_len         = sizeof(nd->mygateway);
        nd->mygateway.sin_family      = AF_INET;
        nd->mygateway.sin_addr.s_addr = g_nfs_boot_cfg.gateway_nbo;
    }

    bcopy("panobsd", nd->my_hostnam, 8);
    return 0;
}

static int
nfs_boot_rpc_udp(struct proc *p, u_int32_t dst_ip_nbo, u_int16_t port_hbo,
                 int resvport, u_int32_t prog, u_int32_t vers, u_int32_t proc,
                 int use_unix_auth, const u_int32_t *args, int arg_words,
                 u_int32_t *rx_words, int rx_max_words, int *rx_words_out,
                 int *accept_stat_out, const u_int32_t **body_out,
                 int *body_words_out)
{
    static u_int32_t tx_words[96];
    struct socket *so = NULL;
    struct mbuf *to = NULL;
    int req_bytes;
    u_int32_t xid;
    int error;
    int tries;

    xid = g_rpc_xid++;
    req_bytes = nfs_rpc_build_call(tx_words, (int)(sizeof(tx_words) / 4u),
                                   xid, prog, vers, proc, use_unix_auth,
                                   args, arg_words);
    if (req_bytes <= 0)
        return EINVAL;

    error = socreate(AF_INET, &so, SOCK_DGRAM, 0);
    if (error)
        return error;

    if (resvport) {
        struct mbuf *bindm;
        struct sockaddr_in *bsin;
        u_short tport = 1023u;

        MGET(bindm, M_WAIT, MT_SONAME);
        bsin = mtod(bindm, struct sockaddr_in *);
        bzero(bsin, sizeof(*bsin));
        bsin->sin_len         = bindm->m_len = sizeof(*bsin);
        bsin->sin_family      = AF_INET;
        bsin->sin_addr.s_addr = INADDR_ANY;
        bsin->sin_port        = htons(tport);
        while ((error = sobind(so, bindm)) == EADDRINUSE && --tport > 600u)
            bsin->sin_port = htons(tport);
        m_freem(bindm);
        if (error) {
            soclose(so);
            return error;
        }
    }

    so->so_rcv.sb_timeo = hz;
    so->so_rcv.sb_flags |= SB_NOINTR;

    MGET(to, M_WAIT, MT_SONAME);
    {
        struct sockaddr_in *tsin = mtod(to, struct sockaddr_in *);
        bzero(tsin, sizeof(*tsin));
        tsin->sin_len         = to->m_len = sizeof(*tsin);
        tsin->sin_family      = AF_INET;
        tsin->sin_port        = htons(port_hbo);
        tsin->sin_addr.s_addr = dst_ip_nbo;
    }

    error = ETIMEDOUT;
    for (tries = 0; tries < 8; tries++) {
        struct mbuf *top;
        struct uio auio;
        struct iovec iov;
        int rx_tries;

        MGETHDR(top, M_WAIT, MT_DATA);
        top->m_len = 0;
        top->m_pkthdr.len = 0;
        m_copyback(top, 0, req_bytes, (caddr_t)tx_words);

        error = sosend(so, to, (struct uio *)0, top, (struct mbuf *)0, 0);
        if (error)
            break;

        for (rx_tries = 0; rx_tries < 4; rx_tries++) {
            int got_bytes;
            int got_words;

            iov.iov_base    = (caddr_t)rx_words;
            iov.iov_len     = (size_t)rx_max_words * 4u;
            auio.uio_iov    = &iov;
            auio.uio_iovcnt = 1;
            auio.uio_offset = 0;
            auio.uio_resid  = (int)(sizeof(u_int32_t) * (size_t)rx_max_words);
            auio.uio_segflg = UIO_SYSSPACE;
            auio.uio_rw     = UIO_READ;
            auio.uio_procp  = p;

            error = soreceive(so, (struct mbuf **)0, &auio,
                              (struct mbuf **)0, (struct mbuf **)0, (int *)0);
            if (error == EWOULDBLOCK)
                break;
            if (error)
                goto done;

            got_bytes = ((int)sizeof(u_int32_t) * rx_max_words) - auio.uio_resid;
            got_words = got_bytes / 4;
            if (nfs_rpc_parse_reply(rx_words, got_words, xid,
                                    accept_stat_out, body_out, body_words_out) == 0) {
                if (rx_words_out)
                    *rx_words_out = got_words;
                error = 0;
                goto done;
            }
        }
        error = ETIMEDOUT;
    }

done:
    m_freem(to);
    soclose(so);
    return error;
}

static int
nfs_boot_pmap_getport(struct proc *p, u_int32_t srv_ip_nbo,
                      u_int32_t prog, u_int32_t vers, u_int16_t *port_out)
{
    u_int32_t args[4];
    u_int32_t rx[64];
    const u_int32_t *body = NULL;
    int body_words = 0;
    int accept_stat = -1;
    int error;

    args[0] = htonl(prog);
    args[1] = htonl(vers);
    args[2] = htonl((u_int32_t)IPPROTO_UDP);
    args[3] = htonl(0u);

    error = nfs_boot_rpc_udp(p, srv_ip_nbo, (u_int16_t)PMAPPORT, 0,
                             RPCPROG_PMAP, PMAPVERS, PMAPPROC_GETPORT, 0,
                             args, 4, rx, 64, NULL, &accept_stat,
                             &body, &body_words);
    if (error)
        return error;
    if (accept_stat != 0 || body_words < 1)
        return EPROGMISMATCH;

    *port_out = (u_int16_t)ntohl(body[0]);
    return (*port_out == 0u) ? EPROGMISMATCH : 0;
}

int
nfs_boot_getfh(struct nfsv3_diskless *nd, struct proc *p)
{
    u_int32_t path_xdr[36];
    u_int32_t rx[128];
    const u_int32_t *body = NULL;
    int path_words, body_words = 0, accept_stat = -1;
    int mnt_vers, nfs_vers;
    u_int16_t mnt_port = 0, nfs_port = 0;
    u_int32_t mnt_stat = 0;
    int fhsize = 0;
    int error;

    if (!nd || !g_nfs_boot_cfg.enabled)
        return EINVAL;

    path_words = nfs_xdr_encode_string(path_xdr, 36, g_nfs_boot_cfg.path);
    if (path_words <= 0)
        return ENAMETOOLONG;

    if (g_nfs_boot_cfg.want_v3) {
        mnt_vers = RPCMNT_VER3;
        nfs_vers = NFS_VER3;
    } else {
        mnt_vers = RPCMNT_VER1;
        nfs_vers = NFS_VER2;
    }

retry_ver:
    error = nfs_boot_pmap_getport(p, g_nfs_boot_cfg.server_ip_nbo,
                                  RPCPROG_MNT, (u_int32_t)mnt_vers, &mnt_port);
    if (error != 0 && mnt_vers == RPCMNT_VER3 && g_nfs_boot_cfg.force_version == 0) {
        mnt_vers = RPCMNT_VER1;
        nfs_vers = NFS_VER2;
        goto retry_ver;
    }
    if (error != 0) {
        printf("nfs_mountroot: pmap MNT v%d err=%d\n", mnt_vers, error);
        return error;
    }

    if (nfs_boot_pmap_getport(p, g_nfs_boot_cfg.server_ip_nbo,
                              RPCPROG_NFS, (u_int32_t)nfs_vers, &nfs_port) != 0)
        nfs_port = (u_int16_t)NFS_PORT;

    error = nfs_boot_rpc_udp(p, g_nfs_boot_cfg.server_ip_nbo, mnt_port, 1,
                             RPCPROG_MNT, (u_int32_t)mnt_vers, RPCMNT_MOUNT, 1,
                             path_xdr, path_words, rx, 128, NULL, &accept_stat,
                             &body, &body_words);
    if (error == 0 && accept_stat == RPC_PROGMISMATCH &&
        mnt_vers == RPCMNT_VER3 && g_nfs_boot_cfg.force_version == 0) {
        mnt_vers = RPCMNT_VER1;
        nfs_vers = NFS_VER2;
        goto retry_ver;
    }
    if (error != 0) {
        printf("nfs_mountroot: MOUNT v%d rpc err=%d stat=%d\n",
               mnt_vers, error, accept_stat);
        return error;
    }
    if (accept_stat != 0) {
        printf("nfs_mountroot: MOUNT v%d rpc err=%d stat=%d\n",
               mnt_vers, error, accept_stat);
        return EPROGMISMATCH;
    }

    if (nfs_mnt_parse_reply(body, body_words, mnt_vers,
                            nd->root_fh, &fhsize, &mnt_stat) != 0) {
        printf("nfs_mountroot: MOUNT %s err=%u\n", g_nfs_boot_cfg.path,
               (unsigned)mnt_stat);
        return mnt_stat ? (int)mnt_stat : EIO;
    }

    nd->root_fhsize               = fhsize;
    nd->root_saddr.sin_len        = sizeof(nd->root_saddr);
    nd->root_saddr.sin_family     = AF_INET;
    nd->root_saddr.sin_port       = htons(nfs_port);
    nd->root_saddr.sin_addr.s_addr = g_nfs_boot_cfg.server_ip_nbo;

    bcopy(g_nfs_boot_cfg.path, nd->root_hostnam,
          min((int)sizeof(nd->root_hostnam) - 1, (int)strlen(g_nfs_boot_cfg.path) + 1));
    nd->root_hostnam[sizeof(nd->root_hostnam) - 1] = '\0';

    nd->root_args.version      = NFS_ARGSVERSION;
    nd->root_args.addr         = (struct sockaddr *)&nd->root_saddr;
    nd->root_args.addrlen      = sizeof(nd->root_saddr);
    nd->root_args.sotype       = SOCK_DGRAM;
    nd->root_args.proto        = IPPROTO_UDP;
    nd->root_args.fh           = nd->root_fh;
    nd->root_args.fhsize       = nd->root_fhsize;
    nd->root_args.flags        = NFSMNT_RESVPORT | NFSMNT_RSIZE | NFSMNT_WSIZE |
                                 NFSMNT_READDIRSIZE |
                                 ((nfs_vers == NFS_VER3) ? NFSMNT_NFSV3 : 0);
    nd->root_args.wsize        = NFS_WSIZE;
    nd->root_args.rsize        = NFS_RSIZE;
    nd->root_args.readdirsize  = NFS_READDIRSIZE;
    nd->root_args.timeo        = 10;
    nd->root_args.retrans      = NFS_RETRANS;
    nd->root_args.maxgrouplist = NFS_MAXGRPS;
    nd->root_args.readahead    = NFS_DEFRAHEAD;
    nd->root_args.hostname     = nd->root_hostnam;

    nfs_diskless_valid = 1;
    return 0;
}
#endif /* KERNEL */
