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
    Rtc.h        — часы реального времени DS1302 (настройка ENABLE_RTC).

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
               сделанные перерывы, расстояние и разброс (настройка LCD_SHOW_SENSORS).
    Подсветка выключена, когда человека нет.

  Кнопка:
    первые 10 с после включения: короткое нажатие — начать новый день;
    идёт напоминание: короткое — отложить на 5 минут,
                      длинное (1,5 с) — пропустить;
    напоминания нет:  короткое — следующая страница дисплея,
                      длинное — режим «не беспокоить» на 30 минут
                      (второе длинное нажатие выключает режим).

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
#if ENABLE_RTC
#include "Rtc.h"
#endif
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
#if ENABLE_RTC
Ds1302 g_rtc;
#endif
#if ENABLE_REMINDERS
ReminderManager g_reminders(g_beeper);
#endif

/* ---------- Общее состояние интерфейса ---------- */

// true = дисплей показывает сохранённое время за день и ждёт кнопку
// (первые BOOT_PROMPT_MS после включения).
bool g_bootPrompt = false;

// Страница дисплея, которую устройство показывает без напоминания.
// Страницы изменяются по времени и по короткому нажатию кнопки.
struct PageCycle {
  uint8_t page = 0;
  uint32_t lastSwitchMs = 0;

  void show(uint8_t newPage, uint32_t now) {
    page = newPage;
    lastSwitchMs = now;
  }
  void next(uint8_t pageCount, uint32_t now) {
    show((uint8_t)((page + 1) % pageCount), now);
  }
  void nextAfter(uint32_t periodMs, uint8_t pageCount, uint32_t now) {
    if ((now - lastSwitchMs) >= periodMs) next(pageCount, now);
  }
};
PageCycle g_pages;

// Номер текущего дня по часам реального времени (Rtc.h).
// 0 = дата неизвестна (часов нет или время не установлено).
uint16_t g_dayStamp = 0;

// Сохраняет данные дня в EEPROM.
void saveDay() {
  DayData data;
  data.totalSitMs = g_sitClock.totalMs();
  data.dayStamp = g_dayStamp;
#if ENABLE_REMINDERS
  data.breaksOffered = g_reminders.breaksOffered();
  data.breaksTaken = g_reminders.breaksTaken();
#endif
  g_storage.save(data);
}

// Начинает новый день: время за день и счётчики напоминаний равны нулю.
void startNewDay(uint32_t now, const __FlashStringHelper* cause) {
  g_bootPrompt = false;
  g_sitClock.setTotalMs(0);
#if ENABLE_REMINDERS
  g_reminders.resetDaily();
#endif
  saveDay();
  logEventStart(now, F("DAY_RESET,"));
  Serial.println(cause);
}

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
  Serial.print((int16_t)g_presence.farLimitMm());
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

#if ENABLE_RTC
/* ---------- Часы реального времени ---------- */

DateTime g_clockTime;       // Последнее прочитанное время
bool g_clockValid = false;  // false = время неизвестно

void printClockTime() {
  char text[20];
  snprintf_P(text, sizeof(text), PSTR("%04u-%02u-%02u %02u:%02u:%02u"),
             g_clockTime.year, g_clockTime.month, g_clockTime.day,
             g_clockTime.hour, g_clockTime.minute, g_clockTime.second);
  Serial.println(text);
}

// Читает часы. Если время известно, новый день начинают часы.
// Если время неизвестно, новый день начинает долгое отсутствие.
void readClock() {
  const bool valid = g_rtc.read(g_clockTime);
  if (valid != g_clockValid) g_sitClock.setAbsenceResetEnabled(!valid);
  g_clockValid = valid;
}

// Проверяет раз в RTC_POLL_MS, начался ли новый день.
void clockTask(uint32_t now) {
  static uint32_t lastPollMs = 0;
  static uint16_t candidateStamp = 0;
  if ((now - lastPollMs) < RTC_POLL_MS) return;
  lastPollMs = now;

  readClock();
  if (!g_clockValid) return;

  const uint16_t stamp = dayStampOf(g_clockTime);
  if (g_dayStamp == 0) {
    g_dayStamp = stamp;  // Время стало известно. Данные дня не изменять.
    return;
  }
  if (stamp == g_dayStamp) {
    candidateStamp = 0;
    return;
  }
  // Новый номер дня должен прийти два раза подряд.
  // Одно неверное чтение часов не начинает новый день.
  if (stamp != candidateStamp) {
    candidateStamp = stamp;
    return;
  }
  candidateStamp = 0;
  g_dayStamp = stamp;
  startNewDay(now, F("clock"));
}

