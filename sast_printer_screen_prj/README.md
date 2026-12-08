# STM32F429IGT6 打印机副屏

硬件固件启动 SAST 云打印终端的 LVGL 界面，经 ESP32 查询连接和打印机状态。Windows 预览使用本地演示数据。LCD、SDRAM 和触摸由板级驱动初始化。

## 生成与构建

1. 在 Keil µVision 打开 `MDK-ARM/sast_printer_screen_prj.uvprojx`，安装 STM32F4xx_DFP 3.1.1，使用 Arm Compiler 6.22。执行 **Rebuild**，AXF 和 HEX 位于 `MDK-ARM/sast_printer_screen_prj/`，Flash 起始地址为 `0x08000000`。
2. 工程集成 LVGL 9.5.0（上游提交 `85aa60d18b3d5e5588d7b247abf90198f07c8a63`），源码和许可证位于 `ThirdParty/lvgl`，配置在 `Core/Inc/lv_conf.h`。
3. GCC 构建可使用 CMake 3.20 或更新版本、Ninja 和 GNU Arm Embedded Toolchain。Release 默认使用 Cortex-M4 硬浮点和 `-O2`。
4. 修改板级配置时，使用 STM32CubeMX 6.18.1 和 STM32Cube FW_F4 V1.28.3 在临时目录生成，再合入所需的生成代码。保留当前 Keil 源码组、工程内的散装加载文件、启动文件的 12 KiB 栈及 `USER CODE` 接入。CubeMX 的 `MX_LTDC_Init` 保持 **Do Not Generate Function Call**，由 `DisplayDiagnostics_Init` 在 SDRAM 自检、面板初始化和清空显存后调用。

```powershell
cmake -S . -B Build/gcc-release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build Build/gcc-release --parallel
```

ELF、HEX 和 BIN 输出到 `Build/gcc-release/`。应用最多占用 896 KiB，Flash 末尾的 128 KiB 存放触摸校准记录。

需要 OTA 时使用独立构建目录，生成引导程序和重定位后的应用。[OTA 首烧与 Flash 布局](Tools/ota/README.md)

使用 DAPLink 和 OpenOCD 时加载 `stm32429i_eval.cfg`。SWD 默认使用 10 MHz，可在加载配置前通过 `-c "set SWD_SPEED_KHZ 1000"` 覆盖速率。

## 打印机界面预览

- 硬件首页可切换黑白和彩色打印机。预览模式可操作分页队列、任务详情和报障页面。固件从 W25Q32 读取完整的 Noto Sans SC 字库，超出字库的文件名字符显示为 `?`。
- 进入 **设置**，输入演示 PIN **2468**，在左侧菜单向下滑到 **演示场景**。可切换待翻面、双面任务接续、Wi-Fi 离线、服务器离线、打印机故障和截止时间过期。选择待翻面会自动进入续打页。
- 上报与续打的确认、等待和结果由本地模拟。详细报障的选填描述可用 LVGL 键盘输入英文、数字和符号。管理员设置只在当前演示会话内生效。
- 无有效触摸校准时，设备先进入校准页，校准完成后打开首页。需要单独验证边线、色块和触摸坐标时，可在编译器宏中定义 `PRINTER_SCREEN_DIAGNOSTIC=1`。

Windows 原生预览使用同一套 LVGL 页面和模拟数据，支持鼠标操作。让 MinGW-w64 GCC、CMake 和 Ninja 位于 PATH 后构建：

```powershell
cmake -S Tools/ui_preview -B Build/ui-preview -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=gcc
cmake --build Build/ui-preview --parallel
./Build/ui-preview/printer_ui_preview.exe
```

预览程序会从可执行文件旁的上一级目录中查找 `flash-fonts/w25q32-fonts.bin`。`--smoke` 模式可在当前目录生成 850×478 的 RGB565 帧，并测试完整字库与模拟触摸流程。`--fallback-smoke` 测试内置字库回退路径。字库许可保存在 `Core/Src/fonts/OFL.txt`。

