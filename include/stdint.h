#ifndef _STDINT_H_
#define _STDINT_H_

#include <sys/types.h>
#include <machine/limits.h>

/*
 * Limits of exact-width types.
 */
#ifndef INT8_MAX
#define INT8_MAX    127
#endif
#ifndef INT16_MAX
#define INT16_MAX   32767
#endif
#ifndef INT32_MAX
#define INT32_MAX   2147483647
#endif
#ifndef INT64_MAX
#define INT64_MAX   9223372036854775807LL
#endif

#ifndef INT8_MIN
#define INT8_MIN    -128
#endif
#ifndef INT16_MIN
#define INT16_MIN   -32768
#endif
#ifndef INT32_MIN
#define INT32_MIN   (-INT32_MAX-1)
#endif
#ifndef INT64_MIN
#define INT64_MIN   (-INT64_MAX-1)
#endif

#ifndef UINT8_MAX
#define UINT8_MAX   255
#endif
#ifndef UINT16_MAX
#define UINT16_MAX  65535
#endif
#ifndef UINT32_MAX
#define UINT32_MAX  4294967295U
#endif
#ifndef UINT64_MAX
#define UINT64_MAX  18446744073709551615ULL
#endif

#ifndef SIZE_MAX
#define SIZE_MAX    UINT32_MAX
#endif

typedef u_intmax_t  uintmax_t;

#ifndef INT8_C
#define INT8_C(c)   c
#define UINT8_C(c)  c
#define INT16_C(c)  c
#define UINT16_C(c) c
#define INT32_C(c)  c
#define UINT32_C(c) c ## U
#define INT64_C(c)  c ## LL
#define UINT64_C(c) c ## ULL
#define INTMAX_C(c)  INT64_C(c)
#define UINTMAX_C(c) UINT64_C(c)
#endif

#endif /* _STDINT_H_ */
