"""Verify HTTPS against the fixture, feeding its response bytes to the firmware parser."""

import socket
import ssl
import subprocess
import sys
import tempfile
import threading
from pathlib import Path

from mock_goprint import DEVICE_KEY, make_server


def receive(port, trust, path, key="", hostname="localhost"):
    with socket.create_connection(("127.0.0.1", port), timeout=3) as tcp:
        with trust.wrap_socket(tcp, server_hostname=hostname) as tls:
            auth = f"X-Printer-Device-Key: {key}\r\n" if key else ""
            tls.sendall((f"GET {path} HTTP/1.0\r\nHost: localhost\r\n{auth}\r\n").encode("ascii"))
            with tls.makefile("rb") as response:
                return response.read()


def assert_rejected(action):
    try:
        action()
    except ssl.SSLCertVerificationError:
        return
    raise AssertionError("Expected certificate verification to fail")


def check(exe, openssl):
    with tempfile.TemporaryDirectory(prefix="esp12f-https-") as temporary:
        cert = Path(temporary) / "fixture.pem"
        key = Path(temporary) / "fixture.key"
        config = Path(temporary) / "openssl.cnf"
        config.write_text("[req]\ndistinguished_name=dn\n[dn]\n", encoding="ascii")
        subprocess.run(
            [openssl, "req", "-config", str(config), "-x509", "-newkey", "ec",
             "-pkeyopt", "ec_paramgen_curve:prime256v1",
             "-nodes", "-keyout", str(key), "-out", str(cert), "-days", "1", "-subj", "/CN=localhost",
             "-addext", "subjectAltName=DNS:localhost"],
            check=True, stdout=subprocess.DEVNULL,
        )
        trust = ssl.create_default_context(cafile=str(cert))
        with make_server("127.0.0.1", 0, cert, key) as server:
            thread = threading.Thread(target=server.serve_forever, daemon=True)
            thread.start()
            try:
                port = server.server_port

                def expect(path, expected, printer_id=None, device_key=""):
                    response = receive(port, trust, path, device_key)
                    args = [exe, "--http"]
                    if printer_id is not None:
                        args.append(printer_id)
                    result = subprocess.run(args, input=response, capture_output=True, check=True)
                    assert result.stdout.decode().strip() == expected, path

                expect("/health", "0 0 0")
                for printer, expected in [("sast-printer", "0 2 2"), ("sast-color-printer", "0 1 1")]:
                    expect(f"/api/device/v1/printers/{printer}/snapshot", expected, printer, DEVICE_KEY)
                expect("/api/device/v1/printers/sast-printer/snapshot", "3 0 0", "sast-printer", "wrong")
                assert_rejected(lambda: receive(port, ssl.create_default_context(), "/health"))
                assert_rejected(lambda: receive(port, trust, "/health", hostname="wrong.example"))
            finally:
                server.shutdown()
                thread.join()
    print("PASS: local TLS 1.2 fixture, both snapshots, unauthorized request, wrong CA and wrong hostname")


if __name__ == "__main__":
    check(*sys.argv[1:])
