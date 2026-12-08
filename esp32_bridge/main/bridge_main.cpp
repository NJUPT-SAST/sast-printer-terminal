#include "bridge_config.h"
#include "goprint_http.h"
#include "protocol.h"
#include "stm32_feed.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <ctime>

#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "nvs_flash.h"

namespace {
using bridge::Frame;
using bridge::QueryResult;
using bridge::Result;

constexpr auto port = static_cast<uart_port_t>(BRIDGE_UART_PORT);
constexpr char tag[] = "printer_bridge";
constexpr time_t earliestValidTime = 1735689600;
constexpr int64_t replyBudgetUs = 7300000;

struct QueryRequest { uint32_t token; const char *printerId; };
struct QueryReply { uint32_t token; QueryResult result; };
QueueHandle_t queries;
QueueHandle_t replies;
std::atomic<bool> wifiConnected{false};
std::atomic<bool> queryPending{false};
std::atomic<bool> uartBusy{false};

void networkEvent(void *, esp_event_base_t base, int32_t event, void *data)
{
    if (base == IP_EVENT && event == IP_EVENT_STA_GOT_IP) {
        wifiConnected.store(true);
        const auto *ip = static_cast<ip_event_got_ip_t *>(data);
        ESP_LOGI(tag, "Wi-Fi connected, IPv4 " IPSTR, IP2STR(&ip->ip_info.ip));
        const auto err = esp_netif_sntp_start();
        if (err != ESP_OK) {
            ESP_LOGW(tag, "Cannot start network time sync: %s", esp_err_to_name(err));
        }
    } else {
        wifiConnected.store(false);
    }
}

void wifiTask(void *)
{
    while (true) {
        if (!wifiConnected.load()) {
            esp_wifi_connect();
        }
        vTaskDelay(pdMS_TO_TICKS(15000));
    }
}

void setupWifi()
{
    if (!settings::wifiSsid[0]) {
        return;
    }
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    if (!esp_netif_create_default_wifi_sta()) {
        abort();
    }
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, networkEvent, nullptr));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, networkEvent, nullptr));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_LOST_IP, networkEvent, nullptr));
    wifi_config_t station{};
    static_assert(sizeof(settings::wifiSsid) <= sizeof(station.sta.ssid) + 1);
    static_assert(sizeof(settings::wifiPassword) <= sizeof(station.sta.password) + 1);
    memcpy(station.sta.ssid, settings::wifiSsid, strlen(settings::wifiSsid));
    memcpy(station.sta.password, settings::wifiPassword, strlen(settings::wifiPassword));
    station.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &station));
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));

    esp_sntp_config_t timeConfig = ESP_NETIF_SNTP_DEFAULT_CONFIG_MULTIPLE(
        2, ESP_SNTP_SERVER_LIST(settings::ntpServer, "ntp.aliyun.com"));
    timeConfig.start = false;
    timeConfig.sync_cb = [](timeval *) { ESP_LOGI(tag, "Network time synchronized"); };
    ESP_ERROR_CHECK(esp_netif_sntp_init(&timeConfig));
    ESP_ERROR_CHECK(esp_wifi_start());
    if (xTaskCreate(wifiTask, "bridge_wifi", 3072, nullptr, 4, nullptr) != pdPASS) {
        abort();
    }
}

void runQueries(void *)
{
    QueryRequest request{};
    while (true) {
        if (xQueueReceive(queries, &request, portMAX_DELAY) == pdTRUE) {
            QueryReply reply{request.token, queryGoPrint(request.printerId)};
            queryPending.store(false);
            xQueueOverwrite(replies, &reply);
        }
    }
}

