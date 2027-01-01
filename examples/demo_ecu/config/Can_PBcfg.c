/** @file Can_PBcfg.c  @brief CAN driver configuration: one classic CAN controller at 500 kbit/s, polled. */
#include "Can_Cfg.h"

static const Can_BaudrateConfigType Can_Baudrates[] = { { 0u, 500u, 0u, 6u, 7u, 2u, 1u } };

static const Can_ControllerConfigType Can_Controllers[] = {
    { 0u, Can_Baudrates, 1u, 0u, CAN_PROCESSING_POLLING, CAN_PROCESSING_POLLING, CAN_PROCESSING_POLLING }
};

static const Can_HardwareObjectConfigType Can_HardwareObjects[2u] = {
    [CanConf_CanHardwareObject_Rx] = { CAN_OBJECT_TYPE_RECEIVE,  CanConf_CanController_Can0, 0u, 0u, 0u, 0u, FALSE },
    [CanConf_CanHardwareObject_Tx] = { CAN_OBJECT_TYPE_TRANSMIT, CanConf_CanController_Can0, 0u, 0u, 0u, 0xCCu, FALSE }
};

const Can_ConfigType Can_Config = { Can_Controllers, 1u, Can_HardwareObjects, 2u };
