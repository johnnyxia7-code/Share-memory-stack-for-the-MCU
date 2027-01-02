/** @file Fls_PBcfg.c  @brief Flash driver configuration: 16 sectors of 512 bytes, 8 byte pages. */
#include "Fls_Cfg.h"
#include "Fee_Cbk.h"

static const Fls_SectorType Fls_SectorList[] = {
    { 0u, FLS_CFG_SECTOR_SIZE, FLS_CFG_PAGE_SIZE, FLS_CFG_NUM_SECTORS }
};

const Fls_ConfigType Fls_Config = {
    Fls_SectorList, 1u,
    256u, 1024u,                /* bytes read per main function: normal, fast    */
    64u, 256u,                  /* bytes programmed per main function            */
    1u, 4u,                     /* sectors erased per main function              */
    MEMIF_MODE_FAST,
    Fee_JobEndNotification,
    Fee_JobErrorNotification
};
