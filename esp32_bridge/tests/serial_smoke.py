"""Send STM32 protocol frames to the ESP32 USB fixture."""
import argparse
import binascii
import struct
import time

import serial


def packet(sequence, opcode, payload=b""):
    raw = struct.pack("<BBHH", 1, opcode, sequence, len(payload)) + payload
    raw += struct.pack("<H", binascii.crc_hqx(raw, 0xFFFF))
    return b"".join(bytes((len(part) + 1,)) + part for part in raw.split(b"\0")) + b"\0"


def reply(encoded):
    raw = bytearray()
    while encoded:
        count = encoded[0]
        if not 1 <= count <= len(encoded):
            return None
        raw += encoded[1:count]
        encoded = encoded[count:]
        if encoded:
            raw.append(0)
    if len(raw) < 8:
        return None
    version, opcode, sequence, size = struct.unpack_from("<BBHH", raw)
    crc = struct.unpack_from("<H", raw, len(raw) - 2)[0]
    if version != 1 or size > 96 or size != len(raw) - 8 or binascii.crc_hqx(raw[:-2], 0xFFFF) != crc:
        return None
    return sequence, opcode, bytes(raw[6:-2])


def exchange(port, sequence, opcode, payload=b"", timeout=8):
    frame = packet(sequence, opcode, payload)
    port.write(b"\0" + frame[:3])
    time.sleep(0.015)
    port.write(frame[3:])
    deadline = time.monotonic() + timeout
    encoded = bytearray()
    while time.monotonic() < deadline:
        for byte in port.read(64):
            if byte == 0:
                if 0 < len(encoded) <= 105:
                    response = reply(encoded)
                    if response and response[:2] == (sequence, opcode | 0x80):
                        return response[2]
                encoded.clear()
            elif len(encoded) <= 105:
                encoded.append(byte)
    raise TimeoutError(f"no reply for opcode 0x{opcode:02x}, seq {sequence}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port")
    parser.add_argument("--expect-printers", action="store_true")
    parser.add_argument("--boot-factory", action="store_true",
                        help="switch an OTA-slot USB fixture to the installed factory image")
    args = parser.parse_args()
    port = serial.Serial(baudrate=38400, timeout=0.3)
    port.port = args.port
    port.dtr = False
    port.rts = False
    with port:
        port.reset_input_buffer()
        if args.boot_factory:
            if exchange(port, 16, 0x7E, b"BOOT", timeout=3) != b"\x00":
                raise RuntimeError("factory handoff rejected")
            print("Factory firmware selected")
            return
        damaged = bytearray(packet(10, 1))
        damaged[-2] ^= 1
        port.write(damaged + b"A" * 120 + b"\0")
        hello = exchange(port, 11, 1, timeout=2)
        if hello not in (b"\x00", b"\x01"):
            raise RuntimeError(f"invalid HELLO payload {hello.hex()}")
        print(f"HELLO: {'Wi-Fi connected' if hello[0] else 'Wi-Fi offline'}")
        print(f"HEALTH: {exchange(port, 12, 2).hex()}")
        for seq, printer in enumerate((b"sast-printer", b"sast-color-printer"), 13):
            result = exchange(port, seq, 3, printer)
            print(f"{printer.decode()}: {result.hex()}")
            if args.expect_printers and (len(result) != 4 or result[0] != 0):
                raise RuntimeError(f"printer query failed: {result.hex()}")
        print(f"STM32 OTA manifest: {exchange(port, 15, 0x10).hex()}")


if __name__ == "__main__":
    main()
