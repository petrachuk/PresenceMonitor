/*
  Rtc.h — часы реального времени DS1302 (модуль "MH-Real-Time Clock
  Modules-2": выводы VCC, GND, CLK, DAT, RST).

  Назначение: устройство знает дату. Новый день начинается в час
  DAY_START_HOUR. Это работает также после выключения питания: батарея
  CR2032 на модуле питает часы.

  DS1302 использует свою шину из трёх линий (не I2C и не SPI):
    CE (RST) — HIGH на время одной передачи;
    CLK      — такты. Микросхема читает бит по фронту (LOW→HIGH)
               и выдаёт следующий бит по спаду (HIGH→LOW);
    DAT      — данные, младший бит идёт первым.

  Точность DS1302 низкая (несколько секунд в сутки). Для границы дня
  этого достаточно. Устанавливайте время командой последовательного
  порта (смотрите README).

  Этот файл не использует особенности микроконтроллера AVR.
*/
#pragma once

#include "Config.h"

struct DateTime {
  uint16_t year;   // 2000…2099
  uint8_t month;   // 1…12
  uint8_t day;     // 1…31
  uint8_t hour;    // 0…23
  uint8_t minute;  // 0…59
  uint8_t second;  // 0…59
};

/* ==================== РАСЧЁТЫ С ДАТОЙ ==================== */

inline bool isLeapYear(uint16_t year) {
  // Для 2000…2099 правило простое: каждый четвёртый год.
  return (year % 4) == 0;
}

inline uint8_t daysInMonth(uint16_t year, uint8_t month) {
  static const uint8_t DAYS[12] PROGMEM = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
  if (month == 2 && isLeapYear(year)) return 29;
  return pgm_read_byte(&DAYS[month - 1]);
}

inline bool isValidDateTime(const DateTime& time) {
  if (time.year < 2000 || time.year > 2099) return false;
  if (time.month < 1 || time.month > 12) return false;
  if (time.day < 1 || time.day > daysInMonth(time.year, time.month)) return false;
  return time.hour < 24 && time.minute < 60 && time.second < 60;
}

// Номер дня: количество дней после 31.12.1999. День начинается в час
// DAY_START_HOUR. До этого часа время относится к предыдущему дню.
// Номер всегда больше 0. Значение 0 значит "дата неизвестна".
inline uint16_t dayStampOf(const DateTime& time) {
  uint16_t days = 0;
  for (uint16_t year = 2000; year < time.year; year++) {
    days += isLeapYear(year) ? 366 : 365;
  }
  for (uint8_t month = 1; month < time.month; month++) {
    days += daysInMonth(time.year, month);
  }
  days += time.day;  // 01.01.2000 = 1
  if (time.hour >= DAY_START_HOUR) days++;
  return days;
}

// Читает дату и время из текста. Функция использует только цифры:
// 14 цифр в порядке ГГГГ ММ ДД чч мм сс. Другие знаки пропускаются.
// Пример: "2026-12-25 14:30:00". Возвращает false, если текст неверный.
inline bool parseDateTime(const char* text, DateTime& time) {
  uint8_t digits[14];
  uint8_t count = 0;
  for (; *text != '\0'; text++) {
    if (*text < '0' || *text > '9') continue;
    if (count >= sizeof(digits)) return false;
    digits[count++] = (uint8_t)(*text - '0');
  }
  if (count != sizeof(digits)) return false;

  time.year = (uint16_t)(digits[0] * 1000 + digits[1] * 100 + digits[2] * 10 + digits[3]);
  time.month = (uint8_t)(digits[4] * 10 + digits[5]);
  time.day = (uint8_t)(digits[6] * 10 + digits[7]);
  time.hour = (uint8_t)(digits[8] * 10 + digits[9]);
  time.minute = (uint8_t)(digits[10] * 10 + digits[11]);
  time.second = (uint8_t)(digits[12] * 10 + digits[13]);
  return isValidDateTime(time);
}

/* ==================== ДРАЙВЕР DS1302 ==================== */

class Ds1302 {
public:
  void begin() {
    digitalWrite(RTC_CE_PIN, LOW);
    digitalWrite(RTC_CLK_PIN, LOW);
    pinMode(RTC_CE_PIN, OUTPUT);
    pinMode(RTC_CLK_PIN, OUTPUT);
    pinMode(RTC_DAT_PIN, INPUT);
  }

