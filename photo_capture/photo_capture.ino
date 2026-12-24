// Washing machine display photo capture
// ESP32-S3 N16R8 + OV3660
//
// What it does:
//  - takes a JPEG photo every CAPTURE_INTERVAL_MS
//  - saves it to the microSD card (FAT32) as /YYYY-MM-DD/YYYYMMDD_HHMMSS.jpg
//  - web page for aiming the camera (needs Wi-Fi):
//      http://<esp-ip>/       live view that refreshes itself, camera settings, last photo saved
//      http://<esp-ip>/photo  one fresh JPEG
//      http://<esp-ip>/last   the last photo saved to the SD card
//      http://<esp-ip>/gallery  browse and delete photos on the SD card
//      http://<esp-ip>/status   uptime, last reset reason, memory, SD, Wi-Fi
//      http://<esp-ip>/update   over-the-air firmware update (browser, or: pio run -e ota -t upload)
//
// Wi-Fi is optional: without it photos are still saved, but the clock is never set,
// so files go to /nosync/bootNNNN_SSSSSS.jpg (boot number + sequence) instead.
//
// Build with PlatformIO (see platformio.ini) or Arduino IDE with Espressif's "esp32" core
// (board: ESP32S3 Dev Module, PSRAM: "OPI PSRAM", Flash Size: 16MB).

#include "esp_camera.h"
#include <WiFi.h>
#include <WebServer.h>
#include <Update.h>
#include <esp_task_wdt.h>
#include <FS.h>
#include <SD_MMC.h>
#include <Preferences.h>
#include <time.h>
#include <vector>
#include <algorithm>

// ---------- CONFIGURATION ----------
// Wi-Fi credentials live in secrets.h (copy secrets.example.h)
#include "secrets.h"
#include "index_html.h"  // aiming web page
const char* WIFI_SSID     = WIFI_SSID_VALUE;
const char* WIFI_PASSWORD = WIFI_PASSWORD_VALUE;
// Optional OTA password: add  #define OTA_PASSWORD_VALUE "..."  to secrets.h, then log in
// to /update as "admin" (pio: set the OTA_PASSWORD environment variable on the PC).
// Without it anyone on the network can flash the board.
#ifdef OTA_PASSWORD_VALUE
const char* OTA_PASSWORD = OTA_PASSWORD_VALUE;
#else
const char* OTA_PASSWORD = "";
#endif
const unsigned long CAPTURE_INTERVAL_MS = 30000;  // one photo every 30 seconds

// Resolution: QXGA = 2048x1536, the OV3660 maximum.
// Needed to get enough pixels on both the digits and the dial in one frame.
const framesize_t FRAME_SIZE = FRAMESIZE_QXGA;
const int JPEG_QUALITY = 10;  // 0-63, lower = higher quality. Startup value: the saved
                              // "quality" camera setting (web page) overrides it

// Clock for file names, set via NTP when Wi-Fi is available.
// POSIX TZ string; "UTC0" = UTC. Example for Central Europe: "CET-1CEST,M3.5.0,M10.5.0/3"
const char* TIMEZONE   = "UTC0";
const char* NTP_SERVER = "pool.ntp.org";
// Name the board gives the router (DHCP), e.g. shown in OpenWrt instead of "esp32s3-XXXXXX".
// Letters, digits and "-" only.
const char* HOSTNAME   = "watching-machine";
const unsigned long WIFI_CONNECT_TIMEOUT_MS = 20000;  // then continue without Wi-Fi
// Reboot if the main loop is stuck this long, or after this many failed captures in a row
const int WDT_TIMEOUT_S = 30;
const int MAX_CAPTURE_FAILURES = 5;
const uint64_t SD_MIN_FREE_BYTES = 10ULL * 1024 * 1024;  // stop writing below this

