#include <string.h>

#include "main.h"
#include "preserved.h"
#include "mx_icache.h"
#include "stm32g5xx.h"
#include "stm32g5xx_hal_flash_itf.h"
#include "stm32g5xx_ll_flash.h"
#include "stm32g5xx_ll_sbs.h"

#define SWITCH_SIGNATURE_MAGIC 0xABABABABU
#define OTHER_FLASH_BANK_OFFSET 0x00040000U
#define BANK_SWAP_OB_TIMEOUT_MS 1000U

// #define SWITCH_COPY_DEBUG /* comment out to avoid print for swtich copy debug */
#if defined SWITCH_COPY_DEBUG
#include "stdio.h"
#endif

extern uint32_t Image$$RW_HANDLERS$$Base;
extern uint32_t Image$$RW_VECTORS$$Base;
extern char HANDLERS_LOAD$$Base;
extern char HANDLERS_LOAD$$Limit;
extern char INTVEC$$Base;
extern char INTVEC$$Limit;
extern const uint32_t Version;
extern void __iar_program_start(void);

__attribute__((used)) uint32_t * const Signature[] =
{
  (uint32_t *)(uintptr_t)SWITCH_SIGNATURE_MAGIC,
  &Image$$RW_HANDLERS$$Base,
  (uint32_t *)&HANDLERS_LOAD$$Base,
  (uint32_t *)&HANDLERS_LOAD$$Limit,
  &Image$$RW_VECTORS$$Base,
  (uint32_t *)&INTVEC$$Base,
  (uint32_t *)&INTVEC$$Limit,
  (uint32_t *)__iar_program_start,
  (uint32_t *)&Version
};

static hal_status_t UpdateBankSwapOptionByte(void)
{
  uint32_t bank_swap;
  uint32_t requested_bank_swap;
  uint32_t elapsed_ms = 0U;
  uint32_t error_flags;

  if ((LL_FLASH_OB_GetLockSwap(FLASH) == LL_FLASH_OB_BANK_SWAP_LOCKED)
      || (LL_FLASH_IsActiveFlag(FLASH, LL_FLASH_FLAG_STATUS_ALL | LL_FLASH_FLAG_ERRORS_ALL) != 0U))
  {
    return HAL_ERROR;
  }

  if (LL_FLASH_OB_IsLocked(FLASH) != 0U)
  {
    LL_FLASH_OB_SetUnlockKey(FLASH, LL_FLASH_OB_OPTKEY1);
    LL_FLASH_OB_SetUnlockKey(FLASH, LL_FLASH_OB_OPTKEY2);
    if (LL_FLASH_OB_IsLocked(FLASH) != 0U)
    {
      return HAL_ERROR;
    }
  }

  bank_swap = LL_FLASH_OB_GetSwapBank(FLASH);
  requested_bank_swap = (bank_swap == LL_FLASH_OB_BANK_SWAPPED) ?
                        LL_FLASH_OB_BANK_NOT_SWAPPED : LL_FLASH_OB_BANK_SWAPPED;
  LL_FLASH_OB_SetSwapBank(FLASH, requested_bank_swap);
  LL_FLASH_ClearFlag_EOP(FLASH);
  LL_FLASH_OB_StartModification(FLASH);

  while (LL_FLASH_IsActiveFlag_BSY(FLASH) != 0U)
  {
    if ((SysTick->CTRL & SysTick_CTRL_COUNTFLAG_Msk) != 0U)
    {
      elapsed_ms++;
      if (elapsed_ms >= BANK_SWAP_OB_TIMEOUT_MS)
      {
        LL_FLASH_OB_Lock(FLASH);
        return HAL_TIMEOUT;
      }
    }
  }

  error_flags = LL_FLASH_ReadFlag(FLASH, LL_FLASH_FLAG_ERRORS_ALL);
  if (error_flags != 0U)
  {
    LL_FLASH_ClearFlag(FLASH, error_flags);
    LL_FLASH_OB_Lock(FLASH);
    return HAL_ERROR;
  }

  if (LL_FLASH_OB_GetSwapBank(FLASH) != requested_bank_swap)
  {
    LL_FLASH_ClearFlag_EOP(FLASH);
    LL_FLASH_OB_Lock(FLASH);
    return HAL_ERROR;
  }

  LL_FLASH_ClearFlag_EOP(FLASH);
  LL_FLASH_OB_Lock(FLASH);
  if (LL_FLASH_OB_IsLocked(FLASH) == 0U)
  {
    return HAL_ERROR;
  }

  return HAL_OK;
}

