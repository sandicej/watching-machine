// Washing machine display photo capture
// ESP32-S3 N16R8 + OV3660
//
// What it does:
//  - takes a JPEG photo every CAPTURE_INTERVAL_MS
//  - sends it via HTTP POST to the collection server (see server/server.py)
//  - serves http://<esp-ip>/photo to check the framing while mounting the camera
//
// Build with PlatformIO (see platformio.ini) or Arduino IDE with Espressif's "esp32" core
// (board: ESP32S3 Dev Module, PSRAM: "OPI PSRAM", Flash Size: 16MB).

#include "esp_camera.h"
#include <WiFi.h>
#include <HTTPClient.h>
#include <WebServer.h>

// ---------- CONFIGURATION ----------
// Wi-Fi and server address live in secrets.h (copy secrets.example.h)
#include "secrets.h"
const char* WIFI_SSID     = WIFI_SSID_VALUE;
const char* WIFI_PASSWORD = WIFI_PASSWORD_VALUE;
const char* UPLOAD_URL    = UPLOAD_URL_VALUE;
const unsigned long CAPTURE_INTERVAL_MS = 30000;  // one photo every 30 seconds

// Resolution: QXGA = 2048x1536, the OV3660 maximum.
// Needed to get enough pixels on both the digits and the dial in one frame.
const framesize_t FRAME_SIZE = FRAMESIZE_QXGA;
const int JPEG_QUALITY = 10;  // 0-63, lower = higher quality

// ---------- CAMERA PINS ----------
// WARNING: these depend on the board. These match "ESP32-S3-EYE" /
// "Freenove ESP32-S3-WROOM CAM" boards. Check your board's schematic.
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

WebServer server(80);
unsigned long lastCapture = 0;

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

void uploadPhoto() {
  camera_fb_t* fb = capture();
  if (!fb) { Serial.println("Capture failed"); return; }

  HTTPClient http;
  http.begin(UPLOAD_URL);
  http.addHeader("Content-Type", "image/jpeg");
  int code = http.POST(fb->buf, fb->len);
  Serial.printf("Photo %u bytes -> HTTP %d\n", fb->len, code);
  http.end();
  esp_camera_fb_return(fb);
}

void handlePhoto() {
  camera_fb_t* fb = capture();
  if (!fb) { server.send(500, "text/plain", "capture failed"); return; }
  server.sendHeader("Cache-Control", "no-store");
  server.send_P(200, "image/jpeg", (const char*)fb->buf, fb->len);
  esp_camera_fb_return(fb);
}

void setup() {
  Serial.begin(115200);
  delay(500);

  if (!psramFound()) Serial.println("WARNING: PSRAM not found, check board settings");
  if (!initCamera()) { delay(5000); ESP.restart(); }

  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  while (WiFi.status() != WL_CONNECTED) { delay(500); Serial.print("."); }
  Serial.printf("\nConnected: http://%s/photo\n", WiFi.localIP().toString().c_str());

  server.on("/photo", handlePhoto);
  server.begin();
}

void loop() {
  server.handleClient();

  if (WiFi.status() != WL_CONNECTED) { WiFi.reconnect(); delay(1000); return; }

  if (millis() - lastCapture >= CAPTURE_INTERVAL_MS) {
    lastCapture = millis();
    uploadPhoto();
  }
}
