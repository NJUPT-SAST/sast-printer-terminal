#include "panel.h"
#include "main.h"
#include <stddef.h>

typedef struct
{
    uint8_t address;
    uint8_t value;
} PanelRegister;

/* Register order and data are from the working FMC_SDRAM Keil firmware. */
static const PanelRegister panel_power[] = {
    {0x08, 0x10}, {0x21, 0x01},
    {0x30, 0x00}, /* ILI9806E page 1 RESCTRL: 480 x 864. */
    {0x31, 0x01},
    {0x40, 0x14}, {0x41, 0x77}, {0x42, 0x02}, {0x43, 0x01},
    {0x44, 0x09}, {0x52, 0x00}, {0x53, 0x24}, {0x50, 0x78},
    {0x51, 0x78}, {0x57, 0x50}, {0x60, 0x07}, {0x61, 0x04},
    {0x62, 0x06}, {0x63, 0x02},
};

static const PanelRegister panel_gamma[] = {
    {0xa0, 0x00}, {0xa1, 0x0a}, {0xa2, 0x11}, {0xa3, 0x0e},
    {0xa4, 0x07}, {0xa5, 0x0b}, {0xa6, 0x07}, {0xa7, 0x04},
    {0xa8, 0x08}, {0xa9, 0x0c}, {0xaa, 0x12}, {0xab, 0x07},
    {0xac, 0x0e}, {0xad, 0x17}, {0xae, 0x0e}, {0xaf, 0x00},
    {0xc0, 0x00}, {0xc1, 0x0a}, {0xc2, 0x11}, {0xc3, 0x0e},
    {0xc4, 0x07}, {0xc5, 0x0b}, {0xc6, 0x06}, {0xc7, 0x04},
    {0xc8, 0x09}, {0xc9, 0x0d}, {0xca, 0x12}, {0xcb, 0x08},
    {0xcc, 0x0e}, {0xcd, 0x16}, {0xce, 0x0e}, {0xcf, 0x00},
};

static const PanelRegister panel_gate[] = {
    {0x00, 0x20}, {0x01, 0x06}, {0x02, 0x20}, {0x03, 0x02},
    {0x04, 0x01}, {0x05, 0x01}, {0x06, 0x98}, {0x07, 0x04},
    {0x08, 0x05}, {0x09, 0x00}, {0x0a, 0x00}, {0x0b, 0x00},
    {0x0c, 0x01}, {0x0d, 0x01}, {0x0e, 0x00}, {0x0f, 0x00},
    {0x10, 0xff}, {0x11, 0xf2}, {0x12, 0x01}, {0x13, 0x00},
    {0x14, 0x00}, {0x15, 0x43}, {0x16, 0x0b}, {0x17, 0x00},
    {0x18, 0x00}, {0x19, 0x00}, {0x1a, 0x00}, {0x1b, 0x00},
    {0x1c, 0x00}, {0x1d, 0x00}, {0x20, 0x01}, {0x21, 0x23},
    {0x22, 0x45}, {0x23, 0x67}, {0x24, 0x01}, {0x25, 0x23},
    {0x26, 0x45}, {0x27, 0x67}, {0x30, 0x02}, {0x31, 0x22},
    {0x32, 0x22}, {0x33, 0x22}, {0x34, 0x77}, {0x35, 0x66},
    {0x36, 0xaa}, {0x37, 0xbb}, {0x38, 0xcc}, {0x39, 0xdd},
    {0x3a, 0x88}, {0x3b, 0x99}, {0x3c, 0x22}, {0x3d, 0x22},
    {0x3e, 0x22}, {0x3f, 0x22}, {0x40, 0x22}, {0x52, 0x10},
    {0x53, 0x10},
};

static const PanelRegister panel_interface[] = {
    {0x17, 0x22}, {0x02, 0x77}, {0xe1, 0x79}, {0x06, 0x13},
};

