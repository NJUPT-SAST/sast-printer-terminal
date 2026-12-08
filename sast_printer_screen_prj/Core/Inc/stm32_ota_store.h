#ifndef STM32_OTA_STORE_H
#define STM32_OTA_STORE_H

#include "stm32_ota_format.h"
#include <stdbool.h>

bool Stm32Ota_ReadRecord(uint32_t slot, Stm32OtaRecord *record);
bool Stm32Ota_CommitRecord(uint32_t slot, const Stm32OtaImage *image, uint32_t backup_for_crc);
bool Stm32Ota_Mark(uint32_t slot, size_t field);
bool Stm32Ota_CheckImage(uint32_t slot, const Stm32OtaImage *image);

#endif
