# OGLE Architecture

Authoritative architecture, hardware map, interface contract, and integration reference for the OGLE vision node. Akin to IRIS's `IRIS_ARCH.md`. Read this before touching the camera, detection, the output contract, or the IRIS integration path.

---

## 1. What OGLE is and why it exists

The IRIS robot tracked faces with a Useful Sensors **Person Sensor** on the Teensy 4.1 I2C bus. That sensor died (IRIS issue **RD-033** — not detected on the bus, dark LED, confirmed firmware-independent). The part is discontinued and rewiring the Teensy enclosure is invasive.

**OGLE** sidesteps all of that: a self-contained ESP32-S3 camera node does the face detection and hands the result to the **Pi4**, which already owns the link to the eyes. The Teensy enclosure is never opened; no I2C-slave is added to the Teensy bus.

```
   ┌──────────────────────┐   USB-CDC 921600    ┌──────────────────┐   UDP :10500   ┌──────────────────┐  USB serial   ┌────────────┐
   │  OGLE node            │  OGLE,1,x,y,...    │  Pi4              │  GAZE:x,y      │  Pi4 assistant   │ GAZE:x,y\n     │ Teensy 4.1 │
   │  ESP32-S3 + OV2640    │ ─────────────────► │  ogle_bridge.py  │ ─────────────► │  CMD listener +  │ ────────────► │  eyes      │
   │  (this repo)          │                    │  (IRIS repo)     │                │  teensy_bridge   │               │  (S136 fw) │
   └──────────────────────┘                     └──────────────────┘                └──────────────────┘               └────────────┘
        detect + derive                          parse + smooth + gate                 single owner of                   GAZE command
        nearest face                             + map 0..239 → -1..1                   /dev/ttyIRIS_EYES                 → setTargetPosition
```

OGLE is a **drop-in** for the dead sensor: it drives the same `setTargetPosition()` tracking surface, just commanded from the Pi4 instead of read over I2C by the Teensy.

---

## 2. Hardware

| Item        | Detail |
|-------------|--------|
| Board       | DFRobot **FireBeetle 2 ESP32-S3**, SKU **DFR0975** (N16R8) |
| MCU         | ESP32-S3, dual-core, native USB |
| Flash       | 16 MB |
| PSRAM       | 8 MB **OCTAL (OPI)** — mandatory for 240×240 detection (`board_build.arduino.memory_type = qio_opi`) |
| Camera      | OV2640, 2 MP, ~68° FOV, on the onboard DVP connector |
| USB         | USB-C wired to the S3 native USB → enumerates as a CDC device (idVendor `303a`) |
| Power chip  | **AXP313A** on V1.0 boards gates camera power (V1.1+ powers the camera directly) |
| Spares      | Two identical DFR0975 boards exist — one build target, one spare / future 2nd node |

### 2.1 Camera DVP pinout (DFR0975 → ESP32-S3 GPIO)