// Команда последовательного порта "T<дата и время>" устанавливает часы.
// Пример: T2026-12-25 14:30:00
void serialTask() {
  static char line[28];
  static uint8_t length = 0;

  while (Serial.available() > 0) {
    const char symbol = (char)Serial.read();
    if (symbol != '\n' && symbol != '\r') {
      if (length < sizeof(line) - 1) line[length++] = symbol;
      continue;
    }
    line[length] = '\0';
    const bool isTimeCommand = (length > 0) && (line[0] == 'T' || line[0] == 't');
    length = 0;
    if (!isTimeCommand) continue;

    DateTime time;
    if (!parseDateTime(line + 1, time)) {
      Serial.println(F("# clock: use T<YYYY-MM-DD hh:mm:ss>"));
      continue;
    }
    g_rtc.write(time);
    readClock();
    if (!g_clockValid) {
      Serial.println(F("# clock: no answer from DS1302"));
      continue;
    }
    // Время установил пользователь. Данные дня относятся к этой дате.
    g_dayStamp = dayStampOf(g_clockTime);
    saveDay();
    Serial.print(F("# clock set: "));
    printClockTime();
  }
}
#endif  // ENABLE_RTC

// Опрос датчиков, присутствие, учёт времени. Один раз в такт.
void sensorTask(uint32_t now) {
  static uint32_t lastTickMs = 0;
  if ((now - lastTickMs) < SENSOR_TICK_MS) return;
  lastTickMs = now;

  g_pir.update(now);
  const PresenceEvent event = g_presence.update(g_ultrasonic.distanceMm(), g_pir, now);

  if (event == PresenceEvent::ENTERED) {
    // Короткое отсутствие не начинает новый сеанс (SESSION_BREAK_MS).
    const uint32_t awayMs = g_sitClock.personReturned();
    logEventStart(now, F("AWAY,"));
    Serial.println(awayMs / 1000UL);
#if ENABLE_REMINDERS
    g_reminders.personReturned(awayMs, now);
#endif
  } else if (event == PresenceEvent::LEFT) {
    // Детектор сообщает об уходе с задержкой. Исправить время сидения.
    const uint32_t seenAgoMs = g_presence.msSinceSeen(now);
    g_sitClock.personLeft(seenAgoMs);
#if ENABLE_REMINDERS
    g_reminders.personLeft(seenAgoMs, now);
#endif
  }

  if (g_sitClock.update(g_presence.isPresent(), now)) {
    startNewDay(now, F("absence"));
  }

#if ENABLE_REMINDERS
  g_reminders.check(g_presence.isPresent(), g_sitClock.totalMs(), now);
#endif

  static uint32_t lastSaveMs = 0;
  if ((now - lastSaveMs) >= EEPROM_SAVE_INTERVAL_MS) {
    lastSaveMs = now;
    saveDay();
  }

#if ENABLE_TELEMETRY
  static uint32_t lastTelemetryMs = 0;
  if ((now - lastTelemetryMs) >= TELEMETRY_MS) {
    lastTelemetryMs = now;
    printTelemetry(now);
  }
#endif
}

/* ---------- Дисплей 3461BS ---------- */
#if DISPLAY_TYPE == DISPLAY_7SEG

enum Page : uint8_t { PAGE_STDDEV, PAGE_DISTANCE, PAGE_SESSION, PAGE_COUNT };
constexpr uint8_t PAGE_QUIET = PAGE_SESSION;  // Страница после включения «не беспокоить»

