#include "printer_link.h"

#include <string.h>

#if defined(STM32_OTA)
#include "stm32_ota.h"
#include "stm32_ota_format.h"
#endif

#ifndef PRINTER_DEFAULT_ID
#define PRINTER_DEFAULT_ID ""
#endif

enum {
    PROTOCOL_VERSION = 1,
    HELLO = 1, HEALTH = 2, PRINTER_GET = 3, REPLY = 0x80,
    HEADER_SIZE = 6, CRC_SIZE = 2, MAX_PAYLOAD = 96,
    RAW_CAPACITY = HEADER_SIZE + MAX_PAYLOAD + CRC_SIZE,
    ENCODED_CAPACITY = RAW_CAPACITY + 1,
    HELLO_TIMEOUT_MS = 1000, HTTP_TIMEOUT_MS = 8000,
    POLL_INTERVAL_MS = 5000, RETRY_INTERVAL_MS = 2000, SEND_RETRY_MS = 50,
    SEND_ATTEMPTS = HELLO_TIMEOUT_MS / SEND_RETRY_MS,
};

static struct {
    PrinterLinkSnapshot snapshot;
    PrinterLinkWrite write;
    uint32_t revision, due, deadline;
    uint16_t sequence;
    uint8_t pending, next, send_attempts;
    uint8_t encoded[ENCODED_CAPACITY];
    size_t received;
    bool discard;
} link;

static uint16_t Read16(const uint8_t *bytes)
{
    return (uint16_t)((uint16_t)bytes[0] | ((uint16_t)bytes[1] << 8));
}

static void Write16(uint8_t *bytes, uint16_t value)
{
    bytes[0] = (uint8_t)value;
    bytes[1] = (uint8_t)(value >> 8);
}

static uint16_t Crc16(const uint8_t *data, size_t length)
{
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < length; ++i) {
        crc ^= (uint16_t)data[i] << 8;
        for (unsigned bit = 0; bit < 8; ++bit) {
            crc = (uint16_t)((crc << 1) ^ ((crc & 0x8000u) != 0 ? 0x1021u : 0u));
        }
    }
    return crc;
}

static size_t Encode(const uint8_t *raw, size_t length, uint8_t *out)
{
    /* Frames in this protocol are shorter than a 254-byte COBS run. */
    size_t code_position = 0;
    size_t used = 1;
    uint8_t code = 1;
    for (size_t i = 0; i < length; ++i) {
        if (raw[i] == 0) {
            out[code_position] = code;
            code_position = used++;
            code = 1;
        } else {
            out[used++] = raw[i];
            ++code;
        }
    }
    out[code_position] = code;
    out[used++] = 0;
    return used;
}

static size_t Decode(uint8_t *out, const uint8_t *encoded, size_t size)
{
    size_t cursor = 0;
    size_t used = 0;
    while (cursor < size) {
        const uint8_t code = encoded[cursor++];
        if (code == 0) {
            return 0;
        }
        const size_t bytes = code - 1u;
        if (bytes > size - cursor || bytes > RAW_CAPACITY - used) {
            return 0;
        }
        memcpy(out + used, encoded + cursor, bytes);
        cursor += bytes;
        used += bytes;
        if (code != 0xFF && cursor < size) {
            if (used == RAW_CAPACITY) {
                return 0;
            }
            out[used++] = 0;
        }
    }
    return used;
}

static bool NameValid(const uint8_t *bytes, size_t length)
{
    size_t i = 0;
    while (i < length) {
        const uint8_t first = bytes[i++];
        if (first < 0x20u || first == 0x7Fu) {
            return false;
        }
        if (first < 0x80u) {
            continue;
        }
        size_t tail;
        uint32_t minimum;
        uint32_t point;
        if (first >= 0xC2u && first <= 0xDFu) {
            tail = 1; minimum = 0x80; point = first & 0x1Fu;
        } else if (first >= 0xE0u && first <= 0xEFu) {
            tail = 2; minimum = 0x800; point = first & 0x0Fu;
        } else if (first >= 0xF0u && first <= 0xF4u) {
            tail = 3; minimum = 0x10000; point = first & 0x07u;
        } else {
            return false;
        }
        if (tail > length - i) {
            return false;
        }
        for (size_t j = 0; j < tail; ++j) {
            const uint8_t next = bytes[i++];
            if ((next & 0xC0u) != 0x80u) {
                return false;
            }
            point = (point << 6) | (next & 0x3Fu);
        }
        if (point < minimum || point > 0x10FFFFu || (point >= 0xD800u && point <= 0xDFFFu)) {
            return false;
        }
    }
    return true;
}

static void InvalidatePrinter(PrinterLinkSnapshot *snapshot)
{
    snapshot->printer_valid = false;
    snapshot->state = PRINTER_UNKNOWN;
    snapshot->accepting = PRINTER_ACCEPTING_UNKNOWN;
    snapshot->printer_name[0] = '\0';
}

