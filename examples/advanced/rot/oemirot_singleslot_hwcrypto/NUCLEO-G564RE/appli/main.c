/**
  ******************************************************************************
  * @file    main.c
  * @brief   Main application file.
  *          This application demonstrates Secure Services
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2025-2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <inttypes.h>
#include <string.h>
#include "mx_hal_def.h"
#include "mx_system.h"
#include "main.h"
#include "system_stm32g5xx.h"
#include "com.h"
#include "common.h"
#include "data.h"
#include "Driver_Flash.h"
#include "mx_basic_stdio_app.h"
#include "fw_update_app.h"
#include "appli_flash_layout.h"
#include "low_level_rng.h"
#include "appli_led_timer.h"
#if defined(APP_LIVE_UPDATE)
#include "preserved.h"
#include "mx_icache.h"
#include "mx_usart2.h"
#include "stm32g5xx.h"
#include "stm32g5xx_hal_flash_itf.h"
#endif

extern ARM_DRIVER_FLASH FLASH_PRIMARY_DEV_NAME;
extern ARM_DRIVER_FLASH FLASH_SECONDARY_DEV_NAME;

#if defined(APP_LIVE_UPDATE)
__attribute__((section(".version"), used)) const uint32_t Version = APP_VERSION;

extern char HANDLERS_LOAD$$Base;
extern char HANDLERS_LOAD$$Limit;
extern char INTVEC$$Base;
extern char INTVEC$$Limit;
extern char Image$$RW_HANDLERS$$Base;
extern char Image$$RW_VECTORS$$Base;

static void LoadHandlers(void)
{
  size_t size = (size_t)((uintptr_t)&HANDLERS_LOAD$$Limit - (uintptr_t)&HANDLERS_LOAD$$Base);
  memcpy(&Image$$RW_HANDLERS$$Base, &HANDLERS_LOAD$$Base, size);
}

static void LoadVectors(void)
{
  size_t size = (size_t)(&INTVEC$$Limit - &INTVEC$$Base);
  memcpy(&Image$$RW_VECTORS$$Base, &INTVEC$$Base, size);
}
#endif

/* Private includes ----------------------------------------------------------*/
/* Private typedef -----------------------------------------------------------*/
/* Private define ------------------------------------------------------------*/
#define MPU_REGIONCOUNT 12U

/* Private variables ---------------------------------------------------------*/
uint8_t *pUserAppId;
const uint8_t UserAppId = 'A';
version_t ver;
/* External References -------------------------------------------------------*/
extern const VECTOR_TABLE_Type __VECTOR_TABLE[];
extern void SystemInit(void);
extern __NO_RETURN void __PROGRAM_START(void);
extern uint32_t __STACK_LIMIT;

/* Private function prototypes -----------------------------------------------*/
void FW_APP_PrintMainMenu(void);
void FW_APP_Run(void);
void read_version(void);
void display_version(const char *label, const version_t *ver);
static void mpu_disable_all_regions(void);
static void crypto_reset_clocks(void);
static void SECURITY_EnableCryptoClocks(void);

/**
  * @brief  Disable and reset the cryptography clocks.
  * @param  None
  * @retval None
  */
static void crypto_reset_clocks(void)
{
  /* -1- Disable the clock of all the used Crypto IPs */
  HAL_RCC_RNG_DisableClock();
  HAL_RCC_SAES_DisableClock();
  HAL_RCC_HASH_DisableClock();
  HAL_RCC_PKA_DisableClock();
  HAL_RCC_CCB_DisableClock();

  /* -2- Reset all the used Crypto IPs */
  HAL_RCC_RNG_Reset();
  HAL_RCC_SAES_Reset();
  HAL_RCC_HASH_Reset();
  HAL_RCC_PKA_Reset();
  HAL_RCC_CCB_Reset();
}

/**
  * @brief  Enable the cryptography clocks.
  * @param  None
  * @retval None
  */
