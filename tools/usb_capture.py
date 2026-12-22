"""Fetch photos from the ESP32 over USB serial (firmware: usb_capture/).

Usage (PlatformIO's Python already has pyserial):
    python tools/usb_capture.py COM5                # save one photo every 30 s
    python tools/usb_capture.py COM5 --interval 0   # as fast as possible

Every photo overwrites photos/latest.jpg (open it in VS Code to check the framing;
the preview refreshes when the file changes). Photos taken every --interval seconds
are also kept in photos/YYYY-MM-DD/YYYYMMDD_HHMMSS.jpg, the same layout as the server.
"""
import argparse
import time
from datetime import datetime
from pathlib import Path

import serial

MAX_BYTES = 5 * 1024 * 1024


def open_port(port, baud):
    ser = serial.Serial()
    ser.port = port
    ser.baudrate = baud
    ser.timeout = 10
    # Keep DTR/RTS low so opening the port does not reset the board
    ser.dtr = False
    ser.rts = False
    ser.open()
    return ser


def decode_line(line):
    """Board log line as plain ASCII; boot ROM output at another baud rate turns into '?'."""
    return line.decode("ascii", errors="replace").replace("\ufffd", "?").strip()


def wait_ready(ser, seconds=5):
    """Print the board's boot messages for a few seconds, if any."""
    end = time.time() + seconds
    ser.timeout = 0.5
    while time.time() < end:
        line = ser.readline()
        if line:
            text = decode_line(line)
            if text and text.strip("? "):
                print(f"[board] {text}")
            if text == "READY":
                break
    ser.timeout = 10


def fetch_photo(ser):
    ser.reset_input_buffer()
    ser.write(b"c")
    while True:
        line = ser.readline()
        if not line:
            raise TimeoutError("no reply from the board")
        text = decode_line(line)
        if text.startswith("FRAME "):
            length = int(text.split()[1])
            if not 0 < length <= MAX_BYTES:
                raise ValueError(f"bad frame length {length}")
            data = ser.read(length)
            if len(data) != length:
                raise TimeoutError(f"got {len(data)} of {length} bytes")
            if not data.startswith(b"\xff\xd8"):
                raise ValueError("not a JPEG")
            return data
        if text:
            print(f"[board] {text}")
            if text.startswith("ERROR"):
                raise RuntimeError(text)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("port", help="serial port, e.g. COM5")
    ap.add_argument("--baud", type=int, default=921600, help="must match BAUD in the firmware")
    ap.add_argument("--interval", type=float, default=30, help="seconds between kept photos (0 = keep every photo)")
    ap.add_argument("--out", default="photos", help="output folder")
    args = ap.parse_args()

    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    latest = out / "latest.jpg"

    ser = open_port(args.port, args.baud)
    print(f"Connected to {args.port}, press Ctrl+C to stop")
    wait_ready(ser)

    last_kept = 0.0
    while True:
        try:
            t0 = time.time()
            data = fetch_photo(ser)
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
            print(msg)
        except (TimeoutError, ValueError, RuntimeError) as e:
            print(f"Error: {e}, retrying")
            time.sleep(2)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        pass
