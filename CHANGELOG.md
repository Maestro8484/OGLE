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
