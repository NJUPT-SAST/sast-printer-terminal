"""Small HTTPS fixture for the bridge. It never contacts CUPS or GoPrint."""

import argparse
import json
import ssl
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer


DEVICE_KEY = "bridge-fixture-key"
PRINTERS = {
    "sast-printer": ("processing", True),
    "sast-color-printer": ("idle", False),
}


class Fixture(BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path == "/health":
            self.reply(200, {"status": "healthy"})
            return

        prefix = "/api/device/v1/printers/"
        suffix = "/snapshot"
        if not self.path.startswith(prefix) or not self.path.endswith(suffix):
            self.reply(404, {"error": "not_found"})
            return
        if self.headers.get("X-Printer-Device-Key") != DEVICE_KEY:
            self.reply(401, {"error": "invalid_device_key"})
            return
        printer_id = self.path[len(prefix):-len(suffix)]
        if printer_id not in PRINTERS:
            self.reply(403, {"error": "printer_not_authorized"})
            return
        state, accepting = PRINTERS[printer_id]
        self.reply(200, {
            "printer_id": printer_id,
            "queue": {
                "available": True,
                "active_count": 20,
                "jobs": [{"id": i, "title": "联调示例.pdf", "state": "pending"} for i in range(1, 21)],
            },
            "status": {"available": True, "state": state, "accepting_jobs": accepting},
        })

    def reply(self, status, document):
        payload = json.dumps(document, ensure_ascii=False).encode()
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(payload)))
        self.end_headers()
        self.wfile.write(payload)

    def log_message(self, *_):
        pass


def make_server(bind, port, cert, key):
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.minimum_version = ssl.TLSVersion.TLSv1_2
    context.maximum_version = ssl.TLSVersion.TLSv1_2
    context.load_cert_chain(cert, key)
    server = ThreadingHTTPServer((bind, port), Fixture)
    server.socket = context.wrap_socket(server.socket, server_side=True)
    return server


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bind", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=8443)
    parser.add_argument("--cert", required=True)
    parser.add_argument("--key", required=True)
    args = parser.parse_args()
    with make_server(args.bind, args.port, args.cert, args.key) as fixture:
        print(f"GoPrint HTTPS fixture on {args.bind}:{args.port}", flush=True)
        try:
            fixture.serve_forever()
        except KeyboardInterrupt:
            pass
