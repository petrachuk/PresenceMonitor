# Presence Monitor v1.1.0

A desk device for Arduino. It detects a person at the desk, counts the sitting time, and gives break reminders.

Русская версия: [README.ru.md](README.ru.md). Audit report (Russian): [docs/AUDIT.ru.md](docs/AUDIT.ru.md).

This document uses Simplified Technical English (ASD-STE100) rules.

---

## Functions

- The device detects presence with an ultrasonic distance sensor and a PIR motion sensor.
- The device counts the sitting time of the session and of the day.
- The device gives six types of break reminders (sound and display).
- The device keeps the sitting time of the day in EEPROM.
- The main loop does not use `delay()`.

## Limits

- The device cannot tell a person who does not move from an empty chair at the same distance.
- The device has no real-time clock. A new day starts after 6 hours of continuous absence.
- You must adjust the detection thresholds on your desk. Refer to [Threshold adjustment](#threshold-adjustment).

---

## Hardware

| Part | Quantity | Note |
|------|----------|------|
| Arduino Nano or Uno (ATmega328P, 5 V, 16 MHz) | 1 | Other boards are not supported |
| HC-SR04 ultrasonic sensor | 1 | |
| AM312 PIR sensor | 1 | |
| 3461BS display, 4 digits, **common anode** | 1 | |
| Resistor for each segment line | 8 | Refer to the caution below |
| Passive piezo buzzer | 1 | |
| Push button | 1 | Connect between A3 and GND |

**CAUTION:** Install one resistor in each segment line. Without resistors, the current damages the display and the microcontroller. One digit pin supplies the current of all 8 segments. Keep this total current below 20 mA (use 1 kΩ resistors), or add a transistor for each digit.

### Connections

| Arduino pin | Function | Note |
|-------------|----------|------|
| A0 | Buzzer | 2 kHz tone |
| A1 | HC-SR04 TRIG | 10 µs pulse |
| A2 | HC-SR04 ECHO | Pin-change interrupt PCINT10 |
| A3 | Button | Internal pull-up. Pushed = LOW |
| A5 | AM312 output | HIGH = motion. With the 1602A screen: pin D2 |
| D2…D9 | Segments A, B, C, D, E, F, G, DP | ON = LOW |
| D10…D13 | Digits 1…4 (anodes) | ON = HIGH |

Do not change the pins. The display driver and the echo interrupt use these pins directly.

### 3461BS display pins

```
    12 11 10  9  8  7
   -------------------
  | D1  A  F D2 D3  B |
  |  E  D DP  C  G D4 |
   -------------------
     1  2  3  4  5  6
```

| Segment | Display pin | Arduino | | Digit | Display pin | Arduino |
|---------|-------------|---------|-|-------|-------------|---------|
| A  | 11 | D2 | | 1 | 12 | D10 |
| B  | 7  | D3 | | 2 | 9  | D11 |
| C  | 4  | D4 | | 3 | 8  | D12 |
| D  | 2  | D5 | | 4 | 6  | D13 |
| E  | 1  | D6 | | | | |
| F  | 10 | D7 | | | | |
| G  | 5  | D8 | | | | |
| DP | 3  | D9 | | | | |

---

### 1602A screen (as an alternative to the 3461BS display)

The firmware can use a 1602A text screen (HD44780, 2 lines of 16 characters, no I2C adapter). Set `DISPLAY_TYPE` to `DISPLAY_LCD1602` in `Config.h`. Disconnect the 3461BS display: the two displays use the same pins D2 to D13.

| 1602A pin | Name | Connection |
|-----------|------|------------|
| 1 | VSS | GND |
| 2 | VDD | 5 V |
| 3 | V0 (contrast) | Center pin of a 10 kΩ variable resistor between 5 V and GND |
| 4 | RS | D4 |
| 5 | RW | GND |
| 6 | E | D5 |
| 7 to 10 | D0 to D3 | Not connected |
| 11 to 14 | D4 to D7 | D6, D7, D8, D9 |
| 15 | A (backlight +) | 5 V through a 100 Ω to 220 Ω resistor |
| 16 | K (backlight −) | Collector of an NPN transistor. Emitter to GND. Base to D10 through 1 kΩ |

With the 1602A screen, connect the AM312 output to pin **D2** (not A5). Then pins A4 and A5 stay free for the I2C bus.

**CAUTION:** Do not connect the backlight directly to pin D10. The backlight current can be more than 20 mA. For the first test, connect pin 16 to GND: the backlight is always on.

If you see no characters, turn the contrast resistor.

Pins D3, A4 and A5 stay free. The clock module uses pins D11, D12 and D13 (see below). Arduino Nano also has the analog inputs A6 and A7.

Screen without a reminder:

| Line | Text | Value |
|------|------|-------|
| 1 | `Session     0:42` | Time of the session, hours and minutes. `Away` = no person |
| 2 | `Today       3:15` | Sitting time of the day |
| 2 | `Next break  18 m` | Time to the next reminder. `Quiet` = time to the end of the quiet mode |
| 2 | `Breaks      5/7` | Completed breaks and all reminders of the day |
| 2 | `D 573mm sd  12mm` | Distance and spread (`LCD_SHOW_SENSORS` = 1). `D----` = no echo |

Line 2 changes each 4 seconds and after a short push of the button. The backlight is off when there is no person.

Screen during a reminder: line 1 shows the name (`Look far away`, `Short break`, `Active break`, `Long break (3 h)`, `Long break (6 h)`, `Day limit 8 h`). Line 2 shows the countdown: `Starts in    5 s`, then `Time left   1:59`.

### DS1302 clock (only with the 1602A screen)

The firmware can use a DS1302 real-time clock module ("MH-Real-Time Clock Modules-2", 5 pins). Set `ENABLE_RTC` to 1 in `Config.h`.

| Module pin | Connection |
|------------|------------|
| VCC | 5 V |
| GND | GND |
| CLK | D13 |
| DAT | D12 |
| RST | D11 |

Install a CR2032 battery in the module. Without the battery, the clock stops when the power is off.

With the clock, a new day starts at the hour `DAY_START_HOUR` (4 o'clock in the morning). This also works after a power-off. The prompt after power-on and the rule "6 hours of absence" are then not used. The screen shows the time in line 1 when there is no person: `Away       14:32`.

**Time setting.** Send a line to the serial port: `T` and the date and time, for example `T2026-12-25 14:30:00`. The device answers `# clock set: 2026-12-25 14:30:00`. The script `tools\serial-log.ps1` with the `-SetTime` parameter sends the computer time automatically.

If the time is not set or the module does not answer, the log shows `# clock: time is not set`. The device then operates as without a clock.

The accuracy of the DS1302 is low: some seconds each day. This is sufficient for the day limit. Set the time again one time in some months.

## Installation

1. Open `PresenceMonitor.ino` in the Arduino IDE. All `.h` files must be in the same folder.
2. Select the board (Arduino Nano or Uno) and the port.
3. Upload the sketch.
4. Put the device on the desk. The sensors must point at your body. The distance must be 30 cm to 80 cm.
5. Open the serial monitor at 115200 baud to see the log.

Sketch size: 13.6 KB of flash memory and 473 bytes of RAM with the 3461BS display; 17.3 KB and 537 bytes with the 1602A screen; 19.3 KB and 582 bytes with the screen and the clock.

---

## Operation

### Display without a reminder

The display shows three values in sequence. The position of the point shows the mode. The point is above the digits, on the left side of its digit (`DISPLAY_ROTATED` = 1: the display is installed with a 180° turn). If `DISPLAY_ROTATED` = 0, the point is below the digits, on the right side of its digit.

| Point position | Value | Time |
|----------------|-------|------|
| Digit 2 | Distance spread (standard deviation), mm | 3 s |
| Digit 3 | Distance, cm. `----` = no echo | 3 s |
| Digit 4 | Time of the session, minutes | 5 s |

### Reminders

| No. | Name | Start condition | Break time | Sound |
|-----|------|-----------------|------------|-------|
| 1 | LOOK20 | Each 20 minutes of a session | 20 s | 1 short |
| 2 | MICRO | Each 45 minutes of a session | 2 min | 2 short |
| 3 | ACTIVE | Each 90 minutes of a session | 5 min | 3 short |
| 4 | LONG1 | 3 hours of sitting in the day | 15 min | 1 long, 1 short |
| 5 | LONG2 | 6 hours of sitting in the day | 15 min | 1 long, 2 short |
| 6 | LIMIT | 8 hours of sitting in the day | 1 min | 3 long |

Each reminder has three stages:

1. The buzzer plays the sound. The display shows the reminder number for 2 seconds.
2. The display counts down 5 seconds. Use this time to prepare.
3. The display counts down the break time. The format is `M.SS` for one minute or more.

Two short sounds tell you that the break is completed.

Rules:

- When a reminder ends, the intervals of this reminder and of all reminders with a smaller number start again.
- A reminder does not start if a reminder with a larger number will start in less than 10 minutes.
- If you go away from the desk during a reminder, the countdown continues. A sound shows the end of the break.

**Absence.** The intervals count the sitting time. The time of an absence is not in the intervals. An absence is also a break:

| Absence | Result |
|---------|--------|
| Less than 20 seconds | No change |
| 20 seconds or more | The interval of LOOK20 starts again |
| 2 minutes or more | The intervals of LOOK20 and MICRO start again. A new session starts |
| 5 minutes or more | All intervals start again |

The device finds an absence 30 to 65 seconds after you go away. It subtracts this delay from the sitting time.

### Button

| State | Short push | Long push (1.5 s) |
|-------|------------|-------------------|
| First 10 seconds after power-on | A new day starts | — |
| A reminder is in progress | The reminder is postponed. It starts again after 5 minutes | The reminder is skipped |
| No reminder | The display shows the next page | Quiet mode for 30 minutes. A second long push stops the mode |

One click confirms a short push. Three clicks confirm a long push and the start of a new day.

**New day after power-on.** If the memory contains a sitting time, the display shows it for 10 seconds (1602A screen: `Saved day   3:15` and `Press = new day`; 3461BS display: `H.MM`). Push the button to start the day from zero. If you do not push the button, the device continues the saved day.

**Quiet mode.** New reminders do not start. The device continues to count the sitting time. The 1602A screen shows `Quiet       24 m`. The 3461BS display switches on the point of digit 1.

**Break counter.** The 1602A screen shows `Breaks      5/7`: the completed breaks and all reminders of the day. A break is completed if the countdown goes to its end. The breaks ACTIVE, LONG1 and LONG2 are completed only if you are away from the desk for a minimum of half of the break time. If you postpone a reminder and then go away for the time of the break, the break is completed. A skipped reminder is not counted. The counter is kept in EEPROM together with the sitting time.

---

## Settings

All settings are in `Config.h`. Change only this file.

| Setting | Default | Function |
|---------|---------|----------|
| `ENTRY_STDDEV_MM` | 15.0 | Spread that shows a person (entry) |
| `CALM_STDDEV_MM` | 3.0 | Spread that shows a scene without motion (exit) |
| `ENTRY_MAX_DISTANCE_MM` | 800 | Maximum distance of a person. A larger distance prevents entry. Before the automatic adjustment is completed, it is also the limit of exit `far` |
| `RANGE_MARGIN_MM` | 120 | Automatic adjustment: the limit of exit `far` is the far sitting distance plus this value |
| `SESSION_BREAK_MS` | 2 min | An absence shorter than this time does not stop the session |
| `ENTRY_CONFIRM_MS` | 1000 | Time to confirm entry |
| `EXIT_CALM_CONFIRM_MS` | 30000 | Time to confirm exit `calm` |
| `EXIT_CALM_SEATED_CONFIRM_MS` | 300000 | Time to confirm exit `calm` if the scene is nearer than the `far` limit and the empty scene is farther than this limit. Then the scene is probably a person who does not move |
| `EXIT_FAR_CONFIRM_MS` | 15000 | Time to confirm exit `far` |
| `PIR_ENTRY_WINDOW_MS` | 10000 | Maximum age of PIR motion for entry |
| `PIR_EXIT_IDLE_MS` | 30000 | Minimum time without PIR motion for exit |
| `DAY_RESET_ABSENCE_MS` | 6 h | Absence time that starts a new day |
| `POSTPONE_MS` | 5 min | Time for which the button postpones a reminder |
| `QUIET_MS` | 30 min | Duration of the quiet mode |
| `BOOT_PROMPT_MS` | 10000 | Time after power-on in which the button starts a new day |
| `ENABLE_REMINDERS` | 1 | 0 = no reminders |
| `ENABLE_TELEMETRY` | 1 | 0 = no `T` lines in the log |
| `ENABLE_WATCHDOG` | 0 | 1 = watchdog timer. Use only with the Optiboot bootloader |
| `RESTORE_TOTAL_ON_BOOT` | 1 | 0 = each power-on starts a new day. Not used when the clock knows the time |
| `ENABLE_RTC` | 0 | 1 = the DS1302 clock is connected |
| `DAY_START_HOUR` | 4 | Hour at which a new day starts (with the clock) |
| `DISPLAY_TYPE` | `DISPLAY_7SEG` | `DISPLAY_LCD1602` = 1602A text screen |
| `LCD_SHOW_SENSORS` | 1 | 1 = the 1602A screen also shows the distance and the spread |
| `PIR_ACTIVE_LEVEL` | `HIGH` | `LOW` = an NPN transistor (level inverter) is between the AM312 and the pin |
| `DISPLAY_ROTATED` | 1 | 1 = the display is installed with a 180° turn. The mode point is above the digits |

---

## Serial log

Speed: 115200 baud. Lines that start with `#` are comments.

### Telemetry line (each 5 seconds)

```
T,uptime_s,present,sd_raw_mm,sd_mm,mean_mm,far_limit_mm,pir_idle_s,miss_ticks,session_min,total_min
T,125,1,7.4,6.9,512,508,3,0,2,37
```

| Field | Meaning |
|-------|---------|
| `uptime_s` | Time after power-on, seconds |
| `present` | 1 = presence, 0 = absence |
| `sd_raw_mm` | Spread of the last 20 distance samples, mm |
| `sd_mm` | Spread after the median filter, mm. The detector uses this value |
| `mean_mm` | Mean distance, mm |
| `far_limit_mm` | Limit of exit `far`, mm (automatic adjustment) |
| `pir_idle_s` | Time after the last PIR motion, seconds. 16383 = no motion until now |
| `miss_ticks` | Number of sensor ticks (250 ms) without echo |
| `session_min` | Sitting time of the session, minutes |
| `total_min` | Sitting time of the day, minutes |

### Event line

```
E,uptime_s,event[,data]
```

| Event | Data | Meaning |
|-------|------|---------|
| `ENTER` | `US`, `PIR` or `US+PIR`, then mean distance in mm | Presence starts |
| `LEAVE` | `calm`, `far` or `miss`, then seconds | Presence stops. The data shows the cause and the time after the person went away |
| `AWAY` | Seconds | Comes after `ENTER`: the duration of the absence |
| `REMIND` | Reminder number | A reminder starts |
| `REMIND_END` | | The break is completed |
| `POSTPONE` | | Short push during a reminder |
| `SKIP` | | Long push during a reminder |
| `QUIET_ON`, `QUIET_OFF` | | Quiet mode starts, stops |
| `DAY_RESET` | `absence`, `button` or `clock` | A new day starts. The data shows the cause |

---

## Threshold adjustment

Do this procedure after the first installation and after you move the device.

1. Record the log for 5 minutes with an empty chair. Do not move near the device.
2. Record the log for 5 minutes while you sit and do not move (for example, read).
3. Record the log for 5 minutes while you work.
4. Find the largest `sd_mm` of step 1. Call it `E`.
5. Find the typical `sd_mm` of step 2 (`S`) and of step 3 (`W`).
6. Set `CALM_STDDEV_MM` to a value larger than `E` and smaller than `S`.
7. Set `ENTRY_STDDEV_MM` to a value larger than `E` and smaller than `W`.
8. If `E` is not smaller than `S`, the spread cannot find the difference. Then the `far` exit and the PIR sensor do the work. Make sure that `mean_mm` of the empty chair is larger than `far_limit_mm`.

### Automatic adjustment of the `far` limit

The device measures two distances during operation:

- the far sitting distance: the largest distance at which the person sits. The device accepts a measurement when the PIR sensor finds motion and the distance stays the same for 20 seconds;
- the near empty distance: the smallest distance of the scene when the person is away for more than 1 minute.

The limit of exit `far` is the far sitting distance plus `RANGE_MARGIN_MM`, but not less than `ENTRY_MAX_DISTANCE_MM`. If the near empty distance is known, the limit is not more than the middle between the two distances. Only this second rule can make the limit smaller than `ENTRY_MAX_DISTANCE_MM`. The column `far_limit_mm` shows the limit. The values are kept in RAM only. After power-on the limit is `ENTRY_MAX_DISTANCE_MM` until the first measurement.

---

## Troubleshooting

| Symptom | Possible cause | Solution |
|---------|----------------|----------|
| No `ENTER` event | `mean_mm` is larger than `ENTRY_MAX_DISTANCE_MM` | Move the device nearer or increase the setting |
| No `ENTER` event | `sd_mm` stays below `ENTRY_STDDEV_MM` and `pir_idle_s` does not go to 0 | Decrease `ENTRY_STDDEV_MM`. Examine the PIR sensor |
| `LEAVE,calm` while you sit | You did not move and the PIR sensor found no motion | Increase `EXIT_CALM_CONFIRM_MS` or decrease `CALM_STDDEV_MM` |
| No `LEAVE` event after you go away | `sd_mm` of the empty chair is larger than `CALM_STDDEV_MM` | Increase `CALM_STDDEV_MM` |
| `ENTER` when a person walks near the desk | The PIR sensor found motion and the chair is in range | Decrease `ENTRY_MAX_DISTANCE_MM` |
| Display shows `----` | No echo | Examine the HC-SR04 wiring and the target distance |
| Sitting time of the day is wrong after power-on | The device restored the value from EEPROM | Set `RESTORE_TOTAL_ON_BOOT` to 0 if you switch the device off each night |

Note: The Arduino Nano restarts when you open the serial monitor. The device restores the sitting time of the day from EEPROM. You can lose a maximum of 10 minutes.

---

## Source files

| File | Function |
|------|----------|
| `PresenceMonitor.ino` | Tasks, `setup()` and `loop()` |
| `Config.h` | Settings and pins |
| `Ultrasonic.h` | HC-SR04 driver (echo capture with an interrupt) |
| `Presence.h` | Distance statistics, PIR sensor, presence detector, sitting time |
| `Reminders.h` | Reminder logic |
| `Beeper.h` | Sound patterns |
| `Button.h` | Button with debounce |
| `Display.h` | 3461BS display driver (timer interrupt) |
| `Lcd.h` | 1602A screen driver (LiquidCrystal library) |
| `Rtc.h` | DS1302 clock: driver, day number, time from text |
| `Storage.h` | EEPROM storage: 8 slots in a ring, sequence number, CRC-8 |
| `tests/host/` | Logic test for a PC. Run `tests\host\build.bat` (MSVC compiler is necessary) |
| `tools/serial-log.ps1` | Records the serial log to `logs/` with the computer time (PowerShell) |

Source comments are in Simplified Technical Russian.

Version format: `MAJOR.MINOR.PATCH`.

---

## Contributing

Contributions are welcome. Create a feature branch and open a pull request.

## License

MIT License. Refer to the `LICENSE` file.

## Acknowledgments

- The 20-20-20 rule — American Optometric Association
- The Arduino community
