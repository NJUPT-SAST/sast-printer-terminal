#include "goprint.h"
#include "protocol.h"

extern "C" {
#include "printer_link.h"
}

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace {

using bridge::Frame;
using bridge::QueryResult;
using bridge::Result;

void check(bool condition, const char *description)
{
    if (!condition) {
        fprintf(stderr, "FAIL: %s\n", description);
        exit(1);
    }
}

struct MemoryInput {
    std::string bytes;
    size_t position = 0;
    int end = -1;

    static int read(void *context)
    {
        auto &input = *static_cast<MemoryInput *>(context);
        return input.position < input.bytes.size() ?
               static_cast<unsigned char>(input.bytes[input.position++]) : input.end;
    }
};

QueryResult parse(const std::string &response, const char *printerId = nullptr, int end = -1)
{
    MemoryInput input{response, 0, end};
    return bridge::readGoPrintResponse(MemoryInput::read, &input, printerId);
}

std::string http(const std::string &body)
{
    return "HTTP/1.0 200 OK\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
}

void testHttp()
{
    check(parse(http(R"({"status":"healthy"})")).result == Result::ok, "GoPrint health");
    check(parse(http(R"({"status":"starting"})")).result == Result::badResponse, "unhealthy status");
    check(parse("HTTP/1.1 401 Unauthorized\r\n", "sast-printer").result == Result::authRequired, "wrong key");
    check(parse("HTTP/1.1 403 Forbidden\r\n", "sast-printer").result == Result::authRequired, "forbidden printer");
    check(parse("HTTP/1.1 404 Not Found\r\n", "sast-printer").result == Result::unsupported, "API unavailable");
    check(parse("HTTP/1.1 503 Service Unavailable\r\n").result == Result::serverError, "server error");
    check(parse("HTTP/1.1 302 Found\r\n").result == Result::badResponse, "redirect rejected");
    check(parse("", nullptr, -2).result == Result::unreachable, "connection timeout");
    check(parse("HTTP/1.0 200 OK\r\nContent-Length: 25\r\n\r\n{\"", nullptr, -2).result ==
          Result::unreachable, "timeout during streamed body");
    check(parse("HTTP/1.0 200 OK\r\nContent-Length: 25\r\n\r\n{\"status\":\"healthy\"}").result ==
          Result::badResponse, "truncated response");
    check(parse("HTTP/1.0 200 OK\r\nContent-Length: 65537\r\n\r\n").result ==
          Result::badResponse, "oversized response");
    check(parse(http(R"({"status":"healthy"}x)")).result == Result::badResponse, "trailing garbage");
    check(parse("HTTP/1.0 200 OK\r\n\r\n{\"status\":\"healthy\"}").result == Result::ok,
          "close-delimited response");

    std::string snapshot = R"({"printer_id":"sast-printer","queue":{"jobs":[)";
    for (int i = 0; i < 20; ++i) {
        if (i) {
            snapshot += ",";
        }
        snapshot += R"({"id":1,"title":")" + std::string(512, 'a') + "\"}";
    }
    snapshot += R"(]},"status":{"available":true,"state":"processing","accepting_jobs":true}})";
    const auto black = parse(http(snapshot), "sast-printer");
    check(black.result == Result::ok && black.state == 2 && black.accepting == 2,
          "stream all queue rows without keeping them");
    check(parse(http(snapshot), "sast-color-printer").result == Result::badResponse, "mismatched printer ID");

    const auto color = parse(http(R"({"printer_id":"sast-color-printer","status":{"available":true,"state":"idle","accepting_jobs":null}})"),
                             "sast-color-printer");
    check(color.result == Result::ok && color.state == 1 && color.accepting == 0,
          "color printer and unknown accepting state");
    check(parse(http(R"({"printer_id":"sast-printer","status":{"available":false}})"), "sast-printer").result ==
          Result::printerUnavailable, "CUPS unavailable");
    check(parse(http(R"({"printer_id":"sast-printer","status":{"available":true,"state":"idle","accepting_jobs":"yes"}})"),
                "sast-printer").result == Result::badResponse, "invalid accepting type");
}