void SECURITY_EnableCryptoClocks(void)
{
  /**
    * - Stop all used Crypton S_HCLK using RCC
    * - Drive low pulse on RNG_HRESETn, SAES_HRESETn, HASH_HRESETn, PKA_HRESETn, CCB_HRESETn using RCC
    * - Start all used crypton clocks RNG_HCLK, HASH_HCLK, PKA_HCLK, CCB_HCLK
    *   except SAES_HCLK (PKA can start PKA RAM clear process)
    */
  crypto_reset_clocks();

  /* -3- Enable the clock of the used Crypto IPs */
  HAL_RCC_RNG_EnableClock();  
  HAL_RCC_SAES_EnableClock();  
  HAL_RCC_PKA_EnableClock();
  HAL_RCC_HASH_EnableClock();
  
  HAL_RCC_RNG_Reset();
  HAL_RCC_SAES_Reset();
  HAL_RCC_PKA_Reset();  
  HAL_RCC_HASH_Reset();
  /* CCB clock enable is not mandatory */
}

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{
  /* Set example to const : this const changes in binary without rebuild */
  pUserAppId = (uint8_t *)&UserAppId;
  
#if defined(APP_LIVE_UPDATE)
  extern uint32_t __INITIAL_SP;
  extern uint32_t __STACK_LIMIT;
#if defined (__ARM_FEATURE_CMSE) && (__ARM_FEATURE_CMSE == 3U)
  extern uint64_t __STACK_SEAL;
#endif /* __ARM_FEATURE_CMSE */

  if (Switched == 1U)
  {
    __set_PSP((uint32_t)(&__INITIAL_SP));
    __set_MSP((uint32_t)(&__INITIAL_SP));

    __set_MSPLIM((uint32_t)(&__STACK_LIMIT));
    __set_PSPLIM((uint32_t)(&__STACK_LIMIT));
  
#if defined (__ARM_FEATURE_CMSE) && (__ARM_FEATURE_CMSE == 3U)
    __TZ_set_STACKSEAL_S((uint32_t *)(&__STACK_SEAL));
#endif /* __ARM_FEATURE_CMSE */
  
    if (HAL_FLASH_ITF_EnablePrefetch(HAL_FLASH) != HAL_OK)
    {
      __enable_irq();
      return (-1);
    }
    STM32_SET_BIT(ICACHE->CR, ICACHE_CR_EN);
    SystemCoreClockUpdate();
    __enable_irq();
    if (mx_system_init(Switched) != SYSTEM_OK)
    {
      return (-1);
    }
    
    Switched = 0U;
    
    /* Initialize basic_stdio separately, but after system init. */
    mx_basic_stdio_init();
    printf("App start from live update bank swap!\r\n");
    
    /* do not start the timer for led toggle if the system is started from bank swap 
     * timer should contiue to run after irq is enabled
     */    
  }
  else
  {
    LoadHandlers();
    LoadVectors();
    SCB->VTOR = (uint32_t)&Image$$RW_VECTORS$$Base;
    
    /**
      * When OEMIROT_FAST_WAKE_UP is enabled, the OEMiRoT relies on the hardware SBF (standby flag)
      * to skip firmware image verification. The SBF flag remains set when the application is entered
      * after a wake-up from standby mode. This allows the application to handle its own software
      * context restoration. To maintain a secure execution environment, the user application must
      * clear the SBF flag after it is processed.
      *
      * In this example, the SBF flag is simply cleared without any processing.
      */
    HAL_PWR_CleanPreviousSystemPowerMode();

    /* MCU Configuration--------------------------------------------------------*/
    HAL_RCC_TZSC1_EnableClock();
    /* Configure SAES as Secure when application isolation is disabled */
    STM32_CLEAR_BIT(GTZC1_TZSC1_PERIPH_S->SECCFGR[2], GTZC_CFGR3_SAES_Msk);
      
    if (mx_system_init(0) != SYSTEM_OK)
    {
      return (-1);
    }
    
    /* Initialize basic_stdio separately, but after system init. */
    mx_basic_stdio_init();
    
    printf("App start from normal full reset\r\n");

    /* start the timer for led toggle if the system is started from oemirot */
    if (appli_led_timer_init() != SYSTEM_OK)
    {
      printf("LED timer init failed\r\n");
      return (-1);
    }
  }
#else
  /**
    * When OEMIROT_FAST_WAKE_UP is enabled, the OEMiRoT relies on the hardware SBF (standby flag)
    * to skip firmware image verification. The SBF flag remains set when the application is entered
    * after a wake-up from standby mode. This allows the application to handle its own software
    * context restoration. To maintain a secure execution environment, the user application must
    * clear the SBF flag after it is processed.
    *
    * In this example, the SBF flag is simply cleared without any processing.
    */
  HAL_PWR_CleanPreviousSystemPowerMode();

  /* MCU Configuration--------------------------------------------------------*/
  HAL_RCC_TZSC1_EnableClock();
  /* Configure SAES as Secure when application isolation is disabled */
  STM32_CLEAR_BIT(GTZC1_TZSC1_PERIPH_S->SECCFGR[2], GTZC_CFGR3_SAES_Msk);
  
  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  if (mx_system_init() != SYSTEM_OK)
  {
    return (-1);
  }

  /* Initialize basic_stdio separately, but after system init. */
  mx_basic_stdio_init();

  if (appli_led_timer_init() != SYSTEM_OK)
  {
    printf("LED timer init failed\r\n");
    return (-1);
  }
#endif
  uint32_t bank_swap = LL_FLASH_OB_GetSwapBank(FLASH);
  
  printf("Flash bank swap ob state: %s\r\n", (bank_swap == LL_FLASH_OB_BANK_SWAPPED) ?
                        "OB BANK SWAPPED" : "OB BANK NOT SWAPPED");
  HAL_RCC_SBS_EnableClock();
  printf("SBS FB_MODE: %x\r\n", SBS->FBMODER);
  printf("VTOR: %08x\r\n", SCB->VTOR);
  printf("MSP: %08x\r\n", __get_MSP());
  printf("PSP: %08x\r\n", __get_PSP());
  printf("MSPLIM: %08x\r\n", __get_MSPLIM());
  printf("PSPLIM: %08x\r\n", __get_PSPLIM());
  
  /* Initialize Flash */
  if (FLASH_PRIMARY_DEV_NAME.Initialize(NULL) != ARM_DRIVER_OK)
  {
    printf("Driver Flash Init : Failed");
  }
  
  SECURITY_EnableCryptoClocks();
    /** HASH */
  if (mx_hash_init() == NULL)
  {
    printf("HASH init failed\r\n");
  }
  else
  {
  
    /** PKA */
    if (mx_pka_init() == NULL)
    {
      printf("PKA init failed\r\n");
    }
    else
    {
      /** SAES */
      if (mx_saes_init() == NULL)
      {
        printf("SAES init failed\r\n");
      }
      else
      {
        RNG_Init();
      }
    }
  }

#if (FLASH_PRIMARY_DEV_NAME != FLASH_SECONDARY_DEV_NAME)
  if (FLASH_SECONDARY_DEV_NAME.Initialize(NULL) != ARM_DRIVER_OK)
  {
    printf("Driver External Flash Init : Failed");
  }
#endif /* FLASH_PRIMARY_DEV_NAME != FLASH_SECONDARY_DEV_NAME */

  printf("\r\n===========================================================");
  printf("\r\n=          (C) COPYRIGHT 2026 STMicroelectronics          =");
  printf("\r\n=              Built on %s: %s             =", __DATE__, __TIME__);
  printf("\r\n=                      Application #%c                     =", *pUserAppId);
  printf("\r\n===========================================================");
  printf("\r\n\r\n");

  /* Print versions of appli image and, if enabled, appli data image */
  read_version();

  printf("App SystemCoreClock: %" PRIu32 " Hz\r\n", SystemCoreClock);

  /* User App firmware runs*/
  FW_APP_Run();

  /* Infinite loop */

  while (1)
  {
  }
}

