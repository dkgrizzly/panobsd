/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 * 3-Clause BSD License. See COPYRIGHT.
 */

#include <fcntl.h>
#include <stdint.h>
#include <string.h>
#include <sys/time.h>
#include <unistd.h>
#include <X11/XdmWrap.h>

/* FIPS 46 DES tables (1-based bit indices stored 0-based for clarity) */
static const uint8_t des_ip[64] = {
	58,50,42,34,26,18,10, 2, 60,52,44,36,28,20,12, 4,
	62,54,46,38,30,22,14, 6, 64,56,48,40,32,24,16, 8,
	57,49,41,33,25,17, 9, 1, 59,51,43,35,27,19,11, 3,
	61,53,45,37,29,21,13, 5, 63,55,47,39,31,23,15, 7
};

static const uint8_t des_fp[64] = {
	40, 8,48,16,56,24,64,32, 39, 7,47,15,55,23,63,31,
	38, 6,46,14,54,22,62,30, 37, 5,45,13,53,21,61,29,
	36, 4,44,12,52,20,60,28, 35, 3,43,11,51,19,59,27,
	34, 2,42,10,50,18,58,26, 33, 1,41, 9,49,17,57,25
};

static const uint8_t des_e[48] = {
	32, 1, 2, 3, 4, 5,  4, 5, 6, 7, 8, 9,
	 8, 9,10,11,12,13, 12,13,14,15,16,17,
	16,17,18,19,20,21, 20,21,22,23,24,25,
	24,25,26,27,28,29, 28,29,30,31,32, 1
};

static const uint8_t des_p[32] = {
	16, 7,20,21, 29,12,28,17,  1,15,23,26,  5,18,31,10,
	 2, 8,24,14, 32,27, 3, 9, 19,13,30, 6, 22,11, 4,25
};

static const uint8_t des_pc1[56] = {
	57,49,41,33,25,17, 9,  1,58,50,42,34,26,18,
	10, 2,59,51,43,35,27, 19,11, 3,60,52,44,36,
	63,55,47,39,31,23,15,  7,62,54,46,38,30,22,
	14, 6,61,53,45,37,29, 21,13, 5,28,20,12, 4
};

static const uint8_t des_pc2[48] = {
	14,17,11,24, 1, 5,  3,28,15, 6,21,10,
	23,19,12, 4,26, 8, 16, 7,27,20,13, 2,
	41,52,31,37,47,55, 30,40,51,45,33,48,
	44,49,39,56,34,53, 46,42,50,36,29,32
};

static const uint8_t des_rot[16] = {
	1, 1, 2, 2, 2, 2, 2, 2, 1, 2, 2, 2, 2, 2, 2, 1
};

static const uint8_t des_sbox[8][64] = {
	{
		14, 4,13, 1, 2,15,11, 8, 3,10, 6,12, 5, 9, 0, 7,
		 0,15, 7, 4,14, 2,13, 1,10, 6,12,11, 9, 5, 3, 8,
		 4, 1,14, 8,13, 6, 2,11,15,12, 9, 7, 3,10, 5, 0,
		15,12, 8, 2, 4, 9, 1, 7, 5,11, 3,14,10, 0, 6,13
	},
	{
		15, 1, 8,14, 6,11, 3, 4, 9, 7, 2,13,12, 0, 5,10,
		 3,13, 4, 7,15, 2, 8,14,12, 0, 1,10, 6, 9,11, 5,
		 0,14, 7,11,10, 4,13, 1, 5, 8,12, 6, 9, 3, 2,15,
		13, 8,10, 1, 3,15, 4, 2,11, 6, 7,12, 0, 5,14, 9
	},
	{
		10, 0, 9,14, 6, 3,15, 5, 1,13,12, 7,11, 4, 2, 8,
		13, 7, 0, 9, 3, 4, 6,10, 2, 8, 5,14,12,11,15, 1,
		13, 6, 4, 9, 8,15, 3, 0,11, 1, 2,12, 5,10,14, 7,
		 1,10,13, 0, 6, 9, 8, 7, 4,15,14, 3,11, 5, 2,12
	},
	{
		 7,13,14, 3, 0, 6, 9,10, 1, 2, 8, 5,11,12, 4,15,
		13, 8,11, 5, 6,15, 0, 3, 4, 7, 2,12, 1,10,14, 9,
		10, 6, 9, 0,12,11, 7,13,15, 1, 3,14, 5, 2, 8, 4,
		 3,15, 0, 6,10, 1,13, 8, 9, 4, 5,11,12, 7, 2,14
	},
	{
		 2,12, 4, 1, 7,10,11, 6, 8, 5, 3,15,13, 0,14, 9,
		14,11, 2,12, 4, 7,13, 1, 5, 0,15,10, 3, 9, 8, 6,
		 4, 2, 1,11,10,13, 7, 8,15, 9,12, 5, 6, 3, 0,14,
		11, 8,12, 7, 1,14, 2,13, 6,15, 0, 9,10, 4, 5, 3
	},
	{
		12, 1,10,15, 9, 2, 6, 8, 0,13, 3, 4,14, 7, 5,11,
		10,15, 4, 2, 7,12, 9, 5, 6, 1,13,14, 0,11, 3, 8,
		 9,14,15, 5, 2, 8,12, 3, 7, 0, 4,10, 1,13,11, 6,
		 4, 3, 2,12, 9, 5,15,10,11,14, 1, 7, 6, 0, 8,13
	},
	{
		 4,11, 2,14,15, 0, 8,13, 3,12, 9, 7, 5,10, 6, 1,
		13, 0,11, 7, 4, 9, 1,10,14, 3, 5,12, 2,15, 8, 6,
		 1, 4,11,13,12, 3, 7,14,10,15, 6, 8, 0, 5, 9, 2,
		 6,11,13, 8, 1, 4,10, 7, 9, 5, 0,15,14, 2, 3,12
	},
	{
		13, 2, 8, 4, 6,15,11, 1,10, 9, 3,14, 5, 0,12, 7,
		 1,15,13, 8,10, 3, 7, 4,12, 5, 6,11, 0,14, 9, 2,
		 7,11, 4, 1, 9,12,14, 2, 0, 6,10,13,15, 3, 5, 8,
		 2, 1,14, 7, 4,10, 8,13,15,12, 9, 0, 3, 5, 6,11
	}
};