// ---------- SD CARD PINS ----------
// 1-bit SD_MMC mode. These match the Freenove ESP32-S3-WROOM CAM / ESP32-S3-EYE.
// Check your board's schematic.
#define SD_MMC_CMD 38
#define SD_MMC_CLK 39
#define SD_MMC_D0  40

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
bool sdOk = false;
bool serverStarted = false;
uint32_t bootCount = 0;
uint32_t photoSeq = 0;
int captureFailures = 0;        // consecutive, reset by a good capture
uint32_t totalCaptureFailures = 0;
String lastSavedPath;  // last photo written to SD, served at /last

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
  // This OV3660 module outputs a mirrored image by default (text reads backwards)
  s->set_hmirror(s, 1);
  // Fixed manual exposure, no gain. The display is multiplexed: short exposures catch only
  // some segments (and show green line noise), long ones make segments bloom together.
  // 500 with gain 0 was tested on the real display. Auto exposure would shorten the exposure
  // when the room light comes on, while the backlit display's brightness never changes.
  s->set_exposure_ctrl(s, 0);
  s->set_aec_value(s, 500);
  s->set_gain_ctrl(s, 0);
  s->set_agc_gain(s, 0);
  // Flip, exposure, quality etc. are camera settings: see applySavedSettings()
  return true;
}

camera_fb_t* capture() {
  // The first frame after a pause may have stale exposure: discard it
  camera_fb_t* fb = esp_camera_fb_get();
  if (fb) esp_camera_fb_return(fb);
  fb = esp_camera_fb_get();
  if (fb) {
    captureFailures = 0;
  } else {
    totalCaptureFailures++;
    Serial.printf("Capture failed (%d in a row)\n", ++captureFailures);
    if (captureFailures >= MAX_CAPTURE_FAILURES) {
      Serial.println("Camera not responding, rebooting");
      delay(200);
      ESP.restart();
    }
  }
  return fb;
}

const char* resetReasonName(esp_reset_reason_t r) {
  switch (r) {
    case ESP_RST_POWERON:  return "power on";
    case ESP_RST_SW:       return "software restart";
    case ESP_RST_PANIC:    return "crash (panic)";
    case ESP_RST_INT_WDT:  return "interrupt watchdog";
    case ESP_RST_TASK_WDT: return "task watchdog (loop stuck)";
    case ESP_RST_WDT:      return "other watchdog";
    case ESP_RST_BROWNOUT: return "brownout (power supply too weak)";
    case ESP_RST_DEEPSLEEP:return "deep sleep";
    default:               return "other";
  }
}

// Appends one line per boot to /boot.log on the SD card
void logBoot() {
  if (!sdOk) return;
  File f = SD_MMC.open("/boot.log", FILE_APPEND);
  if (!f) return;
  f.printf("boot %lu: reset reason: %s\n", (unsigned long)bootCount, resetReasonName(esp_reset_reason()));
  f.close();
}

// ---------- CAMERA SETTINGS ----------
// Tunable from the web page, saved in flash (Preferences "camera"), applied at boot.
// Ranges from the esp32-camera OV3660 driver (sensors/ov3660.c).
// Order matters: auto exposure/gain must be switched off before manual values apply.
struct CamSetting {
  const char* key;    // Preferences key and form field name (max 15 chars)
  const char* label;
  int min, max;
  int (*get)(sensor_t*);
  int (*set)(sensor_t*, int);
};

