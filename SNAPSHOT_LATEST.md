# OGLE Snapshot

> ## ⛔ REPO ARCHIVED 2026-07-04 — ESP32 approach retired, superseded by CyclopsGaze
> The ESP32-S3 + OV2640 camera node is tombstoned. It never passed reliable end-to-end
> face tracking at IRIS's real bench distance/lighting (the all-zeros / low-confidence
> threshold-chain problem below was the last-known state and was never resolved on-board).
> Research + the IRIS HANDOFF C decision (2026-07-04) moved the gaze node to
> **Teensy 4.1 + DFRobot SEN0626** in the [`CyclopsGaze`](../CyclopsGaze) repo, integrated
> as a **native Person-Sensor-bus drop-in** (not the OGLE Pi4 bridge). See
> [CHANGELOG.md](CHANGELOG.md) final entry and CyclopsGaze `09_IRIS_INTEGRATION_PLAN.md`.
> The state recorded below is frozen historical context — no OGLE target is live.

Current verified state of the OGLE node. Read this at session start. Completed history is in [CHANGELOG.md](CHANGELOG.md); architecture is in [OGLE_ARCH.md](OGLE_ARCH.md).

**Session:** 2026-06-15 FOV/range investigation | **Date:** 2026-06-15 | **Branch:** `main`

---

## Status

| Layer | State |
|-------|-------|
| Firmware (`src/main.cpp`) | **fw `O8` BUILT, REPO-ONLY** (Flash 48.4%, RAM 20.5%) — board still runs `O5`. O8 adds OV2640 sharpness=2 + live resize_scale tuning. O7 (threshold fix + OGLE_DEBUG) is subsumed. See notes below. |
| Physical OGLE board | **FLASHED O5, on SuperMaster USB** (moved from Pi4). Symptom: `OGLE,0,0,0,0,0,0,0` continuously; face not detected for 13+ min. Root cause identified — see below. |
| IRIS WebUI "OGLE Vision" card | **DEPLOYED + VERIFIED** (Pi4 `/home/pi/iris_web.{py,html,js}`). |
| Pi4 integration (IRIS repo) | **REPO-ONLY**, not deployed. |
| End-to-end gaze loop | **Not verified.** Phase 2 pending. |

---

## O8 changes summary

- **OV2640 sharpness=2** (`set_sharpness(s, 2)` in AEC block) — improves face feature clarity at range; first time this register is explicitly set.
- **Live resize_scale tuning** — `g_resizeScale` (default 0.2) NVS-backed, exposed via `POST /config?resize=`, WebUI slider, `GET /config`, `GET /health cfg.resize_scale`. Controls MSR01 pyramid scale.
- **SVGA capture NOT feasible** — `detection.h` hardcodes 240×240 check + 172 KB RGB buffer. Documented in CHANGELOG and code comments.
- Subsumed from O7: MNP01 threshold fix + OGLE_DEBUG layer.

---

## Bug: threshold chain gap (root cause of all-zeros)

**Symptom**: `OGLE,0,0,0,0,0,0,0` every frame. fps ≈ 10 (camera + detection running). conf=0 always. `/health` shows present=0, age climbing indefinitely.

**Root cause**: In `accurate()` mode the pipeline is two stages:
```
frame → MSR01 (score_thresh=0.1) → candidates → MNP01 (score_thresh=0.5) → results
```
`detection.confidence(g_conf)` only sets a post-filter **after** MNP01. MNP01 already hard-gates at 0.5 (from `MNPConfig` default). Setting `conf=0.25` via the API had **zero effect** — if a face scores 0.3 at stage 2, MNP01 drops it before our code ever sees it. `detection.results` would be empty despite the model seeing a face.

**Fix (O7)**: `applyConfig()` now propagates `g_conf` to `detection.mnp.config.score_thresh` (accurate mode) and `detection.msr.config.score_thresh` (fast mode), clamped to [0.05, 0.5]. API call `POST /config?conf=0.25` now actually lowers the stage-2 gate.

**Debug layer (O7)**: Build with `-DOGLE_DEBUG=1` (env `firebeetle2_esp32s3_debug`) for raw inference score dump every 30 frames. Confirms whether MNP01 is seeing candidates at all and what their scores are before filtering.

---

## What's verified

- Camera initializes on the physical DFR0975 board (`camera_ok:1`). AXP313A bounded-retry works.
- WiFi associates and holds static `192.168.1.202` (rssi −34 dBm).
- `/health` responds live, OTA accessible (no OTA flash yet attempted).
- Firmware compiles and links against EloquentEsp32cam + DFRobot_AXP313A on `espressif32@6.5.0`.
- IRIS WebUI "OGLE Vision" card deployed and proxy route live on Pi4.
- **Detection was VERIFIED with O5** (Phase 1 PASSED): serial values changed when face was presented. This was on Pi4 USB under O5 — the threshold bug was present but detection still worked (face confidence was >= 0.5 then). Current environment (SuperMaster USB, possibly different lighting/angle/distance) may produce lower-confidence detections that now fail the unfixed MNP01 gate.

---

## Next actions

### Step 1 — Flash O8 (clean build, subsumes O7)
O8 contains the O7 threshold fix, the debug layer, AND the new sharpness + resize_scale tuning.
```powershell
pio run -e firebeetle2_esp32s3 -t upload           # USB, BOOT+RST dance
pio device monitor -e firebeetle2_esp32s3          # watch at 921600
```
Confirm:
- `# OGLE boot fw=O8`
- `# camera AEC stabilised (aec2=off gainceiling=4x sharpness=2)`
- `OGLE,1,...` when face is present

### Step 2 — Tune detection range (optional, at bench)
Browse to `http://192.168.1.202` (self-hosted bench console). New **resize scale** slider controls MSR01 pyramid scale:
- Default: 0.20 (Espressif canonical)
- Lower (e.g. 0.15, 0.10) → smaller minimum detectable face → longer range; slightly slower + more false positives
- Persisted to NVS across reboots

Alternatively via curl: `curl -X POST "http://192.168.1.202/config?resize=0.15"`

### Step 3 — Return to Pi4
```powershell
# On Pi4 after plugging board back in:
sudo udevadm trigger --action=add /dev/ttyACM0
sudo systemctl restart ogle-bridge
```
Check IRIS WebUI Vision Cal tab (http://192.168.1.200:5000) — TRACKING should appear.

If conf is still too low for the Pi4 bridge gate (CONF_GATE=60 in ogle_bridge.py):
```
curl -X POST http://192.168.1.202/config?conf=0.35
```
Lower the IRIS WebUI bridge CONF_GATE if needed (60 = 0–100 scale, bridge side only).

### Debug build (O8 + raw inference dump)
```powershell
pio run -e firebeetle2_esp32s3_debug -t upload   # USB, BOOT+RST dance
pio device monitor -e firebeetle2_esp32s3         # watch at 921600
```
Look for `# DBG results=N` every ~3 s:
- `results > 0, count = 0` → threshold bug still present (should be fixed in O8)
- `results = 0` → MNP01 sees nothing; check `pixsum16` (non-zero = camera OK, angle/lighting issue)
- `pixsum16 = 0` → camera returning black frames

---

## Frozen contract (quick reference)

```
OGLE,present,x,y,size,conf,facing,count\n      x,y = bbox center 0..239
OGLE,0,0,0,0,0,0,0                             no face
```

Full spec: [OGLE_ARCH.md](OGLE_ARCH.md) § 4.