/**
  * @brief  Display the TEST Main Menu choices on HyperTerminal.
  * @param  None.
  * @retval None.
  */
void FW_APP_PrintMainMenu(void)
{
  printf("\r\n======================== Main menu ========================\r\n\n");
  
#if (FLASH_SECONDARY_APP_SLOT_SIZE > 0U) || (defined MCUBOOT_PRIMARY_ONLY)
  printf("  New firmware image ------------------------------------ 1\r\n\n");
#else
  printf("  Firmware update unavailable (single-slot layout)\r\n\n");
#endif /* (FLASH_SECONDARY_APP_SLOT_SIZE > 0U) || (defined MCUBOOT_PRIMARY_ONLY) */
#if (DATA_IMAGE_NUMBER == 1)
  printf("  Read data image --------------------------------------- 2\r\n\n");
#endif /* (DATA_IMAGE_NUMBER == 1) */
  printf("  Selection : ");
}

/**
  * @brief  Display the TEST Main Menu choices on HyperTerminal.
  * @param  None.
  * @retval None.
  */
void FW_APP_Run(void)
{
  uint8_t key = 0U;

  /*##1- Print Main Menu message*/
  FW_APP_PrintMainMenu();

  while (1U)
  {
    /* Clean the input path */
    COM_Flush();

    /* Receive key */
    if (COM_Receive(&key, 1U, RX_TIMEOUT) == HAL_OK)
    {
      (void)printf("%c\r\n", key);
      switch (key)
      {
#if (FLASH_SECONDARY_APP_SLOT_SIZE > 0U) || (defined MCUBOOT_PRIMARY_ONLY)
        case '1' :
          FW_UPDATE_Run();
          break;
#endif /* (FLASH_SECONDARY_APP_SLOT_SIZE > 0U) || (defined MCUBOOT_PRIMARY_ONLY) */
#if (DATA_IMAGE_NUMBER == 1) 
        case '2' :
          DATA_Run();
          break;
#endif /* (DATA_IMAGE_NUMBER == 1) */
        default:
          printf("Invalid number !\r");
          break;
      }

      /* Print Main Menu message */
      FW_APP_PrintMainMenu();
    }
  }
}

