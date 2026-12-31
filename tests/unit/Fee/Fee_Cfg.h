/* Fee configuration of the Fee unit test. */
#ifndef FEE_CFG_H
#define FEE_CFG_H

#include "Std_Types.h"

#define FEE_DEV_ERROR_DETECT              STD_ON

/* Maximum number of configured blocks (size of the RAM block index). */
#define FEE_MAX_BLOCKS                    8u
/* Bytes of the buffer used for scanning and for copying during a sector swap. */
#define FEE_WORK_BUFFER_SIZE              48u

#endif /* FEE_CFG_H */
