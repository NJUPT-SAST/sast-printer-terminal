# STM32F429IGT6 打印机副屏

当前固件用于验证 LCD、SDRAM 和触摸输入。显示配置来自已在板上亮屏的 [FMC_SDRAM Keil 工程](../Drivers/Projects/STM324x9I_EVAL/Examples/FMC/FMC_SDRAM/MDK-ARM/Project.uvprojx)。旧工程内的 AXF 可用于回退。打印功能和 ESP32 通信留待后续接入。

## 生成与构建

1. 用 STM32CubeMX 6.18.1 打开 `sast_printer_screen_prj.ioc`，使用 STM32Cube FW_F4 V1.28.3，工具链选 STM32CubeIDE，保留 `Keep User Code`。
2. 点击 **Generate Code**，在 STM32CubeIDE 中导入该目录，选择 **Debug** 并执行 **Clean** 和 **Build**。本次离线交付的 ELF 位于 `Build/sast_printer_screen_prj.elf`，Flash 起始地址为 `0x08000000`。
3. 在 CubeMX 的 **Advanced Settings** 中保留 `MX_LTDC_Init` 的 **Do Not Generate Function Call**。由 `DisplayDiagnostics_Init` 在 SDRAM 测试、面板初始化和预填显存完成后调用它。

## 板级配置

| 项目 | 设置 |
| --- | --- |
| MCU 和时钟 | STM32F429IGT6，HSE 25 MHz，SYSCLK 180 MHz，LTDC 像素时钟 24 MHz |
| 面板命令 | `PB4` MOSI、`PB5` CLK、`PB6` D/C、`PB7` RST。以 GPIO 发送与旧固件一致的命令和数据，随后把 RGB 管脚交给 LTDC |
| 显示信号 | LTDC RGB888 物理走线，RGB565 显存。`PG7` 为 `LTDC_CLK`；`PA2` 和 `PI3` 延用旧固件的高电平控制状态 |
| 显存 | FMC SDRAM Bank 2，16 位，12 位行地址、8 位列地址，90 MHz，CAS 3，刷新计数 1368。显存从 `0xD0000000` 起，大小为 480×864 像素，行跨度为 960 字节 |

ILI9806E 和 LTDC 图层使用 480×864 原生扫描，界面和触摸使用 864×480 横屏坐标。原生坐标 `(0, 0)` 对应横屏左下角 `(0, 479)`。旧固件的垂直同步寄存器字段为 39，而累计后沿字段为 21。CubeMX 要求后沿非负，`ltdc.c` 的用户代码在 LTDC 启动时恢复旧的同步字段。SDRAM 的写恢复时序使用 3 个周期，符合当前 CubeMX 根据其余时序计算出的下限。旧工程还初始化过 LQFP176 未引出的 `PI13`，生成工程已去掉这一项。

## 亮屏诊断

- 出图后应看到固定色条、边框和每 500 ms 变色的矩形。固件坐标的最后一列是品红色，最后一行是黄色，右下角像素随最后一行显示为黄色。上板核对红绿蓝顺序、边界完整性、冷启动可靠性和连续刷新。
- 调试器可查看 `g_display_boot_state`。`0` 表示仍在生成的初始化代码中，`1` 表示正在检查 SDRAM，`2` 表示检查失败，`3` 表示正在初始化面板，`4` 表示正在启动 LTDC，`5` 表示已进入诊断循环。`g_display_ltdc_errors` 记录收到的 FIFO 欠载和传输错误标志。

## 调试串口

USART3 使用 **115200 8N1**，流控关闭。用 3.3 V USB 转 TTL 串口，将板上的 `PB10`（79 脚，TX）接转接器 RX，`PB11`（80 脚，RX）接转接器 TX，并连接 GND。

复位后先输出 `[BOOT] USART3 ready`，显示初始化完成后输出 `[BOOT] Display diagnostics ready`，随后每秒输出 `[USART3] TX test PB10 115200`。SDRAM 初始化或读写检查失败时会输出 `[SDRAM] Initialization or read/write check failed`。

## XPT2046 触摸

当前 IOC 按实测接线启用了 GPIO 模拟 SPI。STM32 脚号对应 IGT6 的 LQFP176 封装，XPT2046 脚号对应 TSSOP-16 封装。GPIO 输出均为推挽、无上下拉、Medium 速度。[STM32 引脚图](https://www.st.com/resource/en/datasheet/stm32f429ig.pdf#page=48) · [XPT2046 引脚表](https://files.waveshare.com/upload/9/98/XPT2046-EN.pdf#page=9)

| XPT2046 信号和脚号 | STM32 GPIO 和脚号 | CubeMX 标签 | 模式 |
| --- | --- | --- | --- |
| DCLK 16 | PI1 132 | `TOUCH_SCK` | 输出，初始低 |
| CS 15 | PH14 129 | `TOUCH_CS` | 输出，初始高 |
| DIN 14 | PD3 145 | `TOUCH_MOSI` | 输出，初始低 |
| DOUT 12 | PD5 147 | `TOUCH_MISO` | 输入，无上下拉 |
| PENIRQ 11 | PA8 119 | `TOUCH_IRQ` | 上拉输入，低有效 |
| BUSY 13 | 未测量 | | 未使用 |

固件以轮询方式读取 `TOUCH_IRQ`。依次点按并抬起黄色十字，顺序为左上、右上、左下、右下和中心。前三点计算坐标变换，后两点复核。复核未通过时回到左上重新采集。校准成功后，十字跟随触点，松手后消失。调试器可在 `g_touch_debug` 读取状态、原始坐标和屏幕像素坐标。重新上电后再次采集校准点。
