# ESP-12F 串口网络桥

ESP-12F 连接 Wi-Fi，通过 HTTPS 访问 GoPrint。STM32 用原来的 v1 串口协议查看网络、服务器和当前打印机的状态。当前实现面向 `sast-printer` 和 `sast-color-printer`，两台的中文显示名由 STM32 提供。

## Windows 构建

在本目录打开 PowerShell。需要 Windows 的 Python 3.12 和 `py` 启动器。

```powershell
.\setup.ps1
.\pio.ps1 run -e esp12f-test
.\pio.ps1 pkg list -e esp12f-test
```

`setup.ps1` 把 PlatformIO Core 6.2.0 装到项目自己的 `.venv`。`pio.ps1` 使用项目自己的 `.platformio` 包目录。建议在 VS Code 的 PowerShell 终端通过这个脚本运行构建和烧录。

项目固定 [ESP8266 平台 4.2.1](https://github.com/platformio/platform-espressif8266/releases/tag/v4.2.1)、Arduino ESP8266 Core 3.1.2 和 ArduinoJson 7.4.3。平台选择 Xtensa GCC 10.3.0 和 esptool 3.0。ESP-12F 使用 PlatformIO 的 `esp12e` 兼容配置，默认 4 MiB Flash 和 DIO 模式。

默认固件位于 `.pio/build/esp12f-test/firmware.bin`。它使用测试配置，Wi-Fi 关闭，适合先验证串口 HELLO 回包。这是可分享的构建环境。

首次干净构建的测试固件为 398,608 字节。PlatformIO 统计应用 Flash 占用 394,463 字节（37.8%），静态 RAM 占用 29,596 字节（36.1%）。TLS 握手中的空闲堆要在实机上测量。

## 联网配置与首烧

```powershell
Copy-Item .\include\local_config.example.h .\include\local_config.h
```

在本地配置里填入 Wi-Fi 名称和密码、GoPrint 的 HTTPS 主机名与端口、设备密钥、用于验证服务端证书的 PEM 信任锚，以及可达的 NTP 服务器。主机名应匹配证书，且只写主机名，例如 `goprint.example.org`。ESP-12F 联网后校时，取得有效时间才发送 HTTPS 请求。该配置文件及其编译产物应留在本机。

第一次用 **3.3 V USB 转 TTL** 单独连接 ESP-12F。用稳定的 3.3 V 给模块供电并共地。原始模块的 EN 与 GPIO2 保持高电平，GPIO15 保持低电平。复位时让 GPIO0 处于低电平进入烧录模式。USB 转串口 TX 接 ESP 的 GPIO3，RX 接 GPIO1。

```powershell
.\pio.ps1 device list
& .\.venv\Scripts\python.exe .\.platformio\packages\tool-esptoolpy\esptool.py --chip esp8266 --port COMx flash_id
.\pio.ps1 run -e esp12f-local -t upload --upload-port COMx
```

把 `COMx` 换成实际接 ESP-12F 的端口。先用 `flash_id` 确认实物容量为 4 MiB。烧录后把 GPIO0 恢复为高电平并复位。带自动复位电路的底板可由上传工具控制启动状态。

接 STM32 时，断开 USB 转串口的 TX，避免两个器件同时驱动 ESP 的 RX。

| STM32 软件串口 | ESP-12F |
| --- | --- |
| PB13 TX | GPIO3 RX |
| PB14 RX | GPIO1 TX |
| GND | GND |

运行串口为 **38400 8N1**，双方使用 3.3 V 电平。STM32 的 PB10/PB11 仍可用于查看 STM32 调试输出。若需要观测 ESP 的请求结果和空闲堆，在 `esp12f-local` 的 `build_flags` 加 `-DBRIDGE_DIAGNOSTICS`，从 ESP UART1 的 TX（GPIO2）以 115200 读取，只接转接器 RX。

## 联调

| v1 操作 | ESP-12F 行为 |
| --- | --- |
| `HELLO` | 本地回复是否已连接 Wi-Fi |
| `HEALTH` | `GET /health` 返回 200 且正文为健康状态时回复成功 |
| `PRINTER_GET` | 携带设备密钥请求 `/api/device/v1/printers/{id}/snapshot`，回传设备状态、接单能力和空显示名 |

HTTP 路径使用 TLS 1.2，检查信任链、主机名和证书有效期。ESP-12F 用 HTTP/1.0 读取响应，从流中筛出状态字段。CUPS 不可用时返回 v1 错误 4，401/403 返回 3，设备接口 404 返回 6，5xx 返回 7，结构错误返回 5。传输故障返回 2。网络请求从收到帧起使用 7.3 秒预算，超时终止连接并回传原事务编号。STM32 的 v1 等待窗口为 8 秒。

电脑端测试需要 Windows MinGW GCC/G++ 与 OpenSSL。电脑模拟串口使用现有 STM32 C 实现。HTTPS 测试启动一个本地模拟服务，用临时证书验证两个快照、设备密钥和证书错误，并把回包喂给固件共用的解析器。

```powershell
.\test-host.ps1 -CompilerBin 'D:/Program Files/JetBrains/CLion 2026.3.0.2/bin/mingw/bin' -OpenSsl 'E:/anaconda3/Library/bin/openssl.exe'
```

要让 ESP-12F 实机访问模拟服务，可用 `tests/mock_goprint.py`，指定电脑的局域网监听地址和一张匹配所用主机名的 TLS 证书及私钥。模拟设备密钥是 `bridge-fixture-key`。把对应主机名、信任锚和测试 Wi-Fi 填入本地配置，构建 `esp12f-local`。正式服务需要部署 [GoPrint PR #11](https://github.com/NJUPT-SAST/sast-printer/pull/11) 并启用设备 API 后才能回传真实打印机状态。

上板时依次验证两个打印机、断开并恢复 Wi-Fi、错误密钥、错误证书、服务无响应。随后连续轮询 30 分钟，记录超时和 ESP 的空闲堆。带诊断标记时，每个网络事务会在 GPIO2 打印序号、结果和空闲堆字节数。
