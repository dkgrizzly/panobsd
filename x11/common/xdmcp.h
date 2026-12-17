/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 * 3-Clause BSD License. See COPYRIGHT.
 */
#ifndef _X11_COMMON_XDMCP_H_
#define _X11_COMMON_XDMCP_H_

#include <stddef.h>
#include <stdint.h>

#define XDMCP_VERSION       1
#define XDMCP_DEFAULT_PORT  177

/* XDMCP v1 Opcodes */
#define XDMCP_BROADCAST_QUERY  1
#define XDMCP_QUERY            2
#define XDMCP_INDIRECT_QUERY   3
#define XDMCP_FORWARD_QUERY    4
#define XDMCP_WILLING          5
#define XDMCP_UNWILLING        6
#define XDMCP_REQUEST          7
#define XDMCP_ACCEPT           8
#define XDMCP_DECLINE          9
#define XDMCP_MANAGE          10
#define XDMCP_REFUSE          11
#define XDMCP_FAILED          12
#define XDMCP_KEEPALIVE       13
#define XDMCP_ALIVE           14

typedef struct {
	uint8_t *data;
	size_t   len;
	size_t   cap;
	size_t   pos;
	int      err;
} XdmBuf;

void xdm_buf_init_wr(XdmBuf *b, uint8_t *backing, size_t cap);
void xdm_buf_init_rd(XdmBuf *b, const uint8_t *data, size_t len);

void xdm_wr8(XdmBuf *b, uint8_t v);
void xdm_wr16(XdmBuf *b, uint16_t v);
void xdm_wr32(XdmBuf *b, uint32_t v);
void xdm_wr_array8(XdmBuf *b, const uint8_t *p, uint16_t len);
void xdm_wr_header(XdmBuf *b, uint16_t opcode);
void xdm_wr_finish_header(XdmBuf *b);

uint8_t  xdm_rd8(XdmBuf *b);
uint16_t xdm_rd16(XdmBuf *b);
uint32_t xdm_rd32(XdmBuf *b);
int      xdm_rd_array8(XdmBuf *b, uint8_t *out, size_t max_len, uint16_t *out_len);
int      xdm_rd_header(XdmBuf *b, uint16_t *opcode_out, uint16_t *len_out);

/* Hooks implemented by Xfbdev server core */
void xfbdev_auth_set_xdmcp(const char *proto, uint16_t plen, const uint8_t *data, uint16_t dlen);
void xfbdev_reset_session(void);
void xfbdev_request_shutdown(void);

/* Xfbdev XDMCP client controller */
typedef enum {
	XDMCP_MODE_NONE = 0,
	XDMCP_MODE_QUERY,
	XDMCP_MODE_BROADCAST,
	XDMCP_MODE_INDIRECT
} XdmcpMode;

int  xdmcp_client_init(XdmcpMode mode, const char *host, int port, const char *from_ip,
         int display_num, int once);
int  xdmcp_client_fd(void);
int  xdmcp_client_timeout_ms(void);
void xdmcp_client_tick(void);
void xdmcp_client_on_rx(void);
void xdmcp_client_notify_session_activity(int client_count);
void xdmcp_client_notify_session_closed(void);
int  xdmcp_client_is_once(void);
int  xdmcp_client_active(void);
void xdmcp_client_shutdown(void);

#endif /* _X11_COMMON_XDMCP_H_ */
