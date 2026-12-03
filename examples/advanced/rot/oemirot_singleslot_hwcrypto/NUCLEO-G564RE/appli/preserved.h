#ifndef PRESERVED_H
#define PRESERVED_H

#include "stm32_hal.h"

#if defined(APP_LIVE_UPDATE) && defined(APP_VERSION) && (APP_VERSION > 0)
#define Switched preserved_addr_Switched
#define LedTimerPeriodMs preserved_addr_LedTimerPeriodMs
#define LedTimerTicksPerMs preserved_addr_LedTimerTicksPerMs
#define LedTimerTogglesSincePeriodChange preserved_addr_LedTimerTogglesSincePeriodChange
#endif

extern volatile uint32_t Switched;
extern volatile uint32_t LedTimerPeriodMs;
extern uint32_t LedTimerTicksPerMs;
extern uint8_t LedTimerTogglesSincePeriodChange;

hal_status_t SwitchEntry(void);

#endif
