#if defined(STM32_OTA)
#include "stm32_ota.h"
#include "stm32_ota_store.h"
#include "main.h"
#include "usart.h"
#include "w25q32.h"

#include <string.h>

static enum { IDLE, CHECKING, RECEIVING, NO_UPDATE, NO_RELEASE, STORAGE_ERROR,
              LINK_ERROR, BAD_IMAGE } state;
static Stm32OtaImage image;
static uint32_t offset;
static uint32_t crc;
static unsigned timeouts;

bool Stm32Ota_InProgress(void) { return state == CHECKING || state == RECEIVING; }

bool Stm32Ota_Start(void)
{
    if (Stm32Ota_InProgress()) {
        return false;
    }
    if ((FLASH->OPTCR & FLASH_OPTCR_DB1M) != 0) {
        state = STORAGE_ERROR;
        return false;
    }
    offset = 0;
    crc = UINT32_MAX;
    timeouts = 0;
    state = CHECKING;
    return true;
}

uint8_t Stm32Ota_Request(uint8_t payload[12], uint16_t *length)
{
    if (state == CHECKING) {
        *length = 0;
        return STM32_OTA_INFO;
    }
    const uint32_t args[] = {image.version, image.crc, offset};
    memcpy(payload, args, sizeof(args));
    *length = sizeof(args);
    return STM32_OTA_READ;
}

static bool WriteBlock(const uint8_t *data, uint32_t count)
{
    while (count) {
        const uint32_t address = STM32_OTA_UPDATE + STM32_OTA_DATA_OFFSET + offset;
        const uint32_t page_remaining = W25Q32_PAGE_BYTES - address % W25Q32_PAGE_BYTES;
        const uint32_t amount = count < page_remaining ? count : page_remaining;
        if ((address % W25Q32_SECTOR_BYTES == 0 && W25Q32_EraseSector(address) != W25Q32_OK) ||
            W25Q32_ProgramPage(address, data, amount) != W25Q32_OK) {
            return false;
        }
        crc = Stm32Ota_Crc(crc, data, amount);
        offset += amount;
        data += amount;
        count -= amount;
    }
    return true;
}

void Stm32Ota_Reply(const uint8_t *payload, uint16_t length)
{
    if (!Stm32Ota_InProgress() || length == 0) {
        return;
    }
    timeouts = 0;
    if (payload[0] != 0) {
        state = state == CHECKING ? NO_RELEASE : LINK_ERROR;
        DebugUart_Write("[OTA] Bridge did not provide the requested image data\r\n");
        return;
    }

    if (state == CHECKING) {
        if (length != 1 + sizeof(image)) {
            state = BAD_IMAGE;
            return;
        }
        memcpy(&image, payload + 1, sizeof(image));
        if (!Stm32Ota_ValidImage(&image)) {
            state = BAD_IMAGE;
        } else if (image.version <= STM32_OTA_VERSION) {
            state = NO_UPDATE;
        } else if (W25Q32_EraseSector(STM32_OTA_UPDATE) != W25Q32_OK) {
            state = STORAGE_ERROR;
        } else {
            state = RECEIVING;
            DebugUart_Write("[OTA] Receiving STM32 image\r\n");
        }
        return;
    }

    uint32_t expected = image.size - offset;
    if (expected > STM32_OTA_BLOCK_BYTES) {
        expected = STM32_OTA_BLOCK_BYTES;
    }
    if (length != 1 + expected) {
        state = BAD_IMAGE;
    } else if (!WriteBlock(payload + 1, expected)) {
        state = STORAGE_ERROR;
    } else if (offset == image.size) {
        if (~crc != image.crc || !Stm32Ota_CheckImage(STM32_OTA_UPDATE, &image)) {
            state = BAD_IMAGE;
        } else if (!Stm32Ota_CommitRecord(STM32_OTA_UPDATE, &image, 0)) {
            state = STORAGE_ERROR;
        } else {
            DebugUart_Write("[OTA] Image verified and committed, rebooting\r\n");
            NVIC_SystemReset();
        }
    }
}

void Stm32Ota_Timeout(void)
{
    if (Stm32Ota_InProgress() && ++timeouts >= 3) {
        state = LINK_ERROR;
        DebugUart_Write("[OTA] UART transfer timed out\r\n");
    }
}

void Stm32Ota_ConfirmBoot(void)
{
    Stm32OtaRecord update;
    if (Stm32Ota_ReadRecord(STM32_OTA_UPDATE, &update) && update.image.version == STM32_OTA_VERSION &&
        update.trial == STM32_OTA_MARK && update.confirmed != STM32_OTA_MARK &&
        update.restored != STM32_OTA_MARK) {
        if (!Stm32Ota_Mark(STM32_OTA_UPDATE, offsetof(Stm32OtaRecord, confirmed))) {
            NVIC_SystemReset();
        }
        DebugUart_Write("[OTA] Trial image confirmed\r\n");
    }
}

const char *Stm32Ota_Message(void)
{
    switch (state) {
        case CHECKING: return "正在检查更新";
        case RECEIVING: return "正在下载更新";
        case NO_UPDATE: return "当前已是最新版本";
        case NO_RELEASE: return "ESP32 暂无可用更新";
        case STORAGE_ERROR: return "更新存储不可用";
        case LINK_ERROR: return "更新传输中断";
        case BAD_IMAGE: return "固件校验失败";
        default: return "点击检查并安装更新";
    }
}

unsigned Stm32Ota_Progress(void)
{
    return state == RECEIVING ? (unsigned)((offset * 100u) / image.size) : 0u;
}
#endif
