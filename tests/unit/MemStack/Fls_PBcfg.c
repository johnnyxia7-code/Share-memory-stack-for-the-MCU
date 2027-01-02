/* Flash driver configuration of the memory stack example. */
#include "Fls_Cfg.h"
#include "Fee_Cbk.h"

static const Fls_SectorType Fls_SectorList[] = {
    /* start address, sector size, page size, number of sectors */
    { 0u, FLS_CFG_SECTOR_SIZE, FLS_CFG_PAGE_SIZE, FLS_CFG_NUM_SECTORS }
};

const Fls_ConfigType Fls_Config = {
    Fls_SectorList,
    1u,
    64u,                        /* bytes read per Fls_MainFunction, normal mode       */
    256u,                       /* ... fast mode                                      */
    32u,                        /* bytes programmed per Fls_MainFunction, normal mode */
    128u,                       /* ... fast mode                                      */
    1u,                         /* sectors erased per Fls_MainFunction, normal mode   */
    4u,                         /* ... fast mode                                      */
    MEMIF_MODE_SLOW,
    Fee_JobEndNotification,     /* the Fee continues in the context of Fls_MainFunction */
    Fee_JobErrorNotification
};