Set directly on `camera.pinout.pins.*` in `applyDFR0975Pinout()` — EloquentEsp32cam ships **no** DFR0975 preset, and the Freenove map (the library's example default) is wrong for this board.

| DVP signal | esp32-camera field | GPIO |
|------------|--------------------|------|
| D2         | `d0`               | 39   |
| D3         | `d1`               | 40   |
| D4         | `d2`               | 41   |
| D5         | `d3`               | 4    |
| D6         | `d4`               | 7    |
| D7         | `d5`               | 8    |
| D8         | `d6`               | 46   |
| D9         | `d7`               | 48   |
| XCLK       | `xclk`             | 45   |
| PCLK       | `pclk`             | 5    |
| VSYNC      | `vsync`            | 6    |
| HREF       | `href`             | 42   |
| SCCB SDA   | `sccb_sda`         | 1    |
| SCCB SCL   | `sccb_scl`         | 2    |
| PWDN       | `pwdn`             | -1 (pulled down on-board) |
| RESET      | `reset`            | -1 (pulled up on-board)   |

> The OV2640 8-bit bus uses lines D2–D9; esp32-camera names them `d0`–`d7`. The two are the same wires.

### 2.2 AXP313A power-up

V1.0 boards must enable camera power over I2C (DFRobot_AXP313A library, default Wire bus) **before** `camera.begin()`. `powerUpCamera()` calls `axp.begin()` then `axp.enableCameraPower(axp.eOV2640)`. The retry loop is **bounded (10 tries)**: a V1.1+ board has no AXP to ACK, and the stock "loop until begin()==0" would hang forever — so OGLE gives up and proceeds, letting `camera.begin()` be the real power check. Gated by `-DOGLE_USE_AXP313A=1` (default on).

### 2.3 Power budget

Continuous S3 + OV2640 inference draws ~**200–500 mA** on the USB rail. When the node is plugged into the Pi4, confirm PSU headroom before leaving it connected (see RD-033 known risks).

---

## 3. Firmware pipeline (`src/main.cpp`)

```
setup():  Serial 921600 → powerUpCamera() → applyDFR0975Pinout()
          → resolution.face() (240×240) → quality.high()
          → detection.accurate() (5 landmarks) + confidence(0.5)
          → camera.begin()

loop():   camera.capture() → detection.run()
          → if no face: emit "OGLE,0,0,0,0,0,0,0"
          → else: pick nearest face (largest bbox area among detection.faces[0..count-1])
                  cx = x + width/2,  cy = y + height/2   (clamped 0..239)
                  size = width * height
                  conf = round(score * 100), clamped 0..100
                  facing = yaw heuristic (see §5), 0/1
                  emit "OGLE,1,cx,cy,size,conf,facing,count"
```

- **Detection model:** `detection.accurate()` (~80 ms, ~10–12 fps) exposes the 5 facial landmarks needed for `is_facing`. Fall back to `detection.fast()` (~50 ms) only if frame rate is too tight at the bench; fast mode has no landmarks, so `facing` degrades to 0.
- **Why EloquentEsp32cam:** it already solves the headless RGB565 format/quality cliff on this exact board (espressif/arduino-esp32 #9671). Do not hand-roll ESP-WHO.
- **Detection only works at 240×240** (`camera.resolution.face()`). Other sizes return nothing.

---

## 4. Frozen output contract

ASCII line over USB-CDC @ **921600**:

```
OGLE,present,x,y,size,conf,facing,count\n
```

| field   | type | range   | meaning |
|---------|------|---------|---------|
| present | int  | 0/1     | 1 if a nearest face is being reported |
| x       | int  | 0..239  | bbox **center** X in frame space |
| y       | int  | 0..239  | bbox **center** Y in frame space |
| size    | int  | px²     | bbox area (width × height) — proximity proxy |
| conf    | int  | 0..100  | detection score × 100 |
| facing  | int  | 0/1     | yaw gate from landmarks (accurate mode only) |
| count   | int  | ≥0      | faces detected this frame |

- **No face:** `OGLE,0,0,0,0,0,0,0`
- **Example:** `OGLE,1,132,108,15400,92,1,1`
- **Diagnostics:** lines beginning with `#` are human-readable boot/error messages. The Pi4 daemon ignores any line that does not start with `OGLE,`.

> **Frame-space note.** The original brief's illustrative `OGLE,1,318,242,...` predates the 240×240
> lock-in; real x,y are **0..239**. The Pi4 daemon normalizes against 239. This is the authoritative spec.

**This contract is frozen.** Changing it requires a matching change to `pi4/hardware/ogle_bridge.py` in the IRIS repo and an update to this section. See [CLAUDE.md](CLAUDE.md) § Frozen Interface.

---

## 5. `is_facing` heuristic (yaw from landmarks)

Accurate detection yields 5 landmarks. OGLE estimates head yaw as the nose's horizontal offset from the eye-midpoint, normalized by inter-eye distance:

```
eyeMidX = (leftEye.x + rightEye.x) / 2
eyeSep  = |rightEye.x − leftEye.x|
yaw     = |nose.x − eyeMidX| / eyeSep
facing  = (yaw < OGLE_FACING_THRESH) ? 1 : 0      // default threshold 0.38
```

`yaw` ≈ 0 when facing the camera; it grows as the head turns. The threshold is a heuristic — **tune at the bench** via `-DOGLE_FACING_THRESH=0.xx` in `platformio.ini`. `facing` is always 0 in `detection.fast()` mode (no landmarks).

---

## 6. Nearest-face selection

"Nearest" = **largest bounding-box area** among all detections this frame (iterate `detection.faces[i]` for `i` in `0..count-1`, keep the max `width*height`). Bbox area is the proximity proxy reported as `size`.

---

## 7. Build configuration

| Setting | Value | Why |
|---------|-------|-----|
| `platform` | `espressif32@6.5.0` | arduino-esp32 **2.0.14** — last core that bundles the esp-dl human-face-detect model EloquentEsp32cam links against. **Do not bump without re-verifying detection links.** |
| `board` | `dfrobot_firebeetle2_esp32s3` | correct flash/PSRAM defaults for N16R8 |
| `board_build.arduino.memory_type` | `qio_opi` | 8 MB OCTAL PSRAM |
| `board_build.partitions` | `huge_app.csv` | ~3 MB app partition for the esp-dl model |
| `ARDUINO_USB_CDC_ON_BOOT=1`, `ARDUINO_USB_MODE=1` | — | `Serial` == native USB-CDC |
| `BOARD_HAS_PSRAM` | — | enable PSRAM |
| `CORE_DEBUG_LEVEL=0` | — | keep the CDC line clean (only `OGLE,` + `#` lines) |

Libraries (git URLs — the registry shortname `eloquentarduino/EloquentEsp32cam` does **not** resolve):
- `https://github.com/eloquentarduino/EloquentEsp32cam.git`
- `https://github.com/cdjq/DFRobot_AXP313A.git`

S136 build result: `pio run` SUCCESS, RAM 11.3%, Flash 32.8% of the 3 MB app partition.

---

## 8. Tuning knobs

### Firmware (build flags, `platformio.ini`)

| Flag | Default | Effect |
|------|---------|--------|
| `OGLE_USE_AXP313A` | 1 | enable AXP313A camera power-up (V1.0 boards) |
| `OGLE_FACING_THRESH` | 0.38 | yaw gate for `is_facing` (lower = stricter "facing") |

Detection mode is a one-line code change (`detection.accurate()` ↔ `detection.fast()`), not a flag.

### Pi4 daemon (env vars, IRIS repo — see §9)

`OGLE_CONF_GATE`, `OGLE_MIN_SIZE`, `OGLE_FACING_REQUIRED`, `OGLE_LOST_TIMEOUT_S`, `OGLE_FLIP_X`, `OGLE_FLIP_Y`, `OGLE_Y_BIAS`, `OGLE_EMA_ALPHA`, `OGLE_DEADBAND`, `OGLE_MAX_HZ`, `IRIS_OGLE_DEBUG`.

---

## 9. Integration boundary (the IRIS half)

OGLE's output is consumed by code in the **IRIS repo** (`C:\Users\SuperMaster\Documents\PlatformIO\IRIS-Robot-Face`), added in IRIS session **S136**:

| Piece | File (IRIS repo) | Role |
|-------|------------------|------|
| Gaze bridge daemon | `pi4/hardware/ogle_bridge.py` | reads `/dev/ttyIRIS_OGLE`, parses the contract, gates (conf/size/facing/lost-timeout), EMA-smooths, maps 0..239 → normalized, emits `GAZE:x,y` / `GAZE:LOST` |
| systemd unit | `pi4/scripts/ogle-bridge.service` | runs the daemon after `assistant.service` |
| udev symlink | `pi4/scripts/99-iris-teensy.rules` | binds `ttyIRIS_OGLE` to the node's USB serial (idVendor `303a`; serial captured at bring-up) |
| T41 firmware | `src/main.cpp`, `src/config.h` (S136) | `GAZE:x,y` / `GAZE:LOST` serial commands + a gaze watchdog; `FIRMWARE_VERSION` S136 |
| RD-031 log gates | `pi4/hardware/teensy_bridge.py`, `pi4/assistant.py` | suppress per-frame `GAZE:` logging |

### Transport (important)

The daemon does **not** open the eyes serial port. `teensy_bridge.py` is the single owner of `/dev/ttyIRIS_EYES`. The daemon sends `GAZE:` commands as **UDP datagrams to `127.0.0.1:10500`** (the assistant CMD listener), which forwards them to the bridge. This is the same rule IRIS sleep/wake scripts follow.

### Frame → eye mapping (lives on the Pi4, tunable)

The daemon maps the 0..239 frame center to a normalized −1..1 eye target, mirroring the firmware's old Person Sensor math (`src/main.cpp`):

```
nx = cx / 119.5 − 1.0      (119.5 = (239)/2 ≈ frame half; was 127.5 for the sensor's 0..255 space)
ny = cy / 119.5 − 1.0
if OGLE_FLIP_X: nx = −nx    (default on — mirror, matching the old sensor)
if OGLE_FLIP_Y: ny = −ny
ny += OGLE_Y_BIAS           (default −0.10, look slightly up like the old top+h/3 bias)
clamp both to [−1, 1]
```

X/Y flips depend on the **physical camera mounting** and must be confirmed at the bench (a face at image-left must pull the eyes the correct way).

### Firmware GAZE semantics (T41 S136)

- `GAZE:x,y` (normalized −1..1) → `setAutoMove(false)` + `setTargetPosition(x,y)`, honoring `eyesSpeaking` (tracking freezes during TTS). No per-command serial print (RD-031).
- `GAZE:LOST` → re-enable `setAutoMove(true)` (resume wander).
- **Watchdog:** if GAZE commands stop without a `GAZE:LOST` (daemon/USB death), the firmware resumes wander after `FACE_LOST_TIMEOUT_MS` (mirrors the old Person Sensor lost-timeout).
- OGLE and a revived Person Sensor do not conflict in firmware — the sensor path is gated by `hasPersonSensor()` (false while the sensor is dead); GAZE is independent.

---

## 10. Management plane — WiFi, OTA, board identity

WiFi is a **management plane only**. The gaze DATA path is USB-CDC and runs regardless of WiFi state — boot never blocks on WiFi, and a down AP only costs OTA reachability, not tracking. WiFi exists so the node is OTA-flashable in place (no BOOT+RST USB dance once it is mounted in the IRIS face) and has a fixed, board-independent address/identity on the IRIS LAN.

| Item | Value | Set in |
|------|-------|--------|
| Static IP | `192.168.1.202` | `platformio.ini` build flag `OGLE_STATIC_IP` (also reserve it in the router DHCP) |
| Gateway / subnet / DNS | `192.168.1.1` / `255.255.255.0` / `192.168.1.1` | `OGLE_GATEWAY` / `OGLE_SUBNET` / `OGLE_DNS` |
| Hostname / mDNS | `ogle-iris` → `ogle-iris.local` | `OGLE_HOSTNAME` + `ArduinoOTA.setHostname` |
| WiFi SSID / password | from `platformio_secrets.ini` `[wifi]` | `${wifi.ssid}` / `${wifi.password}` (gitignored) |
| OTA auth password | from `platformio_secrets.ini` `[ota]` | `${ota.password}` (gitignored) |
| USB product string | `OGLE` | build flag `USB_PRODUCT` (shows in lsusb / Device Manager) |
| USB idVendor | `303a` (Espressif S3 native USB) | fixed by silicon |
| USB serial | MAC-derived, unique per board | silicon — used by the Pi4 udev `ttyIRIS_OGLE` rule |
| Firmware version | `OGLE_FW_VERSION` (e.g. `O1`) | `src/main.cpp`; printed `# OGLE boot fw=..`; bump before every flash |

**OTA flashing** (once on the LAN): `pio run -e firebeetle2_esp32s3_ota -t upload` (espota → `192.168.1.202` / `ogle-iris.local`, auth from `[ota]`). USB fallback: flash the default env with the BOOT+RST dance. WiFi/OTA come up **before** the camera in `setup()`, and `ArduinoOTA.handle()` also runs inside the camera-init retry loop, so a bad flash or a camera fault never strands the node off-network — you can always OTA-recover.

**Swap-in identity (two-board hardening):** the WiFi identity (IP `192.168.1.202`, mDNS `ogle-iris`) is **board-independent** — flash either DFR0975 and it takes the same address, so OTA and the IRIS-side daemon need no change on a board swap. The only per-board value is the USB serial behind the `/dev/ttyIRIS_OGLE` udev symlink; swapping boards needs a one-line serial re-capture + rule edit (see Pi4 udev rule and `docs/BRINGUP.md`). To make even that board-independent, flash a fixed USB serial string (advanced; requires `ARDUINO_USB_CDC_ON_BOOT=0` + manual `USB.serialNumber()` before `USB.begin()` — not done by default).

### 10.1 HTTP status/management endpoints (fw `O2`)

A sync `WebServer` on `:80` (pumped by `server.handleClient()` once per `loop()`, next to `ArduinoOTA.handle()`) exposes status + live tuning so the IRIS WebUI can show OGLE and retune it without a reflash. This is **management plane only** — the gaze data path stays USB-CDC, and nothing here is logged per-frame (RD-031). `/health` is computed on request from telemetry mirrored off the last emitted `OGLE,` packet. All endpoints are behind `#if OGLE_WIFI`; if WiFi is down they are simply unreachable and tracking is unaffected.

| Method + path | Purpose |
|---------------|---------|
| `GET /` | **Self-hosted bench console** (fw `O6`) — a ~2 KB vanilla-JS page (PROGMEM, no external deps, works offline on the LAN) that polls `/health` and exposes the `conf`/`facing`/`mode` sliders + a reboot button. Lets the operator watch live status and tune detection from a browser at `192.168.1.202` with **no Pi4 proxy or `curl`** — the self-sufficient path for Phase-2 bench tuning. |
| `GET /health` | `{fw, uptime_ms, fps, rssi, ip, heap, wifi_up, reset, camera_ok, cam_err, cfg{conf,facing_thresh,mode}, face{present,x,y,size,conf,facing,count,age_ms}}`. `face.*` mirrors the last emitted packet; `age_ms` = ms since the last `present=1` frame (GAZE-liveness proxy); `fps` = EMA of processed-frame cadence. `reset` (fw `O6`) = `esp_reset_reason()` as a string (`poweron`/`sw`/`panic`/`brownout`/`task_wdt`/…) — tells a clean boot from a brownout over the network (serves the §11 USB-rail power risk); `wifi_up` (fw `O6`) = STA-connected flag. |
| `GET /config` | Current runtime tuning `{conf, facing_thresh, mode}`. |
| `POST /config?conf=&facing=&mode=` | Validate + apply to the live detector (`detection.confidence()` / `accurate()`/`fast()`) and **persist to NVS** (`Preferences`, namespace `ogle`). `conf` 0.1–1.0, `facing` 0.0–2.0, `mode` `accurate`\|`fast`. Mode flip reallocates the model, so it only fires on an actual change. |
| `POST /reboot` | `ESP.restart()` (OTA-recoverable either way). |

`OGLE_FACING_THRESH` is now only the **boot default** for the NVS-backed `g_facingThresh` — retune live via `POST /config` instead of reflashing (kills the bench TODO). The IRIS WebUI consumes all of this through a Pi4 `/api/ogle` proxy (avoids browser CORS / mixed-content); see the IRIS repo `pi4/iris_web.py`.

---

## 11. Known limits / risks (carry into bench)

- **Detection envelope** on this headless board is ~**±22° / 30–45 cm** out of the box (#9671). Measure the real usable cone + steady fps under room lighting before relying on it. IRIS engages frontally at desk distance, so this should land soft — but verify (see [docs/BRINGUP.md](docs/BRINGUP.md)).
- **`is_facing`** is a landmark heuristic; tune the threshold at the bench.
- **USB rail** draw ~200–500 mA on the Pi4, **plus ~80–150 mA when WiFi is active** — confirm PSU headroom. (`WiFi.setSleep(false)` keeps RF awake for steady camera timing + responsive OTA, at the cost of that draw.)

---

## 12. Repo file map

```
OGLE/
├── platformio.ini                  build envs (USB + OTA), platform/lib pins, build flags
├── platformio_secrets.ini          GITIGNORED — real WiFi + OTA creds ([wifi]/[ota])
├── platformio_secrets.ini.example  template for the above
├── src/main.cpp                    the entire node firmware
├── README.md                       quickstart: contract, build, flash (USB + OTA), Phase-1 acceptance
├── CLAUDE.md                       AI-agent operating rules
├── OGLE_ARCH.md                    this file — architecture / pinout / contract / management plane / integration
├── SNAPSHOT_LATEST.md              current verified state + bring-up status
├── CHANGELOG.md                    completed history
└── docs/
    ├── BRINGUP.md                  operator step-by-step: flash, serial capture, deploy, bench-tune, accept
    └── CLAUDE_PROJECT_SETUP.md      copy/paste blocks for a Claude.ai Project (description / instructions / primer)
```

## 13. Glossary

- **DFR0975** — DFRobot FireBeetle 2 ESP32-S3 (N16R8) board SKU.
- **Frozen contract** — the `OGLE,...` USB-CDC line; a published interface, changed only in lockstep with the Pi4 parser.
- **RD-033** — the IRIS issue this node resolves (dead T4.1 Person Sensor face-tracking).
- **#9671** — espressif/arduino-esp32 GitHub issue documenting the headless RGB565 quality cliff.
- **GAZE** — the T41 serial command OGLE ultimately drives, via the Pi4.
