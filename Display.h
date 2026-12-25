/*
  Display.h — драйвер 4-разрядного 7-сегментного дисплея 3461BS
  (общий анод).

  Подключение (не изменяйте):
    сегменты A, B, C, D, E, F — D2…D7  (PORTD, биты 2…7), активный уровень LOW;
    сегменты G, DP            — D8, D9 (PORTB, биты 0…1), активный уровень LOW;
    разряды 1…4               — D10…D13 (PORTB, биты 2…5), активный уровень HIGH.

  Прерывание таймера 0 (TIMER0_COMPA, примерно 976 Гц) включает разряды
  по очереди. Частота обновления каждого разряда — примерно 244 Гц.
  Яркость не зависит от длительности главного цикла.
  Таймер 0 также считает millis(). Драйвер не изменяет его режим.

  Подключайте этот файл только в PresenceMonitor.ino.
*/
#pragma once

#include <avr/pgmspace.h>
#include "Config.h"

#if !defined(__AVR_ATmega328P__) && !defined(__AVR_ATmega168__)
#error "Display.h writes to ATmega328P ports directly. Use Arduino Uno or Nano."
#endif

namespace display_isr {
constexpr uint8_t DIGIT_COUNT = 4;
constexpr uint8_t SEGMENTS_PORTD_MASK = 0b11111100;  // A…F
constexpr uint8_t SEGMENTS_PORTB_MASK = 0b00000011;  // G, DP
constexpr uint8_t DIGITS_PORTB_MASK = 0b00111100;    // Разряды 1…4
constexpr uint8_t FIRST_DIGIT_BIT = 2;

// Кадр: один байт на разряд. Бит 0 = сегмент A … бит 7 = DP.
// Бит 1 включает сегмент.
volatile uint8_t frame[DIGIT_COUNT] = { 0, 0, 0, 0 };
}  // namespace display_isr

ISR(TIMER0_COMPA_vect) {
  using namespace display_isr;
  static uint8_t digit = 0;

  // Сначала выключить все разряды. Это не даёт сегментам светиться
  // в соседнем разряде.
  PORTB &= (uint8_t)~DIGITS_PORTB_MASK;

  const uint8_t pattern = frame[digit];
  PORTD = (uint8_t)((PORTD | SEGMENTS_PORTD_MASK) & ~(pattern << 2));
  PORTB = (uint8_t)((PORTB | SEGMENTS_PORTB_MASK) & ~(pattern >> 6));
  PORTB |= (uint8_t)_BV(FIRST_DIGIT_BIT + digit);

  digit = (uint8_t)((digit + 1) % DIGIT_COUNT);
}

class Display {
public:
  void begin() {
    PORTD |= display_isr::SEGMENTS_PORTD_MASK;  // Сегменты выключены
    PORTB |= display_isr::SEGMENTS_PORTB_MASK;
    PORTB &= (uint8_t)~display_isr::DIGITS_PORTB_MASK;  // Разряды выключены
    DDRD |= display_isr::SEGMENTS_PORTD_MASK;
    DDRB |= display_isr::SEGMENTS_PORTB_MASK | display_isr::DIGITS_PORTB_MASK;

    OCR0A = 0x80;            // Любое значение: одно прерывание на период таймера
    TIMSK0 |= _BV(OCIE0A);
  }

  // Включает точку разряда 1. Эта точка не показывает режим дисплея.
  // Используйте её как признак особого состояния.
  void setAlert(bool on) {
    alert_ = on;
  }

  // Показывает число 0…9999 без ведущих нулей.
  // markDigit: 1…4 = включить точку в этом разряде, 0 = без точки.
  // Разряды считаются слева направо, как их видит человек.
  void showNumber(uint16_t value, uint8_t markDigit = 0) {
    if (value > 9999) value = 9999;

    uint8_t glyphs[display_isr::DIGIT_COUNT];
    bool leading = true;
    uint16_t divisor = 1000;
    for (uint8_t i = 0; i < display_isr::DIGIT_COUNT; i++) {
      const uint8_t digit = (uint8_t)(value / divisor);
      value %= divisor;
      divisor /= 10;

      const bool isLast = (i == display_isr::DIGIT_COUNT - 1);
      if (digit != 0 || isLast) leading = false;
      glyphs[i] = leading ? GLYPH_BLANK : digitGlyph(digit);
    }
    write(glyphs, markDigit);
  }

  // Показывает время в формате "ММ.СС". Точка стоит между минутами
  // и секундами. На повёрнутом дисплее это точка разряда 3 (она слева).
  void showClock(uint8_t minutes, uint8_t seconds) {
    if (minutes > 99) minutes = 99;
    const uint8_t glyphs[display_isr::DIGIT_COUNT] = {
      (minutes >= 10) ? digitGlyph(minutes / 10) : GLYPH_BLANK,
      digitGlyph(minutes % 10),
      digitGlyph(seconds / 10),
      digitGlyph(seconds % 10)
    };
    write(glyphs, DISPLAY_ROTATED ? 3 : 2);
  }

  // Показывает "----". Используйте, когда значение неизвестно.
  void showDashes(uint8_t markDigit = 0) {
    const uint8_t glyphs[display_isr::DIGIT_COUNT] = {
      GLYPH_DASH, GLYPH_DASH, GLYPH_DASH, GLYPH_DASH
    };
    write(glyphs, markDigit);
  }

private:
  static constexpr uint8_t GLYPH_BLANK = 0b00000000;
  static constexpr uint8_t GLYPH_DASH = 0b01000000;
  static constexpr uint8_t GLYPH_POINT = 0b10000000;

  static uint8_t digitGlyph(uint8_t digit) {
    static const uint8_t DIGIT_GLYPHS[10] PROGMEM = {
      0b00111111, 0b00000110, 0b01011011, 0b01001111, 0b01100110,
      0b01101101, 0b01111101, 0b00000111, 0b01111111, 0b01101111
    };
    return pgm_read_byte(&DIGIT_GLYPHS[digit % 10]);
  }

  // Поворот знака на 180°: сегменты A-D, B-E, C-F меняются местами.
  // Сегменты G и DP остаются на месте.
  static uint8_t rotateGlyph(uint8_t glyph) {
    return (uint8_t)((glyph & 0b11000000) | ((glyph & 0b00000111) << 3) | ((glyph >> 3) & 0b00000111));
  }

  // Запись одного байта атомарна. Прерывание может показать один кадр
  // из старых и новых разрядов. Человек этого не видит.
  void write(const uint8_t* glyphs, uint8_t markDigit) const {
    for (uint8_t i = 0; i < display_isr::DIGIT_COUNT; i++) {
      uint8_t glyph = glyphs[i];
      if (markDigit == i + 1) glyph |= GLYPH_POINT;
      if (alert_ && i == 0) glyph |= GLYPH_POINT;
#if DISPLAY_ROTATED
      // Повёрнутый дисплей: порядок разрядов обратный.
      display_isr::frame[display_isr::DIGIT_COUNT - 1 - i] = rotateGlyph(glyph);
#else
      display_isr::frame[i] = glyph;
#endif
    }
  }

  bool alert_ = false;
};
