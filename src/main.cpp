/**
 * OGLE — standalone ESP32-S3 face-tracking vision node
 * Target: DFRobot FireBeetle 2 ESP32-S3 (DFR0975, N16R8) + OV2640
 *
 * Detects the nearest face on-device (EloquentEsp32cam @ 240x240), derives
 * center / size / confidence / is_facing, and streams the FROZEN OGLE packet
 * over USB-CDC @ 921600. The Pi4 ogle_bridge daemon consumes this verbatim.
 *
 *   FROZEN OUTPUT CONTRACT (do not change — the Pi4 daemon parses it field-for-field):
 *     OGLE,present,x,y,size,conf,facing,count\n
 *     present : 1 if a nearest face is being reported, else 0
 *     x,y     : bbox CENTER in 0..239 frame space  (NOTE: the brief's illustrative
 *               318,242 predates the 240x240 lock-in; real values are 0..239)
 *     size    : bbox area in px (width*height)
 *     conf    : 0..100  (detection score * 100)
 *     facing  : 0/1 yaw gate from the 5 landmarks (accurate detection only)
 *     count   : number of faces detected this frame
 *     no face : OGLE,0,0,0,0,0,0,0
 *
 * EloquentEsp32cam is used deliberately to dodge the headless RGB565 quality
 * cliff documented for this exact board (espressif/arduino-esp32 #9671).
 * Do NOT hand-roll raw ESP-WHO here.
 *
 * Lines beginning with '#' are human comments (boot/diagnostics); the Pi4 daemon
 * ignores any line that does not start with "OGLE,". No IRIS contact in this file.
 */
#include <Arduino.h>
#include <eloquent_esp32cam.h>
#include <eloquent_esp32cam/face/detection.h>

// Firmware version — bump before every flash; printed on boot as "# OGLE boot fw=..".
// Lets the operator confirm what the board is actually running (USB monitor or OTA log).
#ifndef OGLE_FW_VERSION
#define OGLE_FW_VERSION "O1"
#endif

#if OGLE_USE_AXP313A
#include "DFRobot_AXP313A.h"
static DFRobot_AXP313A axp;
#endif

using eloq::camera;
using eloq::face_t;
using eloq::face::detection;

// is_facing heuristic — yaw proxy: how far the nose sits off the eye-midpoint,
// normalized by the inter-eye distance. ~0 facing the camera; grows as the head
// turns. Tune at the bench; override with -DOGLE_FACING_THRESH in platformio.ini.
#ifndef OGLE_FACING_THRESH
#define OGLE_FACING_THRESH 0.38f
#endif

// ── WiFi + OTA (management plane only — the gaze DATA path stays USB-CDC) ──────
// WiFi exists so the node is OTA-flashable in place (no BOOT+RST USB dance) and
// has a stable address/identity on the IRIS LAN. It is NOT on the gaze data path:
// even with WiFi down, the USB-CDC OGLE packet stream runs normally. Boot never
// blocks on WiFi. All values come from platformio.ini build flags / secrets.
#if OGLE_WIFI
#include <WiFi.h>
#include <ESPmDNS.h>
#include <ArduinoOTA.h>

#ifndef OGLE_HOSTNAME
#define OGLE_HOSTNAME "ogle-iris"
#endif

static void setupNetwork() {
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.setHostname(OGLE_HOSTNAME);
  WiFi.setSleep(false);  // no modem-sleep — steadier camera timing + responsive OTA
#if defined(OGLE_STATIC_IP) && defined(OGLE_GATEWAY) && defined(OGLE_SUBNET) && defined(OGLE_DNS)
  IPAddress ip, gw, sn, dns;
  if (ip.fromString(OGLE_STATIC_IP) && gw.fromString(OGLE_GATEWAY) &&
      sn.fromString(OGLE_SUBNET) && dns.fromString(OGLE_DNS)) {
    WiFi.config(ip, gw, sn, dns);
  }
#endif
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  // Bounded wait so a down AP can't stall the gaze stream — proceed regardless.
  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 6000) delay(100);
  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("# WiFi up ip="); Serial.print(WiFi.localIP());
    Serial.print(" host="); Serial.println(OGLE_HOSTNAME);
  } else {
    Serial.println("# WiFi down -- continuing on USB-CDC, will auto-reconnect");
  }
  ArduinoOTA.setHostname(OGLE_HOSTNAME);
#ifdef OGLE_OTA_PASS
  ArduinoOTA.setPassword(OGLE_OTA_PASS);
#endif
  ArduinoOTA.onStart([]() { Serial.println("# OTA start"); });
  ArduinoOTA.onError([](ota_error_t e) { Serial.printf("# OTA error %u\n", e); });
  ArduinoOTA.begin();
}
#endif  // OGLE_WIFI

