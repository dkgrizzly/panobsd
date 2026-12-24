// SPDX-License-Identifier: GPL-3.0-or-later
// PanoBoot ULPI USB HID Keyboard Driver

#ifndef PANOBOOT_USB_KBD_H
#define PANOBOOT_USB_KBD_H

#include <stdint.h>

void usb_kbd_init(void);
void usb_kbd_poll(void);
int  usb_kbd_getc_nb(char *out);
int  usb_kbd_count(void);

void usb_host_rescan(void);
int  usb_msc_dev_present(void);
int  usb_msc_get_ep_info(uint8_t *iface, uint8_t *ep_in, uint8_t *ep_out,
                         uint16_t *mps_in, uint16_t *mps_out);
int  usb_msc_ctrl_xfer(uint8_t bmRequestType, uint8_t bRequest,
                       uint16_t wValue, uint16_t wIndex,
                       void *data, uint16_t wLength);
int  usb_msc_bulk_xfer(uint8_t ep, int dir_in, uint16_t mps,
                       uint8_t *dt_io, void *buf, uint32_t len);

void usb_kbd_reset_state(void);
void usb_kbd_set_count(int cnt);
int  usb_kbd_usage_to_ascii(uint8_t usage, uint8_t mods, int caps_lock);
void usb_kbd_decode_boot_report(uint8_t last_keys[6], const uint8_t *buf, uint32_t len);

#endif