/**
  * @brief  Read the application image version and, if enabled, the data image version.
  * @param  None
  * @retval None
  */
void read_version(void)
{
  if (Driver_FLASH0.ReadData(FLASH_PRIMARY_APP_VERSION_OFFSET, &ver, sizeof(ver)) != ARM_DRIVER_OK)
  {
    printf("Failed to read app image version\r\n");
  }
  else
  {
    display_version("App image", &ver);
  }

#if (DATA_IMAGE_NUMBER == 1)
  if (Driver_FLASH0.ReadData(FLASH_PRIMARY_DATA_VERSION_OFFSET, &ver, sizeof(ver)) != ARM_DRIVER_OK)
  {
    printf("Failed to read data image version\r\n");
  }
  else
  {
    display_version("Data image", &ver);
  }
#endif /* (DATA_IMAGE_NUMBER == 1) */
}

/**
  * @brief  Display image version using the provided label.
  * @param  label Pointer to the string identifying the image.
  * @param  ver   Pointer to the version structure to display.
  * @retval None
  */
void display_version(const char *label, const version_t *ver)
{
  printf("%s version: %" PRIu32 ".%" PRIu32 ".%" PRIu32 "\r\n",
         label,
         (uint32_t)ver->iv_major,
         (uint32_t)ver->iv_minor,
         (uint32_t)ver->iv_revision);
}

/**
  * @brief  Disable all available MPU regions.
  * @param  None
  * @retval None
  */
static void mpu_disable_all_regions(void)
{
  uint32_t i;

  /* Disable MPU */
  HAL_CORTEX_MPU_Disable();

  /* Disable all regions */
  for (i = 0U; i < (uint32_t)MPU_REGIONCOUNT; i++)
  {
    HAL_CORTEX_MPU_DisableRegion((hal_cortex_mpu_region_idx_t)i);
  }
}

/**
  * @brief  Override the default post-system initialization hook.
  * @param  None
  * @retval SYSTEM_OK
  */
system_status_t pre_system_init_hook(void)
{
  /* Disable all MPU regions. */
  mpu_disable_all_regions();

  return SYSTEM_OK;
}

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
__NO_RETURN void Error_Handler(void)
{
  while (1);
}

#ifdef  USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */

  /* Infinite loop */
  while (1)
  {
  }

}
#endif /* USE_FULL_ASSERT */
