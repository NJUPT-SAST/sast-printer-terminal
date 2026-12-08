#ifndef STM32_OTA_FORMAT_H
#define STM32_OTA_FORMAT_H

#include <stddef.h>
#include <stdint.h>

#define STM32_OTA_MAGIC       0x31543353u
#define STM32_OTA_APP_BASE    0x08010000u
#define STM32_OTA_IMAGE_MAX   0x0009F000u
#define STM32_OTA_UPDATE      0x002B0000u
#define STM32_OTA_BACKUP      0x00350000u
#define STM32_OTA_DATA_OFFSET 0x1000u
#define STM32_OTA_MARK        0xA54A4F54u
#define STM32_OTA_INFO        0x10u
#define STM32_OTA_READ        0x11u
#define STM32_OTA_BLOCK_BYTES 80u

typedef struct {
    uint32_t magic, base, version, size, crc;
} Stm32OtaImage;

typedef struct {
    Stm32OtaImage image;
    uint32_t backup_for_crc;
    uint32_t header_crc;
    uint32_t committed, trial, confirmed, restored;
} Stm32OtaRecord;

static inline uint32_t Stm32Ota_Crc(uint32_t state, const void *data, size_t size)
{
    const uint8_t *bytes = (const uint8_t *)data;
    while (size--) {
        state ^= *bytes++;
        for (unsigned bit = 0; bit < 8; ++bit) {
            state = (state >> 1) ^ ((state & 1u) ? 0xEDB88320u : 0u);
        }
    }
    return state;
}

static inline int Stm32Ota_ValidImage(const Stm32OtaImage *image)
{
    return image->magic == STM32_OTA_MAGIC && image->base == STM32_OTA_APP_BASE &&
           image->version != 0 && image->size >= 8 && image->size <= STM32_OTA_IMAGE_MAX &&
           (image->size & 3u) == 0;
}

static inline int Stm32Ota_ValidVectors(uint32_t sp, uint32_t entry, uint32_t size)
{
    return sp > 0x20000000u && sp <= 0x20030000u && (sp & 7u) == 0 &&
           (entry & 1u) != 0 && entry >= STM32_OTA_APP_BASE && entry < STM32_OTA_APP_BASE + size;
}

#endif
