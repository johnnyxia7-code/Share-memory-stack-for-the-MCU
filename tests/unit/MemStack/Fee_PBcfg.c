/* Fee configuration of the memory stack example. */
#include "Fee_Cfg.h"
#include "NvM.h"

/* Block sizes = NvM block length + CRC length. */
static const Fee_BlockConfigType Fee_Blocks[] = {
    /* block number, size, immediate data */
    { FeeConf_FeeBlockConfiguration_ConfigId_0,    4u,   FALSE },
    { FeeConf_FeeBlockConfiguration_ConfigId_1,    4u,   FALSE },
    { FeeConf_FeeBlockConfiguration_Odometer,      8u,   FALSE },
    { FeeConf_FeeBlockConfiguration_Calibration_0, 26u,  FALSE },
    { FeeConf_FeeBlockConfiguration_Calibration_1, 26u,  FALSE },
    { FeeConf_FeeBlockConfiguration_DtcMemory,     102u, FALSE },
    { FeeConf_FeeBlockConfiguration_CrashRecord,   6u,   TRUE  },
    { FeeConf_FeeBlockConfiguration_Profile_0,     10u,  FALSE },
    { FeeConf_FeeBlockConfiguration_Profile_1,     10u,  FALSE },
    { FeeConf_FeeBlockConfiguration_Vin,           19u,  FALSE }
};

/* Two logical sectors of four flash sectors (1024 bytes) each. */
static const Fee_SectorConfigType Fee_Sectors[] = {
    { 0u,    1024u },
    { 1024u, 1024u }
};

const Fee_ConfigType Fee_Config = {
    Fee_Blocks,
    (uint16)(sizeof(Fee_Blocks) / sizeof(Fee_Blocks[0])),
    Fee_Sectors,
    2u,
    8u,                         /* virtual page size = flash page size */
    NvM_JobEndNotification,
    NvM_JobErrorNotification
};