## 板级配置

| 项目 | 设置 |
| --- | --- |
| MCU 和时钟 | STM32F429IGT6，HSE 25 MHz，SYSCLK 180 MHz，LTDC 像素时钟 24 MHz |
| 面板命令 | `PB4` MOSI、`PB5` CLK、`PB6` D/C、`PB7` RST。以 GPIO 发送与旧固件一致的命令和数据，随后把 RGB 管脚交给 LTDC |
| 显示信号 | LTDC RGB888 物理走线，RGB565 显存。`PG7` 为 `LTDC_CLK`；`PA2` 和 `PI3` 延用旧固件的高电平控制状态 |
| 显存 | FMC SDRAM Bank 2，16 位，12 位行地址、8 位列地址，90 MHz，CAS 3，刷新计数 1368。双帧缓冲位于 `0xD0000000` 和 `0xD0100000`，每块为 480×864 像素，行跨度为 960 字节 |

ILI9806E 和 LTDC 图层使用 480×864 原生扫描。触摸校准使用 864×480 横屏坐标，原生坐标 `(0, 0)` 对应横屏坐标 `(0, 479)`。实屏确认的默认界面为 850×478，从右侧内收 14 像素、从下侧内收 2 像素。旧固件的垂直同步寄存器字段为 39，而累计后沿字段为 21。CubeMX 要求后沿非负，`ltdc.c` 的用户代码在 LTDC 启动时恢复旧的同步字段。SDRAM 的写恢复时序使用 3 个周期，符合当前 CubeMX 根据其余时序计算出的下限。旧工程还初始化过 LQFP176 未引出的 `PI13`，生成工程已去掉这一项。

## 亮屏诊断

- LVGL 诊断页显示 RGB 色块、四角白色方块和计数按钮。顶边、左边和右边为单像素白线，底边为黄色。按钮在校准可用后启用。
- `g_display_boot_state` 的 `5` 表示 LVGL 诊断已启动，`2` 表示 SDRAM 自检失败，`6` 表示 LVGL 初始化失败。`g_display_ltdc_errors` 记录 FIFO 欠载和传输错误。
- `g_lvgl_refresh` 记录首次整屏和最近一次刷新。诊断在 CCM 使用 32 行 RGB565 绘图缓冲，另在 AHB SRAM 使用同尺寸的转置缓冲。首次刷新应更新 406300 像素。校准后单独点击计数按钮，更新区域应明显小于整个界面。

LTDC 在垂直消隐期切换帧缓冲，DMA2D 上传转置后的大块像素并同步脏区。[显示性能方案与实测](DISPLAY_PERFORMANCE.md)

## 调试串口

USART3 使用 **115200 8N1**，流控关闭。用 3.3 V USB 转 TTL 串口，将板上的 `PB10`（79 脚，TX）接转接器 RX，`PB11`（80 脚，RX）接转接器 TX，并连接 GND。

ESP32 串口桥使用 **PB13 TX → GPIO25、PB14 RX ← GPIO26，38400 8N1**，由 TIM2 和 EXTI14 驱动。设备可在首页切换常用打印机，也可在「设置 → 打印机绑定」输入 GoPrint 打印机 ID。[ESP32 首烧](../esp32_bridge/README.md) · [GoPrint API 审计与接入](GO_PRINT_BRIDGE.md)

复位后输出 `[BOOT] USART3 ready` 和 `[BOOT] LVGL ready`。`[LVGL]` 汇总绘制耗时、显存拷贝耗时、刷新像素数、LVGL 内存池峰值及 LTDC 错误。首帧完成换帧后输出，之后有新刷新时最多每 5 秒输出一次。`[PRESENT]` 记录提交与呈现帧数、DMA2D 上传和脏区同步、换帧等待及超时。SDRAM 检查失败会输出 `[SDRAM] Initialization or read/write check failed`。

