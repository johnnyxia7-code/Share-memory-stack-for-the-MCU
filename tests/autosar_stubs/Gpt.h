/**
 * @file    Gpt.h
 * @brief   Host test double of the AUTOSAR GPT driver (R22-11): the services
 *          the example integration uses for a polled wait before the OS runs.
 */
#ifndef GPT_H
#define GPT_H

#include "Std_Types.h"

typedef uint8  Gpt_ChannelType;     /* [SWS_Gpt_00358] */
typedef uint32 Gpt_ValueType;       /* [SWS_Gpt_00359] */

/* one-shot channel, 1 MHz, no notification, used by the start-up code only */
#define GptConf_GptChannelConfiguration_ShM_StartupWait ((Gpt_ChannelType)2U)

void Gpt_StartTimer(Gpt_ChannelType Channel, Gpt_ValueType Value);
void Gpt_StopTimer(Gpt_ChannelType Channel);
Gpt_ValueType Gpt_GetTimeElapsed(Gpt_ChannelType Channel);

#endif /* GPT_H */
