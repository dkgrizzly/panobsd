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

#ifndef _RISCV_USB_ULPI_H_
#define _RISCV_USB_ULPI_H_

#include <sys/types.h>

struct ulpi_msc_info {
	int       present;
	u_int8_t  dev_idx;
	u_int8_t  iface;
	u_int8_t  ep_in;
	u_int8_t  ep_out;
	u_int16_t mps_in;
	u_int16_t mps_out;
	u_int16_t vid;
	u_int16_t pid;
};

#ifdef KERNEL
int ulpi_msc_get_info __P((int unit, struct ulpi_msc_info *out));
int ulpi_msc_rescan __P((void));
int ulpi_msc_ctrl_xfer __P((int unit, u_int8_t bmRequestType, u_int8_t bRequest,
    u_int16_t wValue, u_int16_t wIndex, void *data, u_int16_t wLength));
int ulpi_msc_bulk_xfer __P((int unit, u_int8_t ep, int dir_in, u_int16_t mps,
    u_int8_t *dt_io, void *buf, u_int32_t len));
#endif

#endif /* _RISCV_USB_ULPI_H_ */
