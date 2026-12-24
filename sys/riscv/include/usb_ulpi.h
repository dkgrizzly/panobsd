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

#define USB_MAX_HID_EPS     4u
#define HID_MAX_REPORTS     8u
#define HID_MAX_BUTTONS     5u

struct hid_field {
	u_int8_t  present;
	u_int8_t  bit_size;
	u_int8_t  is_signed;
	u_int16_t bit_offset;
	int32_t   lmin;
	int32_t   lmax;
};

struct hid_report_fmt {
	u_int8_t  report_id;
	u_int8_t  kinds;       /* 1=kbd, 2=mouse */
	u_int16_t total_bits;
	u_int8_t  has_mod_bits;
	u_int16_t mod_bit_offset;
	u_int16_t key_array_bit_offset;
	u_int8_t  key_array_count;
	u_int8_t  nkro_present;
	u_int8_t  nkro_usage_min;
	u_int16_t nkro_bit_offset;
	u_int16_t nkro_bit_count;
	u_int8_t  button_count;
	u_int16_t button_bit_offset[HID_MAX_BUTTONS];
	struct hid_field rel_x;
	struct hid_field rel_y;
	struct hid_field abs_x;
	struct hid_field abs_y;
	struct hid_field wheel_v;
	struct hid_field wheel_h;
};

struct ulpi_hid_ep {
	u_int8_t  active;
	u_int8_t  iface;
	u_int8_t  proto;       /* 1=kbd, 2=mouse, 0=report-parsed */
	u_int8_t  ep_in;
	u_int8_t  dt_in;
	u_int8_t  mps_in;
	u_int8_t  has_report_ids;
	u_int8_t  report_count;
	u_int16_t rdesc_len;
	u_int8_t  last_keys[6];
	u_int8_t  last_mods;
	u_int8_t  last_nkro[32];
	struct hid_report_fmt reports[HID_MAX_REPORTS];
};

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
void usb_hid_parse_report_desc __P((struct ulpi_hid_ep *hep, const u_int8_t *desc, u_int16_t dlen));
void usb_hid_decode_packet __P((struct ulpi_hid_ep *hep, const u_int8_t *buf, u_int32_t len));

void isp1760_pano_attach __P((int unit));
int  isp1760_msc_get_info __P((int unit, struct ulpi_msc_info *out));
int  isp1760_msc_rescan __P((void));
int  isp1760_msc_ctrl_xfer __P((int unit, u_int8_t bmRequestType, u_int8_t bRequest,
    u_int16_t wValue, u_int16_t wIndex, void *data, u_int16_t wLength));
int  isp1760_msc_bulk_xfer __P((int unit, u_int8_t ep, int dir_in, u_int16_t mps,
    u_int8_t *dt_io, void *buf, u_int32_t len));

int ulpi_msc_get_info __P((int unit, struct ulpi_msc_info *out));
int ulpi_msc_rescan __P((void));
int ulpi_msc_ctrl_xfer __P((int unit, u_int8_t bmRequestType, u_int8_t bRequest,
    u_int16_t wValue, u_int16_t wIndex, void *data, u_int16_t wLength));
int ulpi_msc_bulk_xfer __P((int unit, u_int8_t ep, int dir_in, u_int16_t mps,
    u_int8_t *dt_io, void *buf, u_int32_t len));
#endif

#endif /* _RISCV_USB_ULPI_H_ */
