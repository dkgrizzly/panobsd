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

#ifndef _RISCV_NFS_BOOT_H_
#define _RISCV_NFS_BOOT_H_

#define NFS_BOOT_PATH_MAX   128
#define NFS_BOOT_FH_MAX     64

struct nfs_boot_cfg {
    int       enabled;
    u_int32_t server_ip_nbo;  /* server IPv4 in network byte order */
    u_int32_t client_ip_nbo;  /* client IPv4 in network byte order */
    u_int32_t netmask_nbo;    /* netmask in network byte order */
    u_int32_t gateway_nbo;    /* gateway in network byte order */
    int       want_v3;        /* 1 = prefer NFSv3 (MOUNTv3) */
    int       force_version;  /* 0 = auto (v3->v2 fallback), 2 = v2 only, 3 = v3 only */
    int       rdonly;         /* 1 if 'ro' bootarg present */
    char      path[NFS_BOOT_PATH_MAX];
};

int  nfs_boot_parse_ipv4(const char *s, u_int32_t *out_nbo);
int  nfs_boot_parse_args(const char *bootargs,
                         u_int32_t boot_ip_hbo, u_int32_t boot_mask_hbo,
                         u_int32_t boot_gw_hbo, u_int32_t boot_srv_hbo,
                         int net_valid, struct nfs_boot_cfg *cfg);
int  nfs_xdr_encode_string(u_int32_t *buf, int max_words, const char *str);
int  nfs_rpc_build_call(u_int32_t *buf, int max_words, u_int32_t xid,
                        u_int32_t prog, u_int32_t vers, u_int32_t proc,
                        int use_unix_auth, const u_int32_t *args, int arg_words);
int  nfs_rpc_parse_reply(const u_int32_t *buf, int nwords, u_int32_t expect_xid,
                         int *accept_stat_out, const u_int32_t **body_out,
                         int *body_words_out);
int  nfs_mnt_parse_reply(const u_int32_t *body, int body_words, int mnt_vers,
                         u_char *fh_out, int *fhsize_out, u_int32_t *mnt_stat_out);

#ifdef KERNEL
struct nfsv3_diskless;
struct proc;
int  nfs_boot_configure(void);
int  nfs_boot_init_net(struct nfsv3_diskless *nd);
int  nfs_boot_getfh(struct nfsv3_diskless *nd, struct proc *p);
int  nfs_boot_is_rdonly(void);
void nfs_boot_format_spec(char *buf, int bufsz);
#endif

#endif /* _RISCV_NFS_BOOT_H_ */
