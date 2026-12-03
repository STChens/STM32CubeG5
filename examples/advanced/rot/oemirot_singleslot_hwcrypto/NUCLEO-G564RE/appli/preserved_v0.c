#include "preserved.h"

#if defined(__ICCARM__)
#pragma location = "PRESERVED_Switched"
__root volatile uint32_t Switched;
#pragma location = "PRESERVED_LedTimerPeriodMs"
__root volatile uint32_t LedTimerPeriodMs;
#pragma location = "PRESERVED_LedTimerTicksPerMs"
__root uint32_t LedTimerTicksPerMs;
#pragma location = "PRESERVED_LedTimerTogglesSincePeriodChange"
__root uint8_t LedTimerTogglesSincePeriodChange;
#else
volatile uint32_t Switched;
volatile uint32_t LedTimerPeriodMs;
uint32_t LedTimerTicksPerMs;
uint8_t LedTimerTogglesSincePeriodChange;
#endif
