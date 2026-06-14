# OGLE Snapshot

Current verified state of the OGLE node. Read this at session start. Completed history is in [CHANGELOG.md](CHANGELOG.md); architecture is in [OGLE_ARCH.md](OGLE_ARCH.md).

**Session:** S136 (IRIS session tag) | **Date:** 2026-06-14 | **Branch:** `main`

---

## Status

| Layer | State |
|-------|-------|
| Firmware (`src/main.cpp`) | **BUILT, REPO-ONLY** (fw `O1`). `pio run` SUCCESS (Flash 47.2% with WiFi/OTA). Detection + WiFi/OTA management plane (static `192.168.1.202`, mDNS `ogle-iris`, password OTA). Never flashed yet. |
| Physical OGLE board | **Not flashed.** No board is running OGLE firmware. |
| Pi4 integration (IRIS repo) | **REPO-ONLY**, not deployed — gated on this node being flashed first. |
| End-to-end gaze loop | **Not verified.** No tracking yet. |

Nothing here is FLASHED or VERIFIED. The whole stack is REPO-ONLY pending operator bring-up.

---

## What's verified

- The firmware **compiles and links** against the real EloquentEsp32cam + DFRobot_AXP313A libraries on `espressif32@6.5.0`. All detection API member names (`detection.faces[i]`, `face.leftEye.x`, `hasKeypoints()`, `face.width/height/score`) and the custom `camera.pinout.pins.*` struct were confirmed against library source and compile clean.
- The DFR0975 camera pinout and AXP313A enable sequence are taken from the DFRobot DFR0975 wiki.

## What's NOT yet verified (bench/bring-up TODO)

- Camera actually initializes on the physical board (AXP313A path on V1.0 vs V1.1+).
- The packet stream tracks a real face; plausible `conf`, `size`, `facing` values.
- Real detection cone + steady fps under room lighting (#9671 envelope ~±22° / 30–45 cm).
- `OGLE_FACING_THRESH` tuned to real heads.
- The board's USB serial number (needed for the IRIS udev symlink).
- WiFi associates to the AP and takes static `192.168.1.202`; `ogle-iris.local` resolves.
- OTA flashing works (`pio run -e firebeetle2_esp32s3_ota -t upload`) with the `[ota]` password.
- Set a real `[ota]` password in `platformio_secrets.ini` (change the shipped default); reserve `192.168.1.202` in the router DHCP.

---

## Next action

Operator bring-up, in strict order — see [docs/BRINGUP.md](docs/BRINGUP.md). Do **not** deploy the Pi4 half before this node is flashed and bench-verified (no flashed node ⇒ no USB serial for udev, nothing to test against).

1. Flash this node (BOOT+RST dance), watch the packet stream @ 921600 (Phase 1 acceptance).
2. Flash IRIS **T41 S136** via the Pi4 path.
3. Plug OGLE into the Pi4, capture its USB serial, fill the udev placeholder, deploy the IRIS Pi4 half.
4. Confirm the eyes acquire and **sustain** tracking (Phase 2 — the real gate).

---

## Frozen contract (quick reference)

```
OGLE,present,x,y,size,conf,facing,count\n      x,y = bbox center 0..239
OGLE,0,0,0,0,0,0,0                             no face
```

Full spec: [OGLE_ARCH.md](OGLE_ARCH.md) § 4.
