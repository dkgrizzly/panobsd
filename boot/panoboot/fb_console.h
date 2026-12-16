// SPDX-License-Identifier: GPL-3.0-or-later
// PanoBoot Minimal DVI0 640x480 Text Console & EDID Prober

#ifndef PANOBOOT_FB_CONSOLE_H
#define PANOBOOT_FB_CONSOLE_H

#include <stdint.h>

void fb_console_init(void);
void fb_console_putc(char c);
int  fb_console_read_edid(uint8_t raw128[128]);
int  fb_console_is_active(void);

#endif