void testFrames()
{
    bridge::FrameDecoder decoder;
    Frame request;
    const uint8_t golden[] = {0x04, 0x01, 0x01, 0x01, 0x01, 0x01, 0x03, 0x55, 0x97, 0x00};
    for (size_t i = 0; i < sizeof(golden) - 1; ++i) {
        check(!decoder.push(golden[i], request), "partial HELLO has no response");
    }
    check(decoder.push(0, request), "HELLO delimiter");
    check(request.seq == 1 && request.opcode == 1 && request.length == 0, "HELLO decoded");
    Frame reply;
    check(bridge::handleRequest(request, true, nullptr, nullptr, reply), "HELLO handled");
    uint8_t wire[bridge::maxWireFrame];
    const uint8_t expected[] = {0x04, 0x01, 0x81, 0x01, 0x02, 0x01, 0x04, 0x01, 0x6f, 0x55, 0x00};
    check(bridge::encodeFrame(reply, wire) == sizeof(expected) &&
          memcmp(wire, expected, sizeof(expected)) == 0, "documented HELLO vector");

    for (size_t i = 0; i < sizeof(golden); ++i) {
        const uint8_t byte = i == 7 ? golden[i] ^ 0x01 : golden[i];
        check(!decoder.push(byte, request), "bad CRC rejected");
    }
    for (size_t i = 0; i < 2 * bridge::maxWireFrame; ++i) {
        check(!decoder.push(1, request), "oversized input discarded");
    }
    check(!decoder.push(0, request), "oversized frame terminator discarded");
    for (size_t i = 0; i < sizeof(golden); ++i) {
        check(decoder.push(golden[i], request) == (i == sizeof(golden) - 1), "decoder resynchronizes");
    }
    request.opcode = 3;
    request.length = 2;
    memcpy(request.data, "..", 2);
    check(bridge::handleRequest(request, true, nullptr, nullptr, reply) &&
          reply.data[0] == static_cast<uint8_t>(Result::printerUnavailable), "unrecognized printer blocked");
    request.opcode = 2;
    request.length = 0;
    check(bridge::handleRequest(request, false, nullptr, nullptr, reply) &&
          reply.data[0] == static_cast<uint8_t>(Result::noWifi), "network request offline");
}

std::vector<uint8_t> stm32Wire;

bool stm32Write(const uint8_t *frame, size_t size)
{
    stm32Wire.assign(frame, frame + size);
    return true;
}

QueryResult fixture(void *, const char *printerId)
{
    if (!printerId) {
        return parse(http(R"({"status":"healthy"})"));
    }
    if (strcmp(printerId, "sast-printer") == 0) {
        return parse(http(R"({"printer_id":"sast-printer","status":{"available":true,"state":"processing","accepting_jobs":true}})"),
                     printerId);
    }
    return parse(http(R"({"printer_id":"sast-color-printer","status":{"available":true,"state":"idle","accepting_jobs":false}})"),
                 printerId);
}

void exchange(uint32_t tick, unsigned opcode)
{
    stm32Wire.clear();
    PrinterLink_Poll(tick);
    check(!stm32Wire.empty(), "STM32 wrote request");
    bridge::FrameDecoder decoder;
    Frame request;
    for (size_t i = 0; i < stm32Wire.size(); ++i) {
        check(decoder.push(stm32Wire[i], request) == (i == stm32Wire.size() - 1),
              "read actual STM32 frame");
    }
    check(request.opcode == opcode, "STM32 opcode");
    Frame reply;
    check(bridge::handleRequest(request, true, fixture, nullptr, reply), "route STM32 request");
    uint8_t wire[bridge::maxWireFrame];
    if (opcode == 3) {
        Frame stale = reply;
        ++stale.seq;
        const size_t count = bridge::encodeFrame(stale, wire);
        for (size_t i = 0; i < count; ++i) {
            PrinterLink_Receive(wire[i], tick + 1);
        }
        check(!PrinterLink_Get()->printer_valid, "STM32 ignored wrong transaction");
    }
    const size_t count = bridge::encodeFrame(reply, wire);
    for (size_t i = 0; i < count; ++i) {
        PrinterLink_Receive(wire[i], tick + 2);
    }
}

void testStm32()
{
    PrinterLink_Init(stm32Write, 100);
    check(PrinterLink_SetPrinterId("sast-printer", 100), "select black printer");
    exchange(100, 1);
    exchange(103, 2);
    exchange(106, 3);
    const auto *link = PrinterLink_Get();
    check(link->bridge_online && link->wifi_connected && link->server_online && link->printer_valid &&
          link->state == PRINTER_PROCESSING && link->accepting == PRINTER_ACCEPTING, "STM32 black snapshot");
    check(PrinterLink_SetPrinterId("sast-color-printer", 200), "switch to color");
    exchange(200, 1);
    exchange(203, 2);
    exchange(206, 3);
    check(link->printer_valid && link->state == PRINTER_IDLE && link->accepting == PRINTER_NOT_ACCEPTING,
          "STM32 color snapshot");
}

} // namespace

int main(int argc, char **argv)
{
    if (argc >= 2 && strcmp(argv[1], "--http") == 0) {
#ifdef _WIN32
        _setmode(_fileno(stdin), _O_BINARY);
#endif
        const auto read = [](void *) { return fgetc(stdin); };
        const auto response = bridge::readGoPrintResponse(read, nullptr, argc > 2 ? argv[2] : nullptr);
        printf("%u %u %u\n", static_cast<unsigned>(response.result),
               static_cast<unsigned>(response.state), static_cast<unsigned>(response.accepting));
        return 0;
    }
    testFrames();
    testHttp();
    testStm32();
    puts("PASS: v1 UART framing, strict HTTP mapping, stream parsing and STM32 handshake with both printers");
    return 0;
}
