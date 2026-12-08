#ifndef STM32_OTA_H
#define STM32_OTA_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

bool Stm32Ota_Start(void);
bool Stm32Ota_InProgress(void);
uint8_t Stm32Ota_Request(uint8_t payload[12], uint16_t *length);
void Stm32Ota_Reply(const uint8_t *payload, uint16_t length);
void Stm32Ota_Timeout(void);
void Stm32Ota_ConfirmBoot(void);
const char *Stm32Ota_Message(void);
unsigned Stm32Ota_Progress(void);

#endif
