# watching-machine

An ESP32-S3 with a camera reads the display of an Electrolux washing machine (not connected, no Wi-Fi/app)
and sends status and remaining time to Home Assistant. Reading must happen **on the ESP32-S3**
with a small trained model (TinyML), not in the cloud.

**All code, comments, identifiers and docs in English.** Talk to the user in English.

## Hardware
- ESP32-S3 N16R8 (16 MB flash, 8 MB OPI PSRAM)
- OV3660 camera (max 2048x1536, JPEG; PSRAM required at this resolution)
- The OV3660 module outputs a mirrored image by default: firmware sets hmirror=1
- Camera and SD pins follow the ESP32-S3-EYE / Freenove ESP32-S3 CAM mapping: verified on the board
  (serial prints `Sensor PID: 0x3660`, SD card mounts in 1-bit mode on CMD 38 / CLK 39 / D0 40)
- 16 GB microSD card (FAT32) in the board's slot, stores the training photos
- No NAS. A Home Assistant server will exist later (for the integration step).
  **For now the scope is the device only**: no server-side components

## Washing machine display (from real photos)
- Blue backlit segment display behind dark reflective glass (reflection must be minimized by the mount)
- **Digits have fixed positions**: each digit always uses the same cell; "1" only lights the right segments
- The display is **multiplexed**: the camera needs a fixed manual exposure (500, gain 0 on the OV3660)
  to catch every segment; shorter = missing segments + green line noise, longer = segments bloom.
  Auto exposure is wrong here: the backlit display's brightness never changes with the room light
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
- [x] Photo capture firmware (`photo_capture/`, PlatformIO or Arduino IDE): QXGA photo every 30 s saved to the SD card
      (`/YYYY-MM-DD/YYYYMMDD_HHMMSS.jpg`, clock from NTP over Wi-Fi; `/nosync/` if no clock);
      `http://<esp-ip>/` shows a self-refreshing live view + last saved photo;
      `/gallery` browses and deletes photos on the card; camera settings on `/`, saved in NVS;
      OTA over HTTP (`/update`, `pio run -e ota -t upload`; espota fails because the board is on
      a separate routed subnet from the PC). Hostname `watching-machine`.
      Tested on hardware
- [x] Collection server (`server/server.py`): no longer used by the firmware (device-only scope)
- [ ] Labelling tool (semi-automatic: time decreases one minute at a time)
- [ ] Display detection + region cropping
- [ ] Model training (Python on PC)
- [ ] Conversion and on-device inference on ESP32-S3
- [ ] Home Assistant integration (e.g. MQTT)
- [ ] 3D-printed mount (Bambu Lab P1S available)

## Working preferences
- Don't assume: verify (docs, datasheets) before stating facts