hal_status_t SwitchEntry(void)
{
  const uint32_t *switch_signature =
    (const uint32_t *)((uintptr_t)Signature + OTHER_FLASH_BANK_OFFSET);
  uintptr_t source_start;
  uintptr_t source_limit;
  size_t copy_size;
  void (*entry)(void);
  uint32_t SwitchVectors;
  uint32_t sbs_fb_mode;

  HAL_RCC_SBS_EnableClock();
  HAL_RCC_FLASH_EnableClock();
  sbs_fb_mode = LL_SBS_FLASH_GetBankSwapMode();

  if (switch_signature[0] != SWITCH_SIGNATURE_MAGIC)
  {
    return HAL_ERROR;
  }
  
  /*  We don't check the version in this part. Version is checked with image validation
  if (*(const uint32_t *)(uintptr_t)Signature[8]
          >= *(const uint32_t *)((uintptr_t)switch_signature[8] + OTHER_FLASH_BANK_OFFSET))
  {
    return HAL_ERROR;
  }
  */
  
  entry = (void (*)(void))((uintptr_t)switch_signature[7] + OTHER_FLASH_BANK_OFFSET);  
  SwitchVectors = switch_signature[4];
#ifdef SWITCH_COPY_DEBUG
  printf("New entry: %08x, new Vector: %08x\r\n", (void*)entry, SwitchVectors);
#endif
  
  source_start = (uintptr_t)switch_signature[2] + OTHER_FLASH_BANK_OFFSET;
  source_limit = (uintptr_t)switch_signature[3] + OTHER_FLASH_BANK_OFFSET;
  if (source_limit <= source_start)
  {
    return HAL_ERROR;
  }
  copy_size = (size_t)(source_limit - source_start); 
  memcpy((void *)(uintptr_t)switch_signature[1], (const void *)source_start, copy_size);
#ifdef SWITCH_COPY_DEBUG  
  {
    void *source = (void*)source_start;
    void *destination = (void*)switch_signature[1];
    size_t size = copy_size;
    uint8_t *destinationBytes = ( uint8_t * )destination;
    size_t dumpSize = size < 256U ? size : 256U;
    size_t offset, index;

    printf( "copy src=0x%08X dst=0x%08X size=%u bytes\r\n",
            ( unsigned int )( uintptr_t )source,
            ( unsigned int )( uintptr_t )destination,
            ( unsigned int )size );
  
    printf( "destination 0x%08X, first %u bytes:\r\n",
            ( unsigned int )( uintptr_t )destination,
            ( unsigned int )dumpSize );

    for( offset = 0U; offset < dumpSize; offset += 16U )
    {
      printf( "%08X:", ( unsigned int )( ( uintptr_t )destination + offset ) );
      for( index = 0U; index < 16U && offset + index < dumpSize; index++ )
      {
        printf( " %02X", ( unsigned int )destinationBytes[ offset + index ] );
      }
      printf( "\r\n" );
    }
  }  
#endif 
  source_start = (uintptr_t)switch_signature[5] + OTHER_FLASH_BANK_OFFSET;
  source_limit = (uintptr_t)switch_signature[6] + OTHER_FLASH_BANK_OFFSET;
  if (source_limit <= source_start)
  {
    return HAL_ERROR;
  }
  copy_size = (size_t)(source_limit - source_start);
  memcpy((void *)(uintptr_t)switch_signature[4], (const void *)source_start, copy_size);
#ifdef SWITCH_COPY_DEBUG  
  {
    void *source = (void*)source_start;
    void *destination = (void*)switch_signature[4];
    size_t size = copy_size;
    uint8_t *destinationBytes = ( uint8_t * )destination;
    size_t dumpSize = size < 256U ? size : 256U;
    size_t offset, index;

    printf( "copy src=0x%08X dst=0x%08X size=%u bytes\r\n",
            ( unsigned int )( uintptr_t )source,
            ( unsigned int )( uintptr_t )destination,
            ( unsigned int )size );
  
    printf( "destination 0x%08X, first %u bytes:\r\n",
            ( unsigned int )( uintptr_t )destination,
            ( unsigned int )dumpSize );

    for( offset = 0U; offset < dumpSize; offset += 16U )
    {
      printf( "%08X:", ( unsigned int )( ( uintptr_t )destination + offset ) );
      for( index = 0U; index < 16U && offset + index < dumpSize; index++ )
      {
        printf( " %02X", ( unsigned int )destinationBytes[ offset + index ] );
      }
      printf( "\r\n" );
    }
  }  
#endif 
  
  if (UpdateBankSwapOptionByte() != HAL_OK)
  {
    return HAL_ERROR;
  }

  __disable_irq();
  if (HAL_FLASH_ITF_DisablePrefetch(HAL_FLASH) != HAL_OK)
  {
    __enable_irq();
    return HAL_ERROR;
  }
  STM32_CLEAR_BIT(FLASH->ACR, FLASH_ACR_PRFTEN);
  while ((FLASH->ACR & FLASH_ACR_PRFTEN_Msk) != 0U)
  {
  }
  if ((HAL_ICACHE_Invalidate(mx_icache_gethandle()) != HAL_OK)
      || (HAL_ICACHE_Stop(mx_icache_gethandle()) != HAL_OK))
  {
    __enable_irq();
    return HAL_ERROR;
  }

  SCB->VTOR = SwitchVectors;
  LL_SBS_FLASH_SetBankSwapMode(sbs_fb_mode == 0xB4U ? 0xC3U : 0xB4U);  
  
  /* No need to set MSP if we jump to reset handler */
  //SwitchVectors = switch_signature[4];
  //__set_MSP(*(uint32_t*)SwitchVectors);
  
  __DSB();
  __ISB();
  
  SwitchVectors = switch_signature[4];
  entry = (void (*)(void))(*(uint32_t*)(SwitchVectors+4)); /* This is to jump to reset handler */
  
  //entry = (void (*)(void))((uintptr_t)Signature[7]); /* This is to jump to prog start*/
  entry();

  //__enable_irq();
  return HAL_ERROR;
}
