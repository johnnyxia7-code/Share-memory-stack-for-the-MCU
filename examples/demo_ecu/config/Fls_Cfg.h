#ifndef FLS_CFG_H
#define FLS_CFG_H

#include "Fls.h"

#define FLS_DEV_ERROR_DETECT              STD_ON
#define FLS_ERASE_VERIFICATION_ENABLED    STD_OFF
#define FLS_WRITE_VERIFICATION_ENABLED    STD_ON

#define FLS_CFG_SECTOR_SIZE               512u
#define FLS_CFG_PAGE_SIZE                 8u
#define FLS_CFG_NUM_SECTORS               16u       /* 8 KiB of data flash */

extern const Fls_ConfigType Fls_Config;

#endif /* FLS_CFG_H */