const CamSetting CAM_SETTINGS[] = {
  {"quality",  "JPEG quality (lower = better, bigger files)", 4, 63,
   [](sensor_t* s) { return (int)s->status.quality; }, [](sensor_t* s, int v) { return s->set_quality(s, v); }},
  {"aec",      "Auto exposure (1 = on, 0 = manual)", 0, 1,
   [](sensor_t* s) { return (int)s->status.aec; }, [](sensor_t* s, int v) { return s->set_exposure_ctrl(s, v); }},
  {"ae_level", "Auto exposure level (with auto exposure)", -5, 5,
   [](sensor_t* s) { return (int)s->status.ae_level; }, [](sensor_t* s, int v) { return s->set_ae_level(s, v); }},
  {"aec_value","Manual exposure (with auto exposure off; capped by sensor)", 0, 3000,
   [](sensor_t* s) { return (int)s->status.aec_value; }, [](sensor_t* s, int v) { return s->set_aec_value(s, v); }},
  {"agc",      "Auto gain (1 = on, 0 = manual)", 0, 1,
   [](sensor_t* s) { return (int)s->status.agc; }, [](sensor_t* s, int v) { return s->set_gain_ctrl(s, v); }},
  {"agc_gain", "Manual gain (with auto gain off)", 0, 64,
   [](sensor_t* s) { return (int)s->status.agc_gain; }, [](sensor_t* s, int v) { return s->set_agc_gain(s, v); }},
  // OV3660 driver writes this raw into registers 0x3A18/0x3A19: gain x16 (6.4 fixed point)
  {"gainceil", "Auto gain ceiling, x16: 16 = 1x, 248 = 15.5x (sensor default); lower = less noise", 16, 1023,
   [](sensor_t* s) { return (int)s->status.gainceiling; },
   [](sensor_t* s, int v) { return s->set_gainceiling(s, (gainceiling_t)v); }},
  {"awb",      "Auto white balance (1 = on)", 0, 1,
   [](sensor_t* s) { return (int)s->status.awb; }, [](sensor_t* s, int v) { return s->set_whitebal(s, v); }},
  {"wb_mode",  "White balance mode (0 auto, 1 sunny, 2 cloudy, 3 office, 4 home)", 0, 4,
   [](sensor_t* s) { return (int)s->status.wb_mode; }, [](sensor_t* s, int v) { return s->set_wb_mode(s, v); }},
  {"bright",   "Brightness", -3, 3,
   [](sensor_t* s) { return (int)s->status.brightness; }, [](sensor_t* s, int v) { return s->set_brightness(s, v); }},
  {"contrast", "Contrast", -3, 3,
   [](sensor_t* s) { return (int)s->status.contrast; }, [](sensor_t* s, int v) { return s->set_contrast(s, v); }},
  {"saturation","Saturation", -4, 4,
   [](sensor_t* s) { return (int)s->status.saturation; }, [](sensor_t* s, int v) { return s->set_saturation(s, v); }},
  {"sharpness","Sharpness", -3, 3,
   [](sensor_t* s) { return (int)s->status.sharpness; }, [](sensor_t* s, int v) { return s->set_sharpness(s, v); }},
  {"denoise",  "Denoise", 0, 8,
   [](sensor_t* s) { return (int)s->status.denoise; }, [](sensor_t* s, int v) { return s->set_denoise(s, v); }},
  {"vflip",    "Flip vertically (1 = on)", 0, 1,
   [](sensor_t* s) { return (int)s->status.vflip; }, [](sensor_t* s, int v) { return s->set_vflip(s, v); }},
  {"hmirror",  "Mirror horizontally (1 = on)", 0, 1,
   [](sensor_t* s) { return (int)s->status.hmirror; }, [](sensor_t* s, int v) { return s->set_hmirror(s, v); }},
};
const size_t CAM_SETTINGS_COUNT = sizeof(CAM_SETTINGS) / sizeof(CAM_SETTINGS[0]);

void applySavedSettings() {
  sensor_t* s = esp_camera_sensor_get();
  Preferences prefs;
  prefs.begin("camera", false);  // read-write: creates the namespace on first boot
  for (size_t i = 0; i < CAM_SETTINGS_COUNT; i++) {
    const CamSetting& cs = CAM_SETTINGS[i];
    if (prefs.isKey(cs.key)) cs.set(s, constrain(prefs.getInt(cs.key), cs.min, cs.max));
  }
  prefs.end();
}

// Form rows for the web page, filled with the sensor's current values
String settingsForm() {
  sensor_t* s = esp_camera_sensor_get();
  String rows;
  for (size_t i = 0; i < CAM_SETTINGS_COUNT; i++) {
    const CamSetting& cs = CAM_SETTINGS[i];
    rows += "<tr><td>" + String(cs.label) + "</td><td><input type='number' name='" + cs.key +
            "' min='" + cs.min + "' max='" + cs.max + "' value='" + cs.get(s) + "'></td><td>" +
            cs.min + ".." + cs.max + "</td></tr>";
  }
  return rows;
}

// POST: applies and saves the submitted values; "reset" clears them and reboots
void handleSettings() {
  if (server.method() != HTTP_POST) { server.send(405, "text/plain", "use POST"); return; }
  Preferences prefs;
  prefs.begin("camera", false);
  if (server.hasArg("reset")) {
    prefs.clear();
    prefs.end();
    server.send(200, "text/html", "<meta http-equiv='refresh' content='15;url=/'>Defaults restored, rebooting...");
    delay(500);
    ESP.restart();
  }
  sensor_t* s = esp_camera_sensor_get();
  for (size_t i = 0; i < CAM_SETTINGS_COUNT; i++) {
    const CamSetting& cs = CAM_SETTINGS[i];
    if (!server.hasArg(cs.key)) continue;
    int v = constrain(server.arg(cs.key).toInt(), cs.min, cs.max);
    if (v == cs.get(s)) continue;  // only store what changed
    cs.set(s, v);
    prefs.putInt(cs.key, v);
    Serial.printf("Camera: %s = %d\n", cs.key, v);
  }
  prefs.end();
  server.sendHeader("Location", "/");
  server.send(303);
}