static void Commit(const PrinterLinkSnapshot *snapshot)
{
    const PrinterLinkSnapshot *old = &link.snapshot;
    if (old->bridge_online != snapshot->bridge_online ||
        old->wifi_connected != snapshot->wifi_connected ||
        old->server_online != snapshot->server_online ||
        old->printer_valid != snapshot->printer_valid || old->result != snapshot->result ||
        old->state != snapshot->state || old->accepting != snapshot->accepting ||
        strcmp(old->printer_id, snapshot->printer_id) != 0 ||
        strcmp(old->printer_name, snapshot->printer_name) != 0) {
        link.snapshot = *snapshot;
        ++link.revision;
    }
}

static void LinkTimedOut(uint32_t now)
{
    PrinterLinkSnapshot snapshot = link.snapshot;
    snapshot.bridge_online = false;
    snapshot.wifi_connected = false;
    snapshot.server_online = false;
    snapshot.result = PRINTER_LINK_WAITING;
    InvalidatePrinter(&snapshot);
    Commit(&snapshot);
    link.pending = 0;
    link.next = HELLO;
    link.due = now + RETRY_INTERVAL_MS;
    link.received = 0;
    link.send_attempts = 0;
}

static void HandleReply(const uint8_t *raw, size_t size, uint32_t now)
{
    if (size < HEADER_SIZE + CRC_SIZE || raw[0] != PROTOCOL_VERSION || link.pending == 0 ||
        raw[1] != (link.pending | REPLY) || Read16(raw + 2) != link.sequence ||
        (int32_t)(now - link.deadline) >= 0) {
        return;
    }
    const uint16_t length = Read16(raw + 4);
    if (length == 0 || length > MAX_PAYLOAD || size != (size_t)HEADER_SIZE + length + CRC_SIZE ||
        Crc16(raw, size - CRC_SIZE) != Read16(raw + size - CRC_SIZE)) {
        return;
    }

    const uint8_t *payload = raw + HEADER_SIZE;
#if defined(STM32_OTA)
    if (link.pending == STM32_OTA_INFO || link.pending == STM32_OTA_READ) {
        link.pending = 0;
        Stm32Ota_Reply(payload, length);
        link.due = now;
        return;
    }
#endif
    PrinterLinkSnapshot snapshot = link.snapshot;
    uint8_t next = HELLO;
    uint32_t delay = POLL_INTERVAL_MS;
    if (link.pending == HELLO) {
        if (length != 1 || payload[0] > 1u) {
            return;
        }
        snapshot.bridge_online = true;
        snapshot.wifi_connected = payload[0] != 0;
        if (snapshot.wifi_connected) {
            next = HEALTH;
            delay = 0;
        } else {
            snapshot.server_online = false;
            snapshot.result = PRINTER_LINK_NO_WIFI;
            InvalidatePrinter(&snapshot);
        }
    } else {
        const PrinterLinkResult result = (PrinterLinkResult)payload[0];
        if (result > PRINTER_LINK_SERVER_ERROR) {
            return;
        }
        if (link.pending == HEALTH) {
            if (length != 1) {
                return;
            }
            snapshot.result = result;
            snapshot.server_online = result == PRINTER_LINK_OK;
            if (!snapshot.server_online) {
                InvalidatePrinter(&snapshot);
            } else if (snapshot.printer_id[0] == '\0') {
                snapshot.result = PRINTER_LINK_UNBOUND;
            } else {
                /* Keep the last printer result until the printer query finishes. */
                snapshot.result = link.snapshot.result;
                next = PRINTER_GET;
                delay = 0;
            }
        } else if (result == PRINTER_LINK_OK) {
            if (length < 4 || payload[1] > PRINTER_STOPPED || payload[2] > PRINTER_ACCEPTING ||
                payload[3] > PRINTER_LINK_NAME_BYTES || length != 4u + payload[3] ||
                !NameValid(payload + 4, payload[3])) {
                return;
            }
            snapshot.result = result;
            snapshot.printer_valid = true;
            snapshot.state = (PrinterLinkState)payload[1];
            snapshot.accepting = (PrinterLinkAccepting)payload[2];
            memcpy(snapshot.printer_name, payload + 4, payload[3]);
            snapshot.printer_name[payload[3]] = '\0';
        } else {
            if (length != 1) {
                return;
            }
            snapshot.result = result;
            InvalidatePrinter(&snapshot);
        }
        if (result == PRINTER_LINK_NO_WIFI) {
            snapshot.wifi_connected = false;
            snapshot.server_online = false;
        } else if (result == PRINTER_LINK_UNREACHABLE) {
            snapshot.server_online = false;
        }
    }

    Commit(&snapshot);
    link.pending = 0;
    link.next = next;
    link.due = now + delay;
}

