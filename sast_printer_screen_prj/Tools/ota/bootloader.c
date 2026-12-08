#include "main.h"
#include "spi.h"
#include "stm32_ota_store.h"
#include "w25q32.h"

static const uint32_t *const application = (const uint32_t *)STM32_OTA_APP_BASE;

void SysTick_Handler(void) { HAL_IncTick(); }
void Error_Handler(void)
{
    for (;;) {}
}

static bool SaveApplication(const Stm32OtaImage *update)
{
    if (!Stm32Ota_ValidVectors(application[0], application[1], STM32_OTA_IMAGE_MAX) ||
        W25Q32_EraseSector(STM32_OTA_BACKUP) != W25Q32_OK) {
        return false;
    }
    for (uint32_t offset = 0; offset < STM32_OTA_IMAGE_MAX; offset += W25Q32_PAGE_BYTES) {
        const uint32_t address = STM32_OTA_BACKUP + STM32_OTA_DATA_OFFSET + offset;
        if ((offset % W25Q32_SECTOR_BYTES == 0 && W25Q32_EraseSector(address) != W25Q32_OK) ||
            W25Q32_ProgramPage(address, (const uint8_t *)application + offset, W25Q32_PAGE_BYTES) != W25Q32_OK) {
            return false;
        }
    }
    Stm32OtaImage backup = *update;
    backup.size = STM32_OTA_IMAGE_MAX;
    backup.crc = ~Stm32Ota_Crc(UINT32_MAX, application, backup.size);
    return Stm32Ota_CheckImage(STM32_OTA_BACKUP, &backup) &&
           Stm32Ota_CommitRecord(STM32_OTA_BACKUP, &backup, update->crc);
}

static bool Install(uint32_t slot, const Stm32OtaImage *image)
{
    if (!Stm32Ota_CheckImage(slot, image) || HAL_FLASH_Unlock() != HAL_OK) {
        return false;
    }
    // Sectors 4 through 9 cover 0x08010000 to 0x080BFFFF in 1 MiB single-bank mode.
    FLASH_EraseInitTypeDef erase = {
        .TypeErase = FLASH_TYPEERASE_SECTORS,
        .VoltageRange = FLASH_VOLTAGE_RANGE_3,
        .Sector = FLASH_SECTOR_4,
        .NbSectors = 6,
    };
    uint32_t error;
    bool ok = HAL_FLASHEx_Erase(&erase, &error) == HAL_OK;
    uint32_t vectors[2] = {0};
    uint32_t words[W25Q32_PAGE_BYTES / 4];
    for (uint32_t offset = 0; ok && offset < image->size;) {
        uint32_t count = image->size - offset;
        if (count > sizeof(words)) {
            count = sizeof(words);
        }
        ok = W25Q32_Read(slot + STM32_OTA_DATA_OFFSET + offset, words, count) == W25Q32_OK;
        if (ok && offset == 0) {
            vectors[0] = words[0];
            vectors[1] = words[1];
        }
        for (uint32_t pos = offset == 0 ? sizeof(vectors) : 0; ok && pos < count; pos += 4) {
            if (words[pos / 4] != UINT32_MAX) {
                ok = HAL_FLASH_Program(FLASH_TYPEPROGRAM_WORD,
                                       STM32_OTA_APP_BASE + offset + pos, words[pos / 4]) == HAL_OK;
            }
        }
        offset += count;
    }
    if (ok) {
        uint32_t crc = Stm32Ota_Crc(UINT32_MAX, vectors, sizeof(vectors));
        crc = ~Stm32Ota_Crc(crc, application + 2, image->size - sizeof(vectors));
        ok = crc == image->crc &&
             HAL_FLASH_Program(FLASH_TYPEPROGRAM_WORD, STM32_OTA_APP_BASE + 4u, vectors[1]) == HAL_OK &&
             HAL_FLASH_Program(FLASH_TYPEPROGRAM_WORD, STM32_OTA_APP_BASE, vectors[0]) == HAL_OK;
    }
    HAL_FLASH_Lock();
    return ok;
}

static bool HandleUpdate(void)
{
    Stm32OtaRecord update;
    if (!Stm32Ota_ReadRecord(STM32_OTA_UPDATE, &update) ||
        update.confirmed == STM32_OTA_MARK || update.restored == STM32_OTA_MARK) {
        return true;
    }
    Stm32OtaRecord backup;
    bool backup_ready = Stm32Ota_ReadRecord(STM32_OTA_BACKUP, &backup) &&
                        backup.image.version == update.image.version &&
                        backup.backup_for_crc == update.image.crc &&
                        Stm32Ota_CheckImage(STM32_OTA_BACKUP, &backup.image);
    const bool update_ready = Stm32Ota_CheckImage(STM32_OTA_UPDATE, &update.image);
    if (update.trial != STM32_OTA_MARK && update_ready) {
        if (!backup_ready) {
            // If this fails, the application's flash has not been touched.
            if (!SaveApplication(&update.image)) {
                return true;
            }
            backup_ready = Stm32Ota_ReadRecord(STM32_OTA_BACKUP, &backup);
            if (!backup_ready) {
                return true;
            }
        }
        if (Install(STM32_OTA_UPDATE, &update.image) &&
            Stm32Ota_Mark(STM32_OTA_UPDATE, offsetof(Stm32OtaRecord, trial))) {
            return true;
        }
    }
    if (!backup_ready) {
        return update.trial != STM32_OTA_MARK;
    }
    return Install(STM32_OTA_BACKUP, &backup.image) &&
           Stm32Ota_Mark(STM32_OTA_UPDATE, offsetof(Stm32OtaRecord, restored));
}

__attribute__((naked, noreturn)) static void Jump(uint32_t stack __attribute__((unused)),
                                                   uint32_t entry __attribute__((unused)))
{
    __asm volatile("msr msp, r0\n dsb\n isb\n cpsie i\n bx r1");
}

int main(void)
{
    HAL_Init();
    __HAL_RCC_GPIOF_CLK_ENABLE();
    HAL_GPIO_WritePin(FLASH_CS_GPIO_Port, FLASH_CS_Pin, GPIO_PIN_SET);
    GPIO_InitTypeDef cs = {.Pin = FLASH_CS_Pin, .Mode = GPIO_MODE_OUTPUT_PP};
    HAL_GPIO_Init(FLASH_CS_GPIO_Port, &cs);
    MX_SPI5_Init();
    W25Q32_Info flash;
    if ((FLASH->OPTCR & FLASH_OPTCR_DB1M) == 0 && W25Q32_Probe(&flash) == W25Q32_OK &&
        !HandleUpdate()) {
        Error_Handler();
    }
    if (!Stm32Ota_ValidVectors(application[0], application[1], STM32_OTA_IMAGE_MAX)) {
        Error_Handler();
    }
    const uint32_t stack = application[0], entry = application[1];
    HAL_SPI_DeInit(&hspi5);
    HAL_DeInit();
    __disable_irq();
    SysTick->CTRL = 0;
    SCB->ICSR = SCB_ICSR_PENDSTCLR_Msk | SCB_ICSR_PENDSVCLR_Msk;
    SCB->VTOR = STM32_OTA_APP_BASE;
    Jump(stack, entry);
}
