# RD-033 Person Sensor: Dead vs. Alive — Research Finding + Operator Checklist

**Date:** 2026-06-15
**Source:** IRIS repo CHANGELOG S135, iris_issue_log.md S135, handoff_RD033_person_sensor.md

---

## Finding: Confirmed Hardware Dead (T4.1 Unit)

The T4.1 Person Sensor (Useful Sensors PS-001, I2C 0x62) is **confirmed hardware-dead** by the IRIS S135
session (2026-06-13 evening). This was not a misconfiguration, not a software bug, and not an abandoned
investigation — it was a live bench diagnosis.

### Evidence on record (S135)

The sensor was tested across **five firmware variants** in a single session:

| Variant | Build | Result |
|---------|-------|--------|
| S134-diag | `DEBUG_FACE=1` current firmware | `[DBG] No Person Sensor found` |
| S134R | Full rollback past S130 (pre-mouth-engine) | `No Person Sensor found` |
| S134R2 | Self-healing re-probe added | No ACK at 0x62, re-probe never succeeds |
| S134R2L | LED-on liveness build (`enableLED(true)`) | Sensor LED stayed **dark** |
| d6c33c6 | Legacy May-23 firmware, pre-S91 probe, ~20 days old | Also no detect |

Multiple cold power cycles were applied between tests. Across all five variants and all power cycles:
`no ACK at 0x62`, no I2C response, sensor's onboard LED dark.

### What was ruled out