static void PanelDriveRgbLow(void)
{
    const struct
    {
        GPIO_TypeDef *port;
        uint16_t pins;
    } outputs[] = {
        {GPIOA, GPIO_PIN_3 | GPIO_PIN_11 | GPIO_PIN_12},
        {GPIOB, GPIO_PIN_0 | GPIO_PIN_1 | GPIO_PIN_8 | GPIO_PIN_9},
        {GPIOC, GPIO_PIN_7},
        {GPIOD, GPIO_PIN_6},
        {GPIOE, GPIO_PIN_4 | GPIO_PIN_5 | GPIO_PIN_6},
        {GPIOG, GPIO_PIN_6 | GPIO_PIN_10 | GPIO_PIN_11 | GPIO_PIN_12},
        {GPIOH, GPIO_PIN_2 | GPIO_PIN_3 | GPIO_PIN_8 | GPIO_PIN_13 | GPIO_PIN_15},
        {GPIOI, GPIO_PIN_0 | GPIO_PIN_2 | GPIO_PIN_4},
    };
    GPIO_InitTypeDef gpio = {
        .Mode = GPIO_MODE_OUTPUT_PP,
        .Pull = GPIO_PULLDOWN,
        .Speed = GPIO_SPEED_FREQ_VERY_HIGH,
    };

    /* Only the RGB pins are driven here. MX_LTDC_Init takes them over later. */
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_GPIOC_CLK_ENABLE();
    __HAL_RCC_GPIOD_CLK_ENABLE();
    __HAL_RCC_GPIOE_CLK_ENABLE();
    __HAL_RCC_GPIOG_CLK_ENABLE();
    __HAL_RCC_GPIOH_CLK_ENABLE();
    __HAL_RCC_GPIOI_CLK_ENABLE();
    for (size_t i = 0; i < sizeof(outputs) / sizeof(outputs[0]); ++i)
    {
        gpio.Pin = outputs[i].pins;
        HAL_GPIO_WritePin(outputs[i].port, gpio.Pin, GPIO_PIN_RESET);
        HAL_GPIO_Init(outputs[i].port, &gpio);
    }
}

static void PanelWriteBit(GPIO_PinState state)
{
    HAL_GPIO_WritePin(LCD_CMD_MOSI_GPIO_Port, LCD_CMD_MOSI_Pin, state);
    HAL_GPIO_WritePin(LCD_CMD_CLK_GPIO_Port, LCD_CMD_CLK_Pin, GPIO_PIN_RESET);
    HAL_GPIO_WritePin(LCD_CMD_CLK_GPIO_Port, LCD_CMD_CLK_Pin, GPIO_PIN_SET);
}

static void PanelWriteByte(uint8_t value, GPIO_PinState data_bit)
{
    HAL_GPIO_WritePin(LCD_CMD_DC_GPIO_Port, LCD_CMD_DC_Pin, GPIO_PIN_RESET);
    PanelWriteBit(data_bit);
    for (uint8_t mask = 0x80u; mask != 0; mask >>= 1)
    {
        PanelWriteBit((value & mask) != 0 ? GPIO_PIN_SET : GPIO_PIN_RESET);
    }
    HAL_GPIO_WritePin(LCD_CMD_DC_GPIO_Port, LCD_CMD_DC_Pin, GPIO_PIN_SET);
}

static void PanelSelectPage(uint8_t page)
{
    static const uint8_t key[] = {0xff, 0x98, 0x06, 0x04};
    PanelWriteByte(0xff, GPIO_PIN_RESET);
    for (size_t i = 0; i < sizeof(key); ++i)
    {
        PanelWriteByte(key[i], GPIO_PIN_SET);
    }
    PanelWriteByte(page, GPIO_PIN_SET);
}

static void PanelWriteRegisters(const PanelRegister *registers, size_t count)
{
    for (size_t i = 0; i < count; ++i)
    {
        PanelWriteByte(registers[i].address, GPIO_PIN_RESET);
        PanelWriteByte(registers[i].value, GPIO_PIN_SET);
    }
}

void Panel_Init(void)
{
    /* The old 180 MHz build used busy loops. Use explicit minimum waits. */
    HAL_Delay(700);
    PanelDriveRgbLow();
    HAL_GPIO_WritePin(LCD_CMD_DC_GPIO_Port, LCD_CMD_DC_Pin, GPIO_PIN_RESET);
    HAL_GPIO_WritePin(LCD_RST_GPIO_Port, LCD_RST_Pin, GPIO_PIN_SET);
    HAL_Delay(1);
    HAL_GPIO_WritePin(LCD_RST_GPIO_Port, LCD_RST_Pin, GPIO_PIN_RESET);
    HAL_Delay(300);
    HAL_GPIO_WritePin(LCD_RST_GPIO_Port, LCD_RST_Pin, GPIO_PIN_SET);
    HAL_Delay(300);

    PanelSelectPage(1);
    PanelWriteRegisters(panel_power, sizeof(panel_power) / sizeof(panel_power[0]));
    PanelSelectPage(1);
    PanelWriteRegisters(panel_gamma, sizeof(panel_gamma) / sizeof(panel_gamma[0]));
    PanelSelectPage(6);
    PanelWriteRegisters(panel_gate, sizeof(panel_gate) / sizeof(panel_gate[0]));
    PanelSelectPage(7);
    PanelWriteRegisters(panel_interface, sizeof(panel_interface) / sizeof(panel_interface[0]));
    PanelSelectPage(0);
    HAL_Delay(1);
    PanelWriteByte(0x11, GPIO_PIN_RESET);
    HAL_Delay(180);
    PanelWriteByte(0x29, GPIO_PIN_RESET);
    HAL_Delay(10);
    HAL_GPIO_WritePin(LCD_CTRL_PA2_GPIO_Port, LCD_CTRL_PA2_Pin, GPIO_PIN_SET);
}
