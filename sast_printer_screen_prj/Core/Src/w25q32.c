#include "w25q32.h"
#include "main.h"
#include "spi.h"

#include <stdbool.h>
#include <string.h>

enum
{
    CMD_READ_DATA = 0x03,
    CMD_PROGRAM_PAGE = 0x02,
    CMD_ERASE_SECTOR = 0x20,
    CMD_READ_STATUS_1 = 0x05,
    CMD_READ_STATUS_2 = 0x35,
    CMD_READ_STATUS_3 = 0x15,
    CMD_WRITE_ENABLE = 0x06,
    CMD_WRITE_DISABLE = 0x04,
    CMD_RELEASE_POWER_DOWN = 0xAB,
    CMD_READ_JEDEC = 0x9F,
    CMD_READ_SFDP = 0x5A,
    STATUS_BUSY = 0x01,
    STATUS_WEL = 0x02,
    SPI_TIMEOUT_MS = 40,
    PROGRAM_TIMEOUT_MS = 10,
    ERASE_TIMEOUT_MS = 500,
    MAX_READ_CHUNK = 4096,
};

static bool detected;

static W25Q32_Result Transfer(const uint8_t *command, uint16_t command_size,
                             const uint8_t *tx, uint8_t *rx, size_t size)
{
    HAL_GPIO_WritePin(FLASH_CS_GPIO_Port, FLASH_CS_Pin, GPIO_PIN_RESET);
    HAL_StatusTypeDef status = HAL_SPI_Transmit(&hspi5, command, command_size, SPI_TIMEOUT_MS);

    while (status == HAL_OK && size != 0u)
    {
        const uint16_t chunk = size > MAX_READ_CHUNK ? MAX_READ_CHUNK : (uint16_t)size;
        if (rx != NULL)
        {
            /* HAL full-duplex master Receive clocks out its buffer as dummy bytes. */
            memset(rx, 0xFF, chunk);
            status = HAL_SPI_Receive(&hspi5, rx, chunk, SPI_TIMEOUT_MS);
            rx += chunk;
        }
        else
        {
            status = HAL_SPI_Transmit(&hspi5, tx, chunk, SPI_TIMEOUT_MS);
            tx += chunk;
        }
        size -= chunk;
    }
    HAL_GPIO_WritePin(FLASH_CS_GPIO_Port, FLASH_CS_Pin, GPIO_PIN_SET);
    if (status == HAL_TIMEOUT)
    {
        return W25Q32_TIMEOUT;
    }
    return status == HAL_OK ? W25Q32_OK : W25Q32_SPI_ERROR;
}

static W25Q32_Result Send(uint8_t command)
{
    return Transfer(&command, 1, NULL, NULL, 0);
}

static W25Q32_Result ReadRegister(uint8_t command, uint8_t *data, size_t size)
{
    return Transfer(&command, 1, NULL, data, size);
}

static W25Q32_Result WaitReady(uint32_t timeout_ms, uint8_t *status)
{
    const uint32_t start = HAL_GetTick();
    for (;;)
    {
        const W25Q32_Result result = ReadRegister(CMD_READ_STATUS_1, status, 1);
        if (result != W25Q32_OK || (*status & STATUS_BUSY) == 0u)
        {
            return result;
        }
        if (HAL_GetTick() - start >= timeout_ms)
        {
            return W25Q32_TIMEOUT;
        }
        HAL_Delay(1);
    }
}

static W25Q32_Result EnableWrite(void)
{
    uint8_t status;
    W25Q32_Result result = WaitReady(ERASE_TIMEOUT_MS, &status);
    if (result == W25Q32_OK)
    {
        result = Send(CMD_WRITE_ENABLE);
    }
    if (result == W25Q32_OK)
    {
        result = ReadRegister(CMD_READ_STATUS_1, &status, 1);
    }
    if (result == W25Q32_OK && (status & STATUS_WEL) == 0u)
    {
        return W25Q32_WRITE_REJECTED;
    }
    return result;
}

static W25Q32_Result Write(uint8_t opcode, uint32_t address, const uint8_t *data, size_t size,
                          uint32_t timeout_ms)
{
    const uint8_t command[] = {opcode, (uint8_t)(address >> 16), (uint8_t)(address >> 8),
                               (uint8_t)address};
    W25Q32_Result result = EnableWrite();
    if (result != W25Q32_OK)
    {
        return result;
    }
    result = Transfer(command, sizeof(command), data, NULL, size);
    if (result != W25Q32_OK)
    {
        (void)Send(CMD_WRITE_DISABLE);
        return result;
    }
    uint8_t status;
    result = WaitReady(timeout_ms, &status);
    if (result == W25Q32_OK && (status & STATUS_WEL) != 0u)
    {
        (void)Send(CMD_WRITE_DISABLE);
        return W25Q32_WRITE_REJECTED;
    }
    return result;
}

