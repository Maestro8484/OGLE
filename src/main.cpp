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
#define OGLE_FW_VERSION "O8"
#endif

// Debug mode: every OGLE_DEBUG_EVERY frames emit raw inference scores, pixel health,
// and PSRAM stats as '#'-prefixed lines so the Pi4 daemon ignores them.
// Enable with -DOGLE_DEBUG=1 (see platformio.ini [env:firebeetle2_esp32s3_debug]).
#ifndef OGLE_DEBUG
#define OGLE_DEBUG 0
#endif
#ifndef OGLE_DEBUG_EVERY
#define OGLE_DEBUG_EVERY 30   // frames between dumps (~3 s at 10 fps)
#endif

// USB-serial diagnostics: WiFi connect/disconnect events + a periodic heartbeat that
// confirms WiFi state, fps, and the latest face over the CDC monitor — for bench
// debugging ("is it on the network? is it seeing faces?"). All lines are '#'-prefixed
// so the Pi4 daemon still ignores them; this is NOT per-frame logging (RD-031). Set
// -DOGLE_DIAG=0 to silence, or change the cadence with -DOGLE_DIAG_MS=.
#ifndef OGLE_DIAG
#define OGLE_DIAG 1
#endif
#ifndef OGLE_DIAG_MS
#define OGLE_DIAG_MS 3000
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

// MSR01 image pyramid scale — controls what face sizes the first detection stage
// searches for. 0.2 is the Espressif canonical default (all official examples).
// Lower values → smaller minimum detectable face → longer detection range, but
// more pyramid levels = slower inference and more false positives.
// Tune live via POST /config?resize=0.xx. Override compile-time with this flag.
// NOTE: capture resolution is locked to 240x240 by EloquentEsp32cam's detection
// pipeline (hard check + fixed 240*240*3 RGB buffer). SVGA capture for detection
// is not feasible without library modification — see Handoff-1 research notes.
#ifndef OGLE_RESIZE_SCALE
#define OGLE_RESIZE_SCALE 0.2f
#endif

// ── Runtime-tunable detection config (live, no reflash; persisted in NVS) ─────────
// Defaults come from the compile-time knobs; the WebUI POST /config endpoint
// overrides them at runtime and Preferences (NVS) persists across reboots. This
// kills the bench TODO "tune OGLE_FACING_THRESH" — retune live instead of reflashing.
// The gaze DATA path is unchanged: these only steer detection, never the contract.
#include <Preferences.h>
static Preferences prefs;

static float g_conf         = 0.5f;                 // detection confidence 0..1
static float g_facingThresh = OGLE_FACING_THRESH;   // yaw gate for is_facing
static bool  g_accurate     = true;                 // true=accurate(landmarks), false=fast
static float g_resizeScale  = OGLE_RESIZE_SCALE;    // MSR01 pyramid scale (0.05–0.5)

// ── Live telemetry — snapshot of the most recent frame, read by GET /health ───────
// Written only in loop(); read by the HTTP handler in the SAME task (handleClient is
// pumped from loop()), so no locking is needed. NOT logged anywhere (RD-031: no new
// per-frame disk writers) — this is computed-on-request status, like IRIS /api/sysstat.
static bool     g_present     = false;
static int      g_fx = 0, g_fy = 0, g_fconf = 0, g_ffacing = 0, g_fcount = 0;
static long     g_fsize       = 0;
static uint32_t g_lastFaceMs  = 0;   // millis() at the last present=1 frame (face-age base)
static uint32_t g_lastFrameMs = 0;   // millis() at the last processed frame (fps base)
static float    g_fps         = 0;   // EMA of processed frames/sec
static bool     g_cameraOk    = false;  // set true once camera.begin() succeeds; surfaced in /health
static String   g_camErr      = "";     // last camera.begin() exception string — readable over /health (remote debug)

