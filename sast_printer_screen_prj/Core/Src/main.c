/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"
#include "usart.h"
#include "gpio.h"
#include "fmc.h"
#include "spi.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include "display_diagnostics.h"
#include "esp_uart.h"
#include "printer_ui.h"
#include "w25q32.h"
#ifdef STM32_OTA
#include "stm32_ota.h"
#endif
#include <stdio.h>

/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/

/* USER CODE BEGIN PV */

/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */
#if defined(STM32_OTA_LAB_CONSOLE) && defined(STM32_OTA)
static void PollOtaConsole(void)
{
  static const char command[] = "ota\n";
  static unsigned length;
  if (__HAL_UART_GET_FLAG(&huart3, UART_FLAG_RXNE) == RESET) {
    return;
  }
  const unsigned ch = huart3.Instance->DR & 0xFFu;
  if (ch == '\r') {
    return;
  }
  if (length < sizeof(command) - 1u && ch == (unsigned)command[length]) {
    if (++length == sizeof(command) - 1u) {
      DebugUart_Write(Stm32Ota_Start() ? "[OTA] Check requested\r\n" : "[OTA] Check unavailable\r\n");
    }
  } else {
    length = sizeof(command);
  }
  if (ch == '\n') {
    length = 0;
  }
}
#endif
static void ReportExternalFlash(void)
{
  W25Q32_Info info;
  W25Q32_Result result = W25Q32_Probe(&info);
  uint8_t sample[16];
  if (result == W25Q32_OK)
  {
    result = W25Q32_Read(W25Q32_CAPACITY_BYTES - sizeof(sample), sample, sizeof(sample));
  }

  char message[140];
  snprintf(message, sizeof(message),
           "[EXTFLASH] SPI5 JEDEC=%02X %02X %02X SR=%02X/%02X/%02X SFDP=%02X%02X%02X%02X result=%u\r\n",
           (unsigned)info.jedec_id[0], (unsigned)info.jedec_id[1], (unsigned)info.jedec_id[2],
           (unsigned)info.status[0], (unsigned)info.status[1], (unsigned)info.status[2],
           (unsigned)info.sfdp_signature[0], (unsigned)info.sfdp_signature[1],
           (unsigned)info.sfdp_signature[2], (unsigned)info.sfdp_signature[3], (unsigned)result);
  DebugUart_Write(message);
}

/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{

  /* USER CODE BEGIN 1 */

  /* USER CODE END 1 */

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_USART3_UART_Init();
  MX_FMC_Init();
  MX_SPI5_Init();
  /* USER CODE BEGIN 2 */
  EspUart_Init();
  PrinterUi_UseLiveBridge();
  ReportExternalFlash();
  DisplayDiagnostics_Init();
#ifdef STM32_OTA
  Stm32Ota_ConfirmBoot();
  char ota_log[48];
  (void)snprintf(ota_log, sizeof(ota_log), "[OTA] Running STM32 release %lu\r\n", (unsigned long)STM32_OTA_VERSION);
  DebugUart_Write(ota_log);
#endif
  DebugUart_Write("[BOOT] LVGL ready\r\n");

  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
    EspUart_Poll();
#if defined(STM32_OTA_LAB_CONSOLE) && defined(STM32_OTA)
    PollOtaConsole();
#endif
    DisplayDiagnostics_Poll();
    HAL_Delay(1);
  }
  /* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  /** Configure the main internal regulator output voltage
  */
  __HAL_RCC_PWR_CLK_ENABLE();
  __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE;
  RCC_OscInitStruct.HSEState = RCC_HSE_ON;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLM = 25;
  RCC_OscInitStruct.PLL.PLLN = 360;
  RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV2;
  RCC_OscInitStruct.PLL.PLLQ = 7;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Activate the Over-Drive mode
  */
  if (HAL_PWREx_EnableOverDrive() != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV4;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV2;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_5) != HAL_OK)
  {
    Error_Handler();
  }
}

/* USER CODE BEGIN 4 */

/* USER CODE END 4 */

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* User can add his own implementation to report the HAL error return state */
  __disable_irq();
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}
#ifdef USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