bool initSd() {
  if (!SD_MMC.setPins(SD_MMC_CLK, SD_MMC_CMD, SD_MMC_D0)) {
    Serial.println("SD: setPins failed");
    return false;
  }
  if (!SD_MMC.begin("/sdcard", true)) {  // true = 1-bit mode
    Serial.println("SD: mount failed (card missing or not FAT32?)");
    return false;
  }
  Serial.printf("SD: %llu MB total, %llu MB used\n",
                SD_MMC.totalBytes() / (1024 * 1024), SD_MMC.usedBytes() / (1024 * 1024));
  return true;
}

bool clockIsSet() {
  return time(nullptr) > 1700000000;  // after Nov 2023: NTP has synced
}

// Builds the folder and file path for a new photo
void photoPath(char* dir, size_t dirLen, char* path, size_t pathLen) {
  if (clockIsSet()) {
    time_t now = time(nullptr);
    struct tm t;
    localtime_r(&now, &t);
    strftime(dir, dirLen, "/%Y-%m-%d", &t);
    char name[32];
    strftime(name, sizeof(name), "%Y%m%d_%H%M%S.jpg", &t);
    snprintf(path, pathLen, "%s/%s", dir, name);
  } else {
    snprintf(dir, dirLen, "/nosync");
    snprintf(path, pathLen, "/nosync/boot%04lu_%06lu.jpg",
             (unsigned long)bootCount, (unsigned long)photoSeq);
  }
  photoSeq++;
}

bool savePhoto(const camera_fb_t* fb) {
  if (!sdOk) return false;
  if (SD_MMC.totalBytes() - SD_MMC.usedBytes() < SD_MIN_FREE_BYTES) {
    Serial.println("SD: card full, photo not saved");
    return false;
  }
  char dir[24], path[64];
  photoPath(dir, sizeof(dir), path, sizeof(path));
  if (!SD_MMC.exists(dir)) SD_MMC.mkdir(dir);

  File f = SD_MMC.open(path, FILE_WRITE);
  if (!f) { Serial.printf("SD: cannot open %s\n", path); return false; }
  size_t written = f.write(fb->buf, fb->len);
  f.close();
  if (written != fb->len) {
    Serial.printf("SD: short write %u/%u on %s\n", written, fb->len, path);
    return false;
  }
  Serial.printf("Saved %s (%u bytes)\n", path, fb->len);
  lastSavedPath = path;
  return true;
}

void takePhoto() {
  camera_fb_t* fb = capture();
  if (!fb) return;
  savePhoto(fb);
  esp_camera_fb_return(fb);
}

// Remembers a boot number in flash, so file names without a clock stay unique
void loadBootCount() {
  Preferences prefs;
  prefs.begin("capture", false);
  bootCount = prefs.getUInt("boot", 0) + 1;
  prefs.putUInt("boot", bootCount);
  prefs.end();
}

void handlePhoto() {
  camera_fb_t* fb = capture();
  if (!fb) { server.send(500, "text/plain", "capture failed"); return; }
  server.sendHeader("Cache-Control", "no-store");
  server.send_P(200, "image/jpeg", (const char*)fb->buf, fb->len);
  esp_camera_fb_return(fb);
}

void handleLast() {
  if (!sdOk || lastSavedPath.isEmpty()) {
    server.send(404, "text/plain", "no photo saved yet since boot");
    return;
  }
  File f = SD_MMC.open(lastSavedPath, FILE_READ);
  if (!f) { server.send(500, "text/plain", "cannot read " + lastSavedPath); return; }
  server.sendHeader("Cache-Control", "no-store");
  server.streamFile(f, "image/jpeg");
  f.close();
}


// ---------- GALLERY ----------
const int GALLERY_PAGE_SIZE = 60;

