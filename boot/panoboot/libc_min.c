// SPDX-License-Identifier: GPL-3.0-or-later
// Minimal Freestanding C Library Routines for PanoBoot

#include "libc_min.h"

#ifndef PANOBOOT_HOST_TEST

void *memcpy(void *dst, const void *src, size_t n)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    while (n && ((((uintptr_t)d | (uintptr_t)s) & 3u) != 0u)) {
        *d++ = *s++;
        n--;
    }
    while (n >= 4u) {
        *(uint32_t *)d = *(const uint32_t *)s;
        d += 4u;
        s += 4u;
        n -= 4u;
    }
    while (n--)
        *d++ = *s++;
    return dst;
}

void *memmove(void *dst, const void *src, size_t n)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    if (d == s || n == 0u)
        return dst;
    if (d < s) {
        for (size_t i = 0u; i < n; i++)
            d[i] = s[i];
    } else {
        for (size_t i = n; i > 0u; i--)
            d[i - 1u] = s[i - 1u];
    }
    return dst;
}

void *memset(void *dst, int c, size_t n)
{
    uint8_t *d = (uint8_t *)dst;
    uint8_t v = (uint8_t)c;
    while (n--)
        *d++ = v;
    return dst;
}

int memcmp(const void *s1, const void *s2, size_t n)
{
    const uint8_t *a = (const uint8_t *)s1;
    const uint8_t *b = (const uint8_t *)s2;
    for (size_t i = 0u; i < n; i++) {
        if (a[i] != b[i])
            return (int)a[i] - (int)b[i];
    }
    return 0;
}

size_t strlen(const char *s)
{
    size_t n = 0u;
    while (s[n])
        n++;
    return n;
}

int strcmp(const char *s1, const char *s2)
{
    while (*s1 && *s1 == *s2) {
        s1++;
        s2++;
    }
    return (int)(uint8_t)*s1 - (int)(uint8_t)*s2;
}

int strncmp(const char *s1, const char *s2, size_t n)
{
    for (size_t i = 0u; i < n; i++) {
        if (s1[i] != s2[i] || s1[i] == '\0')
            return (int)(uint8_t)s1[i] - (int)(uint8_t)s2[i];
    }
    return 0;
}

char *strcpy(char *dst, const char *src)
{
    char *r = dst;
    while ((*dst++ = *src++) != '\0')
        ;
    return r;
}

char *strncpy(char *dst, const char *src, size_t n)
{
    size_t i = 0u;
    for (; i < n && src[i]; i++)
        dst[i] = src[i];
    for (; i < n; i++)
        dst[i] = '\0';
    return dst;
}

char *strchr(const char *s, int c)
{
    while (*s) {
        if (*s == (char)c)
            return (char *)(uintptr_t)s;
        s++;
    }
    return ((char)c == '\0') ? (char *)(uintptr_t)s : NULL;
}

size_t strspn(const char *s, const char *accept)
{
    size_t n = 0u;
    while (s[n] && strchr(accept, s[n]) != NULL)
        n++;
    return n;
}

size_t strcspn(const char *s, const char *reject)
{
    size_t n = 0u;
    while (s[n] && strchr(reject, s[n]) == NULL)
        n++;
    return n;
}

unsigned long strtoul(const char *nptr, char **endptr, int base)
{
    const char *s = nptr;
    while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r')
        s++;
    if (base == 0) {
        if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
            base = 16;
            s += 2u;
        } else if (s[0] == '0') {
            base = 8;
        } else {
            base = 10;
        }
    } else if (base == 16 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        s += 2u;
    }

    unsigned long val = 0ul;
    const char *start = s;
    while (*s) {
        unsigned d;
        if (*s >= '0' && *s <= '9')
            d = (unsigned)(*s - '0');
        else if (*s >= 'a' && *s <= 'z')
            d = (unsigned)(*s - 'a' + 10);
        else if (*s >= 'A' && *s <= 'Z')
            d = (unsigned)(*s - 'A' + 10);
        else
            break;
        if ((int)d >= base)
            break;
        val = val * (unsigned long)base + d;
        s++;
    }
    if (endptr)
        *endptr = (char *)(uintptr_t)(s == start ? nptr : s);
    return val;
}

static void fmt_push(char *buf, size_t size, size_t *pos, char c)
{
    if (size > 0u && *pos + 1u < size)
        buf[*pos] = c;
    (*pos)++;
}

