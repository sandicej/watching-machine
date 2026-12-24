# watching-machine

**A camera that watches your washing machine, so you don't have to.**

An ESP32-S3 with a camera reads the display of a non-connected washing machine and sends
the remaining time, program and options to Home Assistant. The reading runs **on the
device** with a small neural network: no cloud, no internet, no subscription.

> 🚧 **Work in progress.** Data collection works; the model is being built.
> See [Roadmap](#roadmap).

## Why

My washing machine has no Wi-Fi and no app. I wanted to know when the wash is done without
walking to the bathroom, and without opening the machine or touching its electronics.

A camera pointed at the display is the least invasive option. Reading a segment display
"by hand" with fixed crops breaks as soon as the camera moves a millimetre, so the
reading is done by a model trained to tolerate small shifts, lighting changes and
reflections.

## What it reads

| Field | Example | Notes |
|---|---|---|
| Time remaining | `3:14`, `0:14` | Read continuously during the cycle |
| Delayed start | `3h` + clock icon | Countdown in hours |
| End of cycle | `0:00` | |
| Temperature | `40°` | Read once at start |
| Spin speed | `1000` | Read once at start |
| Load | `7.0 kg` | Estimated by the machine |
| Options | Prewash, Extra rinse… | Lit bars above the buttons |
| Program | Cotton, Eco 40-60… | Position of the dial (14 positions) |

## How it works

```
OV3660 camera ──> ESP32-S3 ──> find display ──> crop regions ──> tiny CNN ──> sanity check ──> Home Assistant
```

1. **Find the display** in the frame, so small camera movements don't break anything
2. **Crop the regions**: time, temperature, spin, load, options, dial
3. **Classify each digit cell** (`0–9` or blank) and the mode of the time field. The
   display has fixed digit positions, so this is a per-cell problem
4. **Sanity check**: remaining time can only go down, one minute at a time; inconsistent
   readings are discarded
5. **Publish** to Home Assistant

### Training

- The dataset comes from **the device camera itself**, not from phone photos, so the model
  sees exactly what it will see in production
- Augmentation (shifts, small rotations, brightness, blur) makes the model robust to
  mounting imperfections
- Labelling is semi-automatic: during a cycle the time only decreases minute by minute,
  so most labels can be inferred from a few manual ones

## Hardware

- ESP32-S3 N16R8 (16 MB flash, 8 MB PSRAM)
- OV3660 camera (up to 2048×1536)
- 3D-printed mount
- 16 GB microSD card (FAT32) for the training photos

## Repository structure

```
photo_capture/   ESP32 firmware for data collection (photo every 30 s → SD card)
usb_capture/     ESP32 firmware that sends photos over the USB cable (no Wi-Fi, for experimenting)
tools/           PC scripts (usb_capture.py: saves photos sent by usb_capture/)
server/          Minimal Python server that stores uploaded photos by date (not used for now)
```

## Getting started (data collection)

1. Copy `photo_capture/secrets.example.h` to `photo_capture/secrets.h` and set Wi-Fi credentials
   (`secrets.h` is gitignored). Wi-Fi is optional: it sets the clock for file names and serves
   the framing page; without it photos are still saved
2. Insert a FAT32 microSD card
3. Check the camera and SD pins for your board
4. Connect the board's UART USB port and flash with PlatformIO:
   `cd photo_capture && pio run -t upload -t monitor`
   (or Arduino IDE: board `ESP32S3 Dev Module`, PSRAM `OPI PSRAM`, flash `16MB`)
5. Open `http://<esp-ip>/` (IP printed on the serial monitor) to aim the camera: the live view
   refreshes itself, and the last photo saved to the card is shown below it.
   `http://<esp-ip>/gallery` browses all photos on the card and can delete them.
   Camera settings (exposure, gain, quality...) are on the same page and saved on the board
7. Later updates go over Wi-Fi: set `upload_port` in `platformio.ini` to the board's IP, then
   `pio run -e ota -t upload` (or upload `firmware.bin` at `http://<esp-ip>/update`)
6. Photos are saved to the card as `/YYYY-MM-DD/YYYYMMDD_HHMMSS.jpg`: copy them to the PC

## Roadmap

- [x] Data collection firmware
- [x] Collection server
- [ ] Labelling tool
- [ ] Display detection and region cropping
- [ ] Model training
- [ ] On-device inference on ESP32-S3
- [ ] Home Assistant integration (MQTT)
- [ ] 3D-printed mount

## Tested on

An Electrolux washing machine with the SensiCare System display. The approach should
work with any appliance that has a segment display, after retraining.

## License

MIT
