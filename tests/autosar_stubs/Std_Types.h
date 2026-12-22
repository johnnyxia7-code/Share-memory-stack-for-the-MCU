/**
 * @file    Std_Types.h
 * @brief   TEST STUB of the AUTOSAR standard types. On the target this header
 *          comes from the basic software of the project.
 *
 * As on TriCore, uint32 is "unsigned long" where that type has 32 bits, i.e.
 * a different type than uint32_t of the ShM core. The 32-bit host build
 * therefore finds pointer conversions between the two type families.
 */
#ifndef STD_TYPES_H
#define STD_TYPES_H

#include <limits.h>

typedef unsigned char   uint8;
typedef unsigned short  uint16;
#if (ULONG_MAX == 0xFFFFFFFFUL)
typedef unsigned long   uint32;
#else
typedef unsigned int    uint32;
#endif
typedef unsigned char   boolean;

#ifndef TRUE
#define TRUE    ((boolean)1U)
#endif
#ifndef FALSE
#define FALSE   ((boolean)0U)
#endif

typedef uint8 Std_ReturnType;
#define E_OK        ((Std_ReturnType)0x00U)
#define E_NOT_OK    ((Std_ReturnType)0x01U)

#define STD_ON      (0x01U)
#define STD_OFF     (0x00U)

#define NULL_PTR    ((void *)0)

#endif /* STD_TYPES_H */