// Only plain paths on the card: no "..", must start with "/"
bool safePath(const String& p) {
  return p.startsWith("/") && p.length() > 1 && p.indexOf("..") < 0;
}

// Names (not full paths) of the entries in dir, newest first (names sort by time)
std::vector<String> listDir(const String& dir, bool wantDirs) {
  std::vector<String> names;
  File root = SD_MMC.open(dir);
  if (!root || !root.isDirectory()) return names;
  for (File f = root.openNextFile(); f; f = root.openNextFile()) {
    esp_task_wdt_reset();  // big folders take a while
    String name = f.name();
    int slash = name.lastIndexOf('/');
    if (slash >= 0) name = name.substring(slash + 1);
    bool isDir = f.isDirectory();
    f.close();
    if (name.startsWith(".") || name == "System Volume Information") continue;
    if (wantDirs ? isDir : (!isDir && name.endsWith(".jpg"))) names.push_back(name);
  }
  root.close();
  std::sort(names.begin(), names.end(), [](const String& a, const String& b) { return a > b; });
  return names;
}

void sendGalleryHead(const String& title) {
  server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server.send(200, "text/html", "");
  server.sendContent(
    "<!DOCTYPE html><html><head><meta charset='utf-8'>"
    "<meta name='viewport' content='width=device-width'><title>" + title + "</title><style>"
    "body{font-family:sans-serif;margin:8px;background:#111;color:#ddd}a{color:#8cf}"
    ".g{display:grid;grid-template-columns:repeat(auto-fill,minmax(240px,1fr));gap:8px}"
    ".g img{width:100%;aspect-ratio:4/3;background:#222}.g label{font-size:12px}"
    "button{margin:4px 0}"
    "</style></head><body><p><a href='/'>live view</a> | <a href='/gallery'>all days</a></p>"
    "<h3>" + title + "</h3>");
}

void handleGallery() {
  if (!sdOk) { server.send(503, "text/plain", "no SD card"); return; }
  String dir = server.arg("dir");

  if (dir.isEmpty()) {  // list of day folders
    sendGalleryHead("Photos on SD card");
    std::vector<String> dirs = listDir("/", true);
    if (dirs.empty()) server.sendContent("<p>No photos yet.</p>");
    server.sendContent("<ul>");
    for (const String& d : dirs) {
      server.sendContent("<li><a href='/gallery?dir=/" + d + "'>" + d + "</a></li>");
    }
    server.sendContent("</ul></body></html>");
    server.sendContent("");  // end of chunked response
    return;
  }

  if (!safePath(dir)) { server.send(400, "text/plain", "bad dir"); return; }
  std::vector<String> files = listDir(dir, false);
  int pages = max(1, (int)((files.size() + GALLERY_PAGE_SIZE - 1) / GALLERY_PAGE_SIZE));
  int page = constrain(server.arg("page").toInt(), 0, pages - 1);

  sendGalleryHead(dir + " (" + String(files.size()) + " photos, newest first)");
  String nav = "<p>";
  if (page > 0) nav += "<a href='/gallery?dir=" + dir + "&page=" + String(page - 1) + "'>&laquo; newer</a> ";
  nav += "page " + String(page + 1) + " / " + String(pages);
  if (page < pages - 1) nav += " <a href='/gallery?dir=" + dir + "&page=" + String(page + 1) + "'>older &raquo;</a>";
  nav += "</p>";

  // One form for the checkboxes: "delete selected" posts the ticked paths
  server.sendContent(
    nav + "<form method='post' action='/delete' onsubmit=\"return confirm('Delete the selected photos?')\">"
    "<input type='hidden' name='back' value='/gallery?dir=" + dir + "&page=" + String(page) + "'>"
    "<button>Delete selected</button><div class='g'>");
  size_t end = min(files.size(), (size_t)(page + 1) * GALLERY_PAGE_SIZE);
  for (size_t i = (size_t)page * GALLERY_PAGE_SIZE; i < end; i++) {
    String path = dir + "/" + files[i];
    String url = "/img?path=" + path;
    // loading=lazy: only photos scrolled into view are fetched
    server.sendContent("<div><a href='" + url + "' target='_blank'><img loading='lazy' src='" + url +
                       "'></a><label><input type='checkbox' name='f' value='" + path + "'> " +
                       files[i] + "</label></div>");
  }
  server.sendContent(
    "</div><button>Delete selected</button></form>" + nav +
    "<form method='post' action='/delete' onsubmit=\"return confirm('Delete ALL " + String(files.size()) +
    " photos in " + dir + "?')\"><input type='hidden' name='dir' value='" + dir + "'>"
    "<input type='hidden' name='back' value='/gallery'><button>Delete whole day</button></form>"
    "</body></html>");
  server.sendContent("");
}