static void loadConfig() {
  prefs.begin("ogle", true);   // read-only
  g_conf         = prefs.getFloat("conf",    g_conf);
  g_facingThresh = prefs.getFloat("facing",  g_facingThresh);
  g_accurate     = prefs.getBool ("accurate", g_accurate);
  g_resizeScale  = prefs.getFloat("resize",  g_resizeScale);
  prefs.end();
}

static void saveConfig() {
  prefs.begin("ogle", false);  // read-write
  prefs.putFloat("conf",    g_conf);
  prefs.putFloat("facing",  g_facingThresh);
  prefs.putBool ("accurate", g_accurate);
  prefs.putFloat("resize",  g_resizeScale);
  prefs.end();
}

// Push the current config into the live detector. Mode switch reallocates the model,
// so only flip it on an explicit operator change (see handleConfigPost()).
//
// Threshold chain in accurate mode:
//   MSR01 (score_thresh → proposals) → MNP01 (score_thresh → final results)
//   → _confidence (EloquentEsp32cam post-filter)
//
// Bug: detection.confidence(g_conf) only sets the post-filter. In accurate mode the
// MNP01 stage-2 threshold (MNPConfig default = 0.5) is what actually gates results —
// setting conf=0.25 via the API had zero effect because MNP01 already dropped any
// face below 0.5.  Fix: propagate g_conf into the model stage thresholds too.
//
// Clamp to [0.05, 0.5]:  0.05 passes nearly everything; 0.5 is the MNP default.
static void applyConfig() {
  float modelThresh = fmaxf(fminf(g_conf, 0.5f), 0.05f);
  if (g_accurate) {
    detection.accurate();   // sets msr.score_thresh = 0.1 (keep; proposal stage)
    detection.mnp.config.score_thresh = modelThresh;   // FIX: stage-2 gate
  } else {
    detection.fast();       // sets msr.score_thresh = 0.3 (override below)
    detection.msr.config.score_thresh = modelThresh;   // FIX: single-stage gate
  }
  detection.confidence(g_conf);   // still set post-filter (harmless; consistent)
  detection.msr.config.resize_scale = fmaxf(fminf(g_resizeScale, 0.5f), 0.05f);
}

// ── WiFi + OTA (management plane only — the gaze DATA path stays USB-CDC) ──────
// WiFi exists so the node is OTA-flashable in place (no BOOT+RST USB dance) and
// has a stable address/identity on the IRIS LAN. It is NOT on the gaze data path:
// even with WiFi down, the USB-CDC OGLE packet stream runs normally. Boot never
// blocks on WiFi. All values come from platformio.ini build flags / secrets.
#if OGLE_WIFI
#include <WiFi.h>
#include <ESPmDNS.h>
#include <ArduinoOTA.h>
#include <WebServer.h>

#ifndef OGLE_HOSTNAME
#define OGLE_HOSTNAME "ogle-iris"
#endif

// Sync HTTP status/management server. handleClient() is pumped once per loop();
// detection is ~80 ms/frame so the endpoint answers between frames — fine for a
// status poll. This is the management plane only — the gaze stream stays USB-CDC.
static WebServer server(80);

static void httpJson(int code, const String& body) {
  server.sendHeader("Access-Control-Allow-Origin", "*");  // Pi4 proxy / dev convenience
  server.send(code, "application/json", body);
}

// Why the node last (re)started — surfaced in /health so a remote operator can tell a
// clean boot apart from a brownout/panic/watchdog WITHOUT USB serial open. Directly
// serves the documented USB-rail power risk (OGLE_ARCH §11: ~200-500mA + WiFi): if the
// node keeps reappearing with reset="brownout", that's a PSU-headroom problem, not fw.
static const char* resetReasonStr() {
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON:   return "poweron";
    case ESP_RST_SW:        return "sw";        // ESP.restart() (e.g. POST /reboot, OTA)
    case ESP_RST_PANIC:     return "panic";     // firmware crash
    case ESP_RST_INT_WDT:   return "int_wdt";
    case ESP_RST_TASK_WDT:  return "task_wdt";  // a task hung (e.g. stuck detection)
    case ESP_RST_WDT:       return "wdt";
    case ESP_RST_BROWNOUT:  return "brownout";  // PSU sag — the §11 power-budget risk
    case ESP_RST_DEEPSLEEP: return "deepsleep";
    case ESP_RST_EXT:       return "ext";       // RST button
    case ESP_RST_SDIO:      return "sdio";
    default:                return "unknown";
  }
}

