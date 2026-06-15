# OGLE Snapshot

Current verified state of the OGLE node. Read this at session start. Completed history is in [CHANGELOG.md](CHANGELOG.md); architecture is in [OGLE_ARCH.md](OGLE_ARCH.md).

**Session:** 2026-06-15 review pass | **Date:** 2026-06-15 | **Branch:** `main`

---

## Status

| Layer | State |
|-------|-------|
| Firmware (`src/main.cpp`) | **fw `O6` BUILT, REPO-ONLY** (Flash 48.3%, RAM 20.5%) — board still runs `O5`. O6 adds: self-hosted `GET /` bench console (live status + tuning sliders), `/health` `reset`+`wifi_up` fields, fault-path pacing. Management-plane/robustness only — frozen contract, detection, pinout, platform pin all untouched. Last **FLASHED + VERIFIED**: `O5`. |
| Physical OGLE board | **FLASHED O5 + on WiFi at `192.168.1.202`** (rssi −34 dBm). `camera_ok:1`, fps ~10.4. Detection confirmed live — serial values change on face present. Phase 1 **PASSED**. (O6 not yet flashed.) |
| IRIS WebUI "OGLE Vision" card | **DEPLOYED + VERIFIED** (Pi4 `/home/pi/iris_web.{py,html,js}`, persisted to `/media/root-ro`, md5 RAM==SD, `iris-web.service` active). Card will now show live data since node is up. |
| Pi4 integration (IRIS repo) | **REPO-ONLY**, not deployed — gated on USB serial capture + udev. |
| End-to-end gaze loop | **Not verified.** Phase 2 pending. |

---

## What's verified

- **Camera initializes** on the physical DFR0975 board (`camera_ok:1`). AXP313A bounded-retry path works.
- **Detection is running** at ~10 fps (accurate mode, landmarks). Serial values change when a face is presented to the camera.
- **WiFi** associates and holds static `192.168.1.202` (rssi −34 dBm, excellent).
- **`/health`** responds live: `{"fw":"O5","uptime_ms":10915,"fps":10.4,"rssi":-34,"ip":"192.168.1.202","heap":229092,"camera_ok":1,"cam_err":"", ...}`.
- **OTA** is accessible (ArduinoOTA running) — future reflashes via `pio run -e firebeetle2_esp32s3_ota -t upload`, no USB dance.
- Firmware compiles and links against EloquentEsp32cam + DFRobot_AXP313A on `espressif32@6.5.0`.
- IRIS WebUI "OGLE Vision" card deployed and proxy route live on Pi4.

## What's NOT yet verified (next bring-up steps)

- ~~USB serial number of this board~~ **CAPTURED**: by-id = `usb-Espressif_USB_JTAG_serial_debug_unit_DC:B4:D9:2B:B7:A8-if00` → `/dev/ttyACM2`. udev rule needs `ATTRS{serial}=="DC:B4:D9:2B:B7:A8"`, `SYMLINK+="ttyIRIS_OGLE"` — fill this in the IRIS repo next session.
- Packet stream plausibility: `conf`, `size`, `facing` values at known distances/angles.
- `OGLE_FACING_THRESH` (0.38) tuned to real heads — adjustable live via `POST /config?facing=`.
- `ogle-iris.local` mDNS resolution — static IP `192.168.1.202` works; mDNS not confirmed.
- OTA flash verified end-to-end (ArduinoOTA is running but an OTA upload hasn't been attempted yet).
- Pi4 daemon (`ogle_bridge.py`) connected and forwarding GAZE packets to T41.
- IRIS eyes acquire and **sustain** tracking (Phase 2 — the real gate).

---

## Next action

**Flash `O6`** (OTA preferred now the node is on WiFi): `pio run -e firebeetle2_esp32s3_ota -t upload`, or USB with the BOOT+RST dance. Confirm `# OGLE boot fw=O6` and browse to `http://192.168.1.202/` for the new bench console. Then continue Phase 2.

Phase 2 bring-up — see [docs/BRINGUP.md](docs/BRINGUP.md).

1. Capture this board's USB serial number: plug into Pi4, `ls /dev/serial/by-id/` or `udevadm info`.
2. Fill the udev placeholder in IRIS repo (`ttyIRIS_OGLE` symlink rule).
3. Deploy the Pi4 IRIS half (daemon + udev).
4. Confirm the eyes acquire and **sustain** tracking (Phase 2 acceptance).

Optional tuning now that detection is live:
- `curl -X POST http://192.168.1.202/config?facing=0.30` — tighten the yaw gate if too many off-axis faces trigger `facing:1`.
- `curl -X POST http://192.168.1.202/config?conf=0.40` — lower confidence floor if detection is too sparse.

---

## Frozen contract (quick reference)

```
OGLE,present,x,y,size,conf,facing,count\n      x,y = bbox center 0..239
OGLE,0,0,0,0,0,0,0                             no face
```

Full spec: [OGLE_ARCH.md](OGLE_ARCH.md) § 4.
