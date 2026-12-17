// SPDX-License-Identifier: GPL-3.0-or-later
// PanoBoot USB Mass Storage Bulk-Only Transport (BOT) SCSI Reader API

#ifndef PANOBOOT_USB_MSC_H
#define PANOBOOT_USB_MSC_H

#include <stdint.h>

int         usb_msc_probe(void);
int         usb_msc_rescan(void);
int         usb_msc_read_sectors(uint32_t lba, uint32_t count, void *buf);
int         usb_msc_is_ready(void);
uint32_t    usb_msc_total_sectors(void);
const char *usb_msc_vendor(void);
const char *usb_msc_product(void);

#ifdef PANOBOOT_HOST_TEST
void        usb_msc_set_host_image(const uint8_t *img, uint32_t sectors);
#endif

#endif
