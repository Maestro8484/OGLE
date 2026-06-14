# OGLE Bring-Up — Operator Guide

Step-by-step to take OGLE from BUILT (REPO-ONLY) to a live, sustained face-tracking IRIS. Follow the phases **in order** — do not deploy the Pi4 half before the node is flashed and bench-verified.

Cross-refs: [OGLE_ARCH.md](../OGLE_ARCH.md) (architecture/contract), IRIS repo `ROADMAP.md` § RD-033 and `CHANGELOG.md` S136 (the Pi4 half).

---

## Prerequisites

- One DFR0975 OGLE board with the OV2640 camera seated in the DVP connector.
- SuperMaster with PlatformIO (`pio`) and a USB-C cable to the board.
- For Phase 2: the IRIS Pi4 reachable at `192.168.1.200` (pi/ohs), and the IRIS repo checked out.

---

## Phase 1 — Flash the node, verify the packet stream (zero IRIS involvement)

### 1.0 Secrets + DHCP reservation (one-time)

```powershell
cd C:\Users\SuperMaster\Documents\PlatformIO\OGLE
copy platformio_secrets.ini.example platformio_secrets.ini
# edit it: [wifi] ssid/password (your IRIS LAN), [ota] password (choose your own)
```

In your router, **reserve `192.168.1.202` for this board's MAC** (DHCP static lease) so nothing else grabs it. The firmware sets that IP statically; the reservation just prevents conflicts.

### 1.1 Build (rebuild if changed)

```powershell
pio run -e firebeetle2_esp32s3
```

### 1.2 Flash — USB (first time / recovery: BOOT + RST dance)

The S3 native USB will not always auto-enter the bootloader. Force it:

1. Hold **BOOT**.
2. Tap **RST** (still holding BOOT).
3. Release **BOOT** — the board is now in download mode.
4. `pio run -e firebeetle2_esp32s3 -t upload`
5. Tap **RST** once to run the new firmware.

On the monitor, confirm `# OGLE boot fw=..`, then `# WiFi up ip=192.168.1.202 host=ogle-iris` (or `# WiFi down ...` if the AP/creds are off — fix and reflash). After this first USB flash, all later reflashes can go **OTA** (no USB, no dance):

```powershell
pio run -e firebeetle2_esp32s3_ota -t upload     # espota -> 192.168.1.202 / ogle-iris.local, auth from [ota]
```

If the camera ever fails to init or a flash goes bad, OTA still works — WiFi/OTA come up before the camera and run during the camera-retry loop. Last-resort recovery is always the USB BOOT+RST dance above.

### 1.3 Watch the stream

```powershell
pio device monitor -e firebeetle2_esp32s3
```

Expect:
- `# OGLE boot`
- one of `# AXP313A camera power enabled` (V1.0) or `# AXP313A absent -- assuming V1.1+ ...` (V1.1+)
- `# OGLE camera OK`
- then a continuous stream of `OGLE,...` lines.

**If you see `# camera.begin failed: ...` repeating:** the camera did not initialize. On a V1.0 board the AXP313A power-up is the first suspect (reseat the camera ribbon; confirm the board revision). See Troubleshooting below.

### 1.4 Phase 1 acceptance

Sit in front of the node and confirm:
- `x` tracks left/right as you move; `y` tracks up/down.
- `size` grows as you lean in, shrinks as you back off.
- `conf` is plausibly high (~70–95) when clearly in frame.
- `facing` flips to **0** when you turn your head well away, **1** when you face the camera.
- `OGLE,0,0,0,0,0,0,0` when you leave frame.

### 1.5 Measure the real envelope (do this before trusting Phase 2)

