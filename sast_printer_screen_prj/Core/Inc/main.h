/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.h
  * @brief          : Header for main.c file.
  *                   This file contains the common defines of the application.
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

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef __MAIN_H
#define __MAIN_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "stm32f4xx_hal.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */

/* USER CODE END Includes */

/* Exported types ------------------------------------------------------------*/
/* USER CODE BEGIN ET */

/* USER CODE END ET */

/* Exported constants --------------------------------------------------------*/
/* USER CODE BEGIN EC */

/* USER CODE END EC */

/* Exported macro ------------------------------------------------------------*/
/* USER CODE BEGIN EM */

/* USER CODE END EM */

/* Exported functions prototypes ---------------------------------------------*/
void Error_Handler(void);

/* USER CODE BEGIN EFP */

/* USER CODE END EFP */

/* Private defines -----------------------------------------------------------*/
#define FLASH_CS_Pin GPIO_PIN_6
#define FLASH_CS_GPIO_Port GPIOF
#define BOARD_CTRL_PA1_Pin GPIO_PIN_1
#define BOARD_CTRL_PA1_GPIO_Port GPIOA
#define LCD_CTRL_PA2_Pin GPIO_PIN_2
#define LCD_CTRL_PA2_GPIO_Port GPIOA
#define BOARD_CTRL_PA4_Pin GPIO_PIN_4
#define BOARD_CTRL_PA4_GPIO_Port GPIOA
#define BOARD_CTRL_PA5_Pin GPIO_PIN_5
#define BOARD_CTRL_PA5_GPIO_Port GPIOA
#define BOARD_CTRL_PA6_Pin GPIO_PIN_6
#define BOARD_CTRL_PA6_GPIO_Port GPIOA
#define BOARD_CTRL_PA7_Pin GPIO_PIN_7
#define BOARD_CTRL_PA7_GPIO_Port GPIOA
#define BOARD_CTRL_PC4_Pin GPIO_PIN_4
#define BOARD_CTRL_PC4_GPIO_Port GPIOC
#define BOARD_CTRL_PH10_Pin GPIO_PIN_10
#define BOARD_CTRL_PH10_GPIO_Port GPIOH
#define BOARD_CTRL_PH11_Pin GPIO_PIN_11
#define BOARD_CTRL_PH11_GPIO_Port GPIOH
#define BOARD_CTRL_PH12_Pin GPIO_PIN_12
#define BOARD_CTRL_PH12_GPIO_Port GPIOH
#define ESP_SOFT_TX_Pin GPIO_PIN_13
#define ESP_SOFT_TX_GPIO_Port GPIOB
#define ESP_SOFT_RX_Pin GPIO_PIN_14
#define ESP_SOFT_RX_GPIO_Port GPIOB
#define BOARD_CTRL_PB15_Pin GPIO_PIN_15
#define BOARD_CTRL_PB15_GPIO_Port GPIOB
#define BOARD_CTRL_PG2_Pin GPIO_PIN_2
#define BOARD_CTRL_PG2_GPIO_Port GPIOG
#define TOUCH_IRQ_Pin GPIO_PIN_8
#define TOUCH_IRQ_GPIO_Port GPIOA
#define TOUCH_CS_Pin GPIO_PIN_14
#define TOUCH_CS_GPIO_Port GPIOH
#define TOUCH_SCK_Pin GPIO_PIN_1
#define TOUCH_SCK_GPIO_Port GPIOI
#define BOARD_CTRL_PI3_Pin GPIO_PIN_3
#define BOARD_CTRL_PI3_GPIO_Port GPIOI
#define DEBUG_UART_TX_Pin GPIO_PIN_10
#define DEBUG_UART_TX_GPIO_Port GPIOB
#define DEBUG_UART_RX_Pin GPIO_PIN_11
#define DEBUG_UART_RX_GPIO_Port GPIOB
#define TOUCH_MOSI_Pin GPIO_PIN_3
#define TOUCH_MOSI_GPIO_Port GPIOD
#define TOUCH_MISO_Pin GPIO_PIN_5
#define TOUCH_MISO_GPIO_Port GPIOD
#define LCD_CMD_MOSI_Pin GPIO_PIN_4
#define LCD_CMD_MOSI_GPIO_Port GPIOB
#define LCD_CMD_CLK_Pin GPIO_PIN_5
#define LCD_CMD_CLK_GPIO_Port GPIOB
#define LCD_CMD_DC_Pin GPIO_PIN_6
#define LCD_CMD_DC_GPIO_Port GPIOB
#define LCD_RST_Pin GPIO_PIN_7
#define LCD_RST_GPIO_Port GPIOB

/* USER CODE BEGIN Private defines */

/* USER CODE END Private defines */

#ifdef __cplusplus
}
#endif

#endif /* __MAIN_H */
