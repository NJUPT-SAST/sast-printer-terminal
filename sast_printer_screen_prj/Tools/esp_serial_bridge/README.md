# 用 STM32 透传首烧 ESP-12F

DAPLink 用 SWD 把一个临时透传程序加载到 STM32 SRAM。然后电脑通过 DAPLink 的虚拟串口向 ESP-12F 烧录。电脑端 USART3 和 ESP 端软件串口均使用 **38400 8N1**，原样传递二进制数据。透传期间屏幕停止运行。复位 STM32 后恢复终端，USART3 调试串口恢复到 115200。

## 接线

首次接 ESP 的 TX 前，先给 STM32 烧入迁移到软件串口的主固件。旧版主固件上电会把 PB14 配为输出低，ESP 的 TX 空闲时是高电平。

所有串口信号使用 3.3 V 电平，三个设备共地。DAPLink 除 SWD 接线外，还要接其 **虚拟串口**的 TX/RX。

| 一侧 | 另一侧 |
| --- | --- |
| DAPLink VCOM TX | STM32 PB11，USART3 RX |
| DAPLink VCOM RX | STM32 PB10，USART3 TX |
| STM32 PB13，软件串口 TX | ESP-12F GPIO3，UART0 RX |
| STM32 PB14，软件串口 RX | ESP-12F GPIO1，UART0 TX |

ESP-12F 用独立且稳定的 3.3 V 供电。首烧时令 EN、GPIO2 为高，GPIO15 为低，拉低 GPIO0 后复位 ESP-12F。随后读 Flash ID。启动和供电细节也可以参照 [ESP-12F 工程说明](../../../esp12f_bridge/README.md)。

## 从工作区根目录执行

```powershell
.\sast_printer_screen_prj\Tools\esp_serial_bridge\Bridge.ps1 -Action Build
.\sast_printer_screen_prj\Tools\esp_serial_bridge\Bridge.ps1 -Action Start
```

`Build` 只交叉编译。`Start` 通过 SWD 复位并暂停 STM32，写 SRAM、读回校验、启动透传，并检查程序是否就绪。默认 SWD 速率为 1 MHz。透传运行时用 HSI 驱动 PLL 到 84 MHz，给软件串口轮询留足处理时间。脚本成功退出后，保留透传程序在 STM32 上运行。

关闭占用 VCOM 的串口监视器。下例使用项目测试固件，把 `COMx` 换成实际的 DAPLink VCOM。

```powershell
$espPython = '.\esp12f_bridge\.venv\Scripts\python.exe'
$esptool = '.\esp12f_bridge\.platformio\packages\tool-esptoolpy\esptool.py'
$vcom = 'COMx'
$linkArgs = @('--chip', 'esp8266', '--port', $vcom, '--baud', '38400', '--before', 'no_reset', '--after', 'no_reset')
& $espPython $esptool @linkArgs flash_id
```

确认容量为 4 MiB，然后让 **ESP-12F** 在 GPIO0 为低时再复位一次，以便重新进入 ROM 下载模式。STM32 继续运行透传。

```powershell
& $espPython $esptool @linkArgs write_flash --flash_mode dio --flash_freq 40m --flash_size 4MB 0x0 .\esp12f_bridge\build\esp12f-bridge-test.bin
```

烧录结束后，可在串口空闲时读取透传计数。正常情况下两个方向都有转发字节，帧错误、硬件溢出、队列溢出和软件 TX 时序错误计数均为零。

```powershell
.\sast_printer_screen_prj\Tools\esp_serial_bridge\Bridge.ps1 -Action Status
.\sast_printer_screen_prj\Tools\esp_serial_bridge\Bridge.ps1 -Action Stop
```

`Stop` 复位 **STM32**，恢复终端固件。最后把 ESP-12F 的 GPIO0 恢复为高电平并复位 ESP-12F。测试固件关闭 Wi-Fi，适合先看 STM32 是否收到 `HELLO` 回包。实际联网时使用按本地配置构建的 `esp12f-local` 固件。
