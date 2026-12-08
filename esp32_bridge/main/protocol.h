#pragma once

#include <stddef.h>
#include <stdint.h>

namespace bridge {

constexpr size_t maxPayload = 96;
constexpr size_t maxWireFrame = maxPayload + 10; // Header, CRC, one COBS byte and delimiter.

enum class Opcode : uint8_t { hello = 1, health, printerGet };
enum class Result : uint8_t {
    ok, noWifi, unreachable, authRequired, printerUnavailable,
    badResponse, unsupported, serverError,
};

struct Frame {
    uint16_t seq = 0;
    uint8_t opcode = 0;
    uint8_t length = 0;
    uint8_t data[maxPayload] = {};
};

struct QueryResult {
    Result result;
    uint8_t state = 0;
    uint8_t accepting = 0;
};

class FrameDecoder {
public:
    bool push(uint8_t byte, Frame &frame);

private:
    uint8_t encoded_[maxWireFrame - 1];
    size_t size_ = 0;
    bool discard_ = false;
};

using Query = QueryResult (*)(void *context, const char *printerId);
size_t encodeFrame(const Frame &frame, uint8_t (&wire)[maxWireFrame]);
Frame resultReply(const Frame &request, Result result);
bool handleRequest(const Frame &request, bool wifi, Query query, void *context, Frame &reply);

} // namespace bridge
