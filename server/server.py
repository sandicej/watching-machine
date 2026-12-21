"""Receives photos from the ESP32 and stores them with a timestamp in the name.

Run:  python3 server.py
Photos are saved to ./photos/YYYY-MM-DD/YYYYMMDD_HHMMSS.jpg
Standard library only, nothing to install.
"""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from datetime import datetime
from pathlib import Path
import os

PHOTO_DIR = Path(os.environ.get("PHOTO_DIR", "photos"))
PORT = int(os.environ.get("PORT", "8099"))
MAX_BYTES = 5 * 1024 * 1024  # reject uploads larger than 5 MB


class Handler(BaseHTTPRequestHandler):
    def do_POST(self):
        if self.path != "/upload":
            self.send_error(404)
            return
        length = int(self.headers.get("Content-Length", 0))
        if length <= 0 or length > MAX_BYTES:
            self.send_error(400, "invalid size")
            return
        data = self.rfile.read(length)
        if not data.startswith(b"\xff\xd8"):  # JPEG header
            self.send_error(400, "not a JPEG")
            return

        now = datetime.now()
        folder = PHOTO_DIR / now.strftime("%Y-%m-%d")
        folder.mkdir(parents=True, exist_ok=True)
        path = folder / now.strftime("%Y%m%d_%H%M%S.jpg")
        path.write_bytes(data)
        print(f"saved {path} ({len(data)} bytes)")

        self.send_response(200)
        self.end_headers()
        self.wfile.write(b"ok")

    def log_message(self, *args):
        pass  # no per-request log, the print above is enough


if __name__ == "__main__":
    PHOTO_DIR.mkdir(parents=True, exist_ok=True)
    print(f"Listening on port {PORT}, saving to {PHOTO_DIR.resolve()}")
    ThreadingHTTPServer(("0.0.0.0", PORT), Handler).serve_forever()
