// SPDX-License-Identifier: GPL-3.0-or-later
// Host unit tests for PanoBSD NFS root bootargs parser and ONC-RPC/MOUNT XDR codec

#include <arpa/inet.h>
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>

#include "../sys/riscv/include/nfs_boot.h"

static void test_ipv4_parser(void)
{
    u_int32_t ip = 0;

    assert(nfs_boot_parse_ipv4("192.0.2.10", &ip) == 0);
    assert(ip == htonl(0xC000020Au));

    assert(nfs_boot_parse_ipv4("0.0.0.0", &ip) == 0);
    assert(ip == 0u);

    assert(nfs_boot_parse_ipv4("255.255.255.255", &ip) == 0);
    assert(ip == 0xFFFFFFFFu);

    assert(nfs_boot_parse_ipv4("256.0.2.1", &ip) != 0);
    assert(nfs_boot_parse_ipv4("192.0.2", &ip) != 0);
    assert(nfs_boot_parse_ipv4("192.0.2.1.5", &ip) != 0);
    assert(nfs_boot_parse_ipv4("192.0.2.1abc", &ip) != 0);
    assert(nfs_boot_parse_ipv4("", &ip) != 0);
}

static void test_bootargs_parser(void)
{
    struct nfs_boot_cfg cfg;

    /* 1. Standard NFSv3 root with bootinfo static/DHCP IP */
    assert(nfs_boot_parse_args("console=uart0 root=nfs nfsroot=192.0.2.200:/exports/panobsd",
                               0xC0000214u, 0xFFFFFF00u, 0xC0000201u, 0u, 1, &cfg) == 0);
    assert(cfg.enabled == 1);
    assert(cfg.server_ip_nbo == htonl(0xC00002C8u));
    assert(cfg.client_ip_nbo == htonl(0xC0000214u));
    assert(cfg.netmask_nbo == htonl(0xFFFFFF00u));
    assert(cfg.gateway_nbo == htonl(0xC0000201u));
    assert(cfg.want_v3 == 1 && cfg.force_version == 0 && cfg.rdonly == 0);
    assert(strcmp(cfg.path, "/exports/panobsd") == 0);

    /* 2. NFSv2 explicit, read-only, TFTP server fallback, explicit ip= override */
    assert(nfs_boot_parse_args("root=nfs nfsroot=/exports/root,vers=2,ro ip=192.0.2.50:192.0.2.99:192.0.2.254:255.255.255.128",
                               0xC0000214u, 0xFFFFFF00u, 0xC0000201u, 0xC0000205u, 1, &cfg) == 0);
    assert(cfg.server_ip_nbo == htonl(0xC0000263u));
    assert(cfg.client_ip_nbo == htonl(0xC0000232u));
    assert(cfg.gateway_nbo == htonl(0xC00002FEu));
    assert(cfg.netmask_nbo == htonl(0xFFFFFF80u));
    assert(cfg.want_v3 == 0 && cfg.force_version == 2 && cfg.rdonly == 1);
    assert(strcmp(cfg.path, "/exports/root") == 0);

    /* 3. Missing client IP without net_valid or ip= fails cleanly */
    assert(nfs_boot_parse_args("root=nfs nfsroot=192.0.2.200:/exports/panobsd",
                               0u, 0u, 0u, 0u, 0, &cfg) != 0);
    assert(cfg.enabled == 0);

    /* 4. Non-NFS root returns -1 */
    assert(nfs_boot_parse_args("root=sd0a nfsroot=192.0.2.200:/exports/panobsd",
                               0xC0000214u, 0xFFFFFF00u, 0u, 0u, 1, &cfg) != 0);

    /* 5. Relative nfsroot path rejected */
    assert(nfs_boot_parse_args("root=nfs nfsroot=192.0.2.200:relative/path",
                               0xC0000214u, 0xFFFFFF00u, 0u, 0u, 1, &cfg) != 0);
}

