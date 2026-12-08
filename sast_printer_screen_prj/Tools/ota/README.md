# STM32F429IGT6 串口 OTA

首次用 DAPLink 和 OpenOCD 安装引导程序及重定位应用。更新时 ESP32 从指定的 HTTPS 发布地址下载，STM32 从 PB13/PB14 拉取。更新入口在 STM32 设置页。

## 首次构建和烧录

在 STM32 工程根目录使用 ARM GCC 和 Ninja 构建。发布时递增 STM32_OTA_VERSION。普通 GCC 工程默认 STM32_OTA=OFF。

~~~powershell
cmake -S . -B Build/stm32-ota -G Ninja -D CMAKE_BUILD_TYPE=Release -D STM32_OTA=ON -D STM32_OTA_VERSION=1
cmake --build Build/stm32-ota
openocd -f stm32429i_eval.cfg -c "program Build/stm32-ota/stm32_ota_bootloader.elf verify" -c "program Build/stm32-ota/sast_printer_screen_prj.elf verify reset exit"
~~~

将高于已安装版本的 stm32-terminal.ota 文件放到 ESP32 配置的 stm32Url。它含应用镜像、长度、版本和 CRC32。服务器需返回 HTTPS 200 和准确的 Content-Length。使用受控发布服务和可信证书，STM32 依赖机内物理 UART 链路，CRC 用于检错。

实验室构建可加 `-DCMAKE_C_FLAGS=-DSTM32_OTA_LAB_CONSOLE=1`。在调试串口 USART3 的 115200 8N1 会话中发送 `ota` 和换行，等同于在设置页点击检查并安装更新。启动日志会显示当前 STM32 固件版本和试运行确认结果。

## 布局和回退

| 区域 | 用途 |
| --- | --- |
| STM32 0x08000000–0x0800FFFF | 引导程序 |
| STM32 0x08010000–0x080AEFFF | 重定位应用，镜像最多 636 KiB |
| STM32 0x080E0000–0x080FFFFF | 原触摸校准区 |
| W25Q32 0x000000–0x2AFFFF | 字库区，字库包最多 0x2B0000 字节 |
| W25Q32 0x2B0000–0x34FFFF | 待安装镜像和提交记录 |
| W25Q32 0x350000–0x3EFFFF | 旧应用和回退记录 |

启用 OTA 要求 STM32 1 MiB Flash 处于单 Bank 模式。引导程序先校验待装镜像并保存旧应用，再擦写内部 Flash 扇区 4–9。写入完成且 CRC 验证通过后，最后写入应用向量。新应用在显示初始化完成前重启时，下一次引导会恢复旧应用。若卡在初始化过程中，手动复位可触发回退。上板后需验证首次烧录、正常更新、传输中断、掉电恢复，以及回退后触摸校准和字库。

串口沿用 v1 的事务编号和 CRC。指令 0x10 读取镜像信息，0x11 带版本、CRC32 和偏移读取最多 80 字节。整数使用小端编码，响应首字节沿用结果码。W25Q32 整片擦除会同时清除暂存和回退区。
