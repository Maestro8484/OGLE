# OGLE — Claude Code Rules

> **⛔ THIS REPO IS ARCHIVED (2026-07-04).** The ESP32-S3 + OV2640 approach is retired and
> superseded by `../CyclopsGaze` (Teensy 4.1 + DFRobot SEN0626, native Person-Sensor-bus
> drop-in). Do NOT resume OGLE firmware work or resurrect the `OGLE,...` bridge contract.
> See `CHANGELOG.md` (final entry), `README.md` banner, and CyclopsGaze
> `09_IRIS_INTEGRATION_PLAN.md`. The rules below are frozen historical context.

## Mission Context

This repo holds the firmware for **OGLE**, a standalone ESP32-S3 + OV2640 camera that detects the nearest human face on-device and streams a fixed ASCII packet over USB-CDC. It exists to give the IRIS robot face-tracking back after the Teensy 4.1 Person Sensor died (IRIS issue **RD-033**), **without any wiring into the IRIS Teensy enclosure**. OGLE talks to a Pi4 daemon; the Pi4 forwards gaze to the eyes.

Treat this documentation as executable operational guidance: it is used to build, flash, verify, and integrate real hardware. Read it as instructions, not commentary.

This repo is the firmware half only. The integration half (Pi4 daemon, udev, T41 GAZE command) lives in the **separate IRIS repo** — see [OGLE_ARCH.md](OGLE_ARCH.md) § Integration Boundary.

---

## Repository Authority

Canonical source of truth (local repo on SuperMaster desktop):

`C:\Users\SuperMaster\Documents\PlatformIO\OGLE`

This repo is **independent of the IRIS repo**. IRIS deploy gates, the Pi4 read-only overlayfs, and the IRIS `/media/root-ro` persistence rule **do NOT apply here** — OGLE firmware is flashed to the ESP32-S3 over USB, not deployed to the Pi4. (The Pi4-side daemon that consumes OGLE's output lives in the IRIS repo and DOES follow IRIS deploy rules.)

Trust order: (1) local file contents, (2) local `git status` / `git log`, (3) a live build (`pio run`), (4) live serial output from a flashed board, (5) GitHub remote only after fetch/compare.

---

## Session Start

Every session must begin with:

```text
Branch:        [must be main — if not, stop and ask]
Last commit:   [hash + message]
Working tree:  [clean / dirty — if dirty, reconcile before editing]
Task:          [one sentence]
Files to edit: [explicit list]
Risk:          [what could break — usually: a flash that bricks/soft-bricks the only built node]
Rollback:      [git checkout + reflash the prior firmware]
```

Required pre-flight reads:
1. `git status`
2. This file (`CLAUDE.md`)
3. [SNAPSHOT_LATEST.md](SNAPSHOT_LATEST.md) — current verified state + bring-up status
4. [OGLE_ARCH.md](OGLE_ARCH.md) — only when touching the camera, the contract, detection, or integration
5. The exact source files for the task, read in full before editing

---

## Status Terminology (use these exact words)

- **REPO-ONLY** — files changed/committed locally; the physical OGLE board is unchanged.
- **BUILT** — `pio run` succeeds against the change (compiles + links), but not flashed.
- **FLASHED** — firmware written to the ESP32-S3 board over USB.
- **VERIFIED** — behavior observed on the flashed board (serial packet stream watched at the bench, or the full IRIS gaze loop observed tracking a face).

Do not call anything "done," "working," or "complete" unless it is FLASHED + VERIFIED on the real board.

---

## Hard Rules

- **The output contract is FROZEN.** `OGLE,present,x,y,size,conf,facing,count\n` is a published interface the Pi4 daemon parses field-for-field. Do not change field order, count, units, or the 0..239 frame space without simultaneously updating the IRIS-side parser (`pi4/hardware/ogle_bridge.py`) and the spec in [OGLE_ARCH.md](OGLE_ARCH.md). Adding diagnostic `#`-prefixed lines is safe (the daemon ignores them).
- **Do not bump the platform off `espressif32@6.5.0`** (arduino-esp32 2.0.14) without re-verifying that face detection still links. Newer cores (3.x) dropped the bundled esp-dl human-face-detect model that EloquentEsp32cam depends on. This is the single most likely way to break the build silently.
- **Use EloquentEsp32cam for detection.** Do not hand-roll raw ESP-WHO — that re-hits the headless RGB565 quality cliff this board is known for (espressif/arduino-esp32 #9671), which the library already solves.
- **Bump `FIRMWARE_VERSION`** (top of `src/main.cpp` boot banner) before every flash, and confirm the new value prints on boot. It is the only reliable way to know what the board is running.
- One task per session. One implementation pass per batch. Commit each batch separately.
- Read live files before editing; never write from memory.
- Preserve working behavior unless the behavior is the identified bug.
- Provide rollback steps (git + reflash) for every firmware change.
- Update docs after meaningful changes — `CHANGELOG.md` is not optional and is not deferrable to "next session." Current state goes in `SNAPSHOT_LATEST.md`; completed work goes in `CHANGELOG.md`.
- **Never push to GitHub unless explicitly told `PUSH` in the current session.**
- **Never flash a board** without the operator's go-ahead in the session — Claude builds + bumps the version, then STOPS; the operator runs the upload (board is bench-handled, BOOT+RST dance required).

---

## Frozen Interface (do not touch without the matching IRIS-side change)

- The USB-CDC output contract (above).
- The DFR0975 camera pinout in `applyDFR0975Pinout()` — these are physical board traces, not preferences.

## Build / Flash Workflow

```powershell
pio run -e firebeetle2_esp32s3                 # build (Claude does this)
pio run -e firebeetle2_esp32s3 -t upload       # USB flash — operator, after BOOT+RST dance
pio run -e firebeetle2_esp32s3_ota -t upload   # OTA flash over WiFi (192.168.1.202 / ogle-iris.local) — once on the LAN
pio device monitor -e firebeetle2_esp32s3      # watch the packet stream @ 921600
```

USB flash entry (S3 native USB won't always auto-enter the bootloader): hold **BOOT**, tap **RST**, release **BOOT**, run upload, then tap **RST** to run. Once the node is on WiFi, prefer OTA (no USB dance). Bump `OGLE_FW_VERSION` (top of `src/main.cpp`) before every flash and confirm `# OGLE boot fw=..` on the monitor — it is the only reliable way to know what the board runs. WiFi/OTA = management plane only; the gaze data path is USB-CDC. Full steps + secrets setup in [README.md](README.md), [docs/BRINGUP.md](docs/BRINGUP.md), and [OGLE_ARCH.md](OGLE_ARCH.md) § 10.

---

## Source-of-Truth Before Any Technical Claim

All claims about the camera pinout, the AXP313A, the detection API, the output contract, the platform/lib pins, or the integration path must be verified against this repo (and, for the Pi4 side, the IRIS repo) in the current session. Memory and prior conversation are not authoritative. The detection API member names (`face.leftEye.x`, `detection.faces[i]`, `hasKeypoints()`, …) were confirmed against the EloquentEsp32cam source at S136 — re-confirm if the library version changes.