QueryResult waitForQuery(void *, const char *printerId)
{
    static uint32_t token = 0;  // The UART task is the only caller.
    if (queryPending.exchange(true)) {
        return {Result::unreachable};
    }
    xQueueReset(replies);
    const QueryRequest request{++token, printerId};  // The protocol passes a static printer ID.
    if (xQueueSend(queries, &request, 0) != pdTRUE) {
        queryPending.store(false);
        return {Result::unreachable};
    }
    const int64_t deadline = esp_timer_get_time() + replyBudgetUs;
    QueryReply reply{};
    int64_t remaining;
    while ((remaining = deadline - esp_timer_get_time()) > 0 &&
           xQueueReceive(replies, &reply, pdMS_TO_TICKS(remaining / 1000)) == pdTRUE) {
        if (reply.token == request.token) {
            return reply.result;
        }
    }
    return {bridgeWifiConnected() ? Result::unreachable : Result::noWifi};
}

void sendReply(const Frame &reply)
{
    // A leading delimiter resynchronizes the receiver after boot output or line noise.
    struct {
        uint8_t delimiter;
        uint8_t frame[bridge::maxWireFrame];
    } wire{};
    const size_t length = bridge::encodeFrame(reply, wire.frame);
    uart_write_bytes(port, &wire, length + 1);
    uart_wait_tx_done(port, pdMS_TO_TICKS(100));
}

#if defined(BRIDGE_USB_FIXTURE)
bool handleUsbFixture(const Frame &request)
{
    if (request.opcode == 0x7D && request.length == 0) {
        Frame reply = bridge::resultReply(request, Result::ok);
        reply.data[reply.length++] = bridgeTimeReady() ? 1 : 0;
        sendReply(reply);
        return true;
    }
    if (request.opcode != 0x7E || request.length != 4 || memcmp(request.data, "BOOT", 4) != 0) {
        return false;
    }
    const auto *running = esp_ota_get_running_partition();
    const auto *factory = esp_partition_find_first(ESP_PARTITION_TYPE_APP,
                                                   ESP_PARTITION_SUBTYPE_APP_FACTORY, nullptr);
    const bool switched = running && running->subtype == ESP_PARTITION_SUBTYPE_APP_OTA_0 &&
                          factory && esp_ota_set_boot_partition(factory) == ESP_OK;
    sendReply(bridge::resultReply(request, switched ? Result::ok : Result::unsupported));
    if (switched) {
        esp_restart();
    }
    return true;
}
#endif

