#include "panel_memory.h"
#include "fmc.h"

/* The working firmware uses this refresh count at a 90 MHz SDRAM clock. */
enum { SDRAM_REFRESH_COUNT = 1368, SDRAM_COMMAND_TIMEOUT_MS = 10 };

static bool SendCommand(uint32_t mode, uint32_t refresh_cycles, uint32_t mode_register)
{
    FMC_SDRAM_CommandTypeDef command = {
        .CommandMode = mode,
        .CommandTarget = FMC_SDRAM_CMD_TARGET_BANK2,
        .AutoRefreshNumber = refresh_cycles,
        .ModeRegisterDefinition = mode_register,
    };
    return HAL_SDRAM_SendCommand(&hsdram1, &command, SDRAM_COMMAND_TIMEOUT_MS) == HAL_OK;
}

static bool CheckFramebuffer(uint16_t seed)
{
    const uint32_t words = PANEL_FRAME_STRIDE * PANEL_FRAME_ROWS;
    volatile uint16_t *const frame = PANEL_FRAMEBUFFER;

    /* Mix the upper address bits in so the test can catch aliased SDRAM rows. */
    for (uint32_t i = 0; i < words; ++i)
    {
        frame[i] = (uint16_t)(seed ^ i ^ (i >> 16));
    }
    __DSB();
    for (uint32_t i = 0; i < words; ++i)
    {
        if (frame[i] != (uint16_t)(seed ^ i ^ (i >> 16)))
        {
            return false;
        }
    }
    return true;
}

bool PanelMemory_Init(void)
{
    enum { MODE_BURST_LENGTH_2 = 0x001, MODE_CAS_3 = 0x030, MODE_WRITE_SINGLE = 0x200 };

    if (!SendCommand(FMC_SDRAM_CMD_CLK_ENABLE, 1, 0))
    {
        return false;
    }
    HAL_Delay(1);

    return SendCommand(FMC_SDRAM_CMD_PALL, 1, 0)
        && SendCommand(FMC_SDRAM_CMD_AUTOREFRESH_MODE, 4, 0)
        && SendCommand(FMC_SDRAM_CMD_LOAD_MODE, 1,
                       MODE_BURST_LENGTH_2 | MODE_CAS_3 | MODE_WRITE_SINGLE)
        && HAL_SDRAM_ProgramRefreshRate(&hsdram1, SDRAM_REFRESH_COUNT) == HAL_OK
        && CheckFramebuffer(0x55aau)
        && CheckFramebuffer(0xaa55u);
}
