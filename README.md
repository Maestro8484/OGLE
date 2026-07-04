# OGLE

> ## ⛔ ARCHIVED / TOMBSTONED (2026-07-04) — do not resurrect
> The ESP32-S3 + OV2640 camera approach is **retired**. It failed as the Person-Sensor
> drop-in: on-device detection was unreliable at IRIS's real bench distance/lighting
> (persistent all-zeros / low-confidence frames — see [SNAPSHOT_LATEST.md](SNAPSHOT_LATEST.md)
> § threshold-chain gap and [docs/RD033_person_sensor_finding.md](docs/RD033_person_sensor_finding.md)).
>
> **Successor:** [`CyclopsGaze`](../CyclopsGaze) — a **Teensy 4.1 + DFRobot SEN0626**
> gaze node that emulates the Useful Sensors Person Sensor byte-for-byte and is read
> *natively by IRIS's own T4.1* (true sensor-bus drop-in), not via a Pi4 bridge.
> Research concluded T4.1+SEN0626 is far more reliable for face-tracking gaze than
> ESP32+OV2640. **Decision recorded 2026-07-04 (IRIS HANDOFF C):** CyclopsGaze is the
> durable gaze-node identity; the integration path is PS-bus replacement, **not** the
> old OGLE USB-CDC bridge. The IRIS-side OGLE consumer code (`ogle_bridge.py`, the
> `ogle-bridge.service`, the `ttyIRIS_OGLE` udev stanza, the `/api/ogle*` routes, the
> T41 `GAZE` handler) was **removed from IRIS in S184**.
>
> Everything below is preserved **for reference only** (the DFR0975 pinout, the AXP313A
> power-up, the EloquentEsp32cam/#9671 notes). Nothing here is a live target.

Standalone ESP32-S3 face-tracking vision node. A surgery-free drop-in replacement for IRIS's dead Teensy-4.1 Person Sensor (RD-033). OGLE detects the nearest face on-device and streams a frozen ASCII packet over USB-CDC; a Pi4 daemon (`hardware/ogle_bridge.py` in the IRIS repo) turns that into eye-gaze commands.

**This repo is independent of the IRIS repo.** No IRIS deploy gates, no overlayfs rules. Phase 1 here is REPO-ONLY; you flash the board over USB.

## Documentation

| Doc | What's in it |
|-----|--------------|
| [CLAUDE.md](CLAUDE.md) | AI-agent operating rules: session start, status terms, hard rules, frozen interfaces |
| [OGLE_ARCH.md](OGLE_ARCH.md) | Architecture: pinout, AXP313A, firmware pipeline, the frozen contract, `is_facing` math, build config, the full IRIS integration boundary |
| [SNAPSHOT_LATEST.md](SNAPSHOT_LATEST.md) | Current verified state + what's still unverified |
| [CHANGELOG.md](CHANGELOG.md) | Completed history |
| [docs/BRINGUP.md](docs/BRINGUP.md) | Operator step-by-step: flash → bench-verify → deploy the Pi4 half → tune → accept |

## Hardware

- **Board:** DFRobot FireBeetle 2 ESP32-S3, SKU **DFR0975** (N16R8: 16MB flash, 8MB OPI PSRAM)
- **Camera:** OV2640 on the onboard DVP connector
- Two identical DFR0975 boards exist; one is the build target, the other is spare / 2nd node.

## Frozen output contract

ASCII line over USB-CDC @ **921600**:

```
OGLE,present,x,y,size,conf,facing,count\n
```

| field   | meaning                                                        |
|---------|---------------------------------------------------------------|
| present | 1 if a nearest face is reported, else 0                       |
| x, y    | bbox **center**, 0..239 frame space                           |
| size    | bbox area in px (width × height)                              |
| conf    | 0..100 (detection score ×100)                                 |
| facing  | 0/1 yaw gate from the 5 landmarks (accurate detection only)   |
| count   | number of faces detected this frame                          |

No face: `OGLE,0,0,0,0,0,0,0`. Lines starting with `#` are human diagnostics and are ignored by the daemon.

> The brief's illustrative `OGLE,1,318,242,...` predates the 240×240 lock-in; real
> x,y are 0..239. The Pi4 daemon normalizes against 239.

## Secrets (one-time)

WiFi + OTA credentials live in a gitignored file. Copy the template and fill it in before the first build:

```powershell
copy platformio_secrets.ini.example platformio_secrets.ini
# then edit platformio_secrets.ini: [wifi] ssid/password, [ota] password
```

## Build

```powershell
pio run -e firebeetle2_esp32s3
```

Pinned to `espressif32@6.5.0` (arduino-esp32 2.0.14) because that core still bundles the esp-dl human-face-detect model EloquentEsp32cam links against. **Do not bump the platform** without re-verifying face detection still builds — arduino-esp32 3.x removed the bundled models.

## Flash — USB (first time / recovery: BOOT + RST dance, per DFR0975 wiki)

The S3 native USB sometimes won't enter the bootloader on its own. Force it:

1. Hold **BOOT**.
2. Tap **RST** (still holding BOOT).
3. Release **BOOT**. The board is now in download mode.
4. `pio run -e firebeetle2_esp32s3 -t upload`
5. Tap **RST** once to run the new firmware.

## Flash — OTA (after the node is on WiFi)

Once flashed once and joined to WiFi (static `192.168.1.202`, mDNS `ogle-iris`), reflash over the air — no BOOT+RST, no USB needed:

```powershell
pio run -e firebeetle2_esp32s3_ota -t upload
```

WiFi is **management/OTA only** — the gaze data path is USB-CDC and works even if WiFi is down. OTA/WiFi up before the camera in `setup()`, so a bad flash never strands the node off-network. Details: [OGLE_ARCH.md](OGLE_ARCH.md) § 10.

## Phase 1 DONE (bench acceptance — zero IRIS involvement)

Sit in front of OGLE, open a serial terminal on SuperMaster at **921600**:

```powershell
pio device monitor -e firebeetle2_esp32s3
```

Expect `# OGLE camera OK`, then a stream of `OGLE,1,...` lines whose `x` tracks left/right and `y` up/down as you move, `size` grows as you lean in, `conf` is plausibly high (~70-95), and `facing` flips to 0 when you turn your head away. `OGLE,0,...` when you leave frame.

## Known bench risks (measure BEFORE Phase 2)

- **Detection envelope** on this headless board is ~±22° / 30–45 cm out of the box (#9671). Measure the real usable cone + steady fps under room lighting. IRIS engages frontally at desk distance, so this should land soft — but verify.
- **is_facing** is a landmark heuristic; tune `OGLE_FACING_THRESH` (platformio.ini) at the bench.
- **USB rail:** continuous S3+OV2640 inference draws ~200–500 mA on the Pi4 USB rail; confirm PSU headroom before leaving it plugged into IRIS.

## AXP313A power note

DFR0975 **V1.0** gates camera power through an AXP313A (enabled here, bounded so a **V1.1+** board — which powers the camera directly — proceeds instead of hanging). If `camera.begin` fails on a V1.0 board, the AXP power-up is the first suspect.
