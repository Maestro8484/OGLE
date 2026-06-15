# OGLE Snapshot

Current verified state of the OGLE node. Read this at session start. Completed history is in [CHANGELOG.md](CHANGELOG.md); architecture is in [OGLE_ARCH.md](OGLE_ARCH.md).

**Session:** 2026-06-15 face-detect debug | **Date:** 2026-06-15 | **Branch:** `main`

---

## Status

| Layer | State |
|-------|-------|
| Firmware (`src/main.cpp`) | **fw `O7` BUILT, REPO-ONLY** (Flash 48.3%, RAM 20.5%) — board still runs `O5`. O7 fixes threshold propagation bug + adds OGLE_DEBUG diagnostic layer. See bug analysis below. |
| Physical OGLE board | **FLASHED O5, on SuperMaster USB** (moved from Pi4). Symptom: `OGLE,0,0,0,0,0,0,0` continuously; face not detected for 13+ min. Root cause identified — see below. |
| IRIS WebUI "OGLE Vision" card | **DEPLOYED + VERIFIED** (Pi4 `/home/pi/iris_web.{py,html,js}`). |
| Pi4 integration (IRIS repo) | **REPO-ONLY**, not deployed. |
| End-to-end gaze loop | **Not verified.** Phase 2 pending. |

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

### Step 1 — Flash O7 debug build (diagnose)
```powershell
pio run -e firebeetle2_esp32s3_debug -t upload   # USB, BOOT+RST dance
pio device monitor -e firebeetle2_esp32s3         # watch at 921600
```
Look for `# DBG results=N` every ~3 s:
- `results > 0, count = 0, face[0].score = 0.1–0.5` → threshold bug confirmed; O7 fix resolves it
- `results = 0` → MNP01 sees nothing; check `pixsum16` (non-zero = camera OK, angle/lighting issue)
- `pixsum16 = 0` → camera returning black frames (camera hardware or fmt2rgb888 issue)

### Step 2 — Flash O7 clean build (apply fix)
If debug confirms the threshold fix resolves it, flash the clean env:
```powershell
pio run -e firebeetle2_esp32s3 -t upload           # USB, BOOT+RST dance
```
Confirm `# OGLE boot fw=O7` and `OGLE,1,...` when face is present.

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

---

## Frozen contract (quick reference)

```
OGLE,present,x,y,size,conf,facing,count\n      x,y = bbox center 0..239
OGLE,0,0,0,0,0,0,0                             no face
```

Full spec: [OGLE_ARCH.md](OGLE_ARCH.md) § 4.
