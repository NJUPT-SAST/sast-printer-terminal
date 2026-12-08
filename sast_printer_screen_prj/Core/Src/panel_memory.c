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

static bool CheckFramebuffers(uint16_t seed)
{
    const uint32_t words = PANEL_FRAME_STRIDE * PANEL_FRAME_ROWS;
    volatile uint16_t *const first = PANEL_FRAMEBUFFER;
    volatile uint16_t *const second = PANEL_FRAMEBUFFER_BACK;

    /* Complement the patterns so aliases between the two buffers also fail. */
    for (uint32_t i = 0; i < words; ++i)
    {
        const uint16_t pattern = (uint16_t)(seed ^ i ^ (i >> 16));
        first[i] = pattern;
        second[i] = (uint16_t)~pattern;
    }
    __DSB();
    for (uint32_t i = 0; i < words; ++i)
    {
        const uint16_t pattern = (uint16_t)(seed ^ i ^ (i >> 16));
        const uint16_t complement = (uint16_t)~pattern;
        if (first[i] != pattern || second[i] != complement)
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
        && CheckFramebuffers(0x55aau)
        && CheckFramebuffers(0xaa55u);
}
