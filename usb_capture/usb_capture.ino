// Washing machine display photo capture over USB serial (no Wi-Fi)
// ESP32-S3 N16R8 + OV3660
//
// For experimenting without a server: tools/usb_capture.py on the PC asks for
// photos over the board's UART USB port and saves them.
//
// Protocol (PC -> board): 'c' = capture one JPEG.
// Reply: a line "FRAME <length>\n" followed by <length> raw JPEG bytes.
// Any other line the board prints is a log message.
//
// Build with PlatformIO (see platformio.ini) or Arduino IDE with Espressif's "esp32" core
// (board: ESP32S3 Dev Module, PSRAM: "OPI PSRAM", Flash Size: 16MB, USB CDC On Boot: Disabled).

#include "esp_camera.h"

// Must match tools/usb_capture.py --baud
const unsigned long BAUD = 921600;

// Resolution: QXGA = 2048x1536, the OV3660 maximum.
const framesize_t FRAME_SIZE = FRAMESIZE_QXGA;
const int JPEG_QUALITY = 10;  // 0-63, lower = higher quality

// ---------- CAMERA PINS ----------
// Same as photo_capture.ino. WARNING: these depend on the board. These match
// "ESP32-S3-EYE" / "Freenove ESP32-S3-WROOM CAM" boards. Check your board's schematic.
#define PWDN_GPIO_NUM  -1
#define RESET_GPIO_NUM -1
#define XCLK_GPIO_NUM  15
#define SIOD_GPIO_NUM   4
#define SIOC_GPIO_NUM   5
#define Y9_GPIO_NUM    16
#define Y8_GPIO_NUM    17
#define Y7_GPIO_NUM    18
#define Y6_GPIO_NUM    12
#define Y5_GPIO_NUM    10
#define Y4_GPIO_NUM     8
#define Y3_GPIO_NUM     9
#define Y2_GPIO_NUM    11
#define VSYNC_GPIO_NUM  6
#define HREF_GPIO_NUM   7
#define PCLK_GPIO_NUM  13

bool cameraOk = false;

bool initCamera() {
  camera_config_t c = {};
  c.ledc_channel = LEDC_CHANNEL_0;
  c.ledc_timer   = LEDC_TIMER_0;
  c.pin_d0 = Y2_GPIO_NUM;  c.pin_d1 = Y3_GPIO_NUM;
  c.pin_d2 = Y4_GPIO_NUM;  c.pin_d3 = Y5_GPIO_NUM;
  c.pin_d4 = Y6_GPIO_NUM;  c.pin_d5 = Y7_GPIO_NUM;
  c.pin_d6 = Y8_GPIO_NUM;  c.pin_d7 = Y9_GPIO_NUM;
  c.pin_xclk = XCLK_GPIO_NUM;
  c.pin_pclk = PCLK_GPIO_NUM;
  c.pin_vsync = VSYNC_GPIO_NUM;
  c.pin_href = HREF_GPIO_NUM;
  c.pin_sccb_sda = SIOD_GPIO_NUM;
  c.pin_sccb_scl = SIOC_GPIO_NUM;
  c.pin_pwdn = PWDN_GPIO_NUM;
  c.pin_reset = RESET_GPIO_NUM;
  c.xclk_freq_hz = 20000000;
  c.pixel_format = PIXFORMAT_JPEG;   // QXGA requires JPEG + PSRAM
  c.frame_size = FRAME_SIZE;
  c.jpeg_quality = JPEG_QUALITY;
  c.fb_count = 1;
  c.fb_location = CAMERA_FB_IN_PSRAM;
  c.grab_mode = CAMERA_GRAB_LATEST;

  esp_err_t err = esp_camera_init(&c);
  if (err != ESP_OK) {
    Serial.printf("Camera init failed: 0x%x\n", err);
    return false;
  }

  sensor_t* s = esp_camera_sensor_get();
  Serial.printf("Sensor PID: 0x%x\n", s->id.PID);  // OV3660 = 0x3660
  // If the image is upside down or mirrored, change these:
  s->set_vflip(s, 0);
  s->set_hmirror(s, 0);
  return true;
}

camera_fb_t* capture() {
  // The first frame after a pause may have stale exposure: discard it
  camera_fb_t* fb = esp_camera_fb_get();
  if (fb) esp_camera_fb_return(fb);
  return esp_camera_fb_get();
}

void sendPhoto() {
  if (!cameraOk) { Serial.println("ERROR camera not initialised"); return; }
  camera_fb_t* fb = capture();
  if (!fb) { Serial.println("ERROR capture failed"); return; }
  Serial.printf("FRAME %u\n", fb->len);
  Serial.write(fb->buf, fb->len);
  Serial.flush();
  esp_camera_fb_return(fb);
}

void setup() {
  Serial.begin(BAUD);
  delay(500);
  Serial.println();
  if (!psramFound()) Serial.println("WARNING: PSRAM not found, check board settings");
  cameraOk = initCamera();
  Serial.println(cameraOk ? "READY" : "ERROR camera init failed, check the camera pins");
}

void loop() {
  if (Serial.available()) {
    char cmd = Serial.read();
    if (cmd == 'c') sendPhoto();
  }
}