static uint8_t odd_parity(uint8_t c)
{
	uint8_t v = c;
	v ^= (uint8_t)(v >> 4);
	v ^= (uint8_t)(v >> 2);
	v ^= (uint8_t)(v >> 1);
	return (uint8_t)((~v) & 1u);
}

static void wrapper_to_odd_parity(const uint8_t in[8], uint8_t out[8])
{
	int ashift = 7, bshift = 1, i;
	uint8_t c;
	for (i = 0; i < 7; i++) {
		c = (uint8_t)((in[i] >> ashift) | (in[i + 1] << bshift));
		out[i] = (uint8_t)((c << 1) | odd_parity(c));
		ashift--;
		bshift++;
	}
	c = in[i];
	out[i] = (uint8_t)((c << 1) | odd_parity(c));
}

static uint64_t bytes_to_u64(const uint8_t b[8])
{
	uint64_t v = 0;
	int i;
	for (i = 0; i < 8; i++)
		v = (v << 8) | b[i];
	return v;
}

static void u64_to_bytes(uint64_t v, uint8_t b[8])
{
	int i;
	for (i = 7; i >= 0; i--) {
		b[i] = (uint8_t)(v & 0xffu);
		v >>= 8;
	}
}

static uint64_t permute(uint64_t in, int in_bits, const uint8_t *tbl, int n)
{
	uint64_t out = 0;
	int i;
	for (i = 0; i < n; i++) {
		int src = in_bits - (int)tbl[i];
		out = (out << 1) | ((in >> src) & 1ull);
	}
	return out;
}

static void des_key_schedule(const uint8_t odd_key[8], uint64_t subkeys[16])
{
	uint64_t k64 = bytes_to_u64(odd_key);
	uint64_t cd = permute(k64, 64, des_pc1, 56);
	uint32_t c = (uint32_t)((cd >> 28) & 0x0fffffffu);
	uint32_t d = (uint32_t)(cd & 0x0fffffffu);
	int r;

	for (r = 0; r < 16; r++) {
		uint32_t sh = des_rot[r];
		c = ((c << sh) | (c >> (28u - sh))) & 0x0fffffffu;
		d = ((d << sh) | (d >> (28u - sh))) & 0x0fffffffu;
		subkeys[r] = permute(((uint64_t)c << 28) | d, 56, des_pc2, 48);
	}
}

static uint32_t des_f(uint32_t r32, uint64_t subkey)
{
	uint64_t er = permute((uint64_t)r32, 32, des_e, 48) ^ subkey;
	uint32_t s_out = 0;
	int s;

	for (s = 0; s < 8; s++) {
		uint8_t six = (uint8_t)((er >> (42 - s * 6)) & 0x3fu);
		int row = ((six & 0x20u) >> 4) | (six & 0x01u);
		int col = (six >> 1) & 0x0fu;
		uint8_t val = des_sbox[s][row * 16 + col];
		s_out = (s_out << 4) | val;
	}
	return (uint32_t)permute((uint64_t)s_out, 32, des_p, 32);
}

static void des_block(const uint8_t in[8], uint8_t out[8], const uint64_t subkeys[16], int decrypt)
{
	uint64_t blk = permute(bytes_to_u64(in), 64, des_ip, 64);
	uint32_t L = (uint32_t)(blk >> 32);
	uint32_t R = (uint32_t)(blk & 0xffffffffu);
	int r;

	for (r = 0; r < 16; r++) {
		uint64_t sk = subkeys[decrypt ? (15 - r) : r];
		uint32_t nR = L ^ des_f(R, sk);
		L = R;
		R = nR;
	}
	blk = permute(((uint64_t)R << 32) | L, 64, des_fp, 64);
	u64_to_bytes(blk, out);
}

