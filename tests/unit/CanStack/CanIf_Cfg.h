/* CAN Interface configuration of the CAN stack test. */
#ifndef CANIF_CFG_H
#define CANIF_CFG_H

#include "Std_Types.h"

#define CANIF_DEV_ERROR_DETECT        STD_ON
#define CANIF_MAX_CONTROLLERS         2u
#define CANIF_MAX_TX_PDUS             4u
#define CANIF_MAX_TX_BUFFERS          4u
#define CANIF_TX_BUFFER_DATA_LENGTH   64u

#endif /* CANIF_CFG_H */
