/**
 * @file    ShM_Cmac.h
 * @brief   Software AES-128 CMAC (RFC 4493) for the host simulation port.
 *
 * NOT FOR PRODUCTION: no side-channel hardening and the key is held in normal
 * RAM. On the target the MAC is computed inside the HSM / HSE (AoU-09).
 */
#ifndef SHM_CMAC_H
#define SHM_CMAC_H

#include <stdint.h>

#define SHM_CMAC_BLOCK  (16U)

typedef struct
{
    uint8_t  roundKeys[176];
    uint8_t  state[SHM_CMAC_BLOCK];
    uint8_t  buffer[SHM_CMAC_BLOCK];
    uint32_t buffered;
} ShM_CmacCtxType;

void ShM_Cmac_Start(ShM_CmacCtxType *ctx, const uint8_t *key);
void ShM_Cmac_Update(ShM_CmacCtxType *ctx, const uint8_t *data, uint32_t length);
void ShM_Cmac_Finish(ShM_CmacCtxType *ctx, uint8_t *mac);

#endif /* SHM_CMAC_H */
