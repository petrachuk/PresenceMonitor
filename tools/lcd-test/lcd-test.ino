/*
  lcd-test — проверка подключения экрана 1602A.

  Скетч использует только экран и стандартную библиотеку LiquidCrystal.
  Выводы те же, что в прошивке Presence Monitor (Config.h):
    RS — D4, E — D5, данные D4…D7 экрана — D6, D7, D8, D9.

  Каждые 2 секунды скетч настраивает экран заново и пишет текст.
  Поэтому после исправления провода перезапуск не нужен.

  Правильный результат:
    строка 1: "LCD test    NNN"  (NNN — счётчик, он увеличивается)
    строка 2: "0123456789ABCDEF"
*/
#include <LiquidCrystal.h>

LiquidCrystal lcd(4, 5, 6, 7, 8, 9);

void setup() {
  Serial.begin(115200);
  Serial.println(F("# lcd-test"));
}

void loop() {
  static unsigned int counter = 0;
  char line[17];

  lcd.begin(16, 2);
  snprintf(line, sizeof(line), "LCD test    %4u", counter);
  lcd.setCursor(0, 0);
  lcd.print(line);
  lcd.setCursor(0, 1);
  lcd.print(F("0123456789ABCDEF"));

  Serial.println(counter);
  counter++;
  delay(2000);
}
