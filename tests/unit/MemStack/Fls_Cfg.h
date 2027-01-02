/* Flash driver configuration of the memory stack example. */
#ifndef FLS_CFG_H
#define FLS_CFG_H

#include "Fls.h"

#define FLS_DEV_ERROR_DETECT              STD_ON
/* Blank check after every sector erase / read back after every programmed chunk. */
#define FLS_ERASE_VERIFICATION_ENABLED    STD_OFF
#define FLS_WRITE_VERIFICATION_ENABLED    STD_ON

/* Device layout used by the Fee configuration. */
#define FLS_CFG_SECTOR_SIZE               256u
#define FLS_CFG_PAGE_SIZE                 8u
#define FLS_CFG_NUM_SECTORS               8u

extern const Fls_ConfigType Fls_Config;

#endif /* FLS_CFG_H */
