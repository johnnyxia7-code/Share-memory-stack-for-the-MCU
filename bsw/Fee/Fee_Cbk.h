/**
 * @file    Fee_Cbk.h
 * @brief   Flash EEPROM Emulation - notifications called by the flash driver.
 *
 * Configuring them as FlsJobEndNotification / FlsJobErrorNotification lets
 * the Fee continue in the context of Fls_MainFunction().  Without them the
 * Fee polls the flash driver from Fee_MainFunction().
 */
#ifndef FEE_CBK_H
#define FEE_CBK_H

void Fee_JobEndNotification(void);
void Fee_JobErrorNotification(void);

#endif /* FEE_CBK_H */