// GET /health — computed-on-request status snapshot (never logged, RD-031).
static void handleHealth() {
  uint32_t now = millis();
  char buf[768];
  snprintf(buf, sizeof(buf),
    "{\"fw\":\"%s\",\"uptime_ms\":%lu,\"fps\":%.1f,\"rssi\":%d,\"ip\":\"%s\","
    "\"heap\":%u,\"wifi_up\":%d,\"reset\":\"%s\",\"camera_ok\":%d,\"cam_err\":\"%s\","
    "\"cfg\":{\"conf\":%.2f,\"facing_thresh\":%.2f,\"mode\":\"%s\",\"resize_scale\":%.3f},"
    "\"face\":{\"present\":%d,\"x\":%d,\"y\":%d,\"size\":%ld,\"conf\":%d,"
    "\"facing\":%d,\"count\":%d,\"age_ms\":%lu}}",
    OGLE_FW_VERSION, (unsigned long)now, g_fps, (int)WiFi.RSSI(),
    WiFi.localIP().toString().c_str(), (unsigned)ESP.getFreeHeap(),
    (WiFi.status() == WL_CONNECTED) ? 1 : 0, resetReasonStr(),
    g_cameraOk ? 1 : 0, g_camErr.c_str(),
    g_conf, g_facingThresh, g_accurate ? "accurate" : "fast", g_resizeScale,
    g_present ? 1 : 0, g_fx, g_fy, g_fsize, g_fconf, g_ffacing, g_fcount,
    (unsigned long)(now - g_lastFaceMs));
  httpJson(200, buf);
}

// GET /config — current runtime tuning values (for the WebUI sliders).
static void handleConfigGet() {
  char buf[160];
  snprintf(buf, sizeof(buf),
    "{\"conf\":%.2f,\"facing_thresh\":%.2f,\"mode\":\"%s\",\"resize_scale\":%.3f}",
    g_conf, g_facingThresh, g_accurate ? "accurate" : "fast", g_resizeScale);
  httpJson(200, buf);
}

// POST /config?conf=..&facing=..&mode=accurate|fast — apply + persist tuning.
static void handleConfigPost() {
  bool changed = false;
  if (server.hasArg("conf")) {
    float v = server.arg("conf").toFloat();
    if (v >= 0.1f && v <= 1.0f) { g_conf = v; changed = true; }
  }
  if (server.hasArg("facing")) {
    float v = server.arg("facing").toFloat();
    if (v >= 0.0f && v <= 2.0f) { g_facingThresh = v; changed = true; }
  }
  if (server.hasArg("mode")) {
    bool acc = (server.arg("mode") == "accurate");
    if (acc != g_accurate) { g_accurate = acc; changed = true; }
  }
  if (server.hasArg("resize")) {
    float v = server.arg("resize").toFloat();
    if (v >= 0.05f && v <= 0.5f) { g_resizeScale = v; changed = true; }
  }
  if (changed) { applyConfig(); saveConfig(); Serial.println("# config updated via HTTP"); }
  handleConfigGet();
}

// POST /reboot — remote restart (OTA-recoverable either way).
static void handleReboot() {
  httpJson(200, "{\"ok\":1,\"msg\":\"rebooting\"}");
  delay(200);
  ESP.restart();
}