static void test_rpc_and_mount_xdr(void)
{
    u_int32_t call_buf[64];
    u_int32_t args[36];
    int arg_words, bytes;

    arg_words = nfs_xdr_encode_string(args, 36, "/exports/panobsd");
    assert(arg_words == 5); /* len + 16 bytes ("/exports/panobsd" = 16 exact) */
    assert(ntohl(args[0]) == 16u);

    /* Build MOUNTv3 CALL with AUTH_UNIX */
    bytes = nfs_rpc_build_call(call_buf, 64, 0x12345678u,
                               100005u, 3u, 1u, 1, args, arg_words);
    assert(bytes == (6 + 10 + 2 + 5) * 4);
    assert(ntohl(call_buf[0]) == 0x12345678u);
    assert(ntohl(call_buf[1]) == 0u);
    assert(ntohl(call_buf[2]) == 2u);
    assert(ntohl(call_buf[3]) == 100005u);
    assert(ntohl(call_buf[4]) == 3u);
    assert(ntohl(call_buf[5]) == 1u);
    assert(ntohl(call_buf[6]) == 1u);  /* AUTH_UNIX */
    assert(ntohl(call_buf[7]) == 32u); /* 32 bytes */

    /* PMAP_GETPORT CALL with AUTH_NULL */
    u_int32_t pmap_args[4] = { htonl(100005u), htonl(3u), htonl(17u), htonl(0u) };
    bytes = nfs_rpc_build_call(call_buf, 64, 0xAABBCCDDu,
                               100000u, 2u, 3u, 0, pmap_args, 4);
    assert(bytes == (6 + 2 + 2 + 4) * 4);
    assert(ntohl(call_buf[6]) == 0u); /* AUTH_NULL */
    assert(ntohl(call_buf[10]) == 100005u);

    /* Simulate MOUNTv3 reply with 28-byte variable FH */
    u_int32_t rep[32];
    const u_int32_t *body = NULL;
    int body_words = 0, accept_stat = -1, fhsize = 0;
    u_int32_t mnt_stat = 999u;
    u_char fh[64];

    memset(rep, 0, sizeof(rep));
    rep[0] = htonl(0x12345678u);
    rep[1] = htonl(1u); /* RPC_REPLY */
    rep[2] = htonl(0u); /* MSG_ACCEPTED */
    rep[3] = htonl(0u); /* verf AUTH_NULL */
    rep[4] = htonl(0u); /* verf len */
    rep[5] = htonl(0u); /* SUCCESS */
    rep[6] = htonl(0u); /* MNT3_OK */
    rep[7] = htonl(28u); /* 28-byte handle */
    for (int i = 0; i < 7; i++)
        rep[8 + i] = htonl(0xA1B2C300u + (u_int32_t)i);

    assert(nfs_rpc_parse_reply(rep, 15, 0x12345678u,
                               &accept_stat, &body, &body_words) == 0);
    assert(accept_stat == 0);
    assert(body_words == 9);
    assert(nfs_mnt_parse_reply(body, body_words, 3, fh, &fhsize, &mnt_stat) == 0);
    assert(mnt_stat == 0u);
    assert(fhsize == 28);
    assert(fh[0] == 0xA1u && fh[3] == 0x00u && fh[27] == 0x06u);

    /* Simulate PROG_MISMATCH reply (v3 -> v2 fallback trigger) */
    rep[5] = htonl(2u); /* PROG_MISMATCH */
    assert(nfs_rpc_parse_reply(rep, 8, 0x12345678u,
                               &accept_stat, &body, &body_words) == 0);
    assert(accept_stat == 2);

    /* Simulate MOUNTv1 fixed 32-byte FH */
    u_int32_t rep_v1[16];
    memset(rep_v1, 0, sizeof(rep_v1));
    rep_v1[0] = htonl(0x55556666u);
    rep_v1[1] = htonl(1u);
    rep_v1[2] = htonl(0u);
    rep_v1[3] = htonl(0u);
    rep_v1[4] = htonl(0u);
    rep_v1[5] = htonl(0u);
    rep_v1[6] = htonl(0u); /* MNT_OK */
    for (int i = 0; i < 8; i++)
        rep_v1[7 + i] = htonl(0xDEADBEE0u + (u_int32_t)i);

    assert(nfs_rpc_parse_reply(rep_v1, 15, 0x55556666u,
                               &accept_stat, &body, &body_words) == 0);
    assert(nfs_mnt_parse_reply(body, body_words, 1, fh, &fhsize, &mnt_stat) == 0);
    assert(fhsize == 32);
    assert(fh[0] == 0xDEu && fh[31] == 0xE7u);

    /* Simulate EACCES (13) from mountd */
    rep_v1[6] = htonl(13u);
    assert(nfs_rpc_parse_reply(rep_v1, 15, 0x55556666u,
                               &accept_stat, &body, &body_words) == 0);
    assert(nfs_mnt_parse_reply(body, body_words, 1, fh, &fhsize, &mnt_stat) == -2);
    assert(mnt_stat == 13u);
}

int main(void)
{
    test_ipv4_parser();
    test_bootargs_parser();
    test_rpc_and_mount_xdr();
    printf("HOST NFS BOOT TESTS PASS\n");
    return 0;
}
