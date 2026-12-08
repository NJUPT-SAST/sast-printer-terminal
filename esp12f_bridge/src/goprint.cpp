#include "goprint.h"

#include <ArduinoJson.h>
#include <ctype.h>
#include <string.h>

namespace bridge {
namespace {

constexpr int maxBodyBytes = 64 * 1024;
constexpr size_t maxHeaderBytes = 8192;

struct Input {
    ReadByte read;
    void *context;
    bool failed = false;

    int next()
    {
        const int value = read(context);
        if (value < -1) {
            failed = true;
        }
        return value;
    }

    QueryResult error() const
    {
        return {failed ? Result::unreachable : Result::badResponse};
    }
};

bool readLine(Input &input, char *line, size_t capacity, size_t &remaining)
{
    while (remaining != 0 && capacity != 0) {
        --remaining;
        const int byte = input.next();
        if (byte == '\r') {
            *line = '\0';
            if (remaining == 0) {
                return false;
            }
            --remaining;
            return input.next() == '\n';
        }
        if (byte < 0 || byte == '\n' || byte == 0 || capacity == 1) {
            return false;
        }
        *line++ = static_cast<char>(byte);
        --capacity;
    }
    return false;
}

int responseCode(const char *line)
{
    if ((strncmp(line, "HTTP/1.0 ", 9) != 0 && strncmp(line, "HTTP/1.1 ", 9) != 0) ||
        strlen(line) < 12 || (line[12] != '\0' && line[12] != ' ')) {
        return 0;
    }
    int code = 0;
    for (size_t i = 9; i < 12; ++i) {
        if (line[i] < '0' || line[i] > '9') {
            return 0;
        }
        code = 10 * code + line[i] - '0';
    }
    return code;
}

Result httpResult(int code, bool printer)
{
    if (code == 200) {
        return Result::ok;
    }
    if (code == 401 || code == 403) {
        return Result::authRequired;
    }
    if (code == 404 && printer) {
        return Result::unsupported;
    }
    return code >= 500 && code <= 599 ? Result::serverError : Result::badResponse;
}

bool readLength(Input &input, char *line, size_t size, size_t &remaining, int &length)
{
    while (readLine(input, line, size, remaining)) {
        if (line[0] == '\0') {
            return true;
        }
        char *value = strchr(line, ':');
        if (!value || value == line) {
            return false;
        }
        *value++ = '\0';
        for (char *c = line; *c; ++c) {
            *c = static_cast<char>(tolower(static_cast<unsigned char>(*c)));
        }
        if (strcmp(line, "transfer-encoding") == 0) {
            return false; // Requests advertise HTTP/1.0, which has no transfer coding.
        }
        if (strcmp(line, "content-length") != 0) {
            continue;
        }
        if (length >= 0) {
            return false;
        }
        value += strspn(value, " \t");
        if (*value < '0' || *value > '9') {
            return false;
        }
        length = 0;
        for (; *value >= '0' && *value <= '9'; ++value) {
            length = length * 10 + *value - '0';
            if (length > maxBodyBytes) {
                return false;
            }
        }
        if (value[strspn(value, " \t")] != '\0') {
            return false;
        }
    }
    return false;
}

class BodyReader {
public:
    BodyReader(Input &input, int length) : input_(input), remaining_(length) {}

    int read()
    {
        if (ended_ || remaining_ == 0) {
            return -1;
        }
        const int byte = input_.next();
        if (byte < 0) {
            ended_ = true;
            invalid_ = remaining_ > 0;
            return -1;
        }
        if (++consumed_ > maxBodyBytes) {
            ended_ = true;
            invalid_ = true;
            return -1;
        }
        if (remaining_ > 0) {
            --remaining_;
        }
        return byte;
    }

    size_t readBytes(char *data, size_t length)
    {
        size_t count = 0;
        while (count < length) {
            const int byte = read();
            if (byte < 0) {
                break;
            }
            data[count++] = static_cast<char>(byte);
        }
        return count;
    }

    bool finish()
    {
        for (int byte = read(); byte >= 0; byte = read()) {
            if (byte != ' ' && byte != '\t' && byte != '\r' && byte != '\n') {
                return false;
            }
        }
        return !invalid_ && !input_.failed;
    }

private:
    Input &input_;
    int remaining_;
    int consumed_ = 0;
    bool ended_ = false;
    bool invalid_ = false;
};

QueryResult printerStatus(JsonDocument &document, const char *printerId)
{
    const JsonString returnedId = document["printer_id"].as<JsonString>();
    const JsonObjectConst status = document["status"].as<JsonObjectConst>();
    if (returnedId.isNull() || returnedId.size() != strlen(printerId) ||
        memcmp(returnedId.c_str(), printerId, returnedId.size()) != 0 ||
        !status["available"].is<bool>()) {
        return {Result::badResponse};
    }
    if (!status["available"].as<bool>()) {
        return {Result::printerUnavailable};
    }
    if (!status["state"].is<const char *>()) {
        return {Result::badResponse};
    }
    uint8_t state = 0;
    if (status["state"] == "idle") {
        state = 1;
    } else if (status["state"] == "processing") {
        state = 2;
    } else if (status["state"] == "stopped") {
        state = 3;
    }
    const JsonVariantConst accepting = status["accepting_jobs"];
    if (!accepting.isNull() && !accepting.is<bool>()) {
        return {Result::badResponse};
    }
    return {Result::ok, state, static_cast<uint8_t>(accepting.isNull() ? 0 :
                                                   accepting.as<bool>() ? 2 : 1)};
}

} // namespace

QueryResult readGoPrintResponse(ReadByte read, void *context, const char *printerId)
{
    Input input{read, context};
    char line[512];
    size_t headers = maxHeaderBytes;
    if (!readLine(input, line, sizeof(line), headers)) {
        return input.error();
    }
    const Result result = httpResult(responseCode(line), printerId != nullptr);
    if (result != Result::ok) {
        return {result};
    }

    int length = -1;
    if (!readLength(input, line, sizeof(line), headers, length)) {
        return input.error();
    }
    BodyReader body(input, length);
    JsonDocument filter;
    if (printerId) {
        filter["printer_id"] = true;
        filter["status"]["available"] = true;
        filter["status"]["state"] = true;
        filter["status"]["accepting_jobs"] = true;
    } else {
        filter["status"] = true;
    }
    JsonDocument document;
    if (filter.overflowed() ||
        deserializeJson(document, body, DeserializationOption::Filter(filter),
                        DeserializationOption::NestingLimit(12)) ||
        !document.is<JsonObject>() || !body.finish()) {
        return input.error();
    }
    if (printerId) {
        return printerStatus(document, printerId);
    }
    return {document["status"] == "healthy" ? Result::ok : Result::badResponse};
}

} // namespace bridge