  // Читает дату и время. Возвращает false, если часы остановлены
  // (время не установлено или батарея разряжена), если модуль
  // не подключён или если данные неверные.
  bool read(DateTime& time) {
    uint8_t registers[CLOCK_REGISTER_COUNT];
    startTransfer();
    writeByte(COMMAND_CLOCK_BURST | COMMAND_READ, true);
    for (uint8_t i = 0; i < CLOCK_REGISTER_COUNT; i++) registers[i] = readByte();
    endTransfer();

    if (registers[REG_SECONDS] & CLOCK_HALT_BIT) return false;

    uint8_t hourRegister = registers[REG_HOURS];
    uint8_t hour;
    if (hourRegister & HOUR_12_MODE_BIT) {
      // Режим 12 часов: бит 5 = PM, часы 1…12.
      hour = (uint8_t)(fromBcd(hourRegister & 0x1F) % 12);
      if (hourRegister & HOUR_PM_BIT) hour += 12;
    } else {
      hour = fromBcd(hourRegister & 0x3F);
    }

    time.second = fromBcd(registers[REG_SECONDS] & 0x7F);
    time.minute = fromBcd(registers[REG_MINUTES] & 0x7F);
    time.hour = hour;
    time.day = fromBcd(registers[REG_DATE] & 0x3F);
    time.month = fromBcd(registers[REG_MONTH] & 0x1F);
    time.year = (uint16_t)(2000 + fromBcd(registers[REG_YEAR]));
    return isValidDateTime(time);
  }

  // Устанавливает дату и время и запускает часы. Режим 24 часа.
  void write(const DateTime& time) {
    // Сначала снять защиту от записи.
    startTransfer();
    writeByte(COMMAND_WRITE_PROTECT, false);
    writeByte(0x00, false);
    endTransfer();

    startTransfer();
    writeByte(COMMAND_CLOCK_BURST, false);
    writeByte(toBcd(time.second), false);  // Бит CH = 0: часы идут
    writeByte(toBcd(time.minute), false);
    writeByte(toBcd(time.hour), false);    // Бит 7 = 0: режим 24 часа
    writeByte(toBcd(time.day), false);
    writeByte(toBcd(time.month), false);
    writeByte(1, false);                   // День недели: не используется
    writeByte(toBcd((uint8_t)(time.year % 100)), false);
    writeByte(0x00, false);                // Защита от записи выключена
    endTransfer();
  }

private:
  // Байт команды: бит 7 = 1, биты 5…1 = адрес, бит 0 = 1 для чтения.
  static constexpr uint8_t COMMAND_READ = 0x01;
  static constexpr uint8_t COMMAND_CLOCK_BURST = 0xBE;    // Все регистры часов подряд
  static constexpr uint8_t COMMAND_WRITE_PROTECT = 0x8E;
  static constexpr uint8_t CLOCK_REGISTER_COUNT = 8;

  enum : uint8_t { REG_SECONDS, REG_MINUTES, REG_HOURS, REG_DATE, REG_MONTH, REG_WEEKDAY, REG_YEAR };
  static constexpr uint8_t CLOCK_HALT_BIT = 0x80;
  static constexpr uint8_t HOUR_12_MODE_BIT = 0x80;
  static constexpr uint8_t HOUR_PM_BIT = 0x20;

  static uint8_t fromBcd(uint8_t value) {
    return (uint8_t)((value >> 4) * 10 + (value & 0x0F));
  }
  static uint8_t toBcd(uint8_t value) {
    return (uint8_t)(((value / 10) << 4) | (value % 10));
  }

  static void startTransfer() {
    digitalWrite(RTC_CLK_PIN, LOW);
    digitalWrite(RTC_CE_PIN, HIGH);
    delayMicroseconds(4);  // Время установки CE (не меньше 1 мкс при 5 В)
  }

  static void endTransfer() {
    digitalWrite(RTC_CE_PIN, LOW);
    pinMode(RTC_DAT_PIN, INPUT);
    delayMicroseconds(4);  // Пауза между передачами (не меньше 1 мкс при 5 В)
  }

  // Передаёт один байт. releaseLine = true: после последнего бита
  // освободить линию DAT, потому что дальше микросхема выдаёт данные.
  static void writeByte(uint8_t value, bool releaseLine) {
    pinMode(RTC_DAT_PIN, OUTPUT);
    for (uint8_t bit = 0; bit < 8; bit++) {
      digitalWrite(RTC_DAT_PIN, (value & 0x01) ? HIGH : LOW);
      value >>= 1;
      digitalWrite(RTC_CLK_PIN, HIGH);  // Микросхема читает бит
      // Освободить линию до спада: по спаду микросхема начинает выдавать бит.
      if (releaseLine && bit == 7) pinMode(RTC_DAT_PIN, INPUT);
      digitalWrite(RTC_CLK_PIN, LOW);
    }
  }

  // Принимает один байт. Первый бит уже находится на линии.
  static uint8_t readByte() {
    uint8_t value = 0;
    for (uint8_t bit = 0; bit < 8; bit++) {
      if (digitalRead(RTC_DAT_PIN) == HIGH) value |= (uint8_t)(1 << bit);
      digitalWrite(RTC_CLK_PIN, HIGH);
      digitalWrite(RTC_CLK_PIN, LOW);   // Микросхема выдаёт следующий бит
    }
    return value;
  }
};