// GET / — self-hosted bench console (PROGMEM, ~2KB flash, 0 RAM until requested).
// Makes the node SELF-SUFFICIENT for the Phase-2 bench tuning: point a browser at
// 192.168.1.202 and watch live face/fps/heap + drag the conf/facing sliders — no Pi4
// proxy, no curl. Vanilla JS, no external deps (must work offline on the IRIS LAN).
// Management plane only — it reads /health and writes /config, never the gaze contract.
static const char INDEX_HTML[] PROGMEM = R"HTML(<!doctype html><meta charset=utf-8>
<meta name=viewport content="width=device-width,initial-scale=1"><title>OGLE</title>
<style>
body{font:14px system-ui,sans-serif;margin:0;padding:16px;background:#111;color:#ddd}
h1{font-size:18px;margin:0 0 12px}
.g{display:grid;grid-template-columns:auto 1fr;gap:3px 14px;margin-bottom:16px}
.k{color:#888}.v{font-variant-numeric:tabular-nums}
.dot{display:inline-block;width:11px;height:11px;border-radius:50%;vertical-align:middle}
.on{background:#3c3}.off{background:#c33}
fieldset{border:1px solid #333;border-radius:6px;margin:0 0 12px;padding:8px 12px}
legend{color:#888;padding:0 6px}label{display:block;margin:10px 0}
input[type=range]{width:100%}.num{color:#6cf}
button{background:#244;color:#dff;border:1px solid #366;border-radius:5px;padding:6px 12px;cursor:pointer}
</style>
<h1>OGLE <span id=fw class=num></span> <span id=cam class="dot off"></span></h1>
<div class=g id=stat></div>
<fieldset><legend>tuning (live, saved to NVS)</legend>
<label>confidence <span id=cv class=num></span><input id=conf type=range min=0.1 max=1 step=0.05></label>
<label>facing thresh <span id=ftv class=num></span><input id=facing type=range min=0 max=2 step=0.02></label>
<label>resize scale <span id=rsv class=num></span><input id=resize type=range min=0.05 max=0.5 step=0.05><br><small style="color:#666">MSR01 pyramid scale — lower=detect smaller/farther faces (default 0.2)</small></label>
<label>mode <select id=mode><option>accurate</option><option>fast</option></select></label>
</fieldset>
<button onclick=reboot()>reboot node</button>
<script>
const $=s=>document.querySelector(s),row=(k,v)=>'<div class=k>'+k+'</div><div class=v>'+v+'</div>'
let lock=0
async function poll(){try{const h=await(await fetch('/health')).json(),f=h.face
 $('#fw').textContent='fw '+h.fw;$('#cam').className='dot '+(h.camera_ok?'on':'off')
 $('#stat').innerHTML=row('present',f.present?'YES':'no')+row('x,y',f.x+', '+f.y)
  +row('size',f.size)+row('conf',f.conf)+row('facing',f.facing?'1':'0')+row('count',f.count)
  +row('age',f.age_ms+' ms')+row('fps',h.fps)+row('rssi',h.rssi+' dBm')+row('heap',h.heap)
  +row('ip',h.ip)+row('wifi',h.wifi_up?'up':'down')+row('reset',h.reset)+row('cam_err',h.cam_err||'-')
 if(!lock){$('#conf').value=h.cfg.conf;$('#cv').textContent=h.cfg.conf
  $('#facing').value=h.cfg.facing_thresh;$('#ftv').textContent=h.cfg.facing_thresh
  $('#resize').value=h.cfg.resize_scale;$('#rsv').textContent=h.cfg.resize_scale
  $('#mode').value=h.cfg.mode}
 }catch(e){$('#cam').className='dot off'}}
async function send(q){lock=1;await fetch('/config?'+q,{method:'POST'});setTimeout(()=>lock=0,900)}
$('#conf').oninput=e=>$('#cv').textContent=e.target.value
$('#conf').onchange=e=>send('conf='+e.target.value)
$('#facing').oninput=e=>$('#ftv').textContent=e.target.value
$('#facing').onchange=e=>send('facing='+e.target.value)
$('#resize').oninput=e=>$('#rsv').textContent=e.target.value
$('#resize').onchange=e=>send('resize='+e.target.value)
$('#mode').onchange=e=>send('mode='+e.target.value)
function reboot(){if(confirm('Reboot OGLE?'))fetch('/reboot',{method:'POST'})}
poll();setInterval(poll,750)
</script>)HTML";

static void handleRoot() {
  server.sendHeader("Access-Control-Allow-Origin", "*");
  server.send_P(200, "text/html", INDEX_HTML);
}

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

  // Event hooks so connect/disconnect (incl. post-boot auto-reconnects) always show
  // on the USB monitor. The DISCONNECTED reason code is the key bring-up clue:
  // 15=4WAY_HANDSHAKE_TIMEOUT (wrong password), 201=NO_AP_FOUND (wrong SSID / out of
  // range), 2=AUTH_EXPIRE, 8=ASSOC_LEAVE. Registered BEFORE begin() to catch the first try.
  WiFi.onEvent([](WiFiEvent_t e, WiFiEventInfo_t info) {
    switch (e) {
      case ARDUINO_EVENT_WIFI_STA_CONNECTED:
        Serial.println("# wifi: associated to AP"); break;
      case ARDUINO_EVENT_WIFI_STA_GOT_IP:
        Serial.print("# wifi: GOT IP "); Serial.print(WiFi.localIP());
        Serial.print(" rssi="); Serial.print(WiFi.RSSI());
        Serial.print("dBm host="); Serial.print(OGLE_HOSTNAME);
        Serial.println(".local"); break;
      case ARDUINO_EVENT_WIFI_STA_DISCONNECTED:
        Serial.printf("# wifi: DISCONNECTED reason=%u (will auto-reconnect)\n",
                      info.wifi_sta_disconnected.reason); break;
      default: break;
    }
  });

  Serial.print("# wifi: connecting ssid=\""); Serial.print(WIFI_SSID);
  Serial.print("\" mac="); Serial.print(WiFi.macAddress());
  Serial.print(" target_ip="); Serial.println(OGLE_STATIC_IP);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  // Bounded wait so a down AP can't stall the gaze stream — proceed regardless.
  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 6000) delay(100);
  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("# WiFi up ip="); Serial.print(WiFi.localIP());
    Serial.print(" host="); Serial.println(OGLE_HOSTNAME);
  } else {
    Serial.printf("# WiFi NOT up after 6s (status=%d) -- continuing on USB-CDC, "
                  "will keep retrying; watch for '# wifi: GOT IP'\n", WiFi.status());
  }
  ArduinoOTA.setHostname(OGLE_HOSTNAME);
#ifdef OGLE_OTA_PASS
  ArduinoOTA.setPassword(OGLE_OTA_PASS);
#endif
  ArduinoOTA.onStart([]() { Serial.println("# OTA start"); });
  ArduinoOTA.onError([](ota_error_t e) { Serial.printf("# OTA error %u\n", e); });
  ArduinoOTA.begin();

  server.on("/",       HTTP_GET,  handleRoot);    // self-hosted bench console
  server.on("/health", HTTP_GET,  handleHealth);
  server.on("/config", HTTP_GET,  handleConfigGet);
  server.on("/config", HTTP_POST, handleConfigPost);
  server.on("/reboot", HTTP_POST, handleReboot);
  server.onNotFound([]() { httpJson(404, "{\"err\":\"not found\"}"); });
  server.begin();
  Serial.println("# HTTP up :80 (/ /health /config /reboot)");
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
  Serial.printf("# OGLE boot fw=%s psram=%d psramSz=%u heap=%u\n",
    OGLE_FW_VERSION, psramFound() ? 1 : 0,
    (unsigned)ESP.getPsramSize(), (unsigned)ESP.getFreeHeap());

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
  // If the bench frame rate is too tight, swap to fast mode (~50ms, bbox only ->
  // facing falls back to 0) live from the WebUI — no reflash. loadConfig() pulls any
  // persisted overrides from NVS; applyConfig() pushes them into the detector.
  loadConfig();
  applyConfig();

  uint32_t lastCamErr = 0;
  while (!camera.begin().isOk()) {
    if (millis() - lastCamErr >= 2000) {   // throttle the spam to ~once/2s
      lastCamErr = millis();
      g_camErr = camera.exception.toString();
      Serial.print("# camera.begin failed: ");
      Serial.println(g_camErr);
    }
#if OGLE_WIFI
    // Keep the WHOLE management plane alive during a camera fault, not just OTA:
    // pump the web server too so GET /health still answers (camera_ok:0) instead of
    // hanging — otherwise loop() never runs and the node looks dead on the network
    // even though WiFi is up. This is exactly the "port 80 open but /health times
    // out" symptom of a stuck camera init.
    ArduinoOTA.handle();
    server.handleClient();
#endif
    delay(50);   // short — keep handleClient()/OTA responsive between begin() retries
  }
  g_cameraOk = true;
  Serial.println("# OGLE camera OK");

  // OV2640 AEC (auto-exposure) stabilisation.
  // Without this, AEC oscillates after boot: the image briefly hits a good exposure
  // (model detects at conf=98), then AEC over-corrects and detection drops to zero.
  // Fix: cap analog gain ceiling to prevent wild swings, disable the secondary DSP-AEC
  // pass (aec2) that causes the overcorrection, then let AEC settle for 1.5 s before
  // the first inference so it has converged before detection starts.
  {
    sensor_t* s = esp_camera_sensor_get();
    if (s) {
      s->set_aec2(s, 0);                      // disable DSP/DCW AEC2 — main oscillation source
      s->set_gainceiling(s, GAINCEILING_4X);  // cap max analog gain (default can go much higher)
      s->set_ae_level(s, 0);                  // neutral brightness target
      s->set_sharpness(s, 2);                 // max OV2640 sharpness — improves face feature clarity at range
      Serial.println("# camera AEC stabilised (aec2=off gainceiling=4x sharpness=2)");
    }
    delay(1500);   // let AEC converge before first inference
    Serial.println("# AEC settle done");
  }
}

void loop() {
#if OGLE_WIFI
  ArduinoOTA.handle();
  server.handleClient();
#endif

#if OGLE_DIAG
  // Heartbeat: WiFi + camera/face confirmation over USB serial. Runs every loop pass
  // (so it reports even when the camera/detection is failing), throttled to OGLE_DIAG_MS.
  static uint32_t lastHb = 0;
  uint32_t hbNow = millis();
  if (hbNow - lastHb >= OGLE_DIAG_MS) {
    lastHb = hbNow;
#if OGLE_WIFI
    bool up = (WiFi.status() == WL_CONNECTED);
    Serial.printf("# hb t=%lus wifi=%s ip=%s rssi=%ddBm fps=%.1f face=%d conf=%d cnt=%d heap=%u\n",
      (unsigned long)(hbNow / 1000), up ? "UP" : "down",
      up ? WiFi.localIP().toString().c_str() : "-", up ? (int)WiFi.RSSI() : 0,
      g_fps, g_present ? 1 : 0, g_fconf, g_fcount, (unsigned)ESP.getFreeHeap());
#else
    Serial.printf("# hb t=%lus fps=%.1f face=%d conf=%d cnt=%d heap=%u\n",
      (unsigned long)(hbNow / 1000), g_fps, g_present ? 1 : 0, g_fconf, g_fcount,
      (unsigned)ESP.getFreeHeap());
#endif
  }
#endif

  if (!camera.capture().isOk() || !detection.run().isOk()) {
    g_present = false;     // keep last-known x/y so the age climbs; mark not-present
    emitNoFace();
    // Pace the FAULT path only. A persistent post-boot camera fault makes capture()
    // fail instantly, which would tight-loop and flood the CDC (and the Pi4 parser)
    // with thousands of OGLE,0 lines/sec. A healthy no-face frame is already paced by
    // the ~80 ms detection.run(), so this never throttles normal operation. The mgmt
    // plane (OTA/HTTP) already ran at the top of loop(), so it stays responsive.
    delay(20);
    return;
  }

  // fps = EMA of processed-frame cadence (incl. no-face frames). Telemetry only.
  uint32_t now = millis();
  if (g_lastFrameMs) {
    uint32_t dt = now - g_lastFrameMs;
    if (dt > 0) {
      float inst = 1000.0f / (float)dt;
      g_fps = g_fps > 0 ? (g_fps * 0.8f + inst * 0.2f) : inst;
    }
  }
  g_lastFrameMs = now;

#if OGLE_DEBUG
  // Throttled raw inference dump. Exposes what the model is actually returning
  // before the confidence post-filter, pixel health, and PSRAM state.
  // All '#' lines are ignored by the Pi4 daemon.
  static uint32_t _dbgFrames = 0;
  if (++_dbgFrames % OGLE_DEBUG_EVERY == 0) {
    size_t nr = detection.results.size();
    Serial.printf("# DBG f=%lu results=%u count=%u conf_thr=%.2f mnp_thr=%.2f resize=%.3f heap=%u\n",
      (unsigned long)_dbgFrames, (unsigned)nr,
      (unsigned)detection.count(),
      g_conf, detection.mnp.config.score_thresh, detection.msr.config.resize_scale,
      (unsigned)ESP.getFreeHeap());
    unsigned ri = 0;
    for (const auto& r : detection.results) {
      if (ri >= 5) { Serial.println("# DBG  (more...)"); break; }
      Serial.printf("# DBG  face[%u] score=%.3f box=%d,%d,%d,%d kpts=%u\n",
        ri++, r.score,
        (int)(r.box.size() >= 4 ? r.box[0] : -1),
        (int)(r.box.size() >= 4 ? r.box[1] : -1),
        (int)(r.box.size() >= 4 ? r.box[2] : -1),
        (int)(r.box.size() >= 4 ? r.box[3] : -1),
        (unsigned)r.keypoint.size());
    }
    // Pixel health: sample 16 evenly-spaced bytes from the raw JPEG.
    // A non-zero sum confirms the camera is sending real image data.
    camera_fb_t* fb = camera.frame;
    if (fb && fb->len > 16) {
      uint32_t pixsum = 0;
      size_t step = fb->len / 16;
      for (int s = 0; s < 16; s++) pixsum += fb->buf[s * step];
      Serial.printf("# DBG  pixsum16=%lu framelen=%u w=%d h=%d fmt=%d\n",
        (unsigned long)pixsum, (unsigned)fb->len,
        (int)fb->width, (int)fb->height, (int)fb->format);
    } else {
      Serial.println("# DBG  frame null/empty");
    }
  }
#endif

  uint8_t n = detection.count();
  if (n == 0 || detection.notFound()) {
    g_present = false;
    g_fcount  = 0;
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
      facing = (yaw < g_facingThresh) ? 1 : 0;
    }
  }

  // Clamp center into the 0..239 frame (a landmark can push the bbox edge out).
  if (cx < 0)   cx = 0;
  if (cx > 239) cx = 239;
  if (cy < 0)   cy = 0;
  if (cy > 239) cy = 239;

  Serial.printf("OGLE,1,%d,%d,%ld,%d,%d,%d\n", cx, cy, size, conf, facing, (int)n);

  // Mirror the just-emitted packet into telemetry for GET /health (no logging).
  g_present    = true;
  g_fx         = cx;
  g_fy         = cy;
  g_fsize      = size;
  g_fconf      = conf;
  g_ffacing    = facing;
  g_fcount     = (int)n;
  g_lastFaceMs = now;
}
