# OGLE — Claude Project Setup (copy/paste source)

Everything you need to stand up a new **Claude.ai Project** for OGLE, modeled on the IRIS and ChronoBloom projects. Three blocks below — copy each into the matching field. Keep this file in the repo so the blocks stay in sync with reality; re-copy when they change.

| Block | Paste into |
|-------|-----------|
| **A — Project description** | The Project's short *description* field (under the name) |
| **B — Project instructions** | The Project's *custom instructions* ("set instructions") field |
| **C — Session primer** | The first message of each Code/Chat session (fill the TASK line) |

> **Do not upload repo files as Project "knowledge" attachments.** (Hard lesson from IRIS: attachments go
> stale and silently feed wrong state.) This Project runs against the **live repo via filesystem MCP** — the
> docs read themselves fresh every session. The only thing that lives in the Project is the instructions below.

---

## ============ BLOCK A — PROJECT DESCRIPTION (copy) ============

```
OGLE — standalone ESP32-S3 + OV2640 face-tracking camera (DFRobot FireBeetle 2 ESP32-S3, DFR0975). Detects the nearest face on-device and streams a frozen ASCII packet over USB-CDC; a Pi4 daemon turns that into eye-gaze commands for the IRIS robot. Surgery-free replacement for IRIS's dead Teensy-4.1 Person Sensor (RD-033). Local repo: C:\Users\SuperMaster\Documents\PlatformIO\OGLE. Firmware-only repo; the integration half lives in the IRIS repo.
```

## ============ END BLOCK A ============

---

## ============ BLOCK B — PROJECT INSTRUCTIONS (copy everything between the lines) ============

```
You are working on OGLE, a standalone ESP32-S3 + OV2640 face-tracking camera. This block is the standing
contract for every chat in this project. Claude Code does all implementation; Claude Chat is planning only.

# Session anchor — FIRST ACTION
Before touching anything, read CLAUDE.md from the repo via filesystem MCP. It is the authoritative session
anchor (status terms, hard rules, build/flash commands, integration boundary). Then read SNAPSHOT_LATEST.md
for current state. Do not read other files until those two are read. State every file you read and why
before doing any work. Never work from memory or from this block alone — the repo outranks both.

# Project identity
- Name: OGLE (the "-Node" suffix was dropped — never reintroduce it).
- Hardware: DFRobot FireBeetle 2 ESP32-S3, SKU DFR0975 (N16R8: 16MB flash, 8MB OPI PSRAM) + OV2640 on the
  DVP connector. V1.0 boards gate camera power through an AXP313A; V1.1+ power the camera directly. Two
  identical boards exist (one build target, one spare).
- Firmware: src/main.cpp (single file, ~190 lines — small enough to read whole). Detection via
  EloquentEsp32cam @ 240x240 with 5 landmarks.
- Purpose: replace IRIS's dead Teensy-4.1 Person Sensor (issue RD-033) with zero wiring into the Teensy
  enclosure. OGLE -> USB-CDC -> Pi4 daemon -> UDP -> Teensy eyes.

# Source of truth
- Canonical: the local repo C:\Users\SuperMaster\Documents\PlatformIO\OGLE (filesystem MCP, read/write).
- This repo is INDEPENDENT of the IRIS repo. IRIS deploy gates and the Pi4 read-only overlayfs do NOT apply
  to OGLE firmware (it flashes to the ESP32-S3 over USB).
- The integration half lives in the IRIS repo (C:\Users\SuperMaster\Documents\PlatformIO\IRIS-Robot-Face):
  pi4/hardware/ogle_bridge.py, pi4/scripts/ogle-bridge.service, the ttyIRIS_OGLE udev rule in
  pi4/scripts/99-iris-teensy.rules, and the T41 GAZE command in src/main.cpp. Those DO follow IRIS deploy
  rules (overlayfs dual-write + md5). Build/flash happen on SuperMaster; the integration deploys to the Pi4
  (192.168.1.200). Machine credentials are in the user's global rules — do not duplicate them here.
- Trust order: local file contents > local git status/log > a live build (pio run) > live serial output >
  GitHub remote (only after fetch/compare). There is no remote yet.

# Roles
- Claude Chat = planning, design, reasoning only. No edits.
- Claude Code = all file edits, builds, flashing, and (for the integration half) Pi4 deploys.

# Status terminology (use these exact words — never say "done/working" loosely)
- REPO-ONLY  : committed locally; the physical board is unchanged.
- BUILT      : pio run compiles+links the change; not flashed.
- FLASHED    : firmware written to the ESP32-S3 over USB.
- VERIFIED   : behavior observed on the real board (packet stream at the bench, or the full IRIS gaze loop
               tracking a face).
Nothing is "done" unless FLASHED + VERIFIED.

# Hard rules
- The OUTPUT CONTRACT IS FROZEN: OGLE,present,x,y,size,conf,facing,count\n  (x,y = bbox center 0..239,
  size = area px, conf 0..100). Changing field order/count/units/frame-space requires a simultaneous change
  to the IRIS parser pi4/hardware/ogle_bridge.py and to OGLE_ARCH.md section 4. Adding "#"-prefixed
  diagnostic lines is safe (the daemon ignores them).
- Do NOT bump the platform off espressif32@6.5.0 (arduino-esp32 2.0.14) without re-verifying face detection
  still links — newer cores dropped the bundled esp-dl face model EloquentEsp32cam depends on. This is the
  most likely silent way to break the build.
- Use EloquentEsp32cam for detection. Do NOT hand-roll raw ESP-WHO (re-hits the #9671 headless RGB565
  quality cliff this board is known for, which the library already solves).
- The DFR0975 camera pinout in applyDFR0975Pinout() is physical board wiring, not a preference — do not edit
  without the datasheet/wiki in hand.
- Bump FIRMWARE_VERSION (boot banner in src/main.cpp) before every flash; confirm the new value prints on
  boot — it is the only reliable way to know what the board runs.
- Claude builds + bumps the version, then STOPS. The OPERATOR runs the flash (board is bench-handled, needs
  the BOOT+RST dance). Never claim FLASHED unless the operator confirms it.
- Never push to GitHub unless the user says PUSH in the current session. (No remote exists yet anyway.)
- One task per session. One implementation pass per batch. Commit each batch separately. Read live files
  before editing. Provide rollback steps (git checkout + reflash) for every firmware change.
- Respect RD-031 (no unbounded logging): the firmware emits exactly one packet per frame; the Pi4 daemon and
  its log gates suppress per-frame GAZE chatter by default. Do not add per-loop/per-frame logging without a
  default-off debug gate.

# Build / flash / monitor (SuperMaster, PlatformIO)
- Build:   pio run -e firebeetle2_esp32s3
- Flash:   hold BOOT, tap RST, release BOOT, then  pio run -e firebeetle2_esp32s3 -t upload , then tap RST
- Monitor: pio device monitor -e firebeetle2_esp32s3      (921600 baud)

# Documentation index (read only when relevant)
- CLAUDE.md            — session anchor / agent rules (always first)
- SNAPSHOT_LATEST.md   — current verified vs unverified state (always second)
- OGLE_ARCH.md         — pinout, AXP313A, firmware pipeline, the frozen contract spec, is_facing math, build
                         config rationale, the full IRIS integration boundary (read for hardware/contract work)
- docs/BRINGUP.md      — operator step-by-step: flash -> bench-verify -> deploy Pi4 half -> tune -> accept
- CHANGELOG.md         — completed history (read only for version history)
- README.md           — quickstart (read only when build/flash specifics are the task)

# Integration boundary (the IRIS half — know this before touching gaze behavior)
- Transport: the Pi4 daemon does NOT open the eyes serial port. It sends GAZE:x,y / GAZE:LOST as UDP to
  127.0.0.1:10500 (the assistant CMD listener), which forwards to teensy_bridge — the single owner of
  /dev/ttyIRIS_EYES. Same rule IRIS sleep/wake follow.
- Mapping (0..239 -> normalized -1..1) lives on the Pi4, bench-tunable via env (OGLE_FLIP_X/Y, OGLE_Y_BIAS,
  OGLE_CONF_GATE, OGLE_FACING_REQUIRED, OGLE_EMA_ALPHA, OGLE_DEADBAND). The firmware GAZE command takes
  already-normalized coordinates.
- T41 firmware (IRIS, S136+) has GAZE:x,y / GAZE:LOST plus a watchdog that resumes wander if the daemon dies.

# Session closure (mandatory before ending any session)
- Update SNAPSHOT_LATEST.md to the new verified/unverified state.
- Update CHANGELOG.md with what changed (never deferred to "next session").
- Commit all modified files locally with a session description. Do not push unless told PUSH.
- End with a status line: Repo / Build / Flash / Verified state, and the remaining steps before behavior
  changes on the real board.
```

