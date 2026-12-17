// SPDX-License-Identifier: GPL-3.0-or-later
// PanoBoot ULPI USB HID Keyboard Driver

#ifndef PANOBOOT_USB_KBD_H
#define PANOBOOT_USB_KBD_H

#include <stdint.h>

void usb_kbd_init(void);
void usb_kbd_poll(void);
int  usb_kbd_getc_nb(char *out);
int  usb_kbd_count(void);

void usb_kbd_reset_state(void);
int  usb_kbd_usage_to_ascii(uint8_t usage, uint8_t mods, int caps_lock);
void usb_kbd_decode_boot_report(uint8_t last_keys[6], const uint8_t *buf, uint32_t len);

#endif
