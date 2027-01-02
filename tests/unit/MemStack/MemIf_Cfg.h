/* MemIf configuration of the memory stack example. */
#ifndef MEMIF_CFG_H
#define MEMIF_CFG_H

#include "Std_Types.h"

#define MEMIF_DEV_ERROR_DETECT            STD_ON
#define MEMIF_NUMBER_OF_DEVICES           1u

/* Device indices */
#define MemIfConf_MemIfDevice_Fee         0u

#include "MemIf.h"

/** Link-time device table (MemIf_Lcfg.c). */
extern const MemIf_DeviceType MemIf_DeviceTable[MEMIF_NUMBER_OF_DEVICES];

#endif /* MEMIF_CFG_H */
