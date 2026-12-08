#include "protocol.h"

#include <string.h>

namespace bridge {
namespace {

constexpr uint8_t version = 1;
constexpr uint8_t responseBit = 0x80;
constexpr size_t headerSize = 6;
constexpr size_t crcSize = 2;
constexpr size_t rawCapacity = headerSize + maxPayload + crcSize;
static_assert(rawCapacity < 254, "This COBS encoder handles frames shorter than 254 bytes");

uint16_t read16(const uint8_t *bytes)
{
    return static_cast<uint16_t>(bytes[0] | (bytes[1] << 8));
}

void write16(uint8_t *bytes, uint16_t value)
{
    bytes[0] = static_cast<uint8_t>(value);
    bytes[1] = static_cast<uint8_t>(value >> 8);
}

uint16_t crc16(const uint8_t *bytes, size_t count)
{
    uint16_t crc = 0xffff;
    for (size_t i = 0; i < count; ++i) {
        crc ^= static_cast<uint16_t>(bytes[i] << 8);
        for (unsigned bit = 0; bit < 8; ++bit) {
            crc = static_cast<uint16_t>((crc << 1) ^ ((crc & 0x8000) ? 0x1021 : 0));
        }
    }
    return crc;
}

bool decodeFrame(const uint8_t *encoded, size_t size, Frame &frame)
{
    uint8_t raw[rawCapacity];
    size_t position = 0;
    size_t output = 0;
    while (position < size) {
        const uint8_t code = encoded[position++];
        const size_t count = code - 1;
        if (count > size - position || count > sizeof(raw) - output) {
            return false;
        }
        memcpy(raw + output, encoded + position, count);
        position += count;
        output += count;
        if (position < size) {
            if (output == sizeof(raw)) {
                return false;
            }
            raw[output++] = 0;
        }
    }
    if (output < headerSize + crcSize || raw[0] != version) {
        return false;
    }
    const uint16_t seq = read16(raw + 2);
    const size_t payload = read16(raw + 4);
    if (seq == 0 || payload > maxPayload || output != headerSize + payload + crcSize ||
        read16(raw + output - crcSize) != crc16(raw, output - crcSize)) {
        return false;
    }
    frame.seq = seq;
    frame.opcode = raw[1];
    frame.length = static_cast<uint8_t>(payload);
    memcpy(frame.data, raw + headerSize, payload);
    return true;
}

const char *selectedPrinter(const Frame &request)
{
    const char *const ids[] = {"sast-printer", "sast-color-printer"};
    for (const char *id : ids) {
        if (request.length == strlen(id) && memcmp(request.data, id, request.length) == 0) {
            return id;
        }
    }
    return nullptr;
}

} // namespace

bool FrameDecoder::push(uint8_t byte, Frame &frame)
{
    if (byte == 0) {
        const bool complete = !discard_ && size_ != 0 && decodeFrame(encoded_, size_, frame);
        size_ = 0;
        discard_ = false;
        return complete;
    }
    if (size_ == sizeof(encoded_)) {
        discard_ = true;
    } else if (!discard_) {
        encoded_[size_++] = byte;
    }
    return false;
}

size_t encodeFrame(const Frame &frame, uint8_t (&wire)[maxWireFrame])
{
    if (frame.length > maxPayload || frame.seq == 0) {
        return 0;
    }
    uint8_t raw[rawCapacity] = {version, frame.opcode};
    write16(raw + 2, frame.seq);
    write16(raw + 4, frame.length);
    memcpy(raw + headerSize, frame.data, frame.length);
    const size_t content = headerSize + frame.length;
    write16(raw + content, crc16(raw, content));

    size_t output = 1;
    size_t prefix = 0;
    uint8_t run = 1;
    for (size_t i = 0; i < content + crcSize; ++i) {
        if (raw[i] == 0) {
            wire[prefix] = run;
            prefix = output++;
            run = 1;
        } else {
            wire[output++] = raw[i];
            ++run;
        }
    }
    wire[prefix] = run;
    wire[output++] = 0;
    return output;
}

Frame resultReply(const Frame &request, Result result)
{
    Frame reply;
    reply.seq = request.seq;
    reply.opcode = request.opcode | responseBit;
    reply.length = 1;
    reply.data[0] = static_cast<uint8_t>(result);
    return reply;
}

bool handleRequest(const Frame &request, bool wifi, Query query, void *context, Frame &reply)
{
    if ((request.opcode & responseBit) != 0) {
        return false;
    }
    switch (static_cast<Opcode>(request.opcode)) {
    case Opcode::hello:
        if (request.length != 0) {
            return false;
        }
        reply = resultReply(request, Result::ok);
        reply.data[0] = wifi ? 1 : 0;
        return true;
    case Opcode::health:
        reply = resultReply(request, request.length != 0 ? Result::badResponse :
                            wifi ? query(context, nullptr).result : Result::noWifi);
        return true;
    case Opcode::printerGet: {
        const char *id = selectedPrinter(request);
        if (!id) {
            reply = resultReply(request, Result::printerUnavailable);
            return true;
        }
        const QueryResult status = wifi ? query(context, id) : QueryResult{Result::noWifi};
        reply = resultReply(request, status.result);
        if (status.result == Result::ok) {
            reply.length = 4;
            reply.data[1] = status.state;
            reply.data[2] = status.accepting;
            reply.data[3] = 0; // STM32 already has the two printer display names.
        }
        return true;
    }
    default:
        reply = resultReply(request, Result::unsupported);
        return true;
    }
}

} // namespace bridge
