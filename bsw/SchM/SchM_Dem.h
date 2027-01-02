/**
 * @file    SchM_Dem.h
 * @brief   Exclusive areas of the Dem module.
 */
#ifndef SCHM_DEM_H
#define SCHM_DEM_H

#include "SchM.h"

#define SchM_Enter_Dem_DEM_EXCLUSIVE_AREA_0()   SchM_EnterCritical()
#define SchM_Exit_Dem_DEM_EXCLUSIVE_AREA_0()    SchM_ExitCritical()

#endif /* SCHM_DEM_H */
