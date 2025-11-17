/*
  Presence Monitor — VERSION 1.0
  Author: Alex Petrachuk
  Date: 2025-11-17
    
  ARCHITECTURE:
    - Fully non-blocking (no delay() anywhere)
    - Safe millis() overflow handling
    - Structured state management
    - Production-ready code
  
  PINOUT (DO NOT CHANGE):
    A0 - Buzzer (passive piezo)
    A1 - HC-SR04 TRIG
    A2 - HC-SR04 ECHO
    A3 - Button (with pull-up)
    A5 - AM312 PIR sensor
    2-9   - 7-segment display segments (A-G + DP)
    10-13 - 7-segment display digits (1-4)
  
  DISPLAY MODES (with decimal point indicator):
    Mode 0: Variance × 10  (point on 2nd digit)
    Mode 1: Distance (cm)  (point on 3rd digit)
    Mode 2: Session (min)  (point on 4th digit)
  
  REMINDER TYPES:
    1: LOOK20  - 20 min interval, 20 sec duration
    2: MICRO   - 45 min interval, 2 min duration
    3: ACTIVE  - 90 min interval, 5 min duration
    4: LONG1   - 3 hours total, 15 min duration
    5: LONG2   - 6 hours total, 15 min duration
    6: LIMIT   - 8 hours total, 1 min duration
  
  BUTTON ACTIONS:
    Short press: Dismiss reminder / Snooze (5 min)
    Long press (>1.5s): Reset all timers
*/

#include <Arduino.h>
#include <avr/pgmspace.h>
#include <EEPROM.h>
#include <math.h>  // for fabsf()

#define ENABLE_REMINDERS 1

/* ==================== PINOUT ==================== */
#define BUZZER_PIN A0
#define TRIG_PIN A1
#define ECHO_PIN A2
#define BUTTON_PIN A3
#define PIR_PIN A5

const char PM_VERSION[] PROGMEM = "1.0";

const uint8_t segPins[] PROGMEM = { 2, 3, 4, 5, 6, 7, 8, 9 };
const uint8_t digPins[] PROGMEM = { 10, 11, 12, 13 };

const byte numbers[10] PROGMEM = {
  0b00111111, 0b00000110, 0b01011011, 0b01001111,
  0b01100110, 0b01101101, 0b01111101, 0b00000111,
  0b01111111, 0b01101111
};

/* ==================== CONSTANTS ==================== */

// Presence detection thresholds
constexpr float PRES_VARIANCE_THR = 1.50f;   // Min variance for presence entry
constexpr float ABS_VARIANCE_THR = 0.30f;    // Max variance for absence
constexpr uint16_t ABS_CONFIRM_TICKS = 120;  // Ticks to confirm absence (calm)
constexpr float ABS_DISTANCE_CM = 30.0f;     // Distance delta for "far" detection
constexpr uint16_t ABS_FAR_TICKS = 60;       // Ticks to confirm far absence (~15s)
constexpr uint8_t PRES_CONFIRM_TICKS = 4;    // Ticks to confirm presence

// Distance thresholds
constexpr float TOO_FAR_ENTRY_CM = 80.0f;         // Block entry if distance > 80cm
constexpr float MAX_DESK_DISTANCE_CM = 100.0f;    // Max valid desk distance
constexpr float MAX_SENSOR_DISTANCE_CM = 400.0f;  // Max valid HC-SR04 reading

// Timing constants
constexpr unsigned long MIN_PRESENCE_LOCK_MS = 5000UL;       // Lock before allowing exit
constexpr unsigned long PIR_PRES_WINDOW_MS = 90000UL;        // PIR window for entry (90s)
constexpr unsigned long PIR_ABS_WINDOW_MS = 30000UL;         // PIR window for exit (30s)
constexpr unsigned long SENSOR_MS = 250UL;                   // Sensor task interval
constexpr unsigned long US_CYCLE_INTERVAL_US = 60000UL;      // Ultrasonic cycle (60ms)
constexpr unsigned long US_TIMEOUT_US = 25000UL;             // Ultrasonic timeout
constexpr unsigned long DISPLAY_SWITCH_MS = 3000UL;          // Display mode switch (variance/distance)
constexpr unsigned long DISPLAY_SESSION_MS = 5000UL;         // Display session time (longer)
constexpr unsigned long PIR_DEBUG_MS = 5000UL;               // PIR debug output interval
constexpr unsigned long DIAG_INTERVAL_MS = 30000UL;          // Diagnostic output interval
constexpr unsigned long DAY_MS = 86400000UL;                 // 24 hours
constexpr unsigned long EEPROM_SAVE_INTERVAL_MS = 600000UL;  // 10 minutes

// Sensor thresholds
constexpr uint16_t SENSOR_MISS_THRESHOLD = 16;  // Max consecutive sensor misses

// Button timing
constexpr uint16_t BUTTON_DEBOUNCE_MS = 50;
constexpr unsigned long LONG_PRESS_MS = 1500UL;

// Statistics
constexpr uint8_t VAR_BUF_SIZE = 20;
constexpr uint8_t MEDIAN_SIZE = 5;
static_assert(MEDIAN_SIZE % 2 == 1, "MEDIAN_SIZE must be odd for median");
static_assert(VAR_BUF_SIZE >= MEDIAN_SIZE, "VAR_BUF_SIZE must be >= MEDIAN_SIZE");