void installUART(uart_port_t uart, int txPin, int rxPin)
{
    uart_config_t config{};
    config.baud_rate = 38400;
    config.data_bits = UART_DATA_8_BITS;
    config.parity = UART_PARITY_DISABLE;
    config.stop_bits = UART_STOP_BITS_1;
    config.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    config.source_clk = UART_SCLK_DEFAULT;
    ESP_ERROR_CHECK(uart_param_config(uart, &config));
    ESP_ERROR_CHECK(uart_set_pin(uart, txPin, rxPin, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
    ESP_ERROR_CHECK(uart_driver_install(uart, 512, 0, 0, nullptr, 0));
}

#if defined(BRIDGE_UART_RX_PROBE)
static_assert(port == UART_NUM_1);
constexpr uart_port_t probePorts[] = {port, UART_NUM_2};
constexpr int probePins[] = {BRIDGE_UART_RX, BRIDGE_UART_TX};

[[noreturn]] void probeUARTDirection()
{
    struct Input {
        bridge::FrameDecoder decoder;
        unsigned bytes = 0;
        unsigned hellos = 0;
        uint16_t lastSequence = 0;
        bool reported = false;
    } inputs[2];

    while (true) {
        const auto deadline = esp_timer_get_time() + 5000000;
        do {
            for (unsigned i = 0; i < 2; ++i) {
                auto &input = inputs[i];
                uint8_t data[64];
                const int count = uart_read_bytes(probePorts[i], data, sizeof(data), 1);
                for (int pos = 0; pos < count; ++pos) {
                    ++input.bytes;
                    Frame frame;
                    if (input.decoder.push(data[pos], frame) &&
                        frame.opcode == static_cast<uint8_t>(bridge::Opcode::hello) &&
                        frame.length == 0 && frame.seq != input.lastSequence) {
                        input.lastSequence = frame.seq;
                        ++input.hellos;
                    }
                }
            }
        } while (esp_timer_get_time() < deadline);

        for (unsigned i = 0; i < 2; ++i) {
            ESP_LOGI(tag, "Listening GPIO%d: level=%d bytes=%u valid HELLO=%u", probePins[i],
                     gpio_get_level(static_cast<gpio_num_t>(probePins[i])), inputs[i].bytes, inputs[i].hellos);
            if (inputs[i].hellos >= 2 && !inputs[i].reported) {
                inputs[i].reported = true;
                ESP_LOGI(tag, "STM32 HELLO confirmed on GPIO%d; both GPIOs remain inputs", probePins[i]);
            }
        }
    }
}
#endif

void uartTask(void *)
{
#if defined(BRIDGE_UART_RX_PROBE)
    probeUARTDirection();
#endif
    bridge::FrameDecoder decoder;
    uint8_t buffer[128];
    while (true) {
        const int count = uart_read_bytes(port, buffer, sizeof(buffer), pdMS_TO_TICKS(25));
        for (int i = 0; i < count; ++i) {
            Frame request;
            if (!decoder.push(buffer[i], request)) {
                continue;
            }
#if defined(BRIDGE_USB_FIXTURE)
            if (handleUsbFixture(request)) {
                continue;
            }
#endif
            uartBusy.store(true);
            Frame reply;
            if (handleStm32Feed(request, reply) ||
                bridge::handleRequest(request, bridgeWifiConnected(), waitForQuery, nullptr, reply)) {
                sendReply(reply);
            }
            uartBusy.store(false);
        }
    }
}

void setupUART()
{
#if defined(BRIDGE_UART_RX_PROBE)
    gpio_config_t inputs{};
    inputs.pin_bit_mask = (1ULL << probePins[0]) | (1ULL << probePins[1]);
    inputs.mode = GPIO_MODE_INPUT;
    inputs.pull_up_en = GPIO_PULLUP_ENABLE;
    ESP_ERROR_CHECK(gpio_config(&inputs));
    for (unsigned i = 0; i < 2; ++i) {
        installUART(probePorts[i], UART_PIN_NO_CHANGE, probePins[i]);
    }
#else
    installUART(port, BRIDGE_UART_TX, BRIDGE_UART_RX);
    ESP_LOGI(tag, "Bridge UART%d, TX GPIO%d, RX GPIO%d, 38400 baud", BRIDGE_UART_PORT,
             BRIDGE_UART_TX, BRIDGE_UART_RX);
    const char delimiter = 0;
    uart_write_bytes(port, &delimiter, 1);
#endif
    queries = xQueueCreate(1, sizeof(QueryRequest));
    replies = xQueueCreate(1, sizeof(QueryReply));
    if (!queries || !replies ||
        xTaskCreate(runQueries, "bridge_http", 10240, nullptr, 4, nullptr) != pdPASS ||
        xTaskCreate(uartTask, "bridge_uart", 4096, nullptr, 5, nullptr) != pdPASS) {
        abort();
    }
}

void confirmBoot()
{
    const auto *partition = esp_ota_get_running_partition();
    esp_ota_img_states_t state;
    if (partition && esp_ota_get_state_partition(partition, &state) == ESP_OK &&
        state == ESP_OTA_IMG_PENDING_VERIFY) {
        ESP_ERROR_CHECK(esp_ota_mark_app_valid_cancel_rollback());
        ESP_LOGI(tag, "OTA passed local UART, task and network initialization");
    }
}
} // namespace

bool bridgeWifiConnected() { return wifiConnected.load(); }
bool bridgeTimeReady() { return time(nullptr) >= earliestValidTime; }
bool bridgeUartBusy() { return uartBusy.load(); }

extern "C" void app_main()
{
#if BRIDGE_UART_PORT == 0
    // On the USB fixture, ROM starts at 115200, then UART0 carries only bridge frames.
    esp_log_level_set("*", ESP_LOG_NONE);
#endif
    ESP_ERROR_CHECK(nvs_flash_init());
    setupWifi();
    startStm32Feed();
    setupUART();
    confirmBoot();
    startBridgeOTA();
}
