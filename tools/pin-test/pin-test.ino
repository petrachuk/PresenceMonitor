/*
  pin-test — поиск ошибок подключения вокруг экрана 1602A.

  Причина для проверки: скетч lcd-test работает, а основная прошивка
  показывает неверные знаки. Основная прошивка управляет выводами,
  которые в lcd-test не работают (D10, D11, D13, A0, A1).

  Проверка 1 (замыкания). Линии экрана (D4…D9) — входы с подтяжкой.
  Скетч по очереди устанавливает LOW на другом выводе. Если линия
  экрана стала LOW, эти два вывода соединены.

  Проверка 2 (нагрузка). Скетч устанавливает LOW на одном выводе
  на 1,5 секунды и измеряет напряжение питания. Если напряжение
  уменьшилось, через этот вывод идёт большой ток: вывод соединён
  с питанием через малое сопротивление. Смотрите также на подсветку
  экрана: строка порта показывает, какой вывод сейчас LOW.

  Проверка 3 (шины питания макетной платы). Эта проверка необязательна.
  Соедините проводом красную шину (+) с выводом A4 и синюю шину (−)
  с выводом A5. Подключайте провода к шинам рядом с экраном. Скетч
  измеряет напряжение шин, когда все линии экрана HIGH и когда все
  линии LOW. Правильный результат: шина + равна напряжению питания,
  шина − равна 0 мВ, значения одинаковы в двух состояниях.
  ВНИМАНИЕ: шины многих макетных плат разделены посередине. Если шина −
  не соединена с GND, экран получает ток через сигнальные линии.
  Тогда экран показывает неверные знаки или гаснет на некоторых знаках
  (например "o", "O", "/"), и датчики не работают.
  Без проводов на A4 и A5 результат проверки 3 не имеет смысла.

  Скетч не проверяет D2 (выход AM312) и A2 (выход ECHO): эти выводы
  управляются датчиками.

  Результат: последовательный порт, 115200 бод. Проверка повторяется.
*/

const uint8_t LCD_PINS[] = { 4, 5, 6, 7, 8, 9 };
const char* const LCD_NAMES[] = { "RS(D4)", "E(D5)", "DB4(D6)", "DB5(D7)", "DB6(D8)", "DB7(D9)" };

const uint8_t OTHER_PINS[] = { 3, 10, 11, 12, 13, A0, A1, A3 };
const char* const OTHER_NAMES[] = { "D3", "D10", "D11", "D12", "D13", "A0", "A1", "A3" };

const uint8_t LCD_COUNT = sizeof(LCD_PINS);
const uint8_t OTHER_COUNT = sizeof(OTHER_PINS);

void releaseAll() {
  for (uint8_t i = 0; i < LCD_COUNT; i++) pinMode(LCD_PINS[i], INPUT_PULLUP);
  for (uint8_t i = 0; i < OTHER_COUNT; i++) pinMode(OTHER_PINS[i], INPUT_PULLUP);
}

// Напряжение питания в милливольтах. Метод: АЦП измеряет внутренний
// источник 1,1 В относительно напряжения питания.
long readSupplyMv() {
  ADMUX = _BV(REFS0) | _BV(MUX3) | _BV(MUX2) | _BV(MUX1);
  delay(5);
  long sum = 0;
  for (uint8_t i = 0; i < 16; i++) {
    ADCSRA |= _BV(ADSC);
    while (ADCSRA & _BV(ADSC)) {}
    sum += ADC;
  }
  return (1125300L * 16L) / sum;
}

// Напряжение на аналоговом выводе в милливольтах.
long readPinMv(uint8_t pin, long supplyMv) {
  analogRead(pin);  // Первое измерение после смены входа неточное
  long sum = 0;
  for (uint8_t i = 0; i < 16; i++) sum += analogRead(pin);
  return sum * supplyMv / (16L * 1023L);
}

// Проверка 3: напряжение шин при одном уровне на всех линиях экрана.
void checkRails(uint8_t level) {
  for (uint8_t i = 0; i < LCD_COUNT; i++) {
    pinMode(LCD_PINS[i], OUTPUT);
    digitalWrite(LCD_PINS[i], level);
  }
  delay(1000);
  const long supplyMv = readSupplyMv();
  const long plusMv = readPinMv(A4, supplyMv);
  const long minusMv = readPinMv(A5, supplyMv);
  Serial.print(level == HIGH ? F("LCD lines HIGH: ") : F("LCD lines LOW:  "));
  Serial.print(F("supply ")); Serial.print(supplyMv);
  Serial.print(F(" mV, rail+ (A4) ")); Serial.print(plusMv);
  Serial.print(F(" mV, rail- (A5) ")); Serial.print(minusMv);
  Serial.println(F(" mV"));
}

void setup() {
  Serial.begin(115200);
  releaseAll();
}

void loop() {
  uint8_t found = 0;
  Serial.println(F("# pin-test start"));

  // Проверка 1: замыкания.
  releaseAll();
  delay(5);
  for (uint8_t i = 0; i < LCD_COUNT; i++) {
    if (digitalRead(LCD_PINS[i]) == LOW) {
      Serial.print(F("LOW without cause: "));
      Serial.println(LCD_NAMES[i]);
      found++;
    }
  }
  for (uint8_t other = 0; other < OTHER_COUNT; other++) {
    releaseAll();
    pinMode(OTHER_PINS[other], OUTPUT);
    digitalWrite(OTHER_PINS[other], LOW);
    delay(5);
    for (uint8_t i = 0; i < LCD_COUNT; i++) {
      if (digitalRead(LCD_PINS[i]) == LOW) {
        Serial.print(F("CONNECTED: "));
        Serial.print(OTHER_NAMES[other]);
        Serial.print(F(" and "));
        Serial.println(LCD_NAMES[i]);
        found++;
      }
    }
  }
  for (uint8_t driven = 0; driven < LCD_COUNT; driven++) {
    releaseAll();
    pinMode(LCD_PINS[driven], OUTPUT);
    digitalWrite(LCD_PINS[driven], LOW);
    delay(5);
    for (uint8_t i = 0; i < LCD_COUNT; i++) {
      if (i != driven && digitalRead(LCD_PINS[i]) == LOW) {
        Serial.print(F("CONNECTED: "));
        Serial.print(LCD_NAMES[driven]);
        Serial.print(F(" and "));
        Serial.println(LCD_NAMES[i]);
        found++;
      }
    }
  }
  releaseAll();
  Serial.print(F("# shorts found: "));
  Serial.println(found);

  // Проверка 2: нагрузка на питание.
  delay(500);
  const long idleMv = readSupplyMv();
  Serial.print(F("supply, all pins free: "));
  Serial.print(idleMv);
  Serial.println(F(" mV"));
  for (uint8_t other = 0; other < OTHER_COUNT; other++) {
    releaseAll();
    pinMode(OTHER_PINS[other], OUTPUT);
    digitalWrite(OTHER_PINS[other], LOW);
    Serial.print(OTHER_NAMES[other]);
    Serial.print(F(" LOW: "));
    delay(700);
    const long mv = readSupplyMv();
    delay(700);
    Serial.print(mv);
    Serial.print(F(" mV, change "));
    Serial.println(mv - idleMv);
  }
  releaseAll();

  // Проверка 3: шины питания макетной платы (провода на A4 и A5).
  pinMode(A4, INPUT);
  pinMode(A5, INPUT);
  checkRails(HIGH);
  checkRails(LOW);
  releaseAll();
  Serial.println(F("# pin-test end"));
  delay(3000);
}