void PrinterLink_Receive(uint8_t byte, uint32_t now)
{
    if (byte == 0) {
        if (!link.discard && link.received != 0) {
            uint8_t raw[RAW_CAPACITY];
            const size_t length = Decode(raw, link.encoded, link.received);
            HandleReply(raw, length, now);
        }
        link.received = 0;
        link.discard = false;
    } else if (!link.discard) {
        if (link.received < sizeof(link.encoded)) {
            link.encoded[link.received++] = byte;
        } else {
            PrinterLink_DiscardRx();
        }
    }
}

void PrinterLink_DiscardRx(void)
{
    link.received = 0;
    link.discard = true;
}

bool PrinterLink_SetPrinterId(const char *id, uint32_t now)
{
    if (id == NULL || strcmp(id, ".") == 0 || strcmp(id, "..") == 0) {
        return false;
    }
    size_t length = 0;
    while (id[length] != '\0') {
        const char c = id[length];
        if (length == PRINTER_LINK_ID_BYTES ||
            !((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.')) {
            return false;
        }
        ++length;
    }
    if (strcmp(id, link.snapshot.printer_id) != 0) {
        PrinterLinkSnapshot snapshot = link.snapshot;
        memcpy(snapshot.printer_id, id, length + 1u);
        InvalidatePrinter(&snapshot);
        snapshot.result = length == 0 ? PRINTER_LINK_UNBOUND : PRINTER_LINK_WAITING;
        Commit(&snapshot);
#if defined(STM32_OTA)
        if (link.pending != STM32_OTA_INFO && link.pending != STM32_OTA_READ)
#endif
        {
            link.pending = 0;
            link.next = HELLO;
            link.due = now;
        }
        link.send_attempts = 0;
    }
    return true;
}

void PrinterLink_Init(PrinterLinkWrite write, uint32_t now)
{
    memset(&link, 0, sizeof(link));
    link.write = write;
    link.due = now;
    link.next = HELLO;
    link.sequence = (uint16_t)now;
    link.snapshot.result = PRINTER_LINK_WAITING;
    (void)PrinterLink_SetPrinterId(PRINTER_DEFAULT_ID, now);
}

void PrinterLink_Poll(uint32_t now)
{
    if (link.write == NULL) {
        return;
    }
    if (link.pending != 0) {
        if ((int32_t)(now - link.deadline) >= 0) {
#if defined(STM32_OTA)
            if (link.pending == STM32_OTA_INFO || link.pending == STM32_OTA_READ) {
                link.pending = 0;
                link.due = now;
                Stm32Ota_Timeout();
                return;
            }
#endif
            LinkTimedOut(now);
        }
        return;
    }
    if ((int32_t)(now - link.due) < 0) {
        return;
    }

    uint8_t raw[HEADER_SIZE + PRINTER_LINK_ID_BYTES + CRC_SIZE];
    uint8_t frame[sizeof(raw) + 2u];
    uint8_t opcode = link.next;
    uint16_t payload = opcode == PRINTER_GET ? (uint16_t)strlen(link.snapshot.printer_id) : 0;
#if defined(STM32_OTA)
    if (Stm32Ota_InProgress()) {
        opcode = Stm32Ota_Request(raw + HEADER_SIZE, &payload);
    } else
#endif
    {
        memcpy(raw + HEADER_SIZE, link.snapshot.printer_id, payload);
    }
    uint16_t sequence = (uint16_t)(link.sequence + 1u);
    if (sequence == 0) {
        sequence = 1;
    }
    raw[0] = PROTOCOL_VERSION;
    raw[1] = opcode;
    Write16(raw + 2, sequence);
    Write16(raw + 4, payload);
    Write16(raw + HEADER_SIZE + payload, Crc16(raw, HEADER_SIZE + payload));
    const size_t size = Encode(raw, HEADER_SIZE + payload + CRC_SIZE, frame);
    if (!link.write(frame, size)) {
        if (++link.send_attempts >= SEND_ATTEMPTS) {
#if defined(STM32_OTA)
            if (Stm32Ota_InProgress()) {
                Stm32Ota_Timeout();
            }
#endif
            LinkTimedOut(now);
        } else {
            link.due = now + SEND_RETRY_MS;
        }
        return;
    }
    link.send_attempts = 0;
    link.sequence = sequence;
    link.pending = opcode;
    link.deadline = now + (opcode == HEALTH || opcode == PRINTER_GET ? HTTP_TIMEOUT_MS : HELLO_TIMEOUT_MS);
}

const PrinterLinkSnapshot *PrinterLink_Get(void)
{
    return &link.snapshot;
}

uint32_t PrinterLink_Revision(void)
{
    return link.revision;
}