static W25Q32_Result ReadData(uint32_t address, uint8_t *data, size_t size)
{
    const uint8_t command[] = {CMD_READ_DATA, (uint8_t)(address >> 16),
                               (uint8_t)(address >> 8), (uint8_t)address};
    return Transfer(command, sizeof(command), NULL, data, size);
}

static bool RangeValid(uint32_t address, size_t length)
{
    return address < W25Q32_CAPACITY_BYTES && length <= W25Q32_CAPACITY_BYTES - address;
}

W25Q32_Result W25Q32_Probe(W25Q32_Info *info)
{
    static const uint8_t expected_jedec[] = {0xEF, 0x40, 0x16};
    static const uint8_t sfdp_command[] = {CMD_READ_SFDP, 0, 0, 0, 0};
    if (info == NULL)
    {
        return W25Q32_BAD_ARGUMENT;
    }

    detected = false;
    *info = (W25Q32_Info){0};
    HAL_Delay(1);
    W25Q32_Result result = Send(CMD_RELEASE_POWER_DOWN);
    if (result != W25Q32_OK)
    {
        return result;
    }
    HAL_Delay(1);
    result = ReadRegister(CMD_READ_JEDEC, info->jedec_id, sizeof(info->jedec_id));
    if (result != W25Q32_OK)
    {
        return result;
    }
    if (memcmp(info->jedec_id, expected_jedec, sizeof(expected_jedec)) != 0)
    {
        return W25Q32_NOT_DETECTED;
    }
    result = ReadRegister(CMD_READ_STATUS_1, &info->status[0], 1);
    if (result == W25Q32_OK)
    {
        result = ReadRegister(CMD_READ_STATUS_2, &info->status[1], 1);
    }
    if (result == W25Q32_OK)
    {
        result = ReadRegister(CMD_READ_STATUS_3, &info->status[2], 1);
    }
    if (result == W25Q32_OK)
    {
        result = Transfer(sfdp_command, sizeof(sfdp_command), NULL, info->sfdp_signature,
                          sizeof(info->sfdp_signature));
    }
    if (result == W25Q32_OK && memcmp(info->sfdp_signature, "SFDP", 4) != 0)
    {
        return W25Q32_VERIFY_ERROR;
    }
    detected = result == W25Q32_OK;
    return result;
}

W25Q32_Result W25Q32_Read(uint32_t address, void *data, size_t length)
{
    if (data == NULL || !RangeValid(address, length))
    {
        return W25Q32_BAD_ARGUMENT;
    }
    if (!detected || length == 0u)
    {
        return detected ? W25Q32_OK : W25Q32_NOT_DETECTED;
    }
    uint8_t status;
    const W25Q32_Result result = WaitReady(ERASE_TIMEOUT_MS, &status);
    return result == W25Q32_OK ? ReadData(address, data, length) : result;
}

W25Q32_Result W25Q32_ProgramPage(uint32_t address, const void *data, size_t length)
{
    if (data == NULL || length == 0u || !RangeValid(address, length) ||
        length > W25Q32_PAGE_BYTES - address % W25Q32_PAGE_BYTES)
    {
        return W25Q32_BAD_ARGUMENT;
    }

    uint8_t existing[W25Q32_PAGE_BYTES];
    W25Q32_Result result = W25Q32_Read(address, existing, length);
    if (result != W25Q32_OK)
    {
        return result;
    }
    const uint8_t *requested = data;
    for (size_t i = 0; i < length; ++i)
    {
        if ((existing[i] & requested[i]) != requested[i])
        {
            return W25Q32_NEEDS_ERASE;
        }
    }
    if (memcmp(existing, requested, length) == 0)
    {
        return W25Q32_OK;
    }
    result = Write(CMD_PROGRAM_PAGE, address, requested, length, PROGRAM_TIMEOUT_MS);
    if (result == W25Q32_OK)
    {
        result = ReadData(address, existing, length);
    }
    if (result == W25Q32_OK && memcmp(existing, requested, length) != 0)
    {
        return W25Q32_VERIFY_ERROR;
    }
    return result;
}

W25Q32_Result W25Q32_EraseSector(uint32_t address)
{
    if (address % W25Q32_SECTOR_BYTES != 0u || !RangeValid(address, W25Q32_SECTOR_BYTES))
    {
        return W25Q32_BAD_ARGUMENT;
    }
    if (!detected)
    {
        return W25Q32_NOT_DETECTED;
    }
    W25Q32_Result result = Write(CMD_ERASE_SECTOR, address, NULL, 0, ERASE_TIMEOUT_MS);
    uint8_t page[W25Q32_PAGE_BYTES];
    for (uint32_t offset = 0; result == W25Q32_OK && offset < W25Q32_SECTOR_BYTES;
         offset += W25Q32_PAGE_BYTES)
    {
        result = ReadData(address + offset, page, sizeof(page));
        if (result == W25Q32_OK)
        {
            for (size_t i = 0; i < sizeof(page); ++i)
            {
                if (page[i] != 0xFFu)
                {
                    return W25Q32_VERIFY_ERROR;
                }
            }
        }
    }
    return result;
}