static void fmt_uint(char *buf, size_t size, size_t *pos, uint32_t v,
                     uint32_t base, int upper, int width, char pad)
{
    char tmp[16];
    int n = 0;
    const char *digs = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    do {
        tmp[n++] = digs[v % base];
        v /= base;
    } while (v != 0u && n < (int)sizeof(tmp));
    for (int i = n; i < width; i++)
        fmt_push(buf, size, pos, pad);
    while (n > 0)
        fmt_push(buf, size, pos, tmp[--n]);
}

int vsnprintf(char *buf, size_t size, const char *fmt, va_list ap)
{
    size_t pos = 0u;
    while (*fmt) {
        if (*fmt != '%') {
            fmt_push(buf, size, &pos, *fmt++);
            continue;
        }
        fmt++;
        char pad = ' ';
        int width = 0;
        if (*fmt == '0') {
            pad = '0';
            fmt++;
        }
        while (*fmt >= '0' && *fmt <= '9') {
            width = width * 10 + (*fmt - '0');
            fmt++;
        }
        if (*fmt == 'l')
            fmt++;
        char spec = *fmt ? *fmt++ : '\0';
        switch (spec) {
            case '%':
                fmt_push(buf, size, &pos, '%');
                break;
            case 'c':
                fmt_push(buf, size, &pos, (char)va_arg(ap, int));
                break;
            case 's': {
                const char *s = va_arg(ap, const char *);
                if (!s)
                    s = "(null)";
                int len = (int)strlen(s);
                for (int i = len; i < width; i++)
                    fmt_push(buf, size, &pos, ' ');
                while (*s)
                    fmt_push(buf, size, &pos, *s++);
                break;
            }
            case 'd':
            case 'i': {
                int32_t sv = (int32_t)va_arg(ap, int);
                uint32_t uv;
                if (sv < 0) {
                    fmt_push(buf, size, &pos, '-');
                    uv = (uint32_t)(-(int64_t)sv);
                    if (width > 0)
                        width--;
                } else {
                    uv = (uint32_t)sv;
                }
                fmt_uint(buf, size, &pos, uv, 10u, 0, width, pad);
                break;
            }
            case 'u':
                fmt_uint(buf, size, &pos, (uint32_t)va_arg(ap, unsigned int), 10u, 0, width, pad);
                break;
            case 'x':
                fmt_uint(buf, size, &pos, (uint32_t)va_arg(ap, unsigned int), 16u, 0, width, pad);
                break;
            case 'X':
                fmt_uint(buf, size, &pos, (uint32_t)va_arg(ap, unsigned int), 16u, 1, width, pad);
                break;
            case 'p':
                fmt_push(buf, size, &pos, '0');
                fmt_push(buf, size, &pos, 'x');
                fmt_uint(buf, size, &pos, (uint32_t)(uintptr_t)va_arg(ap, void *), 16u, 0, 8, '0');
                break;
            default:
                fmt_push(buf, size, &pos, '%');
                if (spec)
                    fmt_push(buf, size, &pos, spec);
                break;
        }
    }
    if (size > 0u) {
        size_t nul = (pos < size) ? pos : (size - 1u);
        buf[nul] = '\0';
    }
    return (int)pos;
}

int snprintf(char *buf, size_t size, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = vsnprintf(buf, size, fmt, ap);
    va_end(ap);
    return r;
}

#endif // PANOBOOT_HOST_TEST

int pb_strcasecmp(const char *a, const char *b)
{
    while (*a && *b) {
        char ca = *a;
        char cb = *b;
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca + ('a' - 'A'));
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb + ('a' - 'A'));
        if (ca != cb)
            return (int)(uint8_t)ca - (int)(uint8_t)cb;
        a++;
        b++;
    }
    return (int)(uint8_t)*a - (int)(uint8_t)*b;
}

uint32_t pb_crc32(const void *data, uint32_t len)
{
    const uint8_t *p = (const uint8_t *)data;
    uint32_t crc = 0xFFFFFFFFu;
    for (uint32_t i = 0u; i < len; i++) {
        crc ^= (uint32_t)p[i];
        for (int b = 0; b < 8; b++) {
            uint32_t mask = (uint32_t)-(int32_t)(crc & 1u);
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}
