# Handoff — OGLE /health endpoint + IRIS WebUI status panel

Self-contained handoff for a fresh Claude Code session. Spans two repos. Read this, then the anchors listed under "First reads," then work. Nothing here is started yet — all REPO-ONLY.

## Context (cold-start)

OGLE is a standalone ESP32-S3 + OV2640 face-tracking camera (DFRobot DFR0975) that replaces IRIS's dead Teensy-4.1 Person Sensor (RD-033). It streams a frozen `OGLE,present,x,y,size,conf,facing,count` packet over USB-CDC to the Pi4 (`/dev/ttyIRIS_OGLE`); `pi4/hardware/ogle_bridge.py` maps that to `GAZE:` commands for the eyes. As of the last session OGLE also has a WiFi/OTA management plane: static IP **192.168.1.202**, mDNS **ogle-iris**, password OTA. All of this is BUILT/REPO-ONLY — the node has **not been flashed** yet.

Two repos:
- OGLE firmware: `C:\Users\SuperMaster\Documents\PlatformIO\OGLE` (separate repo; OTA env `firebeetle2_esp32s3_ota`).
- IRIS: `C:\Users\SuperMaster\Documents\PlatformIO\IRIS-Robot-Face` (Pi4 WebUI + the gaze bridge live here).

## First reads (do these, in order, before editing)

1. `OGLE/CLAUDE.md` + `OGLE/OGLE_ARCH.md` § 10 (management plane — WiFi/OTA already in place) and § 4 (frozen contract).
2. IRIS `CLAUDE.md` (deploy gates, overlayfs persistence, status terms) — the Pi4 WebUI is an IRIS deploy target.
3. The existing IRIS WebUI resource-monitor feature to COPY THE PATTERN (added RD-032/S131): `pi4/iris_web.py` (`/api/sysstat` — computed on request, never logged), `pi4/iris_web.html` (Resource Monitor card), `pi4/iris_web.js` (10 s poll + sparkline). The OGLE panel should mirror this exactly.

## Tasks

### #2 — change the shipped OTA password (trivial; may already be done)
In `OGLE/platformio_secrets.ini` (gitignored, local only) set `[ota] password` to a real value. Nothing else references the literal. If the operator already changed it, skip.

### #5 — OGLE `/health` HTTP endpoint (firmware, OGLE repo)
Add a tiny HTTP server to `OGLE/src/main.cpp` that serves JSON on the static IP. Suggested shape:
```
GET http://192.168.1.202/health  ->
{ "fw":"O1", "uptime_ms":..., "fps":..., "rssi":..., "ip":"192.168.1.202",
  "face": { "present":0/1, "x":.., "y":.., "size":.., "conf":.., "facing":0/1, "count":.., "age_ms":.. } }
```
Constraints / gotchas:
- Use `WebServer` (sync) or `AsyncWebServer`. Sync `WebServer` is simplest; call `server.handleClient()` once per `loop()` alongside `ArduinoOTA.handle()`. Detection is ~80 ms/frame, so the endpoint responds between frames — fine for a status poll.
- Track `fps` and `last_face` from the existing loop (store the last emitted packet fields + a millis timestamp). Do NOT add per-frame logging (RD-031).
- WiFi may be down (boot never blocks on it) — the endpoint just won't be reachable; that's acceptable. Keep it behind `#if OGLE_WIFI`.
- Bump `OGLE_FW_VERSION` (e.g. `O2`) and confirm on the boot banner. Build: `pio run -e firebeetle2_esp32s3`.
- Memory: WiFi+OTA already at Flash 47.2%; a small WebServer is fine, but re-check the build.

### WebUI — surface OGLE status in the IRIS web UI (IRIS repo, Pi4 deploy)
Add an "OGLE Vision" card to the IRIS WebUI mirroring the Resource Monitor card. **Recommended transport: a Pi4 proxy** (avoids browser CORS / mixed-content to the node):
- `pi4/iris_web.py`: add `/api/ogle` that fetches `http://192.168.1.202/health` (short timeout, cached ~1 s) and returns it. Computed on request, never logged (mirror `/api/sysstat`).
- `pi4/iris_web.html`: add the card (present/conf/size/facing, fps, rssi, last-face age, a "tracking?" indicator).
- `pi4/iris_web.js`: 10 s poll of `/api/ogle` (reuse the sysstat poll/sparkline pattern).
- Optional: also surface whether `ogle-bridge.service` is sending GAZE (the daemon could expose a counter, or infer from `/health` face age). Keep scope tight — a read-only status card first.

## Dependencies / gates (important)

- **The whole feature can be written REPO-ONLY but only VERIFIED after the OGLE node is flashed** and on WiFi (`/health` needs the live node; the WebUI card needs `/api/ogle` to reach it). Don't claim VERIFIED otherwise. This is the same "don't stack on an unflashed node" gate from bring-up.
- IRIS Pi4 WebUI files are an **IRIS deploy target**: overlayfs dual-write + md5 per IRIS `CLAUDE.md`/`/deploy`. REPO-ONLY until the operator authorizes deploy.
- Status terms: REPO-ONLY / BUILT / FLASHED (OGLE) / DEPLOYED (Pi4) / VERIFIED.

## Acceptance

- OGLE: `curl http://192.168.1.202/health` (or `ogle-iris.local`) returns valid JSON that updates as a face moves.
- WebUI: the OGLE card shows live present/conf/fps and a face-age that drops to ~0 when you sit in front of IRIS, climbs when you leave.

## Close-out

Update OGLE `CHANGELOG.md`/`SNAPSHOT_LATEST.md` and IRIS `CHANGELOG.md` (mandatory). Commit each repo separately. No push unless told `PUSH`. Docs one-paragraph-per-line (no hard wrap).
