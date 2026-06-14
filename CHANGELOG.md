<!-- Completed history only. Append new entries at the bottom. Forward-looking work + current state live in SNAPSHOT_LATEST.md. -->

# OGLE Changelog

---

## S136 (2026-06-14) — Phase 1: standalone node created

**Status:** BUILT, REPO-ONLY (operator flashes).

Initial firmware for the OGLE ESP32-S3 face-tracking vision node, the leading fix for IRIS issue RD-033
(dead Teensy 4.1 Person Sensor) with zero wiring into the Teensy enclosure.

- New PlatformIO project: `env:firebeetle2_esp32s3`, board `dfrobot_firebeetle2_esp32s3`, **pinned
  `espressif32@6.5.0`** (arduino-esp32 2.0.14 — last core that ships the esp-dl face-detect model
  EloquentEsp32cam needs; core 3.x dropped it).
- `EloquentEsp32cam` for on-device detection + 5 landmarks @ 240×240 — deliberately dodges the headless
  RGB565 quality cliff on this board (espressif/arduino-esp32 #9671); no hand-rolled ESP-WHO.
- **DFR0975 custom pinout** set directly on `camera.pinout.pins.*` (no Eloquent preset matches this board):
  D2–D9 = 39/40/41/4/7/8/46/48, XCLK 45, PCLK 5, VSYNC 6, HREF 42, SCCB SDA/SCL 1/2, PWDN/RST −1.
- **AXP313A** camera-power enable, **bounded** (10 tries) so V1.1+ direct-powered boards proceed instead
  of hanging on the stock "loop until begin()==0".
- `detection.accurate()` (~80 ms) for landmarks; nearest face = largest bbox area; `is_facing` from
  landmark yaw (`|nose.x − eye-midpoint| / inter-eye`, threshold `OGLE_FACING_THRESH=0.38`).
- **Frozen output contract** over USB-CDC @ 921600: `OGLE,present,x,y,size,conf,facing,count` (x,y = bbox
  center 0..239; size = area px; conf 0..100). No face: `OGLE,0,0,0,0,0,0,0`.
- `pio run` **SUCCESS** — RAM 11.3%, Flash 32.8% of the huge_app partition.
- Library deps use git URLs (the registry shortname `eloquentarduino/EloquentEsp32cam` does not resolve).

Files: `platformio.ini`, `src/main.cpp`, `README.md`, plus the doc set (`CLAUDE.md`, `OGLE_ARCH.md`,
`SNAPSHOT_LATEST.md`, this file, `docs/BRINGUP.md`).

The IRIS-side integration (T41 `GAZE` command, `pi4/hardware/ogle_bridge.py`, udev, log gates) shipped in
the same IRIS session S136 — see the IRIS `CHANGELOG.md` S136 and `OGLE_ARCH.md` § 9.

**Rollback:** `git checkout <commit>~1 -- src/main.cpp platformio.ini` and reflash the prior firmware.
