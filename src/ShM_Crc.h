/**
 * @file    ShM_Crc.h
 * @brief   CRC-32/P4 service of the Shared Memory Manager (internal).
 */
#ifndef SHM_CRC_H
#define SHM_CRC_H

#include "ShM_Types.h"

/** @return start value of a new CRC calculation */
uint32_t ShM_Crc_Start(void);

/** @return CRC continued over @p length bytes of @p data */
uint32_t ShM_Crc_Update(uint32_t crc, const uint8_t *data, uint32_t length);

/** @return final CRC value */
uint32_t ShM_Crc_Finish(uint32_t crc);

#endif /* SHM_CRC_H */
