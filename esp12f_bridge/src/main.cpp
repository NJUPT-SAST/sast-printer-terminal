#include <Arduino.h>
#include <ESP8266WiFi.h>
#include <Schedule.h>
#include <WiFiClientSecureBearSSL.h>
#include <lwip/tcp.h>
#include <include/ClientContext.h>
#include <time.h>

#include "goprint.h"
#include "protocol.h"

#ifdef BRIDGE_TEST_CONFIG
namespace bridge_config {
constexpr char wifiSsid[] = "";
constexpr char wifiPassword[] = "";
constexpr char goPrintHost[] = "goprint-fixture.invalid";
constexpr unsigned goPrintPort = 443;
constexpr char deviceKey[] = "bridge-fixture-key";
constexpr char ntpServer[] = "pool.ntp.org";
constexpr char rootCaPem[] = "Set a trust anchor in the local configuration.";
} // namespace bridge_config
#else
#include "local_config.h"
#endif

namespace {

using bridge::Frame;
using bridge::Opcode;
using bridge::QueryResult;
using bridge::Result;
using namespace bridge_config;

constexpr uint32_t replyBudgetMs = 7300;
constexpr uint32_t wifiRetryMs = 15000;
constexpr time_t earliestValidTime = 1735689600; // 2025-01-01 UTC, distinguishes an unset clock.
static_assert(goPrintPort > 0 && goPrintPort <= 65535, "Invalid GoPrint port");

bridge::FrameDecoder decoder;
uint32_t lastJoin;
bool replyTimerAvailable;

class TlsClient;

struct PendingReply {
    bool active = false;
    bool expired = false;
    bool sent = false;
    uint32_t deadline = 0;
    size_t length = 0;
    uint8_t wire[bridge::maxWireFrame];
    TlsClient *client = nullptr;
} pending;

class TlsClient : public BearSSL::WiFiClientSecureCtx {
public:
    TlsClient() { pending.client = this; }
    ~TlsClient() override { pending.client = nullptr; }

    bool connectTo(IPAddress address, const char *hostname, uint16_t port)
    {
        // Reuse the explicitly timed DNS result and still pass the hostname to
        // BearSSL for SNI and certificate name verification.
        return WiFiClient::connect(address, port) && _connectSSL(hostname);
    }

    void interrupt()
    {
        // Close the TCP PCB without running another (blocking) TLS flush.
        // Keep the context referenced until the suspended BearSSL call returns.
        if (_client) {
            _client->abort();
        }
    }
};

bool due(uint32_t deadline)
{
    return static_cast<int32_t>(millis() - deadline) >= 0;
}

bool checkReplyDeadline()
{
    if (!pending.active || !due(pending.deadline)) {
        return true;
    }
    if (!pending.expired) {
        pending.expired = true;
        if (pending.client) {
            pending.client->interrupt();
        }
    }
    if (!pending.sent && Serial.availableForWrite() >= static_cast<int>(pending.length)) {
        // Runs on the Arduino continuation during SDK yields. Never wait on UART here.
        pending.sent = true;
        Serial.write(pending.wire, pending.length);
    }
    return true;
}

bool validHost()
{
    size_t length = 0;
    for (const char *next = goPrintHost; *next; ++next, ++length) {
        const char c = *next;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '-' || c == '.')) {
            return false;
        }
    }
    return length > 0 && length <= 253;
}

bool validDeviceKey()
{
    size_t length = 0;
    for (const char *next = deviceKey; *next; ++next, ++length) {
        if (*next < '!' || *next > '~') {
            return false;
        }
    }
    return length > 0 && length <= 256;
}

class TlsInput {
public:
    TlsInput(BearSSL::WiFiClientSecureCtx &client, uint32_t deadline) :
        client_(client), deadline_(deadline) {}

    static int read(void *context)
    {
        return static_cast<TlsInput *>(context)->next();
    }

private:
    int next()
    {
        if (due(deadline_)) {
            return -2;
        }
        if (read_ < size_) {
            return data_[read_++];
        }
        while (!due(deadline_) && WiFi.status() == WL_CONNECTED) {
            if (client_.available() > 0) {
                const int count = client_.read(data_, sizeof(data_));
                if (count > 0) {
                    size_ = count;
                    read_ = 1;
                    return data_[0];
                }
            } else if (!client_.connected()) {
                return -1;
            }
            delay(1);
        }
        return -2;
    }

    BearSSL::WiFiClientSecureCtx &client_;
    uint32_t deadline_;
    uint8_t data_[256];
    int read_ = 0;
    int size_ = 0;
};