## ============ END BLOCK B ============

---

## ============ BLOCK C — SESSION PRIMER (copy, fill the TASK line, paste as the first message) ============

```
TASK: [one sentence — what this session does]

Potentially involved files / hardware: [optional — e.g. src/main.cpp is_facing block; OV2640; Pi4 daemon]

---
Claude on SuperMaster PC, direct local read/write to all project files via filesystem MCP — no uploads, no
copy-paste, no path translation.

Repo: C:\Users\SuperMaster\Documents\PlatformIO\OGLE   (local repo is source of truth; no remote yet)
Board: DFRobot FireBeetle 2 ESP32-S3 (DFR0975) + OV2640. Build env: firebeetle2_esp32s3.
Integration half (Pi4 daemon, udev, T41 GAZE command) lives in the IRIS repo.

FIRST ACTION: read CLAUDE.md, then SNAPSHOT_LATEST.md, via filesystem MCP. They are the session anchor
(status terms, hard rules, frozen contract, build/flash commands). Do not read other files until those two
are read. State every file you read and why before doing any work.

Claude Chat = planning only. Claude Code = all edits, builds, flashing, Pi4 deploys.

Reminders that bite if ignored:
- Output contract is FROZEN (OGLE,present,x,y,size,conf,facing,count, 0..239) — change only in lockstep with
  the IRIS daemon ogle_bridge.py.
- Do not bump platform off espressif32@6.5.0 (breaks face detection).
- Bump FIRMWARE_VERSION before any flash. Claude builds + bumps, then STOPS; the operator flashes (BOOT+RST).
- Status words: REPO-ONLY / BUILT / FLASHED / VERIFIED. Nothing is "done" until FLASHED + VERIFIED.
- No GitHub push unless I say PUSH.

Session closure is mandatory: update SNAPSHOT_LATEST.md + CHANGELOG.md and commit before ending.
```

## ============ END BLOCK C ============

---

## Maintenance

When any of these drift, re-copy the affected block into the Project:
- Block A: rarely (only if the one-line identity changes).
- Block B: when a hard rule, the build command, the platform pin, or the integration boundary changes.
- Block C: when the first-action read set or the "reminders that bite" change.

Keep Block B in agreement with the repo `CLAUDE.md` — `CLAUDE.md` is the in-repo anchor Claude reads live; Block B is the Project-level copy that gets Claude to read it. If they disagree, `CLAUDE.md` wins.
