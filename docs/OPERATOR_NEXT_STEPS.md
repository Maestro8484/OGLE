# Operator Next Steps — consolidated (everything the human must do)

A single checklist of every pending human/operator action from the OGLE build + IRIS integration work. Claude has done all code/docs/commits; the items below need hands, hardware, or a GitHub/Claude.ai account. Ordered roughly by dependency. "Detail:" points at the doc with full steps.

## 0. Already done (no action)
- [x] OGLE firmware written + builds clean (USB-CDC contract, WiFi/OTA, identity). REPO-ONLY.
- [x] IRIS side written: T41 `GAZE` command (fw S136), `ogle_bridge.py`, `ogle-bridge.service`, udev rule, RD-031 log gates. REPO-ONLY.
- [x] All docs (OGLE + IRIS) updated; secrets out of git; OTA password set in local `platformio_secrets.ini`.
- [x] Repos committed and pushed (this session).

## 1. Publish / verify GitHub (OGLE)
- [ ] Confirm `github.com/Maestro8484/OGLE` visibility is **public** if that's intended (`gh repo view Maestro8484/OGLE --json visibility`); flip with `gh repo edit Maestro8484/OGLE --visibility public` if needed.

## 2. Set up the OGLE Claude.ai Project (optional, for future sessions)
- [ ] Create a new Claude.ai Project "OGLE" and paste the three blocks from `docs/CLAUDE_PROJECT_SETUP.md` (description / instructions / session primer). Do NOT upload repo files as Project knowledge — it reads the live repo via filesystem MCP.

## 3. Flash + bench-verify the OGLE node (Phase 1 — zero IRIS involvement)
Detail: `docs/BRINGUP.md` §1.
- [ ] Local secrets already set (`platformio_secrets.ini`: `[wifi]` your SSID, `[ota]` password). Confirm the SSID/password are correct for the IRIS LAN.
- [ ] **Reserve `192.168.1.202`** for this board's MAC in the router DHCP (prevents a conflict; firmware sets the IP statically).
- [ ] USB-flash the node (BOOT + RST dance): `pio run -e firebeetle2_esp32s3 -t upload`.
- [ ] Monitor @ 921600: confirm `# OGLE boot fw=O?`, `# WiFi up ip=192.168.1.202 host=ogle-iris`, `# OGLE camera OK`, then a live `OGLE,1,...` stream that tracks your face (`x`/`y`/`size`/`conf`/`facing` plausible; `OGLE,0,...` when you leave). **Phase 1 acceptance.**
- [ ] Measure the real detection cone + fps under room lighting (headless envelope ~±22° / 30–45 cm). Note it in `SNAPSHOT_LATEST.md`.
- [ ] (After first flash) confirm OTA works: `pio run -e firebeetle2_esp32s3_ota -t upload`.

## 4. Flash the T41 eyes firmware (S136)
Detail: IRIS `ROADMAP.md` RD-033, `scripts\flash_t41.ps1`.
- [ ] Flash IRIS **T41 S136** via the Pi4 bootloader-reset path: `.\scripts\flash_t41.ps1`.
- [ ] Verify: `ssh pi@192.168.1.200 "journalctl -u assistant | grep VER"` → `[VER] IRIS-EYES firmware=S136`.

## 5. Bind the node on the Pi4 (udev)
Detail: IRIS `pi4/scripts/99-iris-teensy.rules`, `docs/BRINGUP.md` §2.
- [ ] Plug OGLE into a Pi4 USB port. Capture its serial: `udevadm info -a -n /dev/ttyACMx | grep '{serial}' | head -1` (the `303a` device).
- [ ] Replace `OGLE_SERIAL_TBD` in `pi4/scripts/99-iris-teensy.rules` with that serial.
- [ ] Install + **persist to overlayfs**: copy to `/etc/udev/rules.d/`, reload, then dual-write to `/media/root-ro/etc/udev/rules.d/` with md5 match. Confirm `/dev/ttyIRIS_OGLE` exists.

## 6. Deploy the Pi4 gaze bridge (requires DEPLOY authorization)
Detail: IRIS `CLAUDE.md` deploy rules, `docs/BRINGUP.md` §2.4. All overlayfs dual-write + md5.
- [ ] Deploy `pi4/hardware/ogle_bridge.py`.
- [ ] Install + enable `pi4/scripts/ogle-bridge.service` (`systemctl enable --now ogle-bridge`); adjust WorkingDirectory/ExecStart to the live tree.
- [ ] Deploy the two RD-031 log-gate edits: `pi4/hardware/teensy_bridge.py` (GAZE in routine-TX gate) + `pi4/assistant.py` (CMD listener skips GAZE print); restart `assistant.service`.

## 7. Phase 2 acceptance + tuning (the real gate)
Detail: `docs/BRINGUP.md` §2.5–2.6.
- [ ] Sit in front of IRIS: eyes **acquire and SUSTAIN** tracking, resume wander on loss.
- [ ] Bench-tune daemon env (in `ogle-bridge.service`): `OGLE_FLIP_X`/`OGLE_FLIP_Y` (camera mounting), `OGLE_Y_BIAS`, `OGLE_CONF_GATE`, `OGLE_FACING_REQUIRED`, `OGLE_EMA_ALPHA`/`OGLE_DEADBAND`.
- [ ] Check Pi4 USB-rail headroom (`dmesg | grep -i voltage` for under-voltage; node draws ~300–650 mA with WiFi). Powered hub if needed.
- [ ] Mount the camera in the IRIS face hole (the Person Sensor lens fit — operator-confirmed).

## 8. Next feature session (deferred — has its own handoff)
Detail: `docs/HANDOFF_health_webui.md`.
- [ ] New session: OGLE `/health` JSON endpoint (#5) + IRIS WebUI OGLE status card. Start it with: "Read `OGLE/docs/HANDOFF_health_webui.md` and execute it."

## 9. Nice-to-have hardening
- [ ] Pre-flash the spare DFR0975 with the same firmware and stash it (swap = unplug/replug + one-line udev serial recapture; WiFi identity is board-independent).
- [ ] Change the shipped OTA password if you want your own (edit `[ota]` in `platformio_secrets.ini`). Already set to a non-default value this session.
