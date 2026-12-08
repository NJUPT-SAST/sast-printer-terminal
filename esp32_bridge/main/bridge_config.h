#pragma once

#if __has_include("local_config.h")
#include "local_config.h"
#else
#include "local_config.example.h"
#endif

#include "esp_http_client.h"

bool bridgeWifiConnected();
bool bridgeTimeReady();
bool bridgeUartBusy();
void setBridgeTrust(esp_http_client_config_t &config, const char *overrideCa = nullptr);
void startBridgeOTA();
