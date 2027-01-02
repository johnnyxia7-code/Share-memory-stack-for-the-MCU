/**
 * @file    Platform_Types.h
 * @brief   AUTOSAR platform types (SWS_Platform), derived from <stdint.h> so
 *          that the same header serves every 8/16/32/64-bit target with a C99
 *          compiler.
 */
#ifndef PLATFORM_TYPES_H
#define PLATFORM_TYPES_H

#include <stdint.h>
#include <stddef.h>

#define CPU_TYPE_8        8u
#define CPU_TYPE_16       16u
#define CPU_TYPE_32       32u
#define CPU_TYPE_64       64u

#define MSB_FIRST         0u
#define LSB_FIRST         1u

#define HIGH_BYTE_FIRST   0u
#define LOW_BYTE_FIRST    1u

#if (UINTPTR_MAX > 0xFFFFFFFFu)
#define CPU_TYPE          CPU_TYPE_64
#else
#define CPU_TYPE          CPU_TYPE_32
#endif

#define CPU_BIT_ORDER     LSB_FIRST

/* Byte order of the CPU.  Override with -DCPU_BYTE_ORDER=HIGH_BYTE_FIRST for
 * big-endian targets whose compiler does not provide __BYTE_ORDER__.         */
#ifndef CPU_BYTE_ORDER
#if defined(__BYTE_ORDER__) && defined(__ORDER_BIG_ENDIAN__) && (__BYTE_ORDER__ == __ORDER_BIG_ENDIAN__)
#define CPU_BYTE_ORDER    HIGH_BYTE_FIRST
#else
#define CPU_BYTE_ORDER    LOW_BYTE_FIRST
#endif
#endif

/* With C99 the Boolean type of the language is used: conditions, logical
 * operators and the results of comparisons then have one type, which is also
 * what MISRA C calls "essentially Boolean".  C90 compilers get the classic
 * 8 bit representation.  Both have a size of one byte on the supported
 * platforms; only the values TRUE and FALSE may be stored.                   */
#if defined(__STDC_VERSION__) && (__STDC_VERSION__ >= 199901L)
typedef _Bool             boolean;
#else
typedef unsigned char     boolean;
#endif

typedef int8_t            sint8;
typedef uint8_t           uint8;
typedef int16_t           sint16;
typedef uint16_t          uint16;
typedef int32_t           sint32;
typedef uint32_t          uint32;
typedef int64_t           sint64;
typedef uint64_t          uint64;

typedef int_least8_t      sint8_least;
typedef uint_least8_t     uint8_least;
typedef int_least16_t     sint16_least;
typedef uint_least16_t    uint16_least;
typedef int_least32_t     sint32_least;
typedef uint_least32_t    uint32_least;

typedef float             float32;
typedef double            float64;

/* With the C99 Boolean type the two values are Boolean expressions themselves;
 * the 8 bit representation needs the cast of the constants 1 and 0.          */
#if defined(__STDC_VERSION__) && (__STDC_VERSION__ >= 199901L)
#ifndef TRUE
#define TRUE              ((boolean)(1 == 1))
#endif
#ifndef FALSE
#define FALSE             ((boolean)(1 == 0))
#endif
#else
#ifndef TRUE
#define TRUE              ((boolean)1u)
#endif
#ifndef FALSE
#define FALSE             ((boolean)0u)
#endif
#endif

#endif /* PLATFORM_TYPES_H */