QueryResult fetchGoPrint(void *, const char *printerId)
{
    const time_t now = time(nullptr);
    if (!replyTimerAvailable || !validHost() || !rootCaPem[0] || now < earliestValidTime) {
        return {Result::unreachable};
    }
    if (printerId && !validDeviceKey()) {
        return {Result::authRequired};
    }

    static BearSSL::X509List trust(rootCaPem);
    if (trust.getCount() == 0) {
        return {Result::unreachable};
    }

    IPAddress address;
    if (!WiFi.hostByName(goPrintHost, address, 900) || due(pending.deadline)) {
        return {Result::unreachable};
    }
    TlsClient client;
    client.setTrustAnchors(&trust);
    client.setX509Time(now);
    client.setSSLVersion(BR_TLS12, BR_TLS12);
    client.setTimeout(3000);
    if (!client.connectTo(address, goPrintHost, goPrintPort) || due(pending.deadline)) {
        return {Result::unreachable};
    }

    char request[704];
    const int length = printerId ?
        snprintf(request, sizeof(request),
                 "GET /api/device/v1/printers/%s/snapshot HTTP/1.0\r\n"
                 "Host: %s:%u\r\nX-Printer-Device-Key: %s\r\n"
                 "Accept: application/json\r\nConnection: close\r\n\r\n",
                 printerId, goPrintHost, goPrintPort, deviceKey) :
        snprintf(request, sizeof(request),
                 "GET /health HTTP/1.0\r\nHost: %s:%u\r\n"
                 "Accept: application/json\r\nConnection: close\r\n\r\n",
                 goPrintHost, goPrintPort);
    client.setTimeout(350);
    if (length < 0 || static_cast<size_t>(length) >= sizeof(request) ||
        client.write(reinterpret_cast<const uint8_t *>(request), length) != static_cast<size_t>(length)) {
        return {Result::unreachable};
    }

    TlsInput body(client, pending.deadline);
    const QueryResult result = bridge::readGoPrintResponse(TlsInput::read, &body, printerId);
    return WiFi.status() == WL_CONNECTED ? result : QueryResult{Result::noWifi};
}

void processRequest(const Frame &request)
{
    const bool network = request.opcode == static_cast<uint8_t>(Opcode::health) ||
                         request.opcode == static_cast<uint8_t>(Opcode::printerGet);
    const bool wifi = WiFi.status() == WL_CONNECTED;
    if (network && wifi) {
        pending.deadline = millis() + replyBudgetMs;
        pending.expired = false;
        pending.sent = false;
        pending.length = bridge::encodeFrame(bridge::resultReply(request, Result::unreachable), pending.wire);
        pending.active = true;
    }

    Frame reply;
    const bool respond = bridge::handleRequest(request, wifi, fetchGoPrint, nullptr, reply);
    const bool sent = pending.active && pending.sent;
    if (pending.active && due(pending.deadline)) {
        reply = bridge::resultReply(request, Result::unreachable);
    }
    pending.active = false;
    if (respond && !sent) {
        uint8_t buffer[bridge::maxWireFrame];
        const size_t length = bridge::encodeFrame(reply, buffer);
        Serial.write(buffer, length);
    }
#ifdef BRIDGE_DIAGNOSTICS
    if (respond && network) {
        Serial1.printf("seq=%u result=%u heap=%lu\r\n", static_cast<unsigned>(request.seq),
                       static_cast<unsigned>(reply.data[0]), static_cast<unsigned long>(ESP.getFreeHeap()));
    }
#endif
}

} // namespace

void setup()
{
    Serial.setRxBufferSize(512);
    Serial.begin(38400, SERIAL_8N1);
    Serial.setDebugOutput(false);
    Serial.write(static_cast<uint8_t>(0)); // Resynchronize after ESP8266 ROM boot messages.
#ifdef BRIDGE_DIAGNOSTICS
    Serial1.begin(115200);
#endif
    replyTimerAvailable = schedule_recurrent_function_us(checkReplyDeadline, 10000);

    WiFi.persistent(false);
    if (wifiSsid[0]) {
        WiFi.mode(WIFI_STA);
        WiFi.setAutoReconnect(true);
        WiFi.begin(wifiSsid, wifiPassword);
        configTime(0, 0, ntpServer);
    } else {
        WiFi.mode(WIFI_OFF);
    }
    lastJoin = millis();
}

void loop()
{
    if (wifiSsid[0] && WiFi.status() != WL_CONNECTED && millis() - lastJoin >= wifiRetryMs) {
        lastJoin = millis();
        WiFi.reconnect();
    }
    Frame request;
    for (unsigned count = 0; count < 128 && Serial.available(); ++count) {
        if (decoder.push(static_cast<uint8_t>(Serial.read()), request)) {
            processRequest(request);
        }
    }
    delay(1);
}
