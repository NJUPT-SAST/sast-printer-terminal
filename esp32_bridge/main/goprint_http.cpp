#include "goprint_http.h"
#include "bridge_config.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_timer.h"

namespace {
using bridge::QueryResult;
using bridge::Result;

constexpr size_t maxResponseSize = 64 * 1024;
constexpr int64_t requestBudgetUs = 6900000;

struct HttpDeleter {
    void operator()(esp_http_client_handle_t client) const
    {
        esp_http_client_cleanup(client);
    }
};
using HttpClient = std::unique_ptr<esp_http_client, HttpDeleter>;
using Json = std::unique_ptr<cJSON, decltype(&cJSON_Delete)>;
using Buffer = std::unique_ptr<char, decltype(&free)>;

const cJSON *field(const cJSON *object, const char *name)
{
    return cJSON_GetObjectItemCaseSensitive(object, name);
}

QueryResult readStatus(const cJSON *json, const char *printerId)
{
    const auto *status = field(json, "status");
    if (!printerId) {
        const char *value = cJSON_GetStringValue(status);
        return {value && strcmp(value, "healthy") == 0 ? Result::ok : Result::badResponse};
    }

    const char *returned = cJSON_GetStringValue(field(json, "printer_id"));
    const auto *available = field(status, "available");
    if (!returned || strcmp(returned, printerId) != 0 || !cJSON_IsBool(available)) {
        return {Result::badResponse};
    }
    if (!cJSON_IsTrue(available)) {
        return {Result::printerUnavailable};
    }
    const char *state = cJSON_GetStringValue(field(status, "state"));
    const auto *accepting = field(status, "accepting_jobs");
    if (!state || (accepting && !cJSON_IsNull(accepting) && !cJSON_IsBool(accepting))) {
        return {Result::badResponse};
    }

    uint8_t code = 0;
    if (strcmp(state, "idle") == 0) {
        code = 1;
    } else if (strcmp(state, "processing") == 0) {
        code = 2;
    } else if (strcmp(state, "stopped") == 0) {
        code = 3;
    }
    return {Result::ok, code, static_cast<uint8_t>(
        cJSON_IsTrue(accepting) ? 2 : cJSON_IsFalse(accepting) ? 1 : 0)};
}

Result httpResult(int status, bool printer)
{
    if (status == 200) {
        return Result::ok;
    }
    if (status == 401 || status == 403) {
        return Result::authRequired;
    }
    if (status == 404 && printer) {
        return Result::unsupported;
    }
    if (status == 429 || (status >= 500 && status <= 599)) {
        return Result::serverError;
    }
    return Result::badResponse;
}
} // namespace

void setBridgeTrust(esp_http_client_config_t &config, const char *overrideCa)
{
    if (overrideCa && overrideCa[0]) {
        config.cert_pem = overrideCa;
    } else if (settings::caPem[0]) {
        config.cert_pem = settings::caPem;
    } else {
        config.crt_bundle_attach = esp_crt_bundle_attach;
    }
}

bridge::QueryResult queryGoPrint(const char *printerId)
{
    if (!bridgeWifiConnected()) {
        return {Result::noWifi};
    }
    if (!bridgeTimeReady() || strncmp(settings::goPrintUrl, "https://", 8) != 0) {
        return {Result::unreachable};
    }
    if (printerId && (!settings::deviceKey[0] || strpbrk(settings::deviceKey, "\r\n"))) {
        return {Result::authRequired};
    }

    char url[sizeof(settings::goPrintUrl) + 80];
    const auto length = printerId
        ? snprintf(url, sizeof(url), "%s/api/device/v1/printers/%s/snapshot", settings::goPrintUrl, printerId)
        : snprintf(url, sizeof(url), "%s/health", settings::goPrintUrl);
    if (length < 0 || static_cast<size_t>(length) >= sizeof(url)) {
        return {Result::badResponse};
    }

    esp_http_client_config_t config{};
    config.url = url;
    config.timeout_ms = 2000;
    config.disable_auto_redirect = true;
    setBridgeTrust(config);
    HttpClient client(esp_http_client_init(&config));
    if (!client || esp_http_client_set_header(client.get(), "Accept", "application/json") != ESP_OK ||
        (printerId && esp_http_client_set_header(client.get(), "X-Printer-Device-Key", settings::deviceKey) != ESP_OK)) {
        return {Result::unreachable};
    }
    const int64_t deadline = esp_timer_get_time() + requestBudgetUs;
    const auto transportError = [] { return QueryResult{
        bridgeWifiConnected() ? Result::unreachable : Result::noWifi}; };
    if (esp_http_client_open(client.get(), 0) != ESP_OK) {
        return transportError();
    }
    const int64_t advertised = esp_http_client_fetch_headers(client.get());
    if (advertised < 0 && !esp_http_client_is_chunked_response(client.get())) {
        return transportError();
    }
    const Result result = httpResult(esp_http_client_get_status_code(client.get()), printerId != nullptr);
    if (result != Result::ok) {
        return {result};
    }
    if (advertised > static_cast<int64_t>(maxResponseSize)) {
        return {Result::badResponse};
    }

    Buffer body(nullptr, free);
    size_t used = 0;
    size_t capacity = 0;
    char chunk[1024];
    while (true) {
        if (esp_timer_get_time() >= deadline || !bridgeWifiConnected()) {
            return transportError();
        }
        const int got = esp_http_client_read(client.get(), chunk, sizeof(chunk));
        if (got < 0) {
            return transportError();
        }
        if (got == 0) {
            break;
        }
        const size_t end = used + static_cast<size_t>(got);
        if (end > maxResponseSize) {
            return {Result::badResponse};
        }
        if (end > capacity) {
            capacity = capacity ? capacity * 2 : sizeof(chunk);
            if (end > capacity) {
                capacity = end;
            }
            char *grown = static_cast<char *>(realloc(body.get(), capacity + 1));
            if (!grown) {
                return {Result::unreachable};
            }
            body.release();
            body.reset(grown);
        }
        memcpy(body.get() + used, chunk, got);
        used = end;
        if (advertised > 0 && used >= static_cast<size_t>(advertised)) {
            break;
        }
    }
    if (!used || !esp_http_client_is_complete_data_received(client.get())) {
        return {Result::badResponse};
    }
    body.get()[used] = '\0';
    const Json json(cJSON_ParseWithLengthOpts(body.get(), used + 1, nullptr, true), cJSON_Delete);
    return json ? readStatus(json.get(), printerId) : QueryResult{Result::badResponse};
}