// Adaptive seatedMean
constexpr float SEATED_MEAN_ALPHA = 0.05f;                        // Adaptation rate
constexpr unsigned long SEATED_MEAN_ADAPT_INTERVAL_MS = 30000UL;  // Adapt every 30s
constexpr float MAX_SEATED_MEAN_DRIFT_CM = 5.0f;                  // Max drift per update

#if ENABLE_REMINDERS
// Reminder intervals (periodic)
constexpr unsigned long LOOK_MS = 20UL * 60UL * 1000UL;    // 20 min
constexpr unsigned long MICRO_MS = 45UL * 60UL * 1000UL;   // 45 min
constexpr unsigned long ACTIVE_MS = 90UL * 60UL * 1000UL;  // 90 min

// Reminder milestones (total sitting time)
constexpr unsigned long LONG1_MS = 3UL * 60UL * 60UL * 1000UL;  // 3 hours
constexpr unsigned long LONG2_MS = 6UL * 60UL * 60UL * 1000UL;  // 6 hours
constexpr unsigned long LIMIT_MS = 8UL * 60UL * 60UL * 1000UL;  // 8 hours

// Reminder durations
constexpr unsigned long LOOK_DUR = 20000UL;     // 20 sec
constexpr unsigned long MICRO_DUR = 120000UL;   // 2 min
constexpr unsigned long ACTIVE_DUR = 300000UL;  // 5 min
constexpr unsigned long LONG_DUR = 900000UL;    // 15 min

constexpr unsigned long SNOOZE_MS = 300000UL;  // 5 min

// Buzzer
constexpr uint16_t BEEP_SHORT = 200;
constexpr uint16_t BEEP_LONG = 500;
constexpr uint16_t BEEP_PAUSE = 150;
constexpr uint16_t BEEP_FREQ = 2000;
static_assert(BEEP_FREQ >= 100 && BEEP_FREQ <= 8000, "BEEP_FREQ out of typical piezo range");

// UX
constexpr unsigned long TYPE_DISPLAY_MS = 2000UL;  // Show type for 2s
constexpr unsigned long TIMER_DELAY_MS = 5000UL;   // 5s preparation time

// End beep pattern (auto-calculated size with compile-time check)
constexpr uint16_t END_BEEP_PATTERN[] = { BEEP_SHORT, BEEP_PAUSE, BEEP_SHORT };
constexpr uint8_t END_BEEP_PATTERN_SIZE = sizeof(END_BEEP_PATTERN) / sizeof(uint16_t);
constexpr uint8_t END_BEEP_EXPECTED_SIZE = 3;
static_assert(END_BEEP_PATTERN_SIZE == END_BEEP_EXPECTED_SIZE, 
              "END_BEEP_PATTERN size changed - update expected size");
#endif

/* ==================== EEPROM ==================== */
#define EEPROM_MAGIC 0xC3
#define EEPROM_VERSION 73
#define EEPROM_BASE 0
#define SLOT_COUNT 8

struct EEPROMRecord {
  uint8_t magic;
  uint8_t version;
  uint32_t seq;
  unsigned long dayStartMs;
  unsigned long totalSitTodayMs;
  uint8_t crc;
} __attribute__((packed));

constexpr uint16_t SLOT_SIZE = sizeof(EEPROMRecord);
static_assert(sizeof(EEPROMRecord) <= 16, "EEPROMRecord too large");

/* ==================== STATE STRUCTURES ==================== */

// Welford's online statistics (double precision for stability)
struct RunningStats {
  int count = 0;
  double mean = 0.0;
  double M2 = 0.0;

  void reset() {
    count = 0;
    mean = 0.0;
    M2 = 0.0;
  }

  void add(long value) {
    count++;
    double delta = value - mean;
    mean += delta / count;
    M2 += delta * (value - mean);
  }

  void remove(long value) {
    if (count <= 1) {
      reset();
      return;
    }
    count--;
    double delta = value - mean;
    mean -= delta / count;
    M2 -= delta * (value - mean);
    if (M2 < 0.0) M2 = 0.0;
  }

  float stddev() const {
#ifdef DEBUG
    if(count == 0) Serial.println(F("ERR: stddev on empty"));
#endif
    if (count <= 1) return 0.0f;
    double variance = M2 / count;
    if (variance < 0.0) return 0.0f;
    return (float)sqrt(variance);
  }

  float getMean() const {
    return (float)mean;
  }
};

struct SensorState {
  long distBuf[VAR_BUF_SIZE];
  uint8_t distIndex = 0;
  bool bufFull = false;
  RunningStats stats;

  float varianceHistory[MEDIAN_SIZE];
  uint8_t varianceIndex = 0;
  bool varianceFull = false;

  float cachedStdDev = 0.0f;
  float cachedMean = 0.0f;
  float filteredVariance = 0.0f;

  float seatedMean = 0.0f;
  bool seatedMeanValid = false;
  unsigned long lastSeatedMeanUpdate = 0;

  uint16_t sensorMissCount = 0;
  uint8_t presCnt = 0;
  uint16_t absentCnt = 0;
  uint16_t farCnt = 0;

  bool isReady() const {
    return bufFull || stats.count >= (VAR_BUF_SIZE / 2);
  }

  bool hasData() const {
    return stats.count > 0;
  }

  void reset() {
    stats.reset();
    distIndex = 0;
    bufFull = false;
    varianceIndex = 0;
    varianceFull = false;
    cachedStdDev = 0.0f;
    cachedMean = 0.0f;
    filteredVariance = 0.0f;
    seatedMeanValid = false;
    sensorMissCount = 0;
    presCnt = 0;
    absentCnt = 0;
    farCnt = 0;
  }
};

