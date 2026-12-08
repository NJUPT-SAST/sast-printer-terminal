# ESP32 打印终端网络桥

使用 ESP-IDF 5.5.5，目标为经典 ESP32 和 4 MiB Flash。与旧 ESP-12F 工程共用 v1 帧格式，支持 HELLO、HEALTH 和两台打印机的 PRINTER_GET。队列、续打、取消和报障需要另行扩展串口指令。构建时从相邻的 `esp12f_bridge` 和 `sast_printer_screen_prj` 读取共用源码或头文件。

## 配置和首烧

打开已初始化的 ESP-IDF 终端，将 `main/local_config.example.h` 复制为 `main/local_config.h`，填写 Wi-Fi、GoPrint HTTPS 地址和设备密钥。`caPem` 留空使用公共 CA，私有 HTTPS 服务可填写本地 CA。凭据与带凭据的二进制仅保存在本机。

~~~powershell
idf.py -B build -D SDKCONFIG=build/sdkconfig -D IDF_TARGET=esp32 build
idf.py -B build -D SDKCONFIG=build/sdkconfig -p COMx flash
~~~

将 `COMx` 替换为 ESP32 的实际 USB 串口号。若新板无法自动进入下载模式，按板上的 BOOT 和 EN 操作。

信号为 3.3 V，共地，38400 baud，8N1，无流控。经典 ESP32 默认用 UART1 连接 STM32，保留 UART0 供 USB 下载和日志。

| STM32 | ESP32 | 方向 |
| --- | --- | --- |
| PB13 | GPIO25 | STM32 TX → ESP32 RX |
| PB14 | GPIO26 | ESP32 TX → STM32 RX |
| GND | GND | 共地 |

USB 测试构建使用 -B build-usb-fixture -D SDKCONFIG=build-usb-fixture/sdkconfig -D BRIDGE_USB_FIXTURE=ON。它通过 UART0 跑协议并关闭应用日志。烧录后可用 python tests/serial_smoke.py COM28 发帧。部署好 GoPrint 设备 API 和密钥后，加 --expect-printers 校验两台打印机实际响应。装机使用 UART1 构建。

冷启动取得 Wi-Fi 地址后开始校时，成功后才能校验 GoPrint 的 HTTPS 证书。USB 测试版放在 ota_0 且装机版已写入 factory 时，可以用 python tests/serial_smoke.py COM28 --boot-factory 切回装机版。

## ESP32 自身 OTA

首次 USB 烧录安装 factory、ota_0、ota_1 和 otadata。配置 otaUrl 后，固件每隔 15 分钟从指定 HTTPS 地址检查 ESP32 应用镜像。发布构建用 -D PROJECT_VER=2 等正整数版本递增。镜像须有同一项目名称、更高版本，并通过 ESP-IDF 校验。新固件完成 Wi-Fi、UART 和任务的本地初始化后确认运行分区，确认前启动失败会回退。OTA 使用编译出的应用二进制 sast_esp32_bridge.bin。[ESP-IDF OTA](https://docs.espressif.com/projects/esp-idf/en/v5.5/esp32/api-reference/system/ota.html)

使用私有 CA 调试 OTA 时，可通过 `-D BRIDGE_OTA_CONFIG_DIR=目录` 指定本地配置目录。ESP32 自身更新使用 `local_ota_config.h` 的 `ota_config` 命名空间，STM32 镜像下载使用 `local_stm32_ota_config.h` 的 `stm32_ota_config` 命名空间。两份配置各自提供 `url` 和 `caPem` 字符串，分别保存发布地址和根证书 PEM。GoPrint 仍使用主配置的 TLS 信任设置。

在 ESP32-D0WD-V3 实机上验证了从 factory 的版本 1 升级到 ota_0 的版本 2、跳过相同版本，以及 ota_1 中的版本 3 在确认前重启后自动回退到版本 2。回退后设备重新连接 Wi-Fi。

## STM32 OTA

stm32Url 指向 STM32 构建生成的 stm32-terminal.ota。ESP32 经 HTTPS 下载并校验到独立 Flash 分区。用户在 STM32 设置页点击“检查并安装更新”，再通过软件串口将镜像分块暂存到 W25Q32。详见 [STM32 首烧、布局与回退](../sast_printer_screen_prj/Tools/ota/README.md)。
