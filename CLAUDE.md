# watching-machine

An ESP32-S3 with a camera reads the display of an Electrolux washing machine (not connected, no Wi-Fi/app)
and sends status and remaining time to Home Assistant. Reading must happen **on the ESP32-S3**
with a small trained model (TinyML), not in the cloud.

**All code, comments, identifiers and docs in English.** Talk to the user in English.

## Hardware
- ESP32-S3 N16R8 (16 MB flash, 8 MB OPI PSRAM)
- OV3660 camera (max 2048x1536, JPEG; PSRAM required at this resolution)
- Camera pins in the firmware follow the ESP32-S3-EYE / Freenove ESP32-S3 CAM mapping, **to be verified**
  on the actual board (on boot, serial must print `Sensor PID: 0x3660`)
- Home NAS with Docker, running the photo collection server

## Washing machine display (from real photos)
- Blue backlit segment display behind dark reflective glass (reflection must be minimized by the mount)
- **Digits have fixed positions**: each digit always uses the same cell; "1" only lights the right segments
- Unlit segments are faintly visible (ghost "8"): the model must tell lit from unlit
- Fields: temperature (e.g. 40°, 30°), spin (1000, 800, 600), load in kg (7.0, 3.0, 1.5), time
- Time field states:
  - `H:MM` = remaining time while washing (e.g. 3:14, 0:14)
  - `Nh` + clock icon = delayed start (countdown in hours; not yet known if it updates every hour)
  - `0:00` = end of cycle
  - `:0` = delayed start just disabled, transient: can be ignored
  - off
- Lit bars above the buttons = active options (Prewash, Stains, Extra rinse, Softer, Easy iron)
- Temperature, spin, kg and options **don't change during the cycle**: read once at start, then only read time
- Program dial with a black notch, 14 positions: Eco 40-60, Cotton, Synthetics, Delicates, Quick 14',
  Rinse, Spin/Drain, Denim, Outdoor, Sport, Wool, Silk, Duvet, Steam Anti-Allergy.
  The dial is not lit: in the dark it needs light (possibly an LED on only during capture; watch reflections on the glass)

## Chosen approach
1. Locate the display in the frame (robust to small camera shifts), then crop the regions of interest
2. Small model that outputs 0-9 or blank for each digit cell, plus the mode of the time field
3. Training with augmentation (shifts, small rotations, brightness, blur) so it doesn't depend on exact position
4. Sanity check: remaining time can only decrease one minute at a time; inconsistent readings are discarded
5. The training dataset must come **from the S3 camera**, not from phone photos

## Status
- [x] Photo capture firmware (`photo_capture/`, PlatformIO or Arduino IDE): QXGA photo every 30 s POSTed to the server;
      `http://<esp-ip>/photo` shows live framing. Builds with PlatformIO; not yet tested on hardware
- [x] Collection server (`server/server.py` + `docker-compose.yml`): saves to `photos/YYYY-MM-DD/YYYYMMDD_HHMMSS.jpg`. Tested
- [ ] Labelling tool (semi-automatic: time decreases one minute at a time)
- [ ] Display detection + region cropping
- [ ] Model training (Python on PC)
- [ ] Conversion and on-device inference on ESP32-S3
- [ ] Home Assistant integration (e.g. MQTT)
- [ ] 3D-printed mount (Bambu Lab P1S available)

## Working preferences
- Don't assume: verify (docs, datasheets) before stating facts