struct PresenceState {
  bool isPresent = false;
  unsigned long seatedSince = 0;
  unsigned long lastPresenceChangeMs = 0;
  unsigned long presenceEntryTime = 0;

  unsigned long dayStartMs = 0;
  unsigned long totalSitTodayMs = 0;

  void reset() {
    isPresent = false;
    seatedSince = 0;
  }
};

struct PIRState {
  unsigned long lastMotion = 0;

  bool isRecentMotion(unsigned long now) const {
    return (now >= lastMotion) && ((now - lastMotion) < PIR_PRES_WINDOW_MS);
  }

  bool isLongIdle(unsigned long now) const {
    return (now >= lastMotion) && ((now - lastMotion) >= PIR_ABS_WINDOW_MS);
  }

  unsigned long idleTime(unsigned long now) const {
    return (now >= lastMotion) ? (now - lastMotion) : 0;
  }
};

#if ENABLE_REMINDERS
enum class RemindType : uint8_t {
  NONE = 0,
  LOOK20 = 1,
  MICRO = 2,
  ACTIVE = 3,
  LONG1 = 4,
  LONG2 = 5,
  LIMIT = 6
};

struct BeepPattern {
  uint8_t stepCount;
  uint16_t steps[8];
};

const BeepPattern BEEP_PATTERNS[] PROGMEM = {
  { 0, {} },                                                              // NONE
  { 1, { BEEP_SHORT } },                                                  // LOOK20: 1 short
  { 3, { BEEP_SHORT, BEEP_PAUSE, BEEP_SHORT } },                          // MICRO: 2 short
  { 5, { BEEP_SHORT, BEEP_PAUSE, BEEP_SHORT, BEEP_PAUSE, BEEP_SHORT } },  // ACTIVE: 3 short
  { 3, { BEEP_LONG, BEEP_PAUSE, BEEP_SHORT } },                           // LONG1: long + short
  { 5, { BEEP_LONG, BEEP_PAUSE, BEEP_SHORT, BEEP_PAUSE, BEEP_SHORT } },   // LONG2: long + 2 short
  { 5, { BEEP_LONG, BEEP_PAUSE, BEEP_LONG, BEEP_PAUSE, BEEP_LONG } }      // LIMIT: 3 long
};

struct BeepController {
  bool active = false;
  uint8_t currentStep = 0;
  uint8_t totalSteps = 0;
  unsigned long stepStartTime = 0;
  uint16_t stepDuration = 0;
  bool isTone = false;
  RemindType currentPattern = RemindType::NONE;
  BeepPattern localPattern;

  void start(RemindType type) {
    if (type == RemindType::NONE || (uint8_t)type > 6) return;

    uint8_t idx = (uint8_t)type;

    // Читаем только нужные данные
    totalSteps = pgm_read_byte(&BEEP_PATTERNS[idx].stepCount);
    for(uint8_t i = 0; i < totalSteps && i < 8; i++) {
      localPattern.steps[i] = pgm_read_word(&BEEP_PATTERNS[idx].steps[i]);
    }
    localPattern.stepCount = totalSteps;

    active = true;
    currentPattern = type;
    currentStep = 0;
    stepStartTime = millis();
    stepDuration = localPattern.steps[0];
    isTone = true;

    tone(BUZZER_PIN, BEEP_FREQ);
  }

  void startCustom(const uint16_t* steps, uint8_t stepCount) {
    if (stepCount == 0 || stepCount > 8) return;

    localPattern.stepCount = stepCount;
    memcpy(localPattern.steps, steps, stepCount * sizeof(uint16_t));

    active = true;
    currentPattern = RemindType::NONE;
    currentStep = 0;
    totalSteps = stepCount;
    stepStartTime = millis();
    stepDuration = localPattern.steps[0];
    isTone = true;

    tone(BUZZER_PIN, BEEP_FREQ);
  }

  void update(unsigned long now) {
    if (!active) return;

    if (now < stepStartTime) return;
    unsigned long elapsed = now - stepStartTime;

    if (elapsed >= stepDuration) {
      currentStep++;

      if (currentStep >= totalSteps) {
        noTone(BUZZER_PIN);
        active = false;
        return;
      }

      stepStartTime = now;
      stepDuration = localPattern.steps[currentStep];
      isTone = !isTone;

      if (isTone) {
        tone(BUZZER_PIN, BEEP_FREQ);
      } else {
        noTone(BUZZER_PIN);
      }
    }
  }

  void stop() {
    noTone(BUZZER_PIN);
    active = false;
  }
};

struct ReminderManager {
  RemindType active = RemindType::NONE;
  unsigned long remindStart = 0;
  unsigned long remindDuration = 0;
  unsigned long timerStartDelay = 0;

  unsigned long lastLook = 0;
  unsigned long lastMicro = 0;
  unsigned long lastActive = 0;

  bool long1Done = false;
  bool long2Done = false;
  bool limitWarned = false;

  bool snoozed = false;
  unsigned long snoozeUntil = 0;

  BeepController beeper;
  bool endBeepTriggered = false;

  void start(RemindType type, unsigned long dur, unsigned long now) {
    if (snoozed && now < snoozeUntil) return;
    if (active != RemindType::NONE) return;

    active = type;
    remindStart = now;
    remindDuration = dur;
    timerStartDelay = TIMER_DELAY_MS;
    endBeepTriggered = false;

    beeper.start(type);

    Serial.print(F("REMIND:"));
    Serial.println((uint8_t)type);
  }