void handleImg() {
  String path = server.arg("path");
  if (!sdOk || !safePath(path) || !path.endsWith(".jpg")) {
    server.send(400, "text/plain", "bad path");
    return;
  }
  File f = SD_MMC.open(path, FILE_READ);
  if (!f || f.isDirectory()) { server.send(404, "text/plain", "not found"); return; }
  server.sendHeader("Cache-Control", "max-age=86400");  // saved photos never change
  server.streamFile(f, "image/jpeg");
  f.close();
}

// POST only. Deletes the photos in every "f" field, or the whole folder in "dir"
void handleDelete() {
  if (server.method() != HTTP_POST) { server.send(405, "text/plain", "use POST"); return; }
  if (!sdOk) { server.send(503, "text/plain", "no SD card"); return; }
  int deleted = 0;
  for (int i = 0; i < server.args(); i++) {
    if (server.argName(i) != "f") continue;
    String path = server.arg(i);
    if (safePath(path) && path.endsWith(".jpg") && SD_MMC.remove(path)) deleted++;
  }
  String dir = server.arg("dir");
  if (safePath(dir)) {
    for (const String& name : listDir(dir, false)) {
      esp_task_wdt_reset();
      if (SD_MMC.remove(dir + "/" + name)) deleted++;
    }
    SD_MMC.rmdir(dir);  // only succeeds if nothing else is left in it
  }
  if (lastSavedPath.length() && !SD_MMC.exists(lastSavedPath)) lastSavedPath = "";
  Serial.printf("Deleted %d photos via web\n", deleted);
  String back = server.arg("back");
  server.sendHeader("Location", (back.startsWith("/") && !back.startsWith("//")) ? back : String("/gallery"));
  server.send(303);
}

void handleIndex() {
  String html = FPSTR(INDEX_HTML);
  html.replace("%SETTINGS%", settingsForm());
  html.replace("%LAST%", lastSavedPath.isEmpty() ? String("(none yet)") : lastSavedPath);
  server.send(200, "text/html", html);
}

// ---------- OTA UPDATE OVER HTTP ----------
// Plain HTTP upload (works across routed subnets, unlike espota which needs the board to
// connect back to the PC). The new firmware goes to the other OTA slot; on success the board
// reboots into it, on failure the running firmware stays.
bool otaAllowed() {
  return OTA_PASSWORD[0] == '\0' || server.authenticate("admin", OTA_PASSWORD);
}

void handleUpdatePage() {
  if (!otaAllowed()) return server.requestAuthentication();
  server.send(200, "text/html",
    "<!DOCTYPE html><meta charset='utf-8'><title>Firmware update</title>"
    "<body style='font-family:sans-serif;background:#111;color:#ddd'>"
    "<h3>Firmware update</h3><p>Upload .pio/build/esp32s3/firmware.bin</p>"
    "<form method='post' enctype='multipart/form-data'>"
    "<input type='file' name='firmware' accept='.bin'> <button>Upload</button></form>"
    "<p><a href='/' style='color:#8cf'>back</a></p>");
}

bool otaRejected = false;

void handleUpdateUpload() {
  HTTPUpload& up = server.upload();
  if (up.status == UPLOAD_FILE_START) {
    otaRejected = !otaAllowed();
    if (otaRejected) return;
    Serial.printf("OTA: receiving %s\n", up.filename.c_str());
    if (sdOk) { SD_MMC.end(); sdOk = false; }  // no photo writes while flashing
    if (!Update.begin(UPDATE_SIZE_UNKNOWN)) Update.printError(Serial);
  } else if (otaRejected) {
    return;
  } else if (up.status == UPLOAD_FILE_WRITE) {
    esp_task_wdt_reset();
    if (Update.write(up.buf, up.currentSize) != up.currentSize) Update.printError(Serial);
  } else if (up.status == UPLOAD_FILE_END) {
    if (Update.end(true)) Serial.printf("OTA: %u bytes written\n", up.totalSize);
    else Update.printError(Serial);
  } else if (up.status == UPLOAD_FILE_ABORTED) {
    Update.abort();
    Serial.println("OTA: upload aborted");
  }
}

