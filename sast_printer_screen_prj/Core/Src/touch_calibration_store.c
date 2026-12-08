#include "touch_calibration_store.h"
#include "main.h"
#include "panel_memory.h"

enum
{
    STORE_START = 0x080e0000u,
    STORE_END = 0x08100000u,
    RECORD_MAGIC = 0x43414c31u, /* CAL1, specific to the current landscape orientation. */
    RECORD_GEOMETRY = (PANEL_LANDSCAPE_HEIGHT << 16) | PANEL_LANDSCAPE_WIDTH,
    FIRST_POINT = 2,
    CRC_WORD = FIRST_POINT + TOUCH_CALIBRATION_POINT_COUNT,
    RECORD_WORDS = CRC_WORD + 1,
    RECORD_BYTES = RECORD_WORDS * sizeof(uint32_t),
};

static const volatile uint32_t *RecordAt(uint32_t address)
{
    return (const volatile uint32_t *)(uintptr_t)address;
}

static uint32_t RecordCrc(const volatile uint32_t *record)
{
    uint32_t crc = UINT32_MAX;
    for (uint32_t i = 1; i < CRC_WORD; ++i)
    {
        crc ^= record[i];
        for (uint32_t bit = 0; bit < 32; ++bit)
        {
            crc = (crc >> 1) ^ ((crc & 1u) ? 0xedb88320u : 0u);
        }
    }
    return ~crc;
}

static bool RecordIsValid(const volatile uint32_t *record)
{
    if (record[0] != RECORD_MAGIC || record[1] != RECORD_GEOMETRY ||
        record[CRC_WORD] != RecordCrc(record))
    {
        return false;
    }
    for (uint32_t i = FIRST_POINT; i < CRC_WORD; ++i)
    {
        if ((record[i] & 0xf000f000u) != 0)
        {
            return false;
        }
    }
    return true;
}

bool TouchCalibrationStore_Load(Xpt2046Point points[TOUCH_CALIBRATION_POINT_COUNT])
{
    for (uint32_t end = STORE_END; end > STORE_START; end -= RECORD_BYTES)
    {
        const volatile uint32_t *record = RecordAt(end - RECORD_BYTES);
        if (RecordIsValid(record))
        {
            for (uint32_t i = 0; i < TOUCH_CALIBRATION_POINT_COUNT; ++i)
            {
                const uint32_t packed = record[FIRST_POINT + i];
                points[i] = (Xpt2046Point){(uint16_t)packed, (uint16_t)(packed >> 16)};
            }
            return true;
        }
    }
    return false;
}

static uint32_t FindAppendAddress(void)
{
    for (uint32_t end = STORE_END; end > STORE_START; end -= RECORD_BYTES)
    {
        const volatile uint32_t *record = RecordAt(end - RECORD_BYTES);
        for (uint32_t i = 0; i < RECORD_WORDS; ++i)
        {
            if (record[i] != UINT32_MAX)
            {
                return end;
            }
        }
    }
    return STORE_START;
}

bool TouchCalibrationStore_Save(const Xpt2046Point points[TOUCH_CALIBRATION_POINT_COUNT])
{
    const uint32_t address = FindAppendAddress();
    if (address >= STORE_END || HAL_FLASH_Unlock() != HAL_OK)
    {
        return false;
    }

    uint32_t record[RECORD_WORDS] = {RECORD_MAGIC, RECORD_GEOMETRY};
    for (uint32_t i = 0; i < TOUCH_CALIBRATION_POINT_COUNT; ++i)
    {
        record[FIRST_POINT + i] = (uint32_t)points[i].x | ((uint32_t)points[i].y << 16);
    }
    record[CRC_WORD] = RecordCrc(record);

    /* Write the marker last so a reset cannot expose a partial record. */
    HAL_StatusTypeDef result = HAL_OK;
    for (uint32_t i = 1; i < RECORD_WORDS && result == HAL_OK; ++i)
    {
        result = HAL_FLASH_Program(FLASH_TYPEPROGRAM_WORD, address + i * sizeof(uint32_t), record[i]);
    }
    if (result == HAL_OK)
    {
        result = HAL_FLASH_Program(FLASH_TYPEPROGRAM_WORD, address, RECORD_MAGIC);
    }
    HAL_FLASH_Lock();
    if ((FLASH->ACR & FLASH_ACR_DCEN) != 0)
    {
        __HAL_FLASH_DATA_CACHE_DISABLE();
        __HAL_FLASH_DATA_CACHE_RESET();
        __HAL_FLASH_DATA_CACHE_ENABLE();
    }
    return result == HAL_OK && RecordIsValid(RecordAt(address));
}