  void end() {
    active = RemindType::NONE;
    beeper.stop();
  }

  void dismiss() {
    end();
    Serial.println(F("BTN:DISMISS"));
  }

  void snooze(unsigned long now) {
    snoozed = true;
    snoozeUntil = now + SNOOZE_MS;
    Serial.println(F("BTN:SNOOZE"));
  }

  void resetTimers(unsigned long now) {
    lastLook = lastMicro = lastActive = now;
    snoozed = false;
    end();
  }

  void resetDaily() {
    long1Done = false;
    long2Done = false;
    limitWarned = false;
  }

  unsigned long getElapsedTime(unsigned long now) const {
    if (active == RemindType::NONE) return 0;
    if (now < remindStart) return 0;

    unsigned long total = now - remindStart;
    if (total < timerStartDelay) return 0;
    return total - timerStartDelay;
  }

  unsigned long getRemainingTime(unsigned long now) const {
    unsigned long elapsed = getElapsedTime(now);
    if (elapsed >= remindDuration) return 0;
    return remindDuration - elapsed;
  }

  unsigned long getPreparationCountdown(unsigned long now) const {
    if (active == RemindType::NONE) return 0;
    if (now < remindStart) return 0;

    unsigned long elapsed = now - remindStart;
    if (elapsed < TYPE_DISPLAY_MS) return 0;

    elapsed -= TYPE_DISPLAY_MS;
    if (elapsed >= TIMER_DELAY_MS) return 0;

    unsigned long remaining = TIMER_DELAY_MS - elapsed;
    return (remaining + 999) / 1000;
  }

  bool isInPreparation(unsigned long now) const {
    if (active == RemindType::NONE) return false;
    if (now < remindStart) return false;
    unsigned long elapsed = now - remindStart;
    return elapsed >= TYPE_DISPLAY_MS && elapsed < (TYPE_DISPLAY_MS + TIMER_DELAY_MS);
  }

  void update(unsigned long now) {
    beeper.update(now);

    if (active != RemindType::NONE) {
      unsigned long elapsed = getElapsedTime(now);

      if (elapsed >= remindDuration) {
        if (!endBeepTriggered) {
          end();
          beeper.startCustom(END_BEEP_PATTERN, END_BEEP_PATTERN_SIZE);
          endBeepTriggered = true;
          Serial.println(F("REMIND:END"));
        }
      }
    }
  }

  void check(bool isPresent, unsigned long totalSitNow, unsigned long now) {
    if (!isPresent) return;
    if (active != RemindType::NONE) return;
    if (snoozed && now < snoozeUntil) return;

    if (!limitWarned && totalSitNow >= LIMIT_MS) {
      start(RemindType::LIMIT, 60000UL, now);
      limitWarned = true;
      return;
    }

    if (!long2Done && totalSitNow >= LONG2_MS) {
      start(RemindType::LONG2, LONG_DUR, now);
      long2Done = true;
      return;
    }

    if (!long1Done && totalSitNow >= LONG1_MS) {
      start(RemindType::LONG1, LONG_DUR, now);
      long1Done = true;
      return;
    }

    if (now >= lastActive && (now - lastActive) >= ACTIVE_MS) {
      start(RemindType::ACTIVE, ACTIVE_DUR, now);
      lastActive = now;
      return;
    }

    if (now >= lastMicro && (now - lastMicro) >= MICRO_MS) {
      start(RemindType::MICRO, MICRO_DUR, now);
      lastMicro = now;
      return;
    }

    if (now >= lastLook && (now - lastLook) >= LOOK_MS) {
      start(RemindType::LOOK20, LOOK_DUR, now);
      lastLook = now;
      return;
    }
  }
};
#endif

enum class USState : uint8_t {
  IDLE,
  TRIGGER_LOW,
  TRIGGER_HIGH,
  WAIT_HIGH,
  MEASURE
};

struct UltrasonicSensor {
  USState state = USState::IDLE;
  unsigned long triggerLowTime = 0;
  unsigned long triggerTime = 0;
  unsigned long triggerEndTime = 0;
  unsigned long echoStart = 0;
  unsigned long lastFinished = 0;
  long lastDistance = -1;

  long getDistance() const {
    return lastDistance;
  }

  void update() {
    unsigned long um = micros();

    switch (state) {
      case USState::IDLE:
        if (um >= lastFinished && (um - lastFinished) < US_CYCLE_INTERVAL_US) return;
        digitalWrite(TRIG_PIN, LOW);
        triggerLowTime = um;
        state = USState::TRIGGER_LOW;
        break;

      case USState::TRIGGER_LOW:
        if (um >= triggerLowTime && (um - triggerLowTime) >= 2) {
          digitalWrite(TRIG_PIN, HIGH);
          triggerTime = um;
          state = USState::TRIGGER_HIGH;
        }
        break;

      case USState::TRIGGER_HIGH:
        if (um >= triggerTime && (um - triggerTime) >= 10) {
          digitalWrite(TRIG_PIN, LOW);
          triggerEndTime = um;
          state = USState::WAIT_HIGH;
        }
        break;

      case USState::WAIT_HIGH:
        if (digitalRead(ECHO_PIN) == HIGH) {
          echoStart = um;
          state = USState::MEASURE;
        } else if (um >= triggerEndTime && (um - triggerEndTime) >= US_TIMEOUT_US) {
          lastDistance = -1;
          lastFinished = um;
          state = USState::IDLE;
        }
        break;

      case USState::MEASURE:
        if (digitalRead(ECHO_PIN) == LOW) {
          if (um >= echoStart) {
            unsigned long dur = um - echoStart;
            lastDistance = (long)(dur / 58);  // 58 μs/cm (speed of sound round-trip)
          }
          lastFinished = um;
          state = USState::IDLE;
        } else if (um >= echoStart && (um - echoStart) >= US_TIMEOUT_US) {
          lastDistance = -1;
          lastFinished = um;
          state = USState::IDLE;
        }
        break;

      default:
        state = USState::IDLE;
        break;
    }
  }
};