void handleUpdateDone() {
  if (otaRejected) return server.requestAuthentication();
  bool ok = !Update.hasError() && Update.isFinished();
  server.send(ok ? 200 : 500, "text/plain",
              ok ? "Update OK, rebooting\n" : String("Update failed: ") + Update.errorString() + "\n");
  delay(500);
  ESP.restart();  // also remounts the SD card after a failed update
}

void handleStatus() {
  unsigned long s = millis() / 1000;
  char up[32];
  snprintf(up, sizeof(up), "%lud %02lu:%02lu:%02lu", s / 86400, (s / 3600) % 24, (s / 60) % 60, s % 60);
  String t = "uptime: " + String(up) +
    "\nboot number: " + bootCount +
    "\nlast reset reason: " + resetReasonName(esp_reset_reason()) +
    "\nfree heap: " + ESP.getFreeHeap() + " B, min since boot: " + ESP.getMinFreeHeap() + " B" +
    "\nfree PSRAM: " + ESP.getFreePsram() + " B" +
    "\nWi-Fi RSSI: " + WiFi.RSSI() + " dBm" +
    "\ncapture failures: " + totalCaptureFailures + " total, " + captureFailures + " in a row" +
    "\nlast saved: " + (lastSavedPath.isEmpty() ? String("(none yet)") : lastSavedPath) +
    "\nSD: " + (sdOk ? String((SD_MMC.totalBytes() - SD_MMC.usedBytes()) / (1024 * 1024)) + " MB free"
                      : String("not mounted")) +
    "\n\n/boot.log (last lines):\n";
  if (sdOk) {
    File f = SD_MMC.open("/boot.log", FILE_READ);
    if (f) {
      size_t size = f.size();
      if (size > 1500) f.seek(size - 1500);
      t += f.readString();
      f.close();
    }
  }
  server.send(200, "text/plain", t);
}

void setup() {
  Serial.begin(115200);
  delay(500);

  if (!psramFound()) Serial.println("WARNING: PSRAM not found, check board settings");
  if (!initCamera()) { delay(5000); ESP.restart(); }

  applySavedSettings();
  loadBootCount();
  sdOk = initSd();
  logBoot();
  Serial.printf("Reset reason: %s\n", resetReasonName(esp_reset_reason()));
  if (!sdOk) Serial.println("WARNING: no SD card, photos will not be saved");

  server.on("/", handleIndex);
  server.on("/photo", handlePhoto);
  server.on("/last", handleLast);
  server.on("/settings", handleSettings);
  server.on("/status", handleStatus);
  server.on("/update", HTTP_GET, handleUpdatePage);
  server.on("/update", HTTP_POST, handleUpdateDone, handleUpdateUpload);
  server.on("/gallery", handleGallery);
  server.on("/img", handleImg);
  server.on("/delete", handleDelete);

  WiFi.setHostname(HOSTNAME);  // must come before WiFi.mode()
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < WIFI_CONNECT_TIMEOUT_MS) {
    delay(500);
    Serial.print(".");
  }
  Serial.println();
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("Wi-Fi not connected, capturing to SD only (keeps retrying)");
  }

  // Watch the main loop: reconfigures the task watchdog the Arduino core already started
  esp_task_wdt_init(WDT_TIMEOUT_S, true);  // true = reboot when it fires
  esp_task_wdt_add(NULL);
}

void loop() {
  esp_task_wdt_reset();
  if (WiFi.status() == WL_CONNECTED) {
    if (!serverStarted) {
      // First connection: start the clock sync (SNTP keeps it updated afterwards)
      configTzTime(TIMEZONE, NTP_SERVER);
      server.begin();
      serverStarted = true;
      Serial.printf("Connected: http://%s/\n", WiFi.localIP().toString().c_str());
    }
    server.handleClient();
  }

  if (millis() - lastCapture >= CAPTURE_INTERVAL_MS) {
    lastCapture = millis();
    takePhoto();
  }
}
