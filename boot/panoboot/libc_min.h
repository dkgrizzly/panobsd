// SPDX-License-Identifier: GPL-3.0-or-later
// Minimal Freestanding C Helpers for PanoBoot

#ifndef PANOBOOT_LIBC_MIN_H
#define PANOBOOT_LIBC_MIN_H

#include <stddef.h>
#include <stdint.h>
#include <stdarg.h>

#ifdef PANOBOOT_HOST_TEST
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#else
void    *memcpy(void *dst, const void *src, size_t n);
void    *memmove(void *dst, const void *src, size_t n);
void    *memset(void *dst, int c, size_t n);
int      memcmp(const void *s1, const void *s2, size_t n);
size_t   strlen(const char *s);
int      strcmp(const char *s1, const char *s2);
int      strncmp(const char *s1, const char *s2, size_t n);
char    *strcpy(char *dst, const char *src);
char    *strncpy(char *dst, const char *src, size_t n);
char    *strchr(const char *s, int c);
size_t   strspn(const char *s, const char *accept);
size_t   strcspn(const char *s, const char *reject);
int      vsnprintf(char *buf, size_t size, const char *fmt, va_list ap);
int      snprintf(char *buf, size_t size, const char *fmt, ...);
unsigned long strtoul(const char *nptr, char **endptr, int base);
#endif

int      pb_strcasecmp(const char *a, const char *b);
uint32_t pb_crc32(const void *data, uint32_t len);

#endif