struct ButtonState {
  bool state = HIGH;
  bool pressed = false;
  unsigned long debounceTime = 0;
  unsigned long downTime = 0;

  enum class Event { NONE,
                     SHORT_PRESS,
                     LONG_PRESS };

  Event update(unsigned long now) {
    bool raw = digitalRead(BUTTON_PIN);

    if (raw != state) {
      state = raw;
      debounceTime = now;
    }

    if (now < debounceTime) return Event::NONE;
    if ((now - debounceTime) < BUTTON_DEBOUNCE_MS) return Event::NONE;

    if (raw == LOW && !pressed) {
      pressed = true;
      downTime = now;
    } else if (raw == HIGH && pressed) {
      pressed = false;
      if (now < downTime) return Event::NONE;
      unsigned long held = now - downTime;
      return (held >= LONG_PRESS_MS) ? Event::LONG_PRESS : Event::SHORT_PRESS;
    }

    return Event::NONE;
  }
};

enum class DisplayMode : uint8_t {
  VARIANCE = 0,
  DISTANCE = 1,
  SESSION_TIME = 2,
  COUNT = 3
};

struct DisplayState {
  uint8_t currentDigit = 0;
  DisplayMode mode = DisplayMode::VARIANCE;
  unsigned long lastSwitch = 0;

  void displayNumber(int value, uint8_t decimalPos = 0) {
    if (value < 0) value = 0;
    if (value > 9999) value = 9999;

    int d[4] = {
      value / 1000,
      (value / 100) % 10,
      (value / 10) % 10,
      value % 10
    };

    for (int i = 0; i < 4; i++) {
      digitalWrite(pgm_read_byte(&digPins[i]), LOW);
    }

    for (int i = 0; i < 8; i++) {
      digitalWrite(pgm_read_byte(&segPins[i]), HIGH);
    }

    byte pat = pgm_read_byte(&numbers[d[currentDigit]]);

    if (decimalPos > 0 && currentDigit == (decimalPos - 1)) {
      pat |= 0b10000000;
    }

    for (uint8_t s = 0; s < 8; s++) {
      digitalWrite(pgm_read_byte(&segPins[s]), (pat & (1 << s)) ? LOW : HIGH);
    }

    digitalWrite(pgm_read_byte(&digPins[currentDigit]), HIGH);

    currentDigit++;
    if (currentDigit >= 4) currentDigit = 0;
  }

  void update(const PresenceState& pres, const SensorState& sensor,
              UltrasonicSensor& us, unsigned long now
#if ENABLE_REMINDERS
              ,
              const ReminderManager& reminders
#endif
  ) {
#if ENABLE_REMINDERS
    // Don't enter reminder display during end beep
    if (reminders.active != RemindType::NONE) {
      if (now < reminders.remindStart) return;
      unsigned long elapsed = now - reminders.remindStart;

      // Phase 1: Show type (2s)
      if (elapsed < TYPE_DISPLAY_MS) {
        displayNumber((uint8_t)reminders.active);
        return;
      }

      // Phase 2: Show preparation countdown (5→1)
      unsigned long prepCountdown = reminders.getPreparationCountdown(now);
      if (prepCountdown > 0) {
        displayNumber((int)prepCountdown);
        return;
      }

      // Phase 3: Show timer countdown
      unsigned long remaining = reminders.getRemainingTime(now);
      displayNumber((int)(remaining / 1000));
      return;
    }
#endif

    unsigned long switchInterval = (mode == DisplayMode::SESSION_TIME) ? DISPLAY_SESSION_MS : DISPLAY_SWITCH_MS;

    if (now >= lastSwitch && (now - lastSwitch) > switchInterval) {
      mode = (DisplayMode)(((uint8_t)mode + 1) % (uint8_t)DisplayMode::COUNT);
      lastSwitch = now;
    }

    uint8_t decimalPos = 0;
    int value = 0;

    switch (mode) {
      case DisplayMode::VARIANCE:
        decimalPos = 2;
        value = (int)(sensor.filteredVariance * 10);
        break;

      case DisplayMode::DISTANCE:
        decimalPos = 3;
        value = (int)(us.getDistance() > 0 ? us.getDistance() : 0);
        break;

      case DisplayMode::SESSION_TIME:
        decimalPos = 4;
        if (pres.isPresent && pres.seatedSince > 0) {
          if (now >= pres.seatedSince) {
            value = (int)((now - pres.seatedSince) / 60000UL);
          } else {
            value = 0;
          }
        } else {
          value = 0;
        }
        break;

      default:
        break;
    }

    displayNumber(value, decimalPos);
  }
};

/* ==================== GLOBAL STATE ==================== */
SensorState g_sensor;
PresenceState g_presence;
PIRState g_pir;
UltrasonicSensor g_ultrasonic;
ButtonState g_button;
DisplayState g_display;

#if ENABLE_REMINDERS
ReminderManager g_reminders;
#endif