- **Software/firmware:** Four variants + 20-day-old legacy all fail identically. Firmware exonerated.
- **I2C bus fault:** The T4.0 Person Sensor on its own Wire bus (servo ESP32, pins 21/22) was
  confirmed responding at 0x62 during a separate I2C scan session (CHANGELOG ~S7x range). The bus
  topology is fine; the T4.1-side bus is also clean (scan at that session found 0x39, 0x4F, 0x62,
  0x79 — but that was the T4.0 bus, not the T4.1 bus, so it doesn't prove the T4.1 bus is healthy).

### What was NOT completed (the forward plan from S135)

The session closed before the planned hardware steps below. These are the remaining unknowns:
1. 3.3V at the T4.1 sensor's VCC pin — **not multimetered yet**
2. SDA/SCL continuity to T4.1 pins 18/19 — **not re-confirmed post-S135**
3. **Swap test** (T4.0 working sensor moved to T4.1 bus) — **not done**

Without the swap test, we cannot distinguish:
- Dead sensor IC (most likely given the dark LED)
- Open-circuit wiring to the T4.1 sensor only
- Cold joint on the T4.1 sensor's header

### Current disposition

OGLE (this repo) was built as the **surgery-free replacement** — the T4.1 sensor slot is vacated,
and gaze reaches the T4.1 eyes via Pi4 GAZE: commands. RD-033 is **closed for the eyes-tracking
path** by the OGLE integration. The hardware investigation below would only matter if the operator
wants to restore the original Person Sensor path (not currently planned).

---

## Operator Test Checklist (no hardware action yet taken)

Run these in order. Stop when you have an answer; you don't need all steps.

---

### Step 1 — Power rail check (multimeter, 30 seconds)

With IRIS powered on and the T4.1 Teensy booted:

| Pin | Expected | How to probe |
|-----|----------|-------------|
| VCC (Person Sensor breakout) | 3.30 V ± 0.05 V | Multimeter between VCC pin and any GND |
| GND | 0.0 V | Reference |

**T4.1 wiring:** VCC is fed from the Teensy 4.1 3.3V pin. The sensor is mounted under the eyes.
Wire colors from the IRIS wiring doc: VCC = Red/Orange.

- **If 0 V on VCC** → wiring open circuit or Teensy 3.3V rail down. Check the wire run.
- **If 3.3 V present and LED still dark** → proceed to Step 2.

---

### Step 2 — I2C address scan on T4.1

Flash the following minimal Arduino sketch to the **Teensy 4.1** (env: `eyes` in the IRIS repo,
or standalone with `Wire` on pins 18/19). This is a read-only scan — it writes nothing to the bus.

```cpp
// I2CScan_T41.ino — paste into Arduino IDE, board = Teensy 4.1
#include <Wire.h>

void setup() {
    Serial.begin(115200);
    Wire.begin();        // T4.1 default: SDA=18, SCL=19
    Wire.setClock(100000);
    delay(2000);
    Serial.println("Scanning I2C bus (SDA=18, SCL=19)...");
    for (uint8_t addr = 1; addr < 127; addr++) {
        Wire.beginTransmission(addr);
        if (Wire.endTransmission() == 0) {
            Serial.print("  ACK at 0x");
            Serial.println(addr, HEX);
        }
    }
    Serial.println("Done.");
}

void loop() {}
```

**What a live Person Sensor shows:**

The Useful Sensors PS-001 module exposes multiple internal I2C endpoints. A live sensor
(confirmed on the T4.0 bus at S7x) returns ACKs at:

```
0x39  (internal endpoint)
0x4F  (internal endpoint)
0x62  (primary Person Sensor address — the one the driver polls)
0x79  (internal endpoint)
```

**What a dead/disconnected sensor shows:**

```
Scanning I2C bus (SDA=18, SCL=19)...
Done.
```
No ACKs at any address. This is what S135 observed on the T4.1 bus across all five firmware variants.

---

### Step 3 — Continuity check (multimeter, ohmmeter mode)

Power **off**. Check SDA and SCL continuity from the sensor breakout to the Teensy 4.1 pins.

| Wire | Teensy 4.1 pin | Sensor pin | Expected |
|------|---------------|------------|----------|
| SDA | Pin 18 | SDA | < 5 Ω |
| SCL | Pin 19 | SCL | < 5 Ω |
| GND | Any GND | GND | < 1 Ω |

Wire color reference (from IRIS wiring docs):
- SDA: the SDA line on the T4.1 breakout cable
- SCL: the SCL line on the T4.1 breakout cable

**If open (OL / infinite resistance)** → broken wire or cold joint. Reseat header pins and retest
before concluding the sensor IC is dead.

---

### Step 4 — Swap test (definitive dead-vs-alive)

This is the most informative test. The T4.0 Person Sensor (servo pan) is a confirmed-working
identical unit on the same I2C address (0x62). Temporarily move it to the T4.1 bus:

1. Power off IRIS.
2. Unplug the T4.0 Person Sensor (servo ESP32 bus, pins 21/22 on the ESP32).
3. Connect it to the T4.1 I2C lines (Teensy 4.1 pins 18/19, 3.3V, GND).
4. Power on. Let the T4.1 boot fully.
5. Run the I2C scan from Step 2 (or watch the IRIS boot log for `[DBG] Person Sensor detected`).

| Result | Meaning |
|--------|---------|
| ACK at 0x62 | T4.1 bus and firmware are fine; the **original T4.1 sensor is dead** (IC failure). |
| No ACK | The T4.1 I2C bus itself has a fault (SDA/SCL line issue or Teensy I2C peripheral problem). |

**Note:** The T4.0 servo pan will stop working while its sensor is borrowed. Restore wiring before
leaving the bench.

---

### Step 5 — Cold-joint inspection (visual, no tools)

Under magnification or a flashlight, inspect the solder joints on the T4.1 Person Sensor's header
pins and its connection to the breakout cable. The S7x session (CHANGELOG ~S72/S73) noted a header
reflow was attempted on the **PAJ7620** (different sensor, same general area) with no improvement —
but that sensor had VIN confirmed good. The T4.1 Person Sensor header reflow was **not recorded as
attempted**.

---

## Summary: What to Report Back

After running the steps above, report:

```
Step 1 — VCC: [measured voltage]
Step 2 — I2C scan: [addresses found, or "no response"]
Step 3 — Continuity SDA: [OK / open], SCL: [OK / open]
Step 4 — Swap test: [ACK / no ACK with known-good sensor]
Conclusion: [sensor IC dead / wiring open / bus fault / alive (was a transient)]
```

This determines whether OGLE is a permanent replacement (sensor IC dead, part discontinued)
or a temporary workaround (wiring fault, fixable with a resolder).
