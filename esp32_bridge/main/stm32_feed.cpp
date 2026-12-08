#include "stm32_feed.h"
#include "bridge_config.h"
#include "stm32_ota_format.h"

#include <algorithm>
#include <cstring>
#include <memory>

#include "esp_log.h"
#include "esp_partition.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#if __has_include("local_stm32_ota_config.h")
#include "local_stm32_ota_config.h"
#else
namespace stm32_ota_config {
inline constexpr const char *url = settings::stm32Url;
inline constexpr char caPem[] = "";
}
#endif

namespace {
using bridge::Result;

constexpr char tag[] = "stm32_feed";
constexpr TickType_t retryInterval = pdMS_TO_TICKS(15 * 60 * 1000);
static_assert(sizeof(Stm32OtaImage) == 20);
static_assert(1 + STM32_OTA_BLOCK_BYTES <= bridge::maxPayload);

const esp_partition_t *partition;
SemaphoreHandle_t imageLock;
Stm32OtaImage cachedImage{};

bool readExact(esp_http_client_handle_t client, void *buffer, size_t size, int64_t deadline)
{
    auto *output = static_cast<char *>(buffer);
    while (size && bridgeWifiConnected() && esp_timer_get_time() < deadline) {
        const int count = esp_http_client_read(client, output, size);
        if (count <= 0) {
            return false;
        }
        output += count;
        size -= count;
    }
    return size == 0;
}

bool stageImage()
{
    esp_http_client_config_t config{};
    config.url = stm32_ota_config::url;
    config.timeout_ms = 4000;
    config.disable_auto_redirect = true;
    setBridgeTrust(config, stm32_ota_config::caPem);
    const std::unique_ptr<esp_http_client, decltype(&esp_http_client_cleanup)>
        client(esp_http_client_init(&config), esp_http_client_cleanup);
    if (!client || esp_http_client_open(client.get(), 0) != ESP_OK) {
        return false;
    }
    const int64_t length = esp_http_client_fetch_headers(client.get());
    if (esp_http_client_get_status_code(client.get()) != 200 || length < 0) {
        return false;
    }
    const auto deadline = esp_timer_get_time() + 60000000;
    Stm32OtaImage manifest{};
    if (!readExact(client.get(), &manifest, sizeof(manifest), deadline) ||
        !Stm32Ota_ValidImage(&manifest) || length != static_cast<int64_t>(sizeof(manifest) + manifest.size)) {
        return false;
    }

    xSemaphoreTake(imageLock, portMAX_DELAY);
    const bool cached = cachedImage.version != 0 && manifest.version <= cachedImage.version;
    if (!cached) {
        cachedImage = {};
    }
    xSemaphoreGive(imageLock);
    if (cached) {
        return true;
    }

    uint8_t buffer[1024];
    const size_t eraseSize = (manifest.size + 4095u) & ~4095u;
    if (eraseSize > partition->size || esp_partition_erase_range(partition, 0, eraseSize) != ESP_OK) {
        return false;
    }
    uint32_t crc = UINT32_MAX;
    for (size_t offset = 0; offset < manifest.size;) {
        const size_t count = std::min<size_t>(sizeof(buffer), manifest.size - offset);
        if (!readExact(client.get(), buffer, count, deadline) ||
            esp_partition_write(partition, offset, buffer, count) != ESP_OK) {
            return false;
        }
        if (offset == 0) {
            uint32_t vectors[2]{};
            memcpy(vectors, buffer, sizeof(vectors));
            if (!Stm32Ota_ValidVectors(vectors[0], vectors[1], manifest.size)) {
                return false;
            }
        }
        crc = Stm32Ota_Crc(crc, buffer, count);
        offset += count;
    }
    if (!esp_http_client_is_complete_data_received(client.get()) || ~crc != manifest.crc) {
        return false;
    }
    xSemaphoreTake(imageLock, portMAX_DELAY);
    cachedImage = manifest;
    xSemaphoreGive(imageLock);
    ESP_LOGI(tag, "Verified STM32 release %lu, %lu bytes", static_cast<unsigned long>(manifest.version),
             static_cast<unsigned long>(manifest.size));
    return true;
}

void feedTask(void *)
{
    while (true) {
        if (!bridgeWifiConnected() || !bridgeTimeReady()) {
            vTaskDelay(pdMS_TO_TICKS(5000));
            continue;
        }
        const auto delay = stageImage() ? retryInterval : pdMS_TO_TICKS(30000);
        vTaskDelay(delay);
    }
}
} // namespace

void startStm32Feed()
{
    if (strncmp(stm32_ota_config::url, "https://", 8) != 0) {
        return;
    }
    partition = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "stm32");
    if (!partition) {
        ESP_LOGE(tag, "Missing STM32 download partition");
        return;
    }
    imageLock = xSemaphoreCreateMutex();
    if (!imageLock || xTaskCreate(feedTask, "stm32_feed", 7168, nullptr, 3, nullptr) != pdPASS) {
        ESP_LOGE(tag, "Cannot start STM32 download task");
    }
}

bool handleStm32Feed(const bridge::Frame &request, bridge::Frame &reply)
{
    if (request.opcode != STM32_OTA_INFO && request.opcode != STM32_OTA_READ) {
        return false;
    }
    reply = bridge::resultReply(request, Result::unsupported);
    if (!imageLock) {
        return true;
    }
    xSemaphoreTake(imageLock, portMAX_DELAY);
    if (!cachedImage.version) {
        reply.data[0] = static_cast<uint8_t>(Result::unreachable);
    } else if (request.opcode == STM32_OTA_INFO && request.length == 0) {
        reply.data[0] = static_cast<uint8_t>(Result::ok);
        memcpy(reply.data + 1, &cachedImage, sizeof(cachedImage));
        reply.length += sizeof(cachedImage);
    } else if (request.opcode == STM32_OTA_READ && request.length == 12) {
        uint32_t args[3]{};
        memcpy(args, request.data, sizeof(args));
        if (args[0] == cachedImage.version && args[1] == cachedImage.crc && args[2] < cachedImage.size) {
            const auto count = std::min<uint32_t>(STM32_OTA_BLOCK_BYTES, cachedImage.size - args[2]);
            if (esp_partition_read(partition, args[2], reply.data + 1, count) == ESP_OK) {
                reply.data[0] = static_cast<uint8_t>(Result::ok);
                reply.length += count;
            }
        }
    } else {
        reply.data[0] = static_cast<uint8_t>(Result::badResponse);
    }
    xSemaphoreGive(imageLock);
    return true;
}
