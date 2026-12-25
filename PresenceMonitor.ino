/*
  Presence Monitor — версия 1.1.0
  Автор: Alex Petrachuk

  Назначение:
    Устройство стоит на столе. Оно обнаруживает человека за столом,
    считает время сидения и напоминает о перерывах.

  Аппаратная часть:
    Arduino Nano / Uno (ATmega328P), HC-SR04, AM312 (PIR),
    дисплей: 4-разрядный 7-сегментный 3461BS (общий анод)
    или текстовый экран 1602A (настройка DISPLAY_TYPE),
    пассивный пьезоизлучатель, кнопка.

  Файлы:
    Config.h     — настройки и выводы. Изменяйте только этот файл.
    Ultrasonic.h — датчик расстояния HC-SR04.
    Presence.h   — обнаружение присутствия и учёт времени сидения.
    Reminders.h  — напоминания о перерывах.
    Beeper.h     — звуковые сигналы.
    Button.h     — кнопка.
    Display.h    — 7-сегментный дисплей 3461BS.
    Lcd.h        — текстовый экран 1602A.
    Storage.h    — хранение данных в EEPROM.

  Архитектура:
    Главный цикл не использует delay(). Каждая задача сама проверяет
    время. Интервал всегда считается как (now - start) >= interval.
    Это выражение верно также после переполнения millis() и micros().

    Прерывания:
      TIMER0_COMPA — развёртка дисплея 3461BS (Display.h);
      PCINT1       — измерение эха HC-SR04 (Ultrasonic.h).

  Дисплей 3461BS без напоминания (точка показывает режим):
    точка во 2-м разряде — разброс расстояния, мм;
    точка в 3-м разряде  — расстояние, см ("----" = нет эха);
    точка в 4-м разряде  — время текущего сеанса, минуты.

  Экран 1602A без напоминания:
    строка 1 — время сеанса;
    строка 2 — по очереди: время за день, время до напоминания,
               расстояние и разброс (настройка LCD_SHOW_SENSORS).
    Подсветка выключена, когда человека нет.

  Кнопка:
    короткое нажатие — отклонить напоминание. Если напоминания нет —
                       запретить напоминания на 5 минут;
    длинное нажатие (1,5 с) — сбросить время сеанса и интервалы.

  Формат строк последовательного порта: смотрите README.
*/

#include <Arduino.h>
#include <avr/wdt.h>

#include "Config.h"
#include "Beeper.h"
#include "Button.h"
#if DISPLAY_TYPE == DISPLAY_LCD1602
#include "Lcd.h"
#else
#include "Display.h"
#endif
#include "Presence.h"
#include "Storage.h"
#include "Ultrasonic.h"
#if ENABLE_REMINDERS
#include "Reminders.h"
#endif

/* ==================== ОБЪЕКТЫ ==================== */

UltrasonicSensor g_ultrasonic;
PirSensor g_pir;
PresenceDetector g_presence;
SitClock g_sitClock;
Storage g_storage;
#if DISPLAY_TYPE == DISPLAY_LCD1602
LcdDisplay g_display;
#else
Display g_display;
#endif
Button g_button;
Beeper g_beeper;
#if ENABLE_REMINDERS
ReminderManager g_reminders(g_beeper);
#endif

/* ==================== ЗАДАЧИ ==================== */

#if ENABLE_TELEMETRY
// Печатает одну строку телеметрии. Длина строки меньше буфера
// последовательного порта (64 байта). Поэтому печать не ждёт.
void printTelemetry(uint32_t now) {
  Serial.print(F("T,"));
  Serial.print(now / 1000UL);
  Serial.print(',');
  Serial.print(g_presence.isPresent() ? 1 : 0);
  Serial.print(',');
  Serial.print(g_presence.rawStddevMm(), 1);
  Serial.print(',');
  Serial.print(g_presence.stddevMm(), 1);
  Serial.print(',');
  Serial.print((int16_t)g_presence.meanMm());
  Serial.print(',');
  Serial.print((int16_t)g_presence.seatedMeanMm());
  Serial.print(',');
  Serial.print(g_pir.idleSeconds());
  Serial.print(',');
  Serial.print(g_presence.missTicks());
  Serial.print(',');
  Serial.print(g_sitClock.sessionMs() / MINUTE_MS);
  Serial.print(',');
  Serial.println(g_sitClock.totalMs() / MINUTE_MS);
}
#endif

// Опрос датчиков, присутствие, учёт времени. Один раз в такт.
void sensorTask(uint32_t now) {
  static uint32_t lastTickMs = 0;
  if ((now - lastTickMs) < SENSOR_TICK_MS) return;
  lastTickMs = now;

  g_pir.update(now);
  const PresenceEvent event = g_presence.update(g_ultrasonic.distanceMm(), g_pir, now);

  if (event == PresenceEvent::ENTERED) {
    g_sitClock.startSession();
#if ENABLE_REMINDERS
    g_reminders.restartSession(now);
#endif
  } else if (event == PresenceEvent::LEFT) {
#if ENABLE_REMINDERS
    g_reminders.cancel();  // Человек ушёл. Перерыв уже начался.
#endif
  }

  const bool newDay = g_sitClock.update(g_presence.isPresent(), now);
  if (newDay) {
#if ENABLE_REMINDERS
    g_reminders.resetDaily();
#endif
    g_storage.save(g_sitClock.totalMs());
    logEventStart(now, F("DAY_RESET"));
    Serial.println();
  }

#if ENABLE_REMINDERS
  g_reminders.check(g_presence.isPresent(), g_sitClock.totalMs(), now);
#endif

  static uint32_t lastSaveMs = 0;
  if ((now - lastSaveMs) >= EEPROM_SAVE_INTERVAL_MS) {
    lastSaveMs = now;
    g_storage.save(g_sitClock.totalMs());
  }

#if ENABLE_TELEMETRY
  static uint32_t lastTelemetryMs = 0;
  if ((now - lastTelemetryMs) >= TELEMETRY_MS) {
    lastTelemetryMs = now;
    printTelemetry(now);
  }
#endif
}

void buttonTask(uint32_t now) {
  const Button::Event event = g_button.update(now);
  if (event == Button::Event::NONE) return;

  if (event == Button::Event::LONG_PRESS) {
    g_sitClock.startSession();
#if ENABLE_REMINDERS
    g_reminders.restartSession(now);
#endif
    g_beeper.play(Sound::ACK, now);
    logEventStart(now, F("RESET"));
    Serial.println();
    return;
  }

  // Короткое нажатие.
#if ENABLE_REMINDERS
  if (g_reminders.active() != RemindType::NONE) {
    g_reminders.dismiss(now);
  } else {
    g_reminders.snooze(now);
  }
#endif
  g_beeper.play(Sound::CLICK, now);
}

/* ---------- Дисплей 3461BS ---------- */
#if DISPLAY_TYPE == DISPLAY_7SEG

#if ENABLE_REMINDERS
// Показывает текущий этап напоминания.
void showReminder(uint32_t now) {
  const uint16_t secondsLeft = g_reminders.phaseSecondsLeft(now);

  switch (g_reminders.phase(now)) {
    case RemindPhase::SHOW_TYPE:
      g_display.showNumber((uint8_t)g_reminders.active());
      break;
    case RemindPhase::PREPARE:
      g_display.showNumber(secondsLeft);
      break;
    default:  // RUN
      if (secondsLeft >= 60) {
        g_display.showClock((uint8_t)(secondsLeft / 60), (uint8_t)(secondsLeft % 60));
      } else {
        g_display.showNumber(secondsLeft);
      }
      break;
  }
}
#endif

// Показывает по очереди разброс, расстояние и время сеанса.
void showStatus(uint32_t now) {
  enum class Mode : uint8_t { STDDEV, DISTANCE, SESSION, COUNT };
  static Mode mode = Mode::STDDEV;
  static uint32_t lastSwitchMs = 0;

  const uint32_t showMs = (mode == Mode::SESSION) ? DISPLAY_SESSION_MS : DISPLAY_SWITCH_MS;
  if ((now - lastSwitchMs) >= showMs) {
    lastSwitchMs = now;
    mode = (Mode)(((uint8_t)mode + 1) % (uint8_t)Mode::COUNT);
  }

  switch (mode) {
    case Mode::STDDEV:
      g_display.showNumber((uint16_t)(g_presence.stddevMm() + 0.5f), 2);
      break;
    case Mode::DISTANCE: {
      const int16_t distanceMm = g_ultrasonic.distanceMm();
      if (distanceMm < 0) {
        g_display.showDashes(3);
      } else {
        g_display.showNumber((uint16_t)(distanceMm / 10), 3);
      }
      break;
    }
    default:  // SESSION
      g_display.showNumber(
        g_presence.isPresent() ? (uint16_t)(g_sitClock.sessionMs() / MINUTE_MS) : 0, 4);
      break;
  }
}

#else
/* ---------- Экран 1602A ---------- */

// Буфер одной строки экрана: 16 знаков и конец строки.
typedef char LcdLine[LcdDisplay::COLUMNS + 1];

// Записывает в строку название и время "Ч:ММ" (или "М:СС") справа.
void formatClockLine(LcdLine& line, PGM_P label, uint32_t major, uint8_t minor) {
  snprintf_P(line, sizeof(line), PSTR("%-10S%3lu:%02u"), label, (unsigned long)major, minor);
}

#if ENABLE_REMINDERS
// Показывает название напоминания и отсчёт времени.
void showReminder(uint32_t now) {
  static const char NAME_LOOK20[] PROGMEM = "Look far away";
  static const char NAME_MICRO[] PROGMEM = "Short break";
  static const char NAME_ACTIVE[] PROGMEM = "Active break";
  static const char NAME_LONG1[] PROGMEM = "Long break (3 h)";
  static const char NAME_LONG2[] PROGMEM = "Long break (6 h)";
  static const char NAME_LIMIT[] PROGMEM = "Day limit 8 h";
  static const char* const NAMES[] PROGMEM = {
    NAME_LOOK20, NAME_MICRO, NAME_ACTIVE, NAME_LONG1, NAME_LONG2, NAME_LIMIT
  };

  LcdLine line;
  const uint8_t index = (uint8_t)g_reminders.active() - (uint8_t)RemindType::LOOK20;
  strncpy_P(line, (PGM_P)pgm_read_ptr(&NAMES[index]), sizeof(line) - 1);
  line[sizeof(line) - 1] = '\0';
  g_display.showLine(0, line);

  uint16_t secondsLeft = g_reminders.phaseSecondsLeft(now);
  switch (g_reminders.phase(now)) {
    case RemindPhase::SHOW_TYPE:
      // Этапы SHOW_TYPE и PREPARE вместе: один отсчёт до начала перерыва.
      secondsLeft += (uint16_t)(PREPARE_MS / 1000UL);
      // fallthrough
    case RemindPhase::PREPARE:
      snprintf_P(line, sizeof(line), PSTR("Starts in %4u s"), secondsLeft);
      break;
    default:  // RUN
      formatClockLine(line, PSTR("Time left"), secondsLeft / 60, (uint8_t)(secondsLeft % 60));
      break;
  }
  g_display.showLine(1, line);
}
#endif

// Строка 1: время сеанса. Строка 2: страницы по очереди.
void showStatus(uint32_t now) {
  enum class Page : uint8_t {
    TODAY,
#if ENABLE_REMINDERS
    NEXT_REMINDER,
#endif
#if LCD_SHOW_SENSORS
    SENSORS,
#endif
    COUNT
  };
  static Page page = Page::TODAY;
  static uint32_t lastSwitchMs = 0;

  if ((now - lastSwitchMs) >= LCD_PAGE_MS) {
    lastSwitchMs = now;
    page = (Page)(((uint8_t)page + 1) % (uint8_t)Page::COUNT);
  }

  const bool present = g_presence.isPresent();
  LcdLine line;

  if (present) {
    const uint32_t sessionMin = g_sitClock.sessionMs() / MINUTE_MS;
    formatClockLine(line, PSTR("Session"), sessionMin / 60, (uint8_t)(sessionMin % 60));
  } else {
    strcpy_P(line, PSTR("Away"));
  }
  g_display.showLine(0, line);

  Page shownPage = page;
#if ENABLE_REMINDERS
  // Когда человека нет, время до напоминания не имеет смысла.
  if (!present && shownPage == Page::NEXT_REMINDER) shownPage = Page::TODAY;
#endif

  switch (shownPage) {
#if ENABLE_REMINDERS
    case Page::NEXT_REMINDER: {
      const uint32_t nextMs = g_reminders.msToNext(g_sitClock.totalMs(), now);
      if (nextMs == ReminderManager::NO_REMINDER) {
        strcpy_P(line, PSTR("Next break   ---"));
      } else {
        // Округление вверх: "1 m" остаётся до начала напоминания.
        const uint32_t nextMin = (nextMs + MINUTE_MS - 1) / MINUTE_MS;
        snprintf_P(line, sizeof(line), PSTR("Next break %3lu m"), (unsigned long)nextMin);
      }
      break;
    }
#endif
#if LCD_SHOW_SENSORS
    case Page::SENSORS: {
      const int16_t distanceMm = g_ultrasonic.distanceMm();
      const uint16_t stddevMm = (uint16_t)(g_presence.stddevMm() + 0.5f);
      if (distanceMm < 0) {
        snprintf_P(line, sizeof(line), PSTR("D----mm sd%4umm"), stddevMm);
      } else {
        snprintf_P(line, sizeof(line), PSTR("D%4dmm sd%4umm"), distanceMm, stddevMm);
      }
      break;
    }
#endif
    default: {  // TODAY
      const uint32_t totalMin = g_sitClock.totalMs() / MINUTE_MS;
      formatClockLine(line, PSTR("Today"), totalMin / 60, (uint8_t)(totalMin % 60));
      break;
    }
  }
  g_display.showLine(1, line);
}

#endif  // DISPLAY_TYPE

void displayTask(uint32_t now) {
  static uint32_t lastRefreshMs = 0;
  if ((now - lastRefreshMs) < DISPLAY_REFRESH_MS) return;
  lastRefreshMs = now;

#if DISPLAY_TYPE == DISPLAY_LCD1602
  // Подсветка включена, когда человек на месте.
  g_display.setBacklight(g_presence.isPresent());
#endif

#if ENABLE_REMINDERS
  if (g_reminders.active() != RemindType::NONE) {
    showReminder(now);
    return;
  }
#endif
  showStatus(now);
}

/* ==================== SETUP / LOOP ==================== */

void setup() {
#if ENABLE_WATCHDOG
  wdt_enable(WDTO_2S);
#else
  wdt_disable();
#endif

  Serial.begin(SERIAL_BAUD);

  g_display.begin();
  g_beeper.begin();
  g_button.begin();
  g_pir.begin();
  g_ultrasonic.begin();

  Serial.println(F("# Presence Monitor v" PM_VERSION));

#if RESTORE_TOTAL_ON_BOOT
  uint32_t totalSitMs = 0;
  if (g_storage.load(totalSitMs)) {
    g_sitClock.setTotalMs(totalSitMs);
#if ENABLE_REMINDERS
    g_reminders.restoreDaily(totalSitMs);
#endif
    Serial.print(F("# restored total_min="));
    Serial.println(totalSitMs / MINUTE_MS);
  } else {
    Serial.println(F("# EEPROM: no valid record"));
  }
#else
  // Прочитать запись, чтобы продолжить нумерацию. Время не восстанавливать.
  uint32_t ignoredMs = 0;
  g_storage.load(ignoredMs);
#endif

  Serial.println(F("# E,uptime_s,event[,data]"));
#if ENABLE_TELEMETRY
  Serial.println(F("# T,uptime_s,present,sd_raw_mm,sd_mm,mean_mm,base_mm,"
                   "pir_idle_s,miss_ticks,session_min,total_min"));
#endif
}

void loop() {
  const uint32_t now = millis();

  g_ultrasonic.update();
  g_beeper.update(now);
  buttonTask(now);
  sensorTask(now);
#if ENABLE_REMINDERS
  g_reminders.update(now);
#endif
  displayTask(now);

#if ENABLE_WATCHDOG
  wdt_reset();
#endif
}