The headless detection cone is ~±22° / 30–45 cm out of the box (#9671). Under your actual room lighting:
- Note the **max distance** at which `present` stays 1 reliably.
- Note the **off-axis angle** at which detection drops.
- Note the **fps** (count `OGLE,1,...` lines/second). If too low, consider `detection.fast()` in `src/main.cpp` (loses `facing`).

Record these in `SNAPSHOT_LATEST.md`. IRIS engages frontally at desk distance, so a narrow cone is usually fine — but confirm it covers where people actually stand in front of IRIS.

---

## Phase 2 — Integrate (the real gate: eyes follow)

### 2.1 Flash T41 S136 (IRIS firmware)

In the IRIS repo, the firmware is already built (S136, adds `GAZE:x,y` / `GAZE:LOST`). Flash via the Pi4 bootloader-reset path:

```powershell
cd C:\Users\SuperMaster\Documents\PlatformIO\IRIS-Robot-Face
.\scripts\flash_t41.ps1
# confirm: ssh pi@192.168.1.200 "journalctl -u assistant | grep VER"  -> [VER] IRIS-EYES firmware=S136
```

### 2.2 Plug OGLE into the Pi4, capture its USB serial

Plug the flashed OGLE node into a Pi4 USB port, then:

```bash
# find the 303a CDC device (likely /dev/ttyACM*), then read its serial:
udevadm info -a -n /dev/ttyACMx | grep '{serial}' | head -1
```

### 2.3 Fill the udev rule and install it

In `IRIS-Robot-Face/pi4/scripts/99-iris-teensy.rules`, replace `OGLE_SERIAL_TBD` on the `ttyIRIS_OGLE` line with the captured serial. Then on the Pi4:

```bash
sudo cp 99-iris-teensy.rules /etc/udev/rules.d/
sudo udevadm control --reload-rules && sudo udevadm trigger
ls -l /dev/ttyIRIS_OGLE          # confirm the symlink now exists
```

**Persist to the read-only overlay** (IRIS Pi4 rule — RAM changes are lost on reboot):
```bash
sudo cp /etc/udev/rules.d/99-iris-teensy.rules /media/root-ro/etc/udev/rules.d/99-iris-teensy.rules
md5sum /etc/udev/rules.d/99-iris-teensy.rules /media/root-ro/etc/udev/rules.d/99-iris-teensy.rules  # must match
```

### 2.4 Deploy the Pi4 daemon + the RD-031 gate edits

Deploy these IRIS-repo files to the live Pi4 (overlayfs dual-write + md5 verify each — see IRIS `CLAUDE.md` / `/deploy`):
- `pi4/hardware/ogle_bridge.py`  → the daemon
- `pi4/scripts/ogle-bridge.service` → install to systemd, adjust `WorkingDirectory`/`ExecStart` to the live pi4 tree layout, `systemctl daemon-reload && systemctl enable --now ogle-bridge`
- `pi4/hardware/teensy_bridge.py` (GAZE added to the log gate) — only the routine-TX-prefix line changed
- `pi4/assistant.py` (CMD listener skips the GAZE print) — restart `assistant.service` after

### 2.5 Bench-tune the daemon

Set as `Environment=` lines in `ogle-bridge.service` (or export + run by hand first):

| Knob | Default | Tune when… |
|------|---------|-----------|
| `OGLE_FLIP_X` | 1 | eyes look the **wrong** horizontal way → flip |
| `OGLE_FLIP_Y` | 0 | eyes look the wrong vertical way → flip |
| `OGLE_Y_BIAS` | −0.10 | gaze sits too high/low at rest |
| `OGLE_CONF_GATE` | 60 | jittery false locks (raise) / misses real faces (lower) |
| `OGLE_FACING_REQUIRED` | 1 | set 0 if profile faces should still be tracked |
| `OGLE_EMA_ALPHA` | 0.4 | too laggy (raise) / too twitchy (lower) |
| `OGLE_DEADBAND` | 0.03 | micro-jitter at rest (raise) |
| `IRIS_OGLE_DEBUG` | off | set 1 to log every GAZE send while tuning, then turn **off** |

Watch the daemon: `journalctl -u ogle-bridge -f`. With `IRIS_OGLE_DEBUG=1` you'll see the mapped `GAZE x,y (raw cx,cy conf=…)` per send. Turn it back off when done (RD-031).

### 2.6 Phase 2 acceptance (the gate)

Sit in front of IRIS: the eyes **acquire** your face and **sustain** tracking as you move within the cone, and **resume wander** within ~1 s after you leave. Tracking holds across a full conversation. This — not a green standalone stream — is what "done" means.

---

## Troubleshooting

| Symptom | Likely cause / fix |
|---------|--------------------|
| `# camera.begin failed` loops | V1.0 board AXP313A not enabling: reseat camera ribbon; confirm board rev; check `# AXP313A ...` line. |
| Stream is all `OGLE,0,...` even with a face | lighting too low / too far (envelope, §1.5); lower `detection.confidence()`; verify 240×240. |
| Eyes look the wrong direction | flip `OGLE_FLIP_X` / `OGLE_FLIP_Y` in the daemon (camera mounting). |
| Eyes never move though stream is good | `/dev/ttyIRIS_OGLE` missing (udev serial wrong); or daemon can't reach UDP 10500 (assistant down); or T41 not on S136. |
| Journal flooded with GAZE lines | a gate edit didn't deploy: confirm `teensy_bridge.py` has `GAZE:` in `_ROUTINE_TX_PREFIXES` and `assistant.py` skips the GAZE print; ensure `IRIS_OGLE_DEBUG`/`IRIS_DEBUG_SERIAL` are off. |
| Eyes freeze on a stale target | daemon died without `GAZE:LOST`; the firmware watchdog should resume wander after `FACE_LOST_TIMEOUT_MS` — confirm the daemon/service is up. |