## W25Q32JVSSIQ 外挂 Flash

SPI5 使用 Mode 0、8 位、MSB 优先，APB2 90 MHz 经 32 分频后为 2.8125 MHz。

| W25Q32JVSSIQ 引脚 | STM32 或板级连接 |
| --- | --- |
| 1 /CS | PF6，推挽 GPIO，空闲高电平 |
| 2 DO | PF8，SPI5_MISO，AF5 |
| 3 /WP | 上拉到 3.3 V |
| 4 GND | 与 STM32 共地 |
| 5 DI | PF9，SPI5_MOSI，AF5 |
| 6 CLK | PF7，SPI5_SCK，AF5 |
| 7 /HOLD | 上拉到 3.3 V |
| 8 VCC | 3.3 V，在芯片旁加 100 nF 去耦 |

裸芯片接线时，/CS 也可加外部上拉，让 MCU 复位阶段保持未选中。开机通过 USART3 输出 `[EXTFLASH]`，预期 JEDEC 为 `EF 40 16`，SFDP 为 `53464450`，`result=0` 表示识别和末尾 16 字节读取成功。探测结果不会阻塞后续屏幕初始化。

`w25q32.h` 提供阻塞式读取、单页编程和 4 KiB 扇区擦除。单页编程最多 256 字节，需要调用方按页切分，驱动在编程前检查是否需要先擦除，并在编程和擦除后读回校验。启动诊断不写入外挂 Flash。调用方在使用擦除接口前应分配独立的可擦扇区。

[Winbond W25Q32JVSSIQ](https://www.winbond.com/hq/product/code-storage-flash/qspi-nor/w25q-jv/?__locale=zh&partNo=W25Q32JVSSIQ) · [STM32F429 引脚复用表](https://www.st.com/resource/en/datasheet/dm00071990.pdf#page=81)

### 外挂字库

字库包从 W25Q32 的 `0x000000` 开始，占 2,808,394 字节。18 px 主字库包含 Noto Sans SC 的 30,890 个可映射字符。14、24、36 px 包含界面原生字形，其他字符按目标字号从 18 px 字形缩放。索引存放在 SDRAM，绘制时通过 128 槽缓存按需读取字形。启动时校验索引，读取失败时使用内置界面字库。

依赖 Python 的 Pillow、NumPy 和 fontTools。使用本机安装的 Noto Sans SC 可变字体生成字库包，按实际位置替换示例中的字体路径。

```powershell
python Tools/flash_fonts/make_pack.py C:/Windows/Fonts/NotoSansSC-VF.ttf Build/flash-fonts/w25q32-fonts.bin
./Tools/flash_fonts/Program-Fonts.ps1 -Package Build/flash-fonts/w25q32-fonts.bin
```

把 `openocd` 和 ARM GCC 加入 PATH，或用 `-OpenOcd` 传入 OpenOCD 路径。目标容量和芯片 ID 由 SRAM 烧录程序检查，每块写入后都会读回校验。空白芯片可直接写入。更换字库时，确认整片外挂 Flash 可清空后加 `-Erase`。该选项会擦除 W25Q32 的全部内容。擦写期间程序从 STM32 的 SRAM 运行，完成后复位回到终端界面。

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

固件以轮询方式读取 `TOUCH_IRQ`。首次启动时依次点按并抬起左上、右上、左下、右下和中心的黄色十字。前三点计算坐标变换，后两点复核。复核通过后保存五个采样点，之后上电自动加载并复核。触点标记跟随触点，松手后消失。调试器可在 `g_touch_debug` 读取状态、原始坐标和屏幕像素坐标。

校准记录保存在内部 Flash 的 `0x080E0000` 至 `0x080FFFFF`，最后写入有效标记并通过 CRC 校验。应用链接范围为前 896 KiB。Keil 使用按扇区擦除的烧录模式可保留校准记录，全片擦除会清除校准。
