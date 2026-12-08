#include "bridge_config.h"

#include <cerrno>
#include <cstdlib>
#include <cstring>

#include "esp_app_desc.h"
#include "esp_https_ota.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#if __has_include("local_ota_config.h")
#include "local_ota_config.h"
#else
namespace ota_config {
inline constexpr const char *url = settings::otaUrl;
inline constexpr char caPem[] = "";
}
#endif

namespace {
constexpr char tag[] = "bridge_ota";
constexpr TickType_t retryInterval = pdMS_TO_TICKS(15 * 60 * 1000);

unsigned long releaseNumber(const char *text)
{
    if (!text[0] || strspn(text, "0123456789") != strlen(text)) {
        return 0;
    }
    char *end = nullptr;
    errno = 0;
    const auto value = strtoul(text, &end, 10);
    return errno == 0 && *end == '\0' ? value : 0;
}

bool stageApplication()
{
    esp_http_client_config_t server{};
    server.url = ota_config::url;
    server.timeout_ms = 5000;
    server.disable_auto_redirect = true;
    setBridgeTrust(server, ota_config::caPem);

    esp_https_ota_config_t config{};
    config.http_config = &server;
    esp_https_ota_handle_t update = nullptr;
    esp_err_t err = esp_https_ota_begin(&config, &update);
    if (err != ESP_OK) {
        ESP_LOGW(tag, "OTA connection: %s", esp_err_to_name(err));
        return false;
    }

    esp_app_desc_t next{};
    err = esp_https_ota_get_img_desc(update, &next);
    const esp_app_desc_t *running = esp_app_get_description();
    const auto current = releaseNumber(running->version);
    if (err != ESP_OK || current == 0 ||
        strncmp(next.project_name, running->project_name, sizeof(next.project_name)) != 0 ||
        !memchr(next.version, '\0', sizeof(next.version)) || releaseNumber(next.version) <= current) {
        esp_https_ota_abort(update);
        ESP_LOGI(tag, "No newer matching ESP32 image");
        return false;
    }
    ESP_LOGI(tag, "Downloading ESP32 release %s (running %s)", next.version, running->version);

    do {
        err = esp_https_ota_perform(update);
    } while (err == ESP_ERR_HTTPS_OTA_IN_PROGRESS && bridgeWifiConnected());
    if (err != ESP_OK || !esp_https_ota_is_complete_data_received(update)) {
        esp_https_ota_abort(update);
        ESP_LOGW(tag, "Incomplete OTA: %s", esp_err_to_name(err));
        return false;
    }
    err = esp_https_ota_finish(update);
    ESP_LOGI(tag, "ESP32 OTA finalization: %s", esp_err_to_name(err));
    return err == ESP_OK;
}

void otaTask(void *)
{
    while (true) {
        if (!bridgeWifiConnected() || !bridgeTimeReady()) {
            vTaskDelay(pdMS_TO_TICKS(10000));
            continue;
        }
        if (stageApplication()) {
            for (unsigned attempt = 0; attempt < 80 && bridgeUartBusy(); ++attempt) {
                vTaskDelay(pdMS_TO_TICKS(100));
            }
            esp_restart();
        }
        vTaskDelay(retryInterval);
    }
}
} // namespace

void startBridgeOTA()
{
    if (strncmp(ota_config::url, "https://", 8) == 0 &&
        xTaskCreate(otaTask, "bridge_ota", 8192, nullptr, 3, nullptr) != pdPASS) {
        ESP_LOGE(tag, "Cannot start OTA task");
    }
}