// Показывает сохранённое время за день в формате "ЧЧ.ММ".
void showBootPrompt() {
  const uint32_t totalMin = g_sitClock.totalMs() / MINUTE_MS;
  g_display.showClock((uint8_t)(totalMin / 60), (uint8_t)(totalMin % 60));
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
// Точка в 1-м разряде: режим «не беспокоить» включён.
void showStatus(uint32_t now) {
  const uint32_t showMs = (g_pages.page == PAGE_SESSION) ? DISPLAY_SESSION_MS : DISPLAY_SWITCH_MS;
  g_pages.nextAfter(showMs, PAGE_COUNT, now);

#if ENABLE_REMINDERS
  g_display.setAlert(g_reminders.quietMsLeft(now) > 0);
#endif

  switch (g_pages.page) {
    case PAGE_STDDEV:
      g_display.showNumber((uint16_t)(g_presence.stddevMm() + 0.5f), 2);
      break;
    case PAGE_DISTANCE: {
      const int16_t distanceMm = g_ultrasonic.distanceMm();
      if (distanceMm < 0) {
        g_display.showDashes(3);
      } else {
        g_display.showNumber((uint16_t)(distanceMm / 10), 3);
      }
      break;
    }
    default:  // PAGE_SESSION
      g_display.showNumber(
        g_presence.isPresent() ? (uint16_t)(g_sitClock.sessionMs() / MINUTE_MS) : 0, 4);
      break;
  }
}

#else
/* ---------- Экран 1602A ---------- */

// Страницы строки 2.
enum Page : uint8_t {
  PAGE_TODAY,
#if ENABLE_REMINDERS
  PAGE_NEXT_REMINDER,
  PAGE_BREAKS,
#endif
#if LCD_SHOW_SENSORS
  PAGE_SENSORS,
#endif
  PAGE_COUNT
};
#if ENABLE_REMINDERS
constexpr uint8_t PAGE_QUIET = PAGE_NEXT_REMINDER;  // Страница после включения «не беспокоить»
#endif

// Буфер одной строки экрана: 16 знаков и конец строки.
typedef char LcdLine[LcdDisplay::COLUMNS + 1];

// Записывает в строку название и время "Ч:ММ" (или "М:СС") справа.
void formatClockLine(LcdLine& line, PGM_P label, uint32_t major, uint8_t minor) {
  snprintf_P(line, sizeof(line), PSTR("%-10S%3lu:%02u"), label, (unsigned long)major, minor);
}

// Записывает в строку название и количество минут справа.
// Округление вверх: "1 m" показывается до конца последней минуты.
void formatMinutesLine(LcdLine& line, PGM_P label, uint32_t ms) {
  const uint32_t minutes = (ms + MINUTE_MS - 1) / MINUTE_MS;
  snprintf_P(line, sizeof(line), PSTR("%-11S%3lu m"), label, (unsigned long)minutes);
}

// Показывает сохранённое время за день и подсказку для кнопки.
void showBootPrompt() {
  LcdLine line;
  const uint32_t totalMin = g_sitClock.totalMs() / MINUTE_MS;
  formatClockLine(line, PSTR("Saved day"), totalMin / 60, (uint8_t)(totalMin % 60));
  g_display.showLine(0, line);
  strcpy_P(line, PSTR("Press = new day"));
  g_display.showLine(1, line);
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
  g_pages.nextAfter(LCD_PAGE_MS, PAGE_COUNT, now);

  const bool present = g_presence.isPresent();
  LcdLine line;

  if (present) {
    const uint32_t sessionMin = g_sitClock.sessionMs() / MINUTE_MS;
    formatClockLine(line, PSTR("Session"), sessionMin / 60, (uint8_t)(sessionMin % 60));
  } else {
    strcpy_P(line, PSTR("Away"));
#if ENABLE_RTC
    if (g_clockValid) formatClockLine(line, PSTR("Away"), g_clockTime.hour, g_clockTime.minute);
#endif
  }
  g_display.showLine(0, line);

  uint8_t shownPage = g_pages.page;
#if ENABLE_REMINDERS
  // Когда человека нет, время до напоминания не имеет смысла.
  if (!present && shownPage == PAGE_NEXT_REMINDER) shownPage = PAGE_TODAY;
#endif

  switch (shownPage) {
#if ENABLE_REMINDERS
    case PAGE_NEXT_REMINDER: {
      const uint32_t quietMs = g_reminders.quietMsLeft(now);
      const uint32_t nextMs = g_reminders.msToNext(g_sitClock.totalMs(), now);
      if (quietMs > 0) {
        formatMinutesLine(line, PSTR("Quiet"), quietMs);
      } else if (nextMs == ReminderManager::NO_REMINDER) {
        strcpy_P(line, PSTR("Next break   ---"));
      } else {
        formatMinutesLine(line, PSTR("Next break"), nextMs);
      }
      break;
    }
    case PAGE_BREAKS: {
      // Сделанные перерывы / все напоминания за день.
      char count[8];
      snprintf_P(count, sizeof(count), PSTR("%u/%u"),
                 g_reminders.breaksTaken(), g_reminders.breaksOffered());
      snprintf_P(line, sizeof(line), PSTR("%-9S%7s"), PSTR("Breaks"), count);
      break;
    }
#endif
#if LCD_SHOW_SENSORS
    case PAGE_SENSORS: {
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
    default: {  // PAGE_TODAY
      const uint32_t totalMin = g_sitClock.totalMs() / MINUTE_MS;
      formatClockLine(line, PSTR("Today"), totalMin / 60, (uint8_t)(totalMin % 60));
      break;
    }
  }
  g_display.showLine(1, line);
}

#endif  // DISPLAY_TYPE

/* ---------- Кнопка ---------- */

// Кнопка:
//   первые BOOT_PROMPT_MS после включения: короткое = начать новый день;
//   идёт напоминание: короткое = отложить, длинное = пропустить;
//   напоминания нет:  короткое = следующая страница дисплея,
//                     длинное  = включить или выключить «не беспокоить».
// Звук: один щелчок = короткое нажатие, три щелчка = длинное нажатие
// или новый день.
void buttonTask(uint32_t now) {
  const Button::Event event = g_button.update(now);
  if (event == Button::Event::NONE) return;
  const bool isLong = (event == Button::Event::LONG_PRESS);

  if (g_bootPrompt) {
    if (isLong) return;
    startNewDay(now, F("button"));
    g_beeper.play(Sound::ACK, now);
    return;
  }

#if ENABLE_REMINDERS
  if (g_reminders.active() != RemindType::NONE) {
    if (isLong) {
      g_reminders.skip(now);
      g_beeper.play(Sound::ACK, now);
    } else {
      g_reminders.postpone(now);
      g_beeper.play(Sound::CLICK, now);
    }
    return;
  }

  if (isLong) {
    g_reminders.toggleQuiet(now);
    g_pages.show(PAGE_QUIET, now);
    g_beeper.play(Sound::ACK, now);
    return;
  }
#else
  if (isLong) return;
#endif

  g_pages.next(PAGE_COUNT, now);
  g_beeper.play(Sound::CLICK, now);
}

void displayTask(uint32_t now) {
  static uint32_t lastRefreshMs = 0;
  if ((now - lastRefreshMs) < DISPLAY_REFRESH_MS) return;
  lastRefreshMs = now;

  if (g_bootPrompt && now >= BOOT_PROMPT_MS) g_bootPrompt = false;

#if DISPLAY_TYPE == DISPLAY_LCD1602
  // Подсветка включена, когда человек на месте.
  g_display.setBacklight(g_presence.isPresent() || g_bootPrompt);

  // Повторная настройка экрана. Она занимает 65 мс, поэтому не делать
  // её во время звукового сигнала: длительность тона изменится.
  static uint32_t lastReinitMs = 0;
  if ((now - lastReinitMs) >= LCD_REINIT_MS && !g_beeper.isPlaying()) {
    lastReinitMs = now;
    g_display.reinit();
  }
#endif

  if (g_bootPrompt) {
    showBootPrompt();
    return;
  }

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

#if ENABLE_RTC
  g_rtc.begin();
  readClock();
  if (g_clockValid) {
    g_dayStamp = dayStampOf(g_clockTime);
    Serial.print(F("# clock: "));
    printClockTime();
  } else {
    Serial.println(F("# clock: time is not set. Send T<YYYY-MM-DD hh:mm:ss>"));
  }
#endif

  // Восстановить данные дня из EEPROM.
  DayData saved;
  bool restore = false;
  if (!g_storage.load(saved)) {
    Serial.println(F("# EEPROM: no valid record"));
  } else if (g_dayStamp != 0 && saved.dayStamp != 0) {
    // Часы знают дату. Данные продолжаются, только если день тот же.
    restore = (saved.dayStamp == g_dayStamp);
    if (!restore) Serial.println(F("# clock: new day"));
  } else {
#if RESTORE_TOTAL_ON_BOOT
    // Дата неизвестна. Пользователь может начать новый день кнопкой.
    restore = true;
    g_bootPrompt = (saved.totalSitMs >= MINUTE_MS);
#endif
  }
  if (restore) {
    g_sitClock.setTotalMs(saved.totalSitMs);
#if ENABLE_REMINDERS
    g_reminders.restoreDaily(saved.totalSitMs, saved.breaksOffered, saved.breaksTaken);
#endif
    Serial.print(F("# restored total_min="));
    Serial.println(saved.totalSitMs / MINUTE_MS);
  }

  Serial.println(F("# E,uptime_s,event[,data]"));
#if ENABLE_TELEMETRY
  Serial.println(F("# T,uptime_s,present,sd_raw_mm,sd_mm,mean_mm,far_limit_mm,"
                   "pir_idle_s,miss_ticks,session_min,total_min"));
#endif
}

void loop() {
  const uint32_t now = millis();

  g_ultrasonic.update();
  g_beeper.update(now);
#if ENABLE_RTC
  serialTask();
  clockTask(now);
#endif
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
