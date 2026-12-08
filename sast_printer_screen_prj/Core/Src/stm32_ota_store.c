#include "stm32_ota_store.h"
#include "w25q32.h"

static uint32_t HeaderCrc(const Stm32OtaRecord *record)
{
    return ~Stm32Ota_Crc(UINT32_MAX, record, offsetof(Stm32OtaRecord, header_crc));
}

bool Stm32Ota_ReadRecord(uint32_t slot, Stm32OtaRecord *record)
{
    return W25Q32_Read(slot, record, sizeof(*record)) == W25Q32_OK &&
           Stm32Ota_ValidImage(&record->image) && record->header_crc == HeaderCrc(record) &&
           record->committed == STM32_OTA_MARK;
}

bool Stm32Ota_Mark(uint32_t slot, size_t field)
{
    const uint32_t mark = STM32_OTA_MARK;
    return W25Q32_ProgramPage(slot + field, &mark, sizeof(mark)) == W25Q32_OK;
}

bool Stm32Ota_CommitRecord(uint32_t slot, const Stm32OtaImage *image, uint32_t backup_for_crc)
{
    Stm32OtaRecord record = {.image = *image, .backup_for_crc = backup_for_crc};
    record.header_crc = HeaderCrc(&record);
    return W25Q32_ProgramPage(slot, &record, offsetof(Stm32OtaRecord, committed)) == W25Q32_OK &&
           Stm32Ota_Mark(slot, offsetof(Stm32OtaRecord, committed));
}

bool Stm32Ota_CheckImage(uint32_t slot, const Stm32OtaImage *image)
{
    uint32_t words[W25Q32_PAGE_BYTES / 4];
    uint32_t crc = UINT32_MAX;
    for (uint32_t offset = 0; offset < image->size;) {
        uint32_t count = image->size - offset;
        if (count > sizeof(words)) {
            count = sizeof(words);
        }
        if (W25Q32_Read(slot + STM32_OTA_DATA_OFFSET + offset, words, count) != W25Q32_OK ||
            (offset == 0 && !Stm32Ota_ValidVectors(words[0], words[1], image->size))) {
            return false;
        }
        crc = Stm32Ota_Crc(crc, words, count);
        offset += count;
    }
    return ~crc == image->crc;
}
