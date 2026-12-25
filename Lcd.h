/*
  Lcd.h — драйвер текстового экрана 1602A (HD44780, 2 строки по 16 знаков).

  Подключение: 4-битная шина, выводы заданы в Config.h (LCD_*_PIN).
  Вывод RW экрана соединён с GND: прошивка только пишет.

  Драйвер хранит копию текста экрана и пишет только изменённые знаки.
  Поэтому обновление экрана не задерживает главный цикл: один знак
  занимает примерно 0,1 мс.

  Экран показывает только латинские буквы.

  Подключайте этот файл только в PresenceMonitor.ino.
*/
#pragma once

#include <LiquidCrystal.h>
#include "Config.h"

class LcdDisplay {
public:
  static constexpr uint8_t COLUMNS = 16;
  static constexpr uint8_t ROWS = 2;

  void begin() {
    pinMode(LCD_BACKLIGHT_PIN, OUTPUT);
    setBacklight(true);
    lcd_.begin(COLUMNS, ROWS);
    memset(shown_, ' ', sizeof(shown_));
  }

  void setBacklight(bool on) {
    digitalWrite(LCD_BACKLIGHT_PIN, on ? HIGH : LOW);
  }

  // Настраивает экран заново и пишет на него весь текущий текст.
  //
  // Причина: после короткой потери питания экран HD44780 выполняет
  // внутренний сброс. После сброса экран работает в 8-битном режиме
  // с одной строкой и показывает неверные знаки.
  //
  // ВНИМАНИЕ: функция останавливает главный цикл примерно на 65 мс.
  void reinit() {
    lcd_.begin(COLUMNS, ROWS);
    for (uint8_t row = 0; row < ROWS; row++) {
      lcd_.setCursor(0, row);
      for (uint8_t column = 0; column < COLUMNS; column++) lcd_.write(shown_[row][column]);
    }
  }

  // Показывает текст в строке row (0 или 1). Если текст короче строки,
  // остаток строки заполняется пробелами.
  void showLine(uint8_t row, const char* text) {
    if (row >= ROWS) return;

    bool textEnded = false;
    bool cursorIsHere = false;
    for (uint8_t column = 0; column < COLUMNS; column++) {
      if (!textEnded && text[column] == '\0') textEnded = true;
      const char symbol = textEnded ? ' ' : text[column];

      if (shown_[row][column] == symbol) {
        cursorIsHere = false;
        continue;
      }
      // После записи знака курсор экрана сам переходит на следующее место.
      if (!cursorIsHere) lcd_.setCursor(column, row);
      lcd_.write(symbol);
      shown_[row][column] = symbol;
      cursorIsHere = true;
    }
  }

private:
  LiquidCrystal lcd_{ LCD_RS_PIN, LCD_E_PIN, LCD_D4_PIN, LCD_D5_PIN, LCD_D6_PIN, LCD_D7_PIN };
  char shown_[ROWS][COLUMNS];
};