uint8_t g_currentSlot = 0;
uint32_t g_currentSeq = 0;
unsigned long g_lastEEPROMSave = 0;
unsigned long g_lastSavedTotal = ~0UL;  // Гарантирует запись при первом изменении
bool g_eepromSaving = false;

/* ==================== UTILITY FUNCTIONS ==================== */

uint8_t crc8(const uint8_t* data, size_t len) {
  uint8_t c = 0;
  for (size_t i = 0; i < len; i++) {
    c ^= data[i];
    for (uint8_t b = 0; b < 8; b++) {
      c = (c & 0x80) ? (uint8_t)((c << 1) ^ 0x07) : (uint8_t)(c << 1);
    }
  }
  return c;
}

uint16_t slotAddr(uint8_t slot) {
  return EEPROM_BASE + (uint16_t)slot * SLOT_SIZE;
}

bool readSlot(uint8_t slot, EEPROMRecord& rec) {
  EEPROM.get(slotAddr(slot), rec);
  if (rec.magic != EEPROM_MAGIC || rec.version != EEPROM_VERSION) return false;
  uint8_t calc = crc8((uint8_t*)&rec, sizeof(EEPROMRecord) - 1);
  return calc == rec.crc;
}

void writeSlot(uint8_t slot, const EEPROMRecord& rec) {
  EEPROM.put(slotAddr(slot), rec);
}

bool loadFromEEPROM() {
  EEPROMRecord best{};
  bool found = false;
  uint32_t bestSeq = 0;
  uint8_t bestSlot = 0;

  for (uint8_t i = 0; i < SLOT_COUNT; i++) {
    EEPROMRecord tmp{};
    if (!readSlot(i, tmp)) continue;
    if (!found || tmp.seq > bestSeq) {
      best = tmp;
      bestSeq = tmp.seq;
      bestSlot = i;
      found = true;
    }
  }

  if (!found) {
    Serial.println(F("EEPROM empty"));
    g_currentSlot = 0;
    g_currentSeq = 0;
    return false;
  }

  g_presence.dayStartMs = best.dayStartMs;
  g_presence.totalSitTodayMs = best.totalSitTodayMs;
  g_lastSavedTotal = g_presence.totalSitTodayMs;

  unsigned long now = millis();
  if (now >= g_presence.dayStartMs && (now - g_presence.dayStartMs) > DAY_MS * 2) {
    g_presence.dayStartMs = now;
  }

  g_currentSlot = bestSlot;
  g_currentSeq = bestSeq;

  Serial.print(F("Load slot="));
  Serial.print(bestSlot);
  Serial.print(F(" seq="));
  Serial.println(bestSeq);
  return true;
}

void saveToEEPROM() {
  if (g_eepromSaving) return;
  if (g_presence.totalSitTodayMs == g_lastSavedTotal) return;

  g_eepromSaving = true;

  EEPROMRecord rec{};
  rec.magic = EEPROM_MAGIC;
  rec.version = EEPROM_VERSION;
  rec.seq = g_currentSeq + 1;
  rec.dayStartMs = g_presence.dayStartMs;
  rec.totalSitTodayMs = g_presence.totalSitTodayMs;
  rec.crc = 0;
  rec.crc = crc8((uint8_t*)&rec, sizeof(EEPROMRecord) - 1);

  uint8_t nextSlot = (g_currentSlot + 1) % SLOT_COUNT;
  writeSlot(nextSlot, rec);

  g_currentSlot = nextSlot;
  g_currentSeq = rec.seq;
  g_lastSavedTotal = g_presence.totalSitTodayMs;

  g_eepromSaving = false;
}

unsigned long getTotalSitNow(unsigned long now) {
  if (g_presence.isPresent && g_presence.lastPresenceChangeMs > 0) {
    if (now >= g_presence.lastPresenceChangeMs) {
      return g_presence.totalSitTodayMs + (now - g_presence.lastPresenceChangeMs);
    }
  }
  return g_presence.totalSitTodayMs;
}

void checkDayReset(unsigned long now) {
  if (now < g_presence.dayStartMs) return;

  unsigned long elapsed = now - g_presence.dayStartMs;
  if (elapsed >= DAY_MS) {
    if (g_presence.isPresent && g_presence.lastPresenceChangeMs > 0) {
      if (now >= g_presence.lastPresenceChangeMs) {
        g_presence.totalSitTodayMs +=
          (now - g_presence.lastPresenceChangeMs);
      }
    }

    g_presence.dayStartMs = now;
    g_presence.totalSitTodayMs = 0;

    if (g_presence.isPresent) {
      g_presence.lastPresenceChangeMs = now;
    }

#if ENABLE_REMINDERS
    g_reminders.resetDaily();
#endif

    saveToEEPROM();
    Serial.println(F("DAY_RESET"));
  }
}

/* ==================== SENSOR FUNCTIONS ==================== */

float medianFilter(SensorState& sensor, float newValue) {
  if (isnan(newValue) || isinf(newValue)) newValue = 0.0f;

  sensor.varianceHistory[sensor.varianceIndex++] = newValue;
  if (sensor.varianceIndex >= MEDIAN_SIZE) {
    sensor.varianceIndex = 0;
    sensor.varianceFull = true;
  }

  int count = sensor.varianceFull ? MEDIAN_SIZE : sensor.varianceIndex;
  if (count < 3) return newValue;

  float sorted[MEDIAN_SIZE];
  memcpy(sorted, sensor.varianceHistory, count * sizeof(float));

  for (int i = 1; i < count; i++) {
    float key = sorted[i];
    int j = i - 1;
    while (j >= 0 && sorted[j] > key) {
      sorted[j + 1] = sorted[j];
      j--;
    }
    sorted[j + 1] = key;
  }

  return sorted[count / 2];
}