#if OGLE_USE_AXP313A
// Bound the AXP313A power-up: a V1.1+ board powers the camera directly and has no
// AXP to ACK, so the stock "loop until begin()==0" would hang forever. Try a few
// times, then proceed — camera.begin() will fail loudly if power really is absent.
static void powerUpCamera() {
  uint8_t tries = 0;
  while (axp.begin() != 0) {
    if (++tries >= 10) {
      Serial.println("# AXP313A absent -- assuming V1.1+ direct-powered camera");
      return;
    }
    Serial.println("# AXP313A init retry");
    delay(200);
  }
  axp.enableCameraPower(axp.eOV2640);
  Serial.println("# AXP313A camera power enabled");
  delay(50);
}
#endif

// DFR0975 OV2640 DVP map (GPIO numbers, from the DFRobot DFR0975 wiki pin table).
// Set directly on the pinout struct instead of a board preset — EloquentEsp32cam
// ships no DFR0975 preset and the Freenove map would be wrong on this board.
static void applyDFR0975Pinout() {
  camera.pinout.pins.d0         = 39;  // DVP D2
  camera.pinout.pins.d1         = 40;  // DVP D3
  camera.pinout.pins.d2         = 41;  // DVP D4
  camera.pinout.pins.d3         = 4;   // DVP D5
  camera.pinout.pins.d4         = 7;   // DVP D6
  camera.pinout.pins.d5         = 8;   // DVP D7
  camera.pinout.pins.d6         = 46;  // DVP D8
  camera.pinout.pins.d7         = 48;  // DVP D9
  camera.pinout.pins.xclk       = 45;
  camera.pinout.pins.pclk       = 5;
  camera.pinout.pins.vsync      = 6;
  camera.pinout.pins.href       = 42;
  camera.pinout.pins.sccb_sda   = 1;
  camera.pinout.pins.sccb_scl   = 2;
  camera.pinout.pins.pwdn       = -1;  // pulled down on-board
  camera.pinout.pins.reset      = -1;  // pulled up on-board
  camera.pinout.pins.flashlight = -1;  // unused
}

static void emitNoFace() {
  Serial.println("OGLE,0,0,0,0,0,0,0");
}

void setup() {
  Serial.begin(921600);
  delay(2000);
  Serial.print("# OGLE boot fw=");
  Serial.println(OGLE_FW_VERSION);

#if OGLE_WIFI
  // Bring up WiFi/OTA BEFORE the camera: if the camera ever fails to init, the
  // node must still be reachable to OTA-recover instead of needing the bench.
  setupNetwork();
#endif

#if OGLE_USE_AXP313A
  powerUpCamera();
#endif

  applyDFR0975Pinout();
  camera.brownout.disable();
  camera.resolution.face();   // 240x240 — detection only works at this size
  camera.quality.high();

  // accurate() ~80ms, exposes the 5 landmarks needed for is_facing.
  // If the bench frame rate is too tight, swap to detection.fast() (~50ms,
  // bbox only -> facing falls back to 0).
  detection.accurate();
  detection.confidence(0.5f);

  while (!camera.begin().isOk()) {
    Serial.print("# camera.begin failed: ");
    Serial.println(camera.exception.toString());
#if OGLE_WIFI
    ArduinoOTA.handle();  // stay OTA-flashable even if the camera never inits
#endif
    delay(1000);
  }
  Serial.println("# OGLE camera OK");
}

void loop() {
#if OGLE_WIFI
  ArduinoOTA.handle();
#endif
  if (!camera.capture().isOk() || !detection.run().isOk()) {
    emitNoFace();
    return;
  }

  uint8_t n = detection.count();
  if (n == 0 || detection.notFound()) {
    emitNoFace();
    return;
  }

  // Nearest face = largest bbox area among all detections this frame.
  int  bestIdx  = -1;
  long bestArea = -1;
  for (uint8_t i = 0; i < n; i++) {
    face_t &f = detection.faces[i];
    long area = (long)f.width * (long)f.height;
    if (area > bestArea) { bestArea = area; bestIdx = i; }
  }
  if (bestIdx < 0) { emitNoFace(); return; }

  face_t &face = detection.faces[bestIdx];

  int  cx   = face.x + face.width  / 2;
  int  cy   = face.y + face.height / 2;
  long size = (long)face.width * (long)face.height;

  int conf = (int)(face.score * 100.0f + 0.5f);
  if (conf < 0)   conf = 0;
  if (conf > 100) conf = 100;

  // is_facing from landmark yaw (accurate detection only).
  int facing = 0;
  if (face.hasKeypoints()) {
    float eyeMidX = (face.leftEye.x + face.rightEye.x) / 2.0f;
    float eyeSep  = fabsf((float)face.rightEye.x - (float)face.leftEye.x);
    if (eyeSep > 1.0f) {
      float yaw = fabsf((float)face.nose.x - eyeMidX) / eyeSep;
      facing = (yaw < OGLE_FACING_THRESH) ? 1 : 0;
    }
  }

  // Clamp center into the 0..239 frame (a landmark can push the bbox edge out).
  if (cx < 0)   cx = 0;
  if (cx > 239) cx = 239;
  if (cy < 0)   cy = 0;
  if (cy > 239) cy = 239;

  Serial.printf("OGLE,1,%d,%d,%ld,%d,%d,%d\n", cx, cy, size, conf, facing, (int)n);
}
