# Presence Monitor v1.0

Smart desk presence detector with health reminders for Arduino (HC-SR04 + PIR + 7-Segment).

---

## Features
- Hybrid / accurate presence detection (variance of ultrasonic + PIR motion fusion)
- Adaptive seated baseline / automatic sitting time tracking with EEPROM persistence
- Tiered / ergonomic reminders (LOOK20 / MICRO / ACTIVE / LONG1 / LONG2 / LIMIT)
- Contextual / real-time display: variance / distance / session time
- Non-blocking buzzer controller / production-ready (overflow-safe)
- Wear-leveling EEPROM (rolling slots with CRC)
- Automatic day rollover
- Preparation phase before countdown (visual + acoustic)
- Defensive handling of sensor miss / PIR idle

---

## Hardware Requirements
- Arduino Nano / Uno
- HC-SR04 ultrasonic sensor
- AM312 PIR sensor
- 4-digit 7-segment display (common cathode)
- Passive piezo buzzer
- Push button
- (Optional) 3D printed case

---

## Quick Start
1. Upload `PresenceMonitor.ino` to Arduino.
2. Connect hardware (see [Hardware Connection](#hardware-connection)).
3. Place device on the desk, 30–80 cm from sitting position.
4. Power on — device auto-calibrates baseline in ~10 seconds.

---

## Build
Arduino UNO / Nano (ATmega328P).  
Sketch footprint: ~13 KB Flash / ~520 B RAM.

---

## Usage
1. Power up → baseline learning (~first 10–20 readings).
2. Sit down → presence prints `PRES-US` or `PRES-PIR`.
3. Display cycles (auto-rotate every 3–5 s):
   - Variance ×10 (DP on 2nd digit)
   - Distance (cm) (DP on 3rd digit)
   - Session time (minutes) (DP on 4th digit)
4. Reminders:
   - First 2s: reminder type number
   - Then 5s preparation countdown (5→1)
   - Then duration countdown

---

## Button
- **Short press**
  - If reminder active → dismiss
  - Else → snooze (5 min)
- **Long press (>1.5 s)** → reset session timers

---

## Reminders
1. **LOOK20** — Every 20 min → Look away for 20 sec.
2. **MICRO** — Every 45 min → Microbreak 2 min.
3. **ACTIVE** — Every 90 min → Active break 5 min.
4. **LONG1** — After 3 hours → Long break 15 min.
5. **LONG2** — After 6 hours → Extended break 15 min.
6. **LIMIT** — After 8 hours → Daily limit warning.

---

## Hardware Connection

| Pin | Function | Notes |
|-----|----------|-------|
| A0  | Buzzer (passive) | 2 kHz patterns |
| A1  | HC-SR04 TRIG | 10 µs pulse |
| A2  | HC-SR04 ECHO | Read pulse width |
| A3  | Button (pull-up) | Short=Dismiss/Snooze, Long=Reset |
| A5  | PIR (AM312) | Digital HIGH on motion |
| 2-9 | Segments A,B,C,D,E,F,G,DP | Active LOW |
| 10-13 | Digits 1..4 | Active HIGH |

### 7-Segment Display Pinout (3461BS-1)
```
    12 11 10  9  8  7
   -------------------
  | D1  A  F D2 D3  B |
  |  E  D DP  C  G D4 |
   -------------------
     1  2  3  4  5  6
```

### Segments → Arduino
| Segment | Pin | Arduino |
|---------|-----|---------|
| A       | 11  | D2      |
| B       | 7   | D3      |
| C       | 4   | D4      |
| D       | 2   | D5      |
| E       | 1   | D6      |
| F       | 10  | D7      |
| G       | 5   | D8      |
| DP      | 3   | D9      |

### Digits (Common Cathodes) → Arduino
| Digit   | Pin | Arduino |
|---------|-----|---------|
| Digit 1 | 12  | D10     |
| Digit 2 | 9   | D11     |
| Digit 3 | 8   | D12     |
| Digit 4 | 6   | D13     |

---

## Calibration Guide

### Initial Setup
1. Place device on the desk (30–80 cm from sitting position).
2. Power on and wait ~10 seconds for sensor stabilization.
3. Sit normally — baseline auto-calibrates.

### Adjusting Sensitivity
Edit constants in `PresenceMonitor.ino`:
```cpp
constexpr float PRES_VARIANCE_THR = 1.5f;   // lower = more sensitive (entry)
constexpr float ABS_VARIANCE_THR  = 0.3f;   // higher = slower exit detection
constexpr float TOO_FAR_ENTRY_CM  = 80.0f;  // max distance considered "sitting"
constexpr uint8_t PRES_CONFIRM_TICKS = 4;   // ticks to confirm presence
constexpr uint16_t ABS_CONFIRM_TICKS = 120; // ticks to confirm absence
```

---

## Troubleshooting

### Device not detecting presence
- Check serial output: `PIR_RAW=` toggles 0/1.
- Verify variance `v=` increases when moving (>1.5).
- Ensure distance `m=` is reasonable (30–100 cm).

### False exits
- Increase `ABS_CONFIRM_TICKS` (default 120 = 30 s).
- Decrease `ABS_VARIANCE_THR` (default 0.3).

### False entries from people passing by
- Decrease `TOO_FAR_ENTRY_CM` (default 80 cm).
- Increase `PRES_CONFIRM_TICKS` (default 4).

### EEPROM corruption
- Device recovers automatically using wear-leveling (8 slots).
- To manually reset: reflash with `EEPROM.write(0, 0xFF)`.

---

## Serial Monitor Output
Connect at **115200 baud**:
```
=== PM v1.0 ===
FINAL PRODUCTION
- Fully non-blocking
- Safe overflow handling
Load slot=3 seq=142

D:1 v=2.3 m=45 base=43 PIR=12s sit=15 total=180
PIR_RAW=1 idle=5
PRES-US @45
REMIND:1
REMIND:END
ABS:calm+PIR
```
**Legend**:
- `D:1` — presence detected (0 = absent)
- `v=2.3` — variance (movement)
- `m=45` — current distance (cm)
- `base=43` — baseline distance
- `PIR=12s` — PIR idle time
- `sit=15` — current session (min)
- `total=180` — total today (min)

---

## EEPROM
Circular buffer of 8 slots:
```cpp
struct EEPROMRecord {
  magic, version, seq,
  dayStartMs, totalSitTodayMs,
  crc
};
```
Stored only when `totalSitTodayMs` changes.

---

## Extending
- Add new reminder types → expand `RemindType` + pattern table.
- Add settings mode → store threshold tuning struct.
- Optional watchdog for hardening.

---

## Serial Diagnostics
- `D:` line every 30 s  
- `PIR_RAW=` every 5 s  
- `REMIND:END` on completion  
- `ABS:*` reasons on exit

---

## Versioning
Use semantic versioning + suffix: `MAJOR.MINOR.Polish[-tag]`.  
Current: `1.0`.

---

## Safety Notes
- Ultrasonic sensors can be noisy with reflective surfaces.  
- Validate baseline if variance stays abnormally high.

---

## License
MIT License — see LICENSE file

---

## Contributing
Contributions are welcome! Please:
1. Fork the repository.
2. Create a feature branch (`git checkout -b feature/amazing-feature`).
3. Commit your changes (`git commit -m 'Add amazing feature'`).
4. Push to the branch (`git push origin feature/amazing-feature`).
5. Open a Pull Request.

---

## Acknowledgments
- **20-20-20 rule** — American Optometric Association  
- **Welford's algorithm** — online variance calculation  
- **Arduino community** — libraries and support

![Version](https://img.shields.io/badge/version-1.0-blue)
![License](https://img.shields.io/badge/license-MIT-green)
![Arduino](https://img.shields.io/badge/arduino-compatible-brightgreen)