/*
  Presence Monitor — версия 1.1.0
  Автор: Alex Petrachuk

  Назначение:
    Устройство стоит на столе. Оно обнаруживает человека за столом,
    считает время сидения и напоминает о перерывах.

  Аппаратная часть:
    Arduino Nano / Uno (ATmega328P), HC-SR04, AM312 (PIR),
    4-разрядный 7-сегментный дисплей 3461BS (общий анод),
    пассивный пьезоизлучатель, кнопка.

  Файлы:
    Config.h     — настройки и выводы. Изменяйте только этот файл.
    Ultrasonic.h — датчик расстояния HC-SR04.
    Presence.h   — обнаружение присутствия и учёт времени сидения.
    Reminders.h  — напоминания о перерывах.
    Beeper.h     — звуковые сигналы.
    Button.h     — кнопка.
    Display.h    — 7-сегментный дисплей.
    Storage.h    — хранение данных в EEPROM.

  Архитектура:
    Главный цикл не использует delay(). Каждая задача сама проверяет
    время. Интервал всегда считается как (now - start) >= interval.
    Это выражение верно также после переполнения millis() и micros().

    Прерывания:
      TIMER0_COMPA — развёртка дисплея (Display.h);
      PCINT1       — измерение эха HC-SR04 (Ultrasonic.h).

  Дисплей без напоминания (точка показывает режим):
    точка во 2-м разряде — разброс расстояния, мм;
    точка в 3-м разряде  — расстояние, см ("----" = нет эха);
    точка в 4-м разряде  — время текущего сеанса, минуты.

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
#include "Display.h"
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
Display g_display;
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

void displayTask(uint32_t now) {
  static uint32_t lastRefreshMs = 0;
  if ((now - lastRefreshMs) < DISPLAY_REFRESH_MS) return;
  lastRefreshMs = now;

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
