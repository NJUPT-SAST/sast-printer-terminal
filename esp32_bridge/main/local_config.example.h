#pragma once

namespace settings {
inline constexpr char wifiSsid[] = "";
inline constexpr char wifiPassword[] = "";
inline constexpr char goPrintUrl[] = "https://cloud-print.sast.fun:4433";
inline constexpr char deviceKey[] = "";
inline constexpr char ntpServer[] = "pool.ntp.org";
inline constexpr char caPem[] = "";  // Empty uses the ESP-IDF trust bundle.
inline constexpr char stm32Url[] = ""; // Optional HTTPS URL of the packaged STM32 image.
inline constexpr char otaUrl[] = ""; // Optional HTTPS URL of the ESP32 application .bin.
}

#ifndef BRIDGE_UART_PORT
#define BRIDGE_UART_PORT 1
#define BRIDGE_UART_TX 26
#define BRIDGE_UART_RX 25
#endif
