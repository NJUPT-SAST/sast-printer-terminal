# SAST 云打印终端

SAST 云打印的触摸屏终端。STM32F429 运行 LVGL 界面，ESP32 通过 Wi‑Fi 和 HTTPS 连接 GoPrint，两颗芯片通过 3.3 V 串口通信。[GoPrint 后端](https://github.com/NJUPT-SAST/sast-printer) · [网页端](https://github.com/NJUPT-SAST/sast-printer-next-frontend)

## 当前功能

- 终端可切换两台打印机，显示 Wi‑Fi、服务器和打印机状态。真实状态查询需要在 GoPrint 启用设备 API，并为终端授权两台打印机。
- STM32 使用 RGB565 双帧缓冲、DMA2D 和垂直消隐换帧。电阻触摸校准保存于内部 Flash，完整中文字库可写入 W25Q32。
- ESP32 自身支持 HTTPS OTA，也能下载 STM32 更新包并通过串口转发。双向串口与 STM32 的整包升级已在实机验证。
- Windows 原生 LVGL 预览使用演示数据。真实队列、双面续打、取消打印和报障仍待扩展串口协议并接入终端。

## 目录

| 路径 | 内容 |
| --- | --- |
| [sast_printer_screen_prj](sast_printer_screen_prj/) | STM32CubeMX 工程、GCC 和 Keil 固件、板级驱动、LVGL 界面 |
| [esp32_bridge](esp32_bridge/) | ESP-IDF 网络桥、GoPrint 接入和 OTA |
| [esp12f_bridge](esp12f_bridge/) | 旧 ESP‑12F/PlatformIO 工程，含 ESP32 共用的串口协议 |
| [sast_printer_screen_prj/Tools](sast_printer_screen_prj/Tools/) | Windows UI 预览、外挂字库、串口透传和 STM32 OTA 工具 |
| [datasheet](datasheet/) | STM32F429 和 XPT2046 参考手册 |

## 从源码构建

### STM32

安装 ARM GNU 工具链、CMake 3.20 或以上和 Ninja。从仓库根目录执行普通固件构建。

```powershell
cmake -S sast_printer_screen_prj -B sast_printer_screen_prj/Build/gcc-release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build sast_printer_screen_prj/Build/gcc-release --parallel
```

普通固件从 `0x08000000` 启动。要保留并使用 OTA 引导程序，按 OTA 文档构建和烧录引导程序与从 `0x08010000` 启动的应用。[STM32 板级配置](sast_printer_screen_prj/README.md) · [OTA 首烧和 Flash 布局](sast_printer_screen_prj/Tools/ota/README.md)

### ESP32

使用 ESP-IDF 5.5.5，目标为经典 ESP32、4 MiB Flash。在 ESP-IDF 环境中执行。

```powershell
Set-Location esp32_bridge
Copy-Item main/local_config.example.h main/local_config.h
# 编辑 local_config.h，填入 Wi-Fi、GoPrint 地址和设备密钥。
idf.py -B build -D SDKCONFIG=build/sdkconfig -D IDF_TARGET=esp32 build
```

串口号按本机实际情况填写。Wi‑Fi 凭据、设备密钥、私有 CA 和含凭据的固件保存在本地。[ESP32 设置、首烧与 OTA](esp32_bridge/README.md)

## 接线与调试

| STM32 | ESP32 | 信号方向 |
| --- | --- | --- |
| PB13 | GPIO25 | STM32 TX → ESP32 RX |
| PB14 | GPIO26 | STM32 RX ← ESP32 TX |
| GND | GND | 共地 |

桥接串口为 38400 8N1，电平为 3.3 V。STM32 独立调试串口为 USART3（PB10 TX、PB11 RX，115200 8N1）。[串口帧格式及待接入接口](sast_printer_screen_prj/GO_PRINT_BRIDGE.md) · [Windows 预览及外挂字库](sast_printer_screen_prj/README.md#打印机界面预览)

## 第三方源码

STM32 HAL、CMSIS、LVGL 和 Noto Sans SC 随附各自许可证。重新生成 STM32 工程前，参照板级说明保留手写模块和 CubeMX 的用户代码区。[HAL](sast_printer_screen_prj/Drivers/STM32F4xx_HAL_Driver/LICENSE.txt) · [CMSIS](sast_printer_screen_prj/Drivers/CMSIS/LICENSE.txt) · [LVGL](sast_printer_screen_prj/ThirdParty/lvgl/LICENCE.txt) · [Noto Sans SC](sast_printer_screen_prj/Core/Src/fonts/OFL.txt)
