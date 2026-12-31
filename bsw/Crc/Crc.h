/**
 * @file    Crc.h
 * @brief   CRC library (SWS_CRCLibrary).
 */
#ifndef CRC_H
#define CRC_H

#include "Std_Types.h"

#define CRC_VENDOR_ID                 STD_VENDOR_ID
#define CRC_MODULE_ID                 201u
#define CRC_SW_MAJOR_VERSION          1u
#define CRC_SW_MINOR_VERSION          0u
#define CRC_SW_PATCH_VERSION          0u

/** CRC-8 SAE J1850: polynomial 0x1D, initial value 0xFF, XOR value 0xFF. */
uint8 Crc_CalculateCRC8(const uint8* Crc_DataPtr, uint32 Crc_Length, uint8 Crc_StartValue8,
                        boolean Crc_IsFirstCall);
/** CRC-8 0x2F: polynomial 0x2F, initial value 0xFF, XOR value 0xFF. */
uint8 Crc_CalculateCRC8H2F(const uint8* Crc_DataPtr, uint32 Crc_Length, uint8 Crc_StartValue8H2F,
                           boolean Crc_IsFirstCall);
/** CRC-16 CCITT-FALSE: polynomial 0x1021, initial value 0xFFFF, no reflection, XOR value 0. */
uint16 Crc_CalculateCRC16(const uint8* Crc_DataPtr, uint32 Crc_Length, uint16 Crc_StartValue16,
                          boolean Crc_IsFirstCall);
/** CRC-16 ARC: polynomial 0x8005, initial value 0, reflected, XOR value 0. */
uint16 Crc_CalculateCRC16ARC(const uint8* Crc_DataPtr, uint32 Crc_Length, uint16 Crc_StartValue16,
                             boolean Crc_IsFirstCall);
/** CRC-32 Ethernet: polynomial 0x04C11DB7, initial value 0xFFFFFFFF, reflected, XOR value 0xFFFFFFFF. */
uint32 Crc_CalculateCRC32(const uint8* Crc_DataPtr, uint32 Crc_Length, uint32 Crc_StartValue32,
                          boolean Crc_IsFirstCall);
/** CRC-32 P4: polynomial 0xF4ACFB13, initial value 0xFFFFFFFF, reflected, XOR value 0xFFFFFFFF. */
uint32 Crc_CalculateCRC32P4(const uint8* Crc_DataPtr, uint32 Crc_Length, uint32 Crc_StartValue32,
                            boolean Crc_IsFirstCall);
/** CRC-64 ECMA: polynomial 0x42F0E1EBA9EA3693, initial value all ones, reflected, XOR value all ones. */
uint64 Crc_CalculateCRC64(const uint8* Crc_DataPtr, uint32 Crc_Length, uint64 Crc_StartValue64,
                          boolean Crc_IsFirstCall);

void Crc_GetVersionInfo(Std_VersionInfoType* Versioninfo);

#endif /* CRC_H */