void XdmcpWrap(const uint8_t *input, const uint8_t *wrapper, uint8_t *output, int bytes)
{
	uint8_t odd_key[8];
	uint64_t subkeys[16];
	uint8_t prev[8];
	int off;

	if (!input || !wrapper || !output || bytes <= 0)
		return;
	wrapper_to_odd_parity(wrapper, odd_key);
	des_key_schedule(odd_key, subkeys);
	memset(prev, 0, sizeof(prev));

	for (off = 0; off < bytes; off += 8) {
		uint8_t blk[8];
		int i;
		memset(blk, 0, sizeof(blk));
		for (i = 0; i < 8 && (off + i) < bytes; i++)
			blk[i] = (uint8_t)(input[off + i] ^ prev[i]);
		for (; i < 8; i++)
			blk[i] = prev[i];
		des_block(blk, prev, subkeys, 0);
		for (i = 0; i < 8 && (off + i) < bytes; i++)
			output[off + i] = prev[i];
	}
}

void XdmcpUnwrap(const uint8_t *input, const uint8_t *wrapper, uint8_t *output, int bytes)
{
	uint8_t odd_key[8];
	uint64_t subkeys[16];
	uint8_t prev[8];
	int off;

	if (!input || !wrapper || !output || bytes <= 0)
		return;
	wrapper_to_odd_parity(wrapper, odd_key);
	des_key_schedule(odd_key, subkeys);
	memset(prev, 0, sizeof(prev));

	for (off = 0; off + 8 <= bytes; off += 8) {
		uint8_t dec[8];
		int i;
		des_block(input + off, dec, subkeys, 1);
		for (i = 0; i < 8; i++) {
			output[off + i] = (uint8_t)(dec[i] ^ prev[i]);
			prev[i] = input[off + i];
		}
	}
}

void xdm_random_bytes(uint8_t *out, size_t len)
{
	static uint32_t prng_state = 0;
	int fd = open("/dev/urandom", O_RDONLY);
	size_t i = 0;

	if (fd >= 0) {
		while (i < len) {
			ssize_t r = read(fd, out + i, len - i);
			if (r <= 0)
				break;
			i += (size_t)r;
		}
		close(fd);
	}
	if (i < len) {
		struct timeval tv;
		gettimeofday(&tv, NULL);
		if (prng_state == 0)
			prng_state = (uint32_t)(tv.tv_sec ^ tv.tv_usec ^ (uint32_t)getpid() ^ 0xa5a55a5au);
		for (; i < len; i++) {
			prng_state ^= prng_state << 13;
			prng_state ^= prng_state >> 17;
			prng_state ^= prng_state << 5;
			prng_state += (uint32_t)(tv.tv_usec + (uint32_t)i * 0x9e3779b9u);
			out[i] = (uint8_t)(prng_state >> 24);
		}
	}
}

int XdmAuthBuildClientPacket(const uint8_t key16[16], uint32_t ipv4_be,
    uint16_t port_be, uint32_t now_sec, uint8_t out24[24])
{
	uint8_t plain[24];
	if (!key16 || !out24)
		return -1;
	memset(plain, 0, sizeof(plain));
	memcpy(plain, key16, 8); /* rho */
	memcpy(plain + 8, &ipv4_be, 4);
	memcpy(plain + 12, &port_be, 2);
	plain[14] = (uint8_t)((now_sec >> 24) & 0xffu);
	plain[15] = (uint8_t)((now_sec >> 16) & 0xffu);
	plain[16] = (uint8_t)((now_sec >> 8) & 0xffu);
	plain[17] = (uint8_t)(now_sec & 0xffu);
	/* plain[18..23] = 0 */
	XdmcpWrap(plain, key16 + 8, out24, 24);
	return 0;
}

int XdmAuthVerifyClientPacket(const uint8_t key16[16], const uint8_t pkt[24],
    uint32_t peer_ipv4_be, uint32_t now_sec, uint32_t max_skew_sec,
    uint32_t *out_addr_be, uint16_t *out_port_be, uint32_t *out_time_sec)
{
	uint8_t plain[24];
	uint32_t addr_be = 0, ts = 0;
	uint16_t port_be = 0;
	uint32_t diff;
	int i;

	if (!key16 || !pkt)
		return -1;
	XdmcpUnwrap(pkt, key16 + 8, plain, 24);
	if (memcmp(plain, key16, 8) != 0)
		return -1;
	for (i = 18; i < 24; i++) {
		if (plain[i] != 0)
			return -1;
	}
	memcpy(&addr_be, plain + 8, 4);
	memcpy(&port_be, plain + 12, 2);
	ts = ((uint32_t)plain[14] << 24) | ((uint32_t)plain[15] << 16) |
	     ((uint32_t)plain[16] << 8) | (uint32_t)plain[17];

	if (peer_ipv4_be != 0 && addr_be != peer_ipv4_be)
		return -1;
	diff = (now_sec >= ts) ? (now_sec - ts) : (ts - now_sec);
	if (max_skew_sec > 0 && diff > max_skew_sec)
		return -1;

	if (out_addr_be) *out_addr_be = addr_be;
	if (out_port_be) *out_port_be = port_be;
	if (out_time_sec) *out_time_sec = ts;
	return 0;
}
