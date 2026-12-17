/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 * 3-Clause BSD License. See COPYRIGHT.
 */
#ifndef _X11_XDMWRAP_H_
#define _X11_XDMWRAP_H_

#include <stddef.h>
#include <stdint.h>

void XdmcpWrap(const uint8_t *input, const uint8_t *wrapper, uint8_t *output, int bytes);
void XdmcpUnwrap(const uint8_t *input, const uint8_t *wrapper, uint8_t *output, int bytes);
void xdm_random_bytes(uint8_t *out, size_t len);

/*
 * Build a 24-byte XDM-AUTHORIZATION-1 X11 client connection packet:
 *   key16[0..7]  = rho (64-bit random authenticator prefix)
 *   key16[8..15] = 56-bit DES key wrapper (byte 0 bit 7 ignored / 0 per XDMCP)
 *   plaintext    = rho[8] | ipv4_be[4] | port_be[2] | now_sec_be[4] | zeros[6]
 */
int XdmAuthBuildClientPacket(const uint8_t key16[16], uint32_t ipv4_be,
    uint16_t port_be, uint32_t now_sec, uint8_t out24[24]);

/*
 * Verify and unwrap a 24-byte XDM-AUTHORIZATION-1 packet.
 * Extracts timestamp & sender address for caller replay detection.
 */
int XdmAuthVerifyClientPacket(const uint8_t key16[16], const uint8_t pkt[24],
    uint32_t peer_ipv4_be, uint32_t now_sec, uint32_t max_skew_sec,
    uint32_t *out_addr_be, uint16_t *out_port_be, uint32_t *out_time_sec);

#endif /* _X11_XDMWRAP_H_ */