void addDistance(SensorState& sensor, long d) {
  if (d < 0 || d > MAX_SENSOR_DISTANCE_CM) {
    sensor.sensorMissCount++;
    return;
  }
  sensor.sensorMissCount = 0;

  if (sensor.bufFull) {
    sensor.stats.remove(sensor.distBuf[sensor.distIndex]);
  }

  sensor.distBuf[sensor.distIndex] = d;
  sensor.stats.add(d);

  sensor.distIndex++;
  if (sensor.distIndex >= VAR_BUF_SIZE) {
    sensor.distIndex = 0;
    sensor.bufFull = true;
  }

  sensor.cachedStdDev = sensor.stats.stddev();
  sensor.cachedMean = sensor.stats.getMean();
  sensor.filteredVariance = medianFilter(sensor, sensor.cachedStdDev);
}

void updatePIR(PIRState& pir, unsigned long now) {
  if (digitalRead(PIR_PIN) == HIGH) {
    pir.lastMotion = now;
  }
}

void adaptSeatedMean(SensorState& sensor, unsigned long now) {
  if (!sensor.seatedMeanValid) return;
  if (sensor.filteredVariance > ABS_VARIANCE_THR) return;
  if (now < sensor.lastSeatedMeanUpdate) return;
  if ((now - sensor.lastSeatedMeanUpdate) < SEATED_MEAN_ADAPT_INTERVAL_MS) return;

  float newMean = SEATED_MEAN_ALPHA * sensor.cachedMean + (1.0f - SEATED_MEAN_ALPHA) * sensor.seatedMean;

  float drift = fabsf(newMean - sensor.seatedMean);
  if (drift > MAX_SEATED_MEAN_DRIFT_CM) {
    newMean = sensor.seatedMean + (newMean > sensor.seatedMean ? MAX_SEATED_MEAN_DRIFT_CM : -MAX_SEATED_MEAN_DRIFT_CM);
  }

  sensor.seatedMean = newMean;
  sensor.lastSeatedMeanUpdate = now;
}

void resetPresence(PresenceState& pres, SensorState& sensor, unsigned long now,
                   const __FlashStringHelper* reason) {
  if (pres.lastPresenceChangeMs > 0 && now >= pres.lastPresenceChangeMs) {
    pres.totalSitTodayMs += (now - pres.lastPresenceChangeMs);
  }

  pres.isPresent = false;
  pres.seatedSince = 0;
  pres.lastPresenceChangeMs = now;

  sensor.absentCnt = 0;
  sensor.farCnt = 0;
  sensor.presCnt = 0;

  sensor.seatedMeanValid = false;

#if ENABLE_REMINDERS
  g_reminders.end();
#endif

  Serial.print(F("ABS:"));
  Serial.println(reason);
}

void presenceLogic(PresenceState& pres, SensorState& sensor,
                   const PIRState& pir, unsigned long now) {
  float v = sensor.filteredVariance;
  float m = sensor.cachedMean;

  bool recentPirMotion = pir.isRecentMotion(now);
  bool longPirIdle = pir.isLongIdle(now);

  if (sensor.sensorMissCount >= SENSOR_MISS_THRESHOLD && pres.isPresent && longPirIdle) {
    resetPresence(pres, sensor, now, F("miss"));
    return;
  }

  if (!pres.isPresent) {
    bool statsReady = sensor.isReady();
    bool haveSomeUS = sensor.hasData();

    bool ultrasonicDetection = statsReady && (v >= PRES_VARIANCE_THR) && (m < MAX_DESK_DISTANCE_CM);
    bool pirDetection = recentPirMotion;

    bool tooFar = statsReady && (m > TOO_FAR_ENTRY_CM);

    if ((ultrasonicDetection || (pirDetection && haveSomeUS)) && !tooFar) {
      sensor.presCnt++;
      if (sensor.presCnt >= PRES_CONFIRM_TICKS) {
        pres.isPresent = true;
        pres.seatedSince = now;
        pres.lastPresenceChangeMs = now;
        pres.presenceEntryTime = now;

#if ENABLE_REMINDERS
        g_reminders.resetTimers(now);
#endif

        sensor.absentCnt = 0;
        sensor.farCnt = 0;

        if (m < MAX_DESK_DISTANCE_CM) {
          sensor.seatedMean = m;
          sensor.seatedMeanValid = true;
          sensor.lastSeatedMeanUpdate = now;
        }

        Serial.print(F("PRES"));
        if (ultrasonicDetection) Serial.print(F("-US"));
        if (pirDetection) Serial.print(F("-PIR"));
        Serial.print(F(" @"));
        Serial.println((int)m);
      }
    } else {
      sensor.presCnt = 0;
    }
  } else {
    unsigned long locked = 0;
    if (now >= pres.presenceEntryTime) {
      locked = now - pres.presenceEntryTime;
    }
    bool lockExpired = (locked >= MIN_PRESENCE_LOCK_MS);

    adaptSeatedMean(sensor, now);

    bool ultrasonicFar = false;
    if (sensor.seatedMeanValid) {
      float distDelta = m - sensor.seatedMean;
      ultrasonicFar = (distDelta > ABS_DISTANCE_CM);
    }

    if (ultrasonicFar && longPirIdle && lockExpired) {
      sensor.farCnt++;
      if (sensor.farCnt >= ABS_FAR_TICKS) {
        resetPresence(pres, sensor, now, F("far+PIR"));
        return;
      }
    } else {
      if (sensor.farCnt > 0) sensor.farCnt--;
    }

    bool lowVar = (v <= ABS_VARIANCE_THR);

    if (lowVar && longPirIdle && lockExpired) {
      sensor.absentCnt++;
      if (sensor.absentCnt >= ABS_CONFIRM_TICKS) {
        resetPresence(pres, sensor, now, F("calm+PIR"));
      }
    } else {
      if (sensor.absentCnt > 0) sensor.absentCnt--;
    }
  }
}

