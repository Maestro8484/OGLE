<!-- Completed history only. Append new entries at the bottom. Forward-looking work + current state live in SNAPSHOT_LATEST.md. -->

# OGLE Changelog

---

## S136 (2026-06-14) — Phase 1: standalone node created

**Status:** BUILT, REPO-ONLY (operator flashes).

Initial firmware for the OGLE ESP32-S3 face-tracking vision node, the leading fix for IRIS issue RD-033 (dead Teensy 4.1 Person Sensor) with zero wiring into the Teensy enclosure.

- New PlatformIO project: `env:firebeetle2_esp32s3`, board `dfrobot_firebeetle2_esp32s3`, **pinned `espressif32@6.5.0`** (arduino-esp32 2.0.14 — last core that ships the esp-dl face-detect model EloquentEsp32cam needs; core 3.x dropped it).
- `EloquentEsp32cam` for on-device detection + 5 landmarks @ 240×240 — deliberately dodges the headless RGB565 quality cliff on this board (espressif/arduino-esp32 #9671); no hand-rolled ESP-WHO.
- **DFR0975 custom pinout** set directly on `camera.pinout.pins.*` (no Eloquent preset matches this board): D2–D9 = 39/40/41/4/7/8/46/48, XCLK 45, PCLK 5, VSYNC 6, HREF 42, SCCB SDA/SCL 1/2, PWDN/RST −1.
- **AXP313A** camera-power enable, **bounded** (10 tries) so V1.1+ direct-powered boards proceed instead of hanging on the stock "loop until begin()==0".
- `detection.accurate()` (~80 ms) for landmarks; nearest face = largest bbox area; `is_facing` from landmark yaw (`|nose.x − eye-midpoint| / inter-eye`, threshold `OGLE_FACING_THRESH=0.38`).
- **Frozen output contract** over USB-CDC @ 921600: `OGLE,present,x,y,size,conf,facing,count` (x,y = bbox center 0..239; size = area px; conf 0..100). No face: `OGLE,0,0,0,0,0,0,0`.
- `pio run` **SUCCESS** — RAM 11.3%, Flash 32.8% of the huge_app partition.
- Library deps use git URLs (the registry shortname `eloquentarduino/EloquentEsp32cam` does not resolve).

Files: `platformio.ini`, `src/main.cpp`, `README.md`, plus the doc set (`CLAUDE.md`, `OGLE_ARCH.md`, `SNAPSHOT_LATEST.md`, this file, `docs/BRINGUP.md`).

The IRIS-side integration (T41 `GAZE` command, `pi4/hardware/ogle_bridge.py`, udev, log gates) shipped in the same IRIS session S136 — see the IRIS `CHANGELOG.md` S136 and `OGLE_ARCH.md` § 9.

**Rollback:** `git checkout <commit>~1 -- src/main.cpp platformio.ini` and reflash the prior firmware.

---

## 2026-06-14 — WiFi + OTA management plane, secrets hygiene, IRIS doc integration

**Status:** BUILT, REPO-ONLY. `pio run` SUCCESS (Flash 47.2% with the WiFi/OTA stack).

Hardening pass to make OGLE a permanent, swap-in replacement for the dead T4.1 Person Sensor.

- **WiFi (management plane only)** — `WiFi.h`, static IP **192.168.1.202** (gw `.1`, /24, DNS `.1`), hostname/mDNS **`ogle-iris`**, auto-reconnect, `setSleep(false)`. Boot does **not** block on WiFi (bounded 6 s) — the gaze DATA path stays USB-CDC and runs regardless. `OGLE_FW_VERSION` (`O1`) added to the boot banner.
- **OTA (ArduinoOTA)** — password-protected (`[ota]` in secrets), hostname `ogle-iris`. Brought up **before** the camera and serviced inside the camera-init retry loop, so a bad flash / camera fault never strands the node off-network. New env `firebeetle2_esp32s3_ota` (`espota` → `192.168.1.202`): `pio run -e firebeetle2_esp32s3_ota -t upload`.
- **Identity** — USB product string set to `OGLE` (idVendor `303a`); per-board MAC serial still backs the Pi4 `ttyIRIS_OGLE` udev symlink. WiFi identity (IP + mDNS) is **board-independent**, so a swap to the spare DFR0975 needs no daemon/OTA change (only a one-line udev serial re-capture).
- **Secrets hygiene** — WiFi + OTA creds moved out of `platformio.ini` into gitignored `platformio_secrets.ini` (`${wifi.*}` / `${ota.password}`), with `platformio_secrets.ini.example`. (Local history was rewritten earlier so the plaintext WiFi creds were never in a pushable commit.)
- **IRIS-side docs updated** (in the IRIS repo, same date) so all references are accurate with OGLE as the staged eye-tracking source: `IRIS_ARCH.md` (System Roles, System Architecture network table + `192.168.1.202`, udev table + `ttyIRIS_OGLE`, T4.1 Person Sensor section marked DEAD/superseded, Serial Protocol + `GAZE`/`OGLE,` packet), `CLAUDE.md` (symlink hard rule + OGLE ownership note). The OGLE camera mounts in the same IRIS face hole the dead Person Sensor's lens occupied. The Teensy **4.0** Person Sensor (servo pan) is a different chip and still works.
- All docs unwrapped to one-paragraph-per-line; `OGLE_ARCH.md` gained § 10 (management plane).

**Rollback:** `git checkout <commit>~1 -- src/main.cpp platformio.ini` and reflash the prior firmware (USB or OTA).

---

## 2026-06-14 — HTTP status/management endpoints + live runtime tuning (fw `O2`)

**Status:** BUILT, REPO-ONLY. `pio run` SUCCESS (Flash 47.2% → **48.1%**, RAM 20.5% — +0.9% flash for the sync `WebServer` + `Preferences`). Not flashed yet; endpoints are unreachable until the node is on WiFi.

Adds a small management-plane HTTP server (sync `WebServer` on `:80`, `server.handleClient()` pumped once per `loop()` alongside `ArduinoOTA.handle()`) so the Pi4 WebUI can show OGLE status and retune detection without a reflash. The frozen USB-CDC gaze contract is untouched, and nothing here is logged per-frame (RD-031) — `/health` is computed on request from telemetry mirrored off the last emitted packet.

- **`GET /health`** → JSON `{fw, uptime_ms, fps, rssi, ip, heap, cfg{conf,facing_thresh,mode}, face{present,x,y,size,conf,facing,count,age_ms}}`. `face.*` mirrors the last emitted `OGLE,` packet; `age_ms` = ms since the last `present=1` frame (a GAZE-liveness proxy). `fps` is an EMA of the processed-frame cadence. All behind `#if OGLE_WIFI`.
- **Runtime tuning (live, persisted to NVS):** `GET /config` returns `{conf, facing_thresh, mode}`; `POST /config?conf=&facing=&mode=accurate|fast` validates, applies to the live detector (`detection.confidence()` / `accurate()`/`fast()`), and persists via `Preferences` (namespace `ogle`). `OGLE_FACING_THRESH` is now a runtime default, not a compile-time constant — **kills the bench TODO "tune facing thresh by reflashing."** Mode flip reallocates the model, so it only fires on an explicit change.
- **`POST /reboot`** → restarts the node (always OTA-recoverable). `onNotFound` returns JSON 404.
- `OGLE_FW_VERSION` bumped `O1` → **`O2`**; boot banner now also prints `# HTTP up :80 (/health /config /reboot)`.

Consumed by the IRIS WebUI "OGLE Vision" card via a Pi4 `/api/ogle` proxy (IRIS repo, same date). VERIFY gate unchanged: nothing is reachable/verified until the operator flashes the node and it associates to WiFi.

**Rollback:** `git checkout <commit>~1 -- src/main.cpp` (reverts to `O1`, no HTTP server) and reflash (USB or OTA).

---

## 2026-06-14 — USB-serial diagnostics + camera-fault resilience (fw `O3` → `O4`)

**Status:** BUILT, REPO-ONLY. `pio run` SUCCESS (Flash 48.2%, RAM 20.5%). Not flashed; the node is currently running an earlier build (see SNAPSHOT bring-up note).

Triggered by an operator bring-up where the node "couldn't be found on the network." Pi4-side probing proved the node **is** on WiFi at `192.168.1.202` (ping 0% loss, MAC `dc:b4:d9:2b:b7:a8` = Espressif OUI) with **port 80 open but `/health` timing out** — the signature of firmware stuck in `setup()`'s `camera.begin()` retry loop (which pumped only `ArduinoOTA.handle()`, never `server.handleClient()`), so `loop()` never ran. "Can't find it" was mDNS (`ogle-iris.local`) not resolving; the static IP was always reachable.

- **`O3` — USB-serial diagnostics** (for "is it on WiFi? is it seeing faces?" at the bench, all `#`-prefixed/daemon-safe, gated by `OGLE_DIAG`, cadence `OGLE_DIAG_MS`=3000):
  - `WiFi.onEvent()` logs associate / **GOT IP** / **DISCONNECTED with reason code** (15=wrong password, 201=AP not found/out of range, …) — catches post-boot auto-reconnects too.
  - Boot line now prints SSID + **MAC** + target IP; the 6 s-timeout message prints the raw `WiFi.status()`.
  - 3 s **heartbeat**: `# hb t=.. wifi=UP ip=.. rssi=.. fps=.. face=.. conf=.. cnt=.. heap=..`, emitted from the top of `loop()` so it reports even when capture/detection is failing.
- **`O4` — camera-fault resilience:**
  - The `camera.begin()` retry loop now also pumps `server.handleClient()` (not just OTA) with a short 50 ms delay, so **`GET /health` keeps answering during a camera fault** (`camera_ok:0`) instead of hanging — the node shows up "online, camera FAULT" in the WebUI instead of looking dead. Failure print throttled to ~once/2 s.
  - New `g_cameraOk` flag (set true after `camera.begin()` succeeds), surfaced as **`"camera_ok"`** in `/health`.

**Rollback:** `git checkout <commit>~1 -- src/main.cpp` and reflash. The currently-flashed build is unaffected until the operator OTA/USB-flashes `O4`.

---

## 2026-06-14 — Camera error string in `/health` (fw `O5`)

**Status:** BUILT, REPO-ONLY. `pio run` SUCCESS (Flash 48.2%, RAM 20.5%). Not flashed.

Small remote-diagnosis hardening: surface the exact `camera.begin()` failure reason in `/health` so it can be read over the network without USB serial open.

- `g_camErr` (declared as a global `String` in O4 but not wired) is now captured in the `camera.begin()` retry loop: `g_camErr = camera.exception.toString()` before each serial print (throttled ~once/2 s).
- `/health` JSON gains `"cam_err":"<string>"` immediately after `"camera_ok"`, e.g. `"cam_err":"[camera] Failed to init sensor"`. Empty string when camera is OK.
- `/health` buffer bumped 512 → 640 bytes to accommodate the error string.
- `OGLE_FW_VERSION` bumped `O4` → **`O5`**.

**Rollback:** `git checkout <commit>~1 -- src/main.cpp` and reflash (USB COM16 or OTA at 192.168.1.202). ArduinoOTA is running during the camera-fault loop so OTA flash is viable even with a stuck camera.

**VERIFIED (same session):** Operator flashed O5 (USB, COM16). Serial confirms detection live — values change on face presented. `/health` returns `{"fw":"O5","fps":10.4,"rssi":-34,"camera_ok":1,"cam_err":"", ...}`. `camera_ok:1`, Phase 1 **PASSED**.

---

## 2026-06-15 — Self-hosted bench console + reset/wifi diagnostics + fault-path pacing (fw `O6`)

**Status:** BUILT, REPO-ONLY. `pio run` SUCCESS (Flash 48.2% → **48.3%**, RAM 20.5% — +~2 KB for the PROGMEM HTML). Not flashed.

Review-pass hardening of the **management plane and robustness only** — the frozen `OGLE,` USB-CDC data contract, the detection algorithm, the DFR0975 pinout, and the `espressif32@6.5.0` pin are all untouched.

- **`GET /` self-hosted bench console** — a ~2 KB vanilla-JS page served from PROGMEM (`send_P`, 0 RAM until requested, no external deps so it works offline on the IRIS LAN). Polls `/health` every 750 ms (live face/fps/heap/rssi/camera_ok/reset) and exposes the same tuning sliders the Pi4 proxy does (`conf`, `facing_thresh`, `mode`) plus a reboot button, all POSTing to `/config`. Makes the node **self-sufficient for Phase-2 bench tuning** — browse to `192.168.1.202`, no Pi4 proxy or `curl` needed. Previously `/` returned the JSON 404.
- **`/health` gains `reset` + `wifi_up`** — `reset` maps `esp_reset_reason()` to a short string (`poweron`/`sw`/`panic`/`brownout`/`task_wdt`/…). Directly serves the documented USB-rail power risk (OGLE_ARCH §11): a node that keeps reappearing with `reset:"brownout"` is a PSU-headroom problem, readable over the network without USB serial. Buffer bumped 640 → 768 B. Additive JSON only — the Pi4 daemon ignores HTTP entirely; the IRIS WebUI just sees extra fields.
- **Fault-path pacing in `loop()`** — a persistent post-boot camera fault makes `camera.capture()` fail instantly, which previously tight-looped and flooded the CDC (and the Pi4 parser) with thousands of `OGLE,0` lines/sec. Added a 20 ms `delay()` on the **error branch only** (caps it at ~50 Hz); healthy no-face frames are still paced by the ~80 ms `detection.run()`, and the mgmt plane already ran at the top of `loop()`, so OTA/HTTP stay responsive.
- `OGLE_FW_VERSION` bumped `O5` → **`O6`**; boot banner now prints `# HTTP up :80 (/ /health /config /reboot)`.

**Deferred (proposed, not implemented — each risks the VERIFIED detection path, own session):** a `/snapshot` JPEG endpoint (view the live frame in a browser to confirm camera mounting + X/Y flip direction — the unverified Phase-2 item) and multi-face nearest-face hysteresis (stop "nearest" flip-flopping between two equidistant faces; lower priority since the Pi4 already EMA-smooths).

**Rollback:** `git checkout <commit>~1 -- src/main.cpp` (reverts to `O5`) and reflash (USB COM16 or OTA at 192.168.1.202).

---

## 2026-06-15 — Face-detect threshold bug fix + OGLE_DEBUG diagnostic layer (fw `O7`)

**Status:** BUILT, REPO-ONLY (Flash 48.3%, RAM 20.5%). Board on SuperMaster USB runs O5; all-zeros symptom under investigation.

### Root cause analysis

In `accurate()` (two-stage) mode the detection pipeline is:
```
frame → MSR01 (score_thresh=0.1) → candidates → MNP01 (score_thresh=0.5) → results
                                                     ↑
                                      this threshold was never wired to the API
```
`detection.confidence(g_conf)` sets `_confidence` — a **post-filter** that runs after MNP01. `MNPConfig` default is `score_thresh=0.5`, and that value is never updated when the operator calls `POST /config?conf=0.25`. Any face whose MNP01 score is below 0.5 is dropped before our code sees it; `detection.results` is empty; `detection.count()` returns 0; output is always `OGLE,0,0,0,0,0,0,0`. Setting conf=0.25 via the API had **zero effect** on the actual detection gate.

The same gap exists in `fast()` (single-stage) mode: `fast()` sets `msr.score_thresh=0.3`, but `_confidence` can't go below that — the API accepts 0.1 but MSR01's own threshold is the real floor.

### Fix

`applyConfig()` now propagates `g_conf` to both model stage thresholds:
- **Accurate mode**: `detection.mnp.config.score_thresh = clamp(g_conf, 0.05, 0.5)` (stage-2 gate)
- **Fast mode**: `detection.msr.config.score_thresh = clamp(g_conf, 0.05, 0.5)` (single-stage gate)

The `_confidence` post-filter call (`detection.confidence(g_conf)`) is kept for consistency. Clamp floor 0.05 passes nearly everything; 0.5 is the original MNP default so the fix is backward-compatible at the default conf=0.5.

### Debug layer

New `OGLE_DEBUG` flag (enable with `-DOGLE_DEBUG=1`, env `firebeetle2_esp32s3_debug`). Every `OGLE_DEBUG_EVERY=30` frames (~3 s at 10 fps) emits `#`-prefixed lines (daemon-safe) showing:
- `# DBG results=N count=M conf_thr=X mnp_thr=Y heap=Z` — raw model output count vs. post-filter count; effective thresholds
- `# DBG face[i] score=X.XXX box=...` — raw MNP01 score for each result (up to 5)
- `# DBG pixsum16=N framelen=... w=... h=... fmt=...` — pixel health check (sum 0 = black frame)

Pixel health check samples 16 evenly-spaced bytes from the raw JPEG buffer. Boot line now prints `# OGLE boot fw=O7 psram=1 psramSz=N heap=N`.

### Build artifacts

- `pio run -e firebeetle2_esp32s3` → clean O7 (threshold fix only, no debug spam)
- `pio run -e firebeetle2_esp32s3_debug` → debug O7 (threshold fix + OGLE_DEBUG=1)

**Rollback:** `git checkout <commit>~1 -- src/main.cpp platformio.ini` and reflash (USB or OTA).

---

## 2026-06-15 — FOV/range investigation + sharpness tuning + resize_scale live control (fw `O8`)

**Status:** BUILT, REPO-ONLY (Flash 48.4%, RAM 20.5%). Board on SuperMaster USB still runs O5.

### Research findings (Handoff-1)

Full investigation of whether higher capture resolution can extend detection range:

- **SVGA/higher capture for detection is NOT feasible without library modification.** `detection.h:104` hard-checks `camera.resolution == 240×240` and rejects any other size. The internal RGB888 buffer is hardcoded to `240*240*3 = 172 KB`; decoding SVGA (800×600) into it would overflow and crash. Bypassing requires either patching EloquentEsp32cam or replacing the detection pipeline entirely — both violate the "no hand-rolled ESP-WHO" hard rule.
- **`resize_scale = 0.2`** is the Espressif canonical default used in every official example (`CameraWebServer`, ESP-WHO). It controls the MSR01 image pyramid scale. The field is publicly accessible as `detection.msr.config.resize_scale`. Safe range for live tuning: `[0.05, 0.5]`.
- **OV2640 sharpness** (`set_sharpness`) defaults to 0 (off); max is 2. Setting it to max improves edge definition, directly helping the neural net resolve facial features at longer distance.

### Changes

- **OV2640 `set_sharpness(s, 2)`** added to the AEC stabilization block in `setup()`. Zero risk to contract; helps detect distant faces by producing sharper JPEG images for the `fmt2rgb888` conversion.
- **`g_resizeScale`** (`OGLE_RESIZE_SCALE` compile-time default, 0.2) added as an NVS-backed live-tunable. Propagated in `applyConfig()` → `detection.msr.config.resize_scale`. Exposed via:
  - `GET /config` → new `"resize_scale"` field
  - `POST /config?resize=0.xx` → clamps to `[0.05, 0.5]`, applies immediately + saves to NVS
  - `GET /health` → `cfg.resize_scale`
  - WebUI bench console: new **resize scale** slider (range 0.05–0.5, step 0.05) with inline label noting this is the detection range knob
- **Debug dump** gains `resize=X.XXX` in the `# DBG` line.
- `platformio.ini` gains commented-out `-DOGLE_RESIZE_SCALE=0.2` doc entry.
- `OGLE_FW_VERSION` bumped **`O7` → `O8`**.

### Tuning guidance

At the bench (browse `192.168.1.202`):
1. Flash O8, confirm `# OGLE boot fw=O8` and `# camera AEC stabilised (aec2=off gainceiling=4x sharpness=2)`.
2. Check baseline detection distance with O8 defaults.
3. If detection drops out at distance → try `POST /config?resize=0.15` or `0.1` (lower = smaller minimum face = longer range, but slower + more false positives).
4. If false-positive rate increases → raise resize_scale back toward 0.2.

The `resize_scale` setting persists to NVS across reboots, so tuned values survive power cycles.

**Rollback:** `git checkout <commit>~1 -- src/main.cpp platformio.ini` and reflash (USB or OTA).

---

## 2026-07-04 — REPO ARCHIVED / TOMBSTONED (ESP32 approach retired)

**Status:** ARCHIVED. No further OGLE development. Reference only.

The ESP32-S3 (DFR0975) + OV2640 vision-node approach is retired. It never reached
reliable end-to-end face tracking at IRIS's real bench distance/lighting — the last
recorded on-board state was the all-zeros / low-confidence "threshold-chain gap"
(fw O7/O8 attempted a fix but it was never bench-confirmed to track end-to-end).
Research concluded a **Teensy 4.1 + DFRobot SEN0626** node is substantially more
reliable for face-tracking gaze than the ESP32 camera path.

**IRIS HANDOFF C decision (2026-07-04):**
- **Successor repo:** `../CyclopsGaze` (T4.1 + SEN0626, Modbus/UART, emulates the
  Useful Sensors Person Sensor byte-for-byte). CyclopsGaze is the durable gaze-node
  identity going forward; OGLE is tombstoned.
- **Integration path:** the successor feeds IRIS as a **native Person-Sensor-bus
  drop-in** (read directly by IRIS's own T4.1), **not** via OGLE's old USB-CDC →
  Pi4 `ogle_bridge.py` → UDP `GAZE:` bridge. The `OGLE,...` frozen contract is
  therefore also retired.
- **IRIS-side cleanup already done (IRIS S184, HANDOFF A):** `pi4/hardware/ogle_bridge.py`,
  `pi4/scripts/ogle-bridge.service`, the `ttyIRIS_OGLE` udev stanza, every `/api/ogle*`
  route, and the WebUI OGLE cards were removed from the IRIS repo. The T41 `GAZE`
  handler was removed earlier (IRIS S140).

**What is preserved here (reference only):** the DFR0975 → ESP32-S3 DVP pinout, the
AXP313A bounded power-up, the EloquentEsp32cam / arduino-esp32 #9671 headless-RGB565
notes, and the WiFi/OTA management-plane design. None of it is a live target.

**Rollback / un-archive:** not planned. If the ESP32 path is ever revisited, remove the
ARCHIVED banners in `README.md` and `SNAPSHOT_LATEST.md` and reconcile against whatever
CyclopsGaze integration is live at that time — but the standing research recommendation
is T4.1+SEN0626, not this board.
