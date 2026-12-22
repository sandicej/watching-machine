"""Fetch photos from the ESP32 over Wi-Fi by downloading http://<esp-ip>/photo.

Use this when the board cannot reach the PC (different network, firewall) but the
PC can reach the board. Works with the photo_capture/ firmware. Standard library only.

Usage:
    python tools/pull_capture.py 192.168.1.50                # keep one photo every 30 s
    python tools/pull_capture.py 192.168.1.50 --interval 0   # keep every photo

Every photo overwrites photos/latest.jpg (open it in VS Code to check the framing).
Photos taken every --interval seconds are also kept in photos/YYYY-MM-DD/YYYYMMDD_HHMMSS.jpg,
the same layout as the server.
"""
import argparse
import time
import urllib.request
from datetime import datetime
from pathlib import Path


def fetch_photo(host, timeout=20):
    with urllib.request.urlopen(f"http://{host}/photo", timeout=timeout) as r:
        data = r.read()
    if not data.startswith(b"\xff\xd8"):
        raise ValueError("not a JPEG")
    return data


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("host", help="board IP address, printed on the serial port at boot")
    ap.add_argument("--interval", type=float, default=30, help="seconds between kept photos (0 = keep every photo)")
    ap.add_argument("--out", default="photos", help="output folder")
    args = ap.parse_args()

    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    latest = out / "latest.jpg"
    print(f"Fetching from http://{args.host}/photo, press Ctrl+C to stop")

    last_kept = 0.0
    while True:
        try:
            t0 = time.time()
            data = fetch_photo(args.host)
            latest.write_bytes(data)
            msg = f"{len(data) // 1024} KB in {time.time() - t0:.1f} s"
            if time.time() - last_kept >= args.interval:
                last_kept = time.time()
                now = datetime.now()
                day = out / now.strftime("%Y-%m-%d")
                day.mkdir(exist_ok=True)
                path = day / now.strftime("%Y%m%d_%H%M%S.jpg")
                path.write_bytes(data)
                msg += f" -> saved {path}"
            print(msg, flush=True)
        except Exception as e:  # network hiccups: report and keep going
            print(f"Error: {e}, retrying", flush=True)
            time.sleep(2)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        pass