/* ==================== TASKS ==================== */

void sensorTask(unsigned long now) {
  static unsigned long lastTick = 0;

  if (now >= lastTick && (now - lastTick) < SENSOR_MS) return;
  lastTick = now;

  checkDayReset(now);

  if (now >= g_lastEEPROMSave && (now - g_lastEEPROMSave) >= EEPROM_SAVE_INTERVAL_MS) {
    g_lastEEPROMSave = now;
    saveToEEPROM();
  }

  long d = g_ultrasonic.getDistance();
  addDistance(g_sensor, d);
  updatePIR(g_pir, now);
  presenceLogic(g_presence, g_sensor, g_pir, now);

#if ENABLE_REMINDERS
  unsigned long totalNow = getTotalSitNow(now);
  g_reminders.check(g_presence.isPresent, totalNow, now);
  g_reminders.update(now);
#endif

  static unsigned long lastDiag = 0;
  if (now >= lastDiag && (now - lastDiag) > DIAG_INTERVAL_MS) {
    lastDiag = now;

    unsigned long currentSit = 0;
    if (g_presence.isPresent && g_presence.seatedSince > 0) {
      if (now >= g_presence.seatedSince) {
        currentSit = (now - g_presence.seatedSince) / 60000UL;
      }
    }

    Serial.print(F("D:"));
    Serial.print(g_presence.isPresent ? 1 : 0);
    Serial.print(F(" v="));
    Serial.print(g_sensor.filteredVariance, 1);
    Serial.print(F(" m="));
    Serial.print((int)g_sensor.cachedMean);
    Serial.print(F(" base="));
    Serial.print((int)g_sensor.seatedMean);
    Serial.print(F(" PIR="));
    Serial.print(g_pir.idleTime(now) / 1000);
    Serial.print(F("s sit="));
    Serial.print(currentSit);
    Serial.print(F(" total="));
    Serial.println(g_presence.totalSitTodayMs / 60000UL);
  }

  static unsigned long lastPirDebug = 0;
  if (now >= lastPirDebug && (now - lastPirDebug) > PIR_DEBUG_MS) {
    lastPirDebug = now;
    Serial.print(F("PIR_RAW="));
    Serial.print(digitalRead(PIR_PIN));
    Serial.print(F(" idle="));
    Serial.println(g_pir.idleTime(now) / 1000);
  }
}

void buttonTask(unsigned long now) {
  ButtonState::Event event = g_button.update(now);

  if (event == ButtonState::Event::LONG_PRESS) {
    g_presence.seatedSince = now;
#if ENABLE_REMINDERS
    g_reminders.resetTimers(now);
#endif
    Serial.println(F("BTN:RESET"));
  } else if (event == ButtonState::Event::SHORT_PRESS) {
#if ENABLE_REMINDERS
    if (g_reminders.active != RemindType::NONE) {
      g_reminders.dismiss();
    } else {
      g_reminders.snooze(now);
    }
#endif
  }
}

/* ==================== SETUP / LOOP ==================== */

void setup() {
  Serial.begin(115200);

  pinMode(TRIG_PIN, OUTPUT);
  pinMode(ECHO_PIN, INPUT);
  pinMode(BUTTON_PIN, INPUT_PULLUP);
  pinMode(PIR_PIN, INPUT);
  pinMode(BUZZER_PIN, OUTPUT);

  for (int i = 0; i < 8; i++) {
    pinMode(pgm_read_byte(&segPins[i]), OUTPUT);
    digitalWrite(pgm_read_byte(&segPins[i]), HIGH);
  }

  for (int i = 0; i < 4; i++) {
    pinMode(pgm_read_byte(&digPins[i]), OUTPUT);
    digitalWrite(pgm_read_byte(&digPins[i]), LOW);
  }

  if (!loadFromEEPROM()) {
    g_presence.dayStartMs = millis();
    g_presence.totalSitTodayMs = 0;
    g_lastSavedTotal = 0;
    saveToEEPROM();
  }

  g_lastEEPROMSave = millis();
  g_pir.lastMotion = millis();

  Serial.println(F("=== PM v1.0 ==="));
  Serial.println(F("- Fully non-blocking"));
  Serial.println(F("- Safe overflow handling"));
  Serial.println(F("- Auto-calculated pattern size"));
  Serial.println(F("- Buffer safety checks"));
  Serial.println(F("A0:Buzzer A1:TRIG A2:ECHO A3:BTN A5:PIR"));
#if ENABLE_REMINDERS
  Serial.println(F("Reminders: 1:LOOK20 2:MICRO 3:ACTIVE"));
  Serial.println(F("           4:LONG1 5:LONG2 6:LIMIT"));
#endif
}

void loop() {
  unsigned long now = millis();

  g_display.update(g_presence, g_sensor, g_ultrasonic, now
#if ENABLE_REMINDERS
                   ,
                   g_reminders
#endif
  );
  g_ultrasonic.update();
  buttonTask(now);
  sensorTask(now);
}