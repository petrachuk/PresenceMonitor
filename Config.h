/*
  Config.h — настройки устройства Presence Monitor.

  Измените значения в этом файле, чтобы настроить устройство.
  Не изменяйте другие файлы для настройки.

  Единицы измерения:
    - время:      миллисекунды (суффикс _MS) или микросекунды (суффикс _US);
    - расстояние: миллиметры (суффикс _MM).

  Термины (один термин = одно значение):
    такт      — один шаг опроса датчиков (SENSOR_TICK_MS);
    окно      — последние WINDOW_SIZE измерений расстояния;
    разброс   — стандартное отклонение расстояния в окне;
    пропуск   — такт, в котором датчик расстояния не дал результат;
    сеанс     — время сидения без отсутствия длиннее SESSION_BREAK_MS;
    граница «far» — расстояние, дальше которого человек не сидит.
*/
#pragma once

#include <Arduino.h>

/* ==================== ФУНКЦИИ ПРОШИВКИ ==================== */

// 1 = напоминания включены. 0 = устройство только считает время.
#define ENABLE_REMINDERS 1

// Тип дисплея:
//   DISPLAY_7SEG    — 4-разрядный 7-сегментный дисплей 3461BS (Display.h);
//   DISPLAY_LCD1602 — текстовый экран 1602A, 2 строки по 16 знаков (Lcd.h).
// Оба дисплея используют выводы D2…D13. Подключайте только один.
#define DISPLAY_7SEG 1
#define DISPLAY_LCD1602 2
#define DISPLAY_TYPE DISPLAY_LCD1602

// Только для DISPLAY_LCD1602. 1 = вторая строка показывает также
// расстояние и разброс. Используйте, чтобы настроить пороги.
#define LCD_SHOW_SENSORS 1

// Только для DISPLAY_7SEG.
// 1 = дисплей установлен с поворотом на 180°. Прошивка поворачивает
// цифры, и они читаются обычно. Точка режима находится сверху слева
// от разряда. 0 = обычная установка, точка внизу справа от разряда.
#define DISPLAY_ROTATED 1

// 1 = устройство печатает строку телеметрии каждые TELEMETRY_MS.
// Используйте телеметрию, чтобы настроить пороги.
#define ENABLE_TELEMETRY 1

// 1 = сторожевой таймер включён (перезапуск при зависании, 2 с).
// ВНИМАНИЕ: старый загрузчик Arduino Nano (ATmegaBOOT) после срабатывания
// сторожевого таймера входит в бесконечный перезапуск. Включайте только
// с загрузчиком Optiboot.
#define ENABLE_WATCHDOG 0

// 1 = часы реального времени DS1302 подключены (Rtc.h).
// Новый день начинается в час DAY_START_HOUR, также после выключения
// питания. Только для DISPLAY_LCD1602: дисплей 3461BS занимает выводы часов.
#define ENABLE_RTC 1

// Следующая настройка работает, только если часов нет или время в часах
// не установлено.
// 1 = после включения устройство восстанавливает время сидения из EEPROM.
// 0 = каждое включение начинает новый день.
// Установите 0, если устройство выключено каждую ночь.
#define RESTORE_TOTAL_ON_BOOT 1

#define PM_VERSION "1.1.0"

/* ==================== ВЫВОДЫ ==================== */
// Не изменяйте выводы без изменения схемы.
// Номера выводов Arduino Uno и Arduino Nano одинаковы.
//
// План выводов для DISPLAY_LCD1602 (вариант для печатной платы):
//   D0, D1   — USB (журнал). Не используйте.
//   D2       — датчик движения AM312.
//   D3       — резерв (прерывание INT1, например выход радара).
//   D4…D9    — экран 1602A: RS, E, D4…D7. На плате Nano эти выводы
//              расположены подряд, в том же порядке, что на экране.
//   D10      — подсветка экрана (вывод с ШИМ).
//   D11…D13  — часы DS1302: CE (RST), DAT, CLK. К D13 подключён светодиод
//              платы: он мигает при обмене с часами.
//   A0…A3    — пьезоизлучатель, TRIG, ECHO, кнопка.
//   A4, A5   — резерв (шина I2C).
//   A6, A7   — резерв. Только Nano, только аналоговый вход.
//
// Для DISPLAY_7SEG дисплей 3461BS использует D2…D13 (смотрите Display.h).
// Поэтому датчик движения подключён к A5.

// Выводы экрана 1602A (только для DISPLAY_LCD1602).
constexpr uint8_t LCD_RS_PIN = 4;
constexpr uint8_t LCD_E_PIN = 5;
constexpr uint8_t LCD_D4_PIN = 6;
constexpr uint8_t LCD_D5_PIN = 7;
constexpr uint8_t LCD_D6_PIN = 8;
constexpr uint8_t LCD_D7_PIN = 9;
// Подсветка: HIGH = включена. Подключайте подсветку через транзистор.
constexpr uint8_t LCD_BACKLIGHT_PIN = 10;

// Выводы часов DS1302 (только для ENABLE_RTC).
constexpr uint8_t RTC_CE_PIN = 11;   // Вывод RST модуля
constexpr uint8_t RTC_DAT_PIN = 12;  // Вывод DAT модуля
constexpr uint8_t RTC_CLK_PIN = 13;  // Вывод CLK модуля

constexpr uint8_t BUZZER_PIN = A0;  // Пассивный пьезоизлучатель
constexpr uint8_t TRIG_PIN = A1;    // HC-SR04 TRIG
constexpr uint8_t ECHO_PIN = A2;    // HC-SR04 ECHO (прерывание PCINT10)
constexpr uint8_t BUTTON_PIN = A3;  // Кнопка на GND (внутренняя подтяжка)

// Датчик движения AM312.
#if DISPLAY_TYPE == DISPLAY_LCD1602
constexpr uint8_t PIR_PIN = 2;
#else
constexpr uint8_t PIR_PIN = A5;
#endif
// Уровень на выводе PIR_PIN, когда есть движение.
// HIGH — выход AM312 подключён прямо к выводу.
// LOW  — между датчиком и выводом стоит транзистор NPN (инвертор уровня).
//        Прошивка включает внутреннюю подтяжку вывода.
constexpr uint8_t PIR_ACTIVE_LEVEL = HIGH;

#if DISPLAY_TYPE == DISPLAY_LCD1602
// Проверка: один вывод не назначен двум функциям.
constexpr uint8_t USED_PINS[] = {
  LCD_RS_PIN, LCD_E_PIN, LCD_D4_PIN, LCD_D5_PIN, LCD_D6_PIN, LCD_D7_PIN,
  LCD_BACKLIGHT_PIN, BUZZER_PIN, TRIG_PIN, ECHO_PIN, BUTTON_PIN, PIR_PIN,
#if ENABLE_RTC
  RTC_CE_PIN, RTC_DAT_PIN, RTC_CLK_PIN,
#endif
};
constexpr bool pinsAreUnique(uint8_t first = 0, uint8_t second = 1) {
  return (first >= sizeof(USED_PINS) - 1) ? true
       : (second >= sizeof(USED_PINS)) ? pinsAreUnique(first + 1, first + 2)
       : (USED_PINS[first] != USED_PINS[second]) && pinsAreUnique(first, second + 1);
}
static_assert(pinsAreUnique(), "One pin has two functions. Examine the pin settings");
#endif

#if ENABLE_RTC && DISPLAY_TYPE != DISPLAY_LCD1602
#error "ENABLE_RTC needs DISPLAY_LCD1602: the 3461BS display uses the clock pins."
#endif

/* ==================== ТАКТ ДАТЧИКОВ ==================== */

constexpr uint32_t SENSOR_TICK_MS = 250UL;

// Переводит время в количество тактов.
constexpr uint16_t msToTicks(uint32_t ms) {
  return (uint16_t)(ms / SENSOR_TICK_MS);
}

/* ==================== ДАТЧИК РАССТОЯНИЯ ==================== */

constexpr uint32_t US_CYCLE_INTERVAL_US = 60000UL;  // Пауза между измерениями
constexpr uint32_t US_TIMEOUT_US = 25000UL;         // Макс. ожидание эха (~4,2 м)
constexpr uint8_t US_TRIGGER_PULSE_US = 10;         // Длина импульса TRIG
constexpr int16_t US_MIN_DISTANCE_MM = 20;          // Меньше — результат неверный
constexpr int16_t US_MAX_DISTANCE_MM = 4000;        // Больше — результат неверный

constexpr uint8_t WINDOW_SIZE = 20;  // Размер окна (20 тактов = 5 с)
constexpr uint8_t MEDIAN_SIZE = 5;   // Медианный фильтр разброса
static_assert(MEDIAN_SIZE % 2 == 1, "MEDIAN_SIZE must be odd");

// Устройство считает датчик расстояния потерянным после такого времени
// непрерывных пропусков.
constexpr uint32_t US_LOST_MS = 4000UL;

/* ==================== ОБНАРУЖЕНИЕ ПРИСУТСТВИЯ ==================== */
// ВАЖНО: настройте пороги разброса по телеметрии на реальном устройстве.

// Вход: разброс не меньше этого значения показывает движение человека.
constexpr float ENTRY_STDDEV_MM = 15.0f;
// Выход: разброс не больше этого значения показывает неподвижную сцену.
constexpr float CALM_STDDEV_MM = 3.0f;

// Человек сидит не дальше этого расстояния. Если среднее расстояние
// больше, вход запрещён. До конца автоматической настройки это также
// граница выхода «far».
constexpr int16_t ENTRY_MAX_DISTANCE_MM = 800;

constexpr uint32_t ENTRY_CONFIRM_MS = 1000UL;      // Подтверждение входа
constexpr uint32_t EXIT_CALM_CONFIRM_MS = 30000UL; // Подтверждение выхода «calm»
// Подтверждение выхода «calm», когда сцена ближе границы «far»,
// а пустое место дальше этой границы (вероятно, неподвижный человек).
constexpr uint32_t EXIT_CALM_SEATED_CONFIRM_MS = 300000UL;
constexpr uint32_t EXIT_FAR_CONFIRM_MS = 15000UL;  // Подтверждение выхода «far»
constexpr uint32_t MIN_PRESENCE_LOCK_MS = 5000UL;  // Запрет выхода после входа

// Датчик движения (PIR).
constexpr uint32_t PIR_WARMUP_MS = 15000UL;       // Прогрев AM312 после включения
constexpr uint32_t PIR_ENTRY_WINDOW_MS = 10000UL; // Движение не старше — вход разрешён
constexpr uint32_t PIR_EXIT_IDLE_MS = 30000UL;    // Нет движения дольше — выход разрешён
// Это условие не даёт устройству войти в присутствие сразу после выхода.
static_assert(PIR_ENTRY_WINDOW_MS < PIR_EXIT_IDLE_MS,
              "PIR_ENTRY_WINDOW_MS must be less than PIR_EXIT_IDLE_MS");

/* ---------- Автоматическая настройка границы выхода «far» ---------- */
// Устройство само измеряет два расстояния (класс RangeCalibrator):
//   - дальнее расстояние сидения: самое большое расстояние, на котором
//     человек сидит. Измерение идёт, когда датчик движения сработал
//     и расстояние не изменилось за RANGE_LEARN_CONFIRM_MS;
//   - ближнее расстояние пустого места: самое малое расстояние, когда
//     человека нет дольше RANGE_EMPTY_DELAY_MS.
// Граница «far» = дальнее расстояние сидения + RANGE_MARGIN_MM, но не
// меньше ENTRY_MAX_DISTANCE_MM. Если расстояние пустого места известно,
// граница не больше середины между двумя расстояниями.
constexpr int16_t RANGE_MARGIN_MM = 120;
constexpr uint32_t RANGE_LEARN_CONFIRM_MS = 20000UL;
// Измерение принято, если за RANGE_LEARN_CONFIRM_MS расстояние
// изменилось не больше чем на это значение.
constexpr int16_t RANGE_LEARN_TOLERANCE_MM = 150;
// Доля нового значения. Дальнее расстояние сидения увеличивается быстро
// и уменьшается медленно: новая дальняя поза принимается сразу.
constexpr float RANGE_SEATED_UP_ALPHA = 0.5f;
constexpr float RANGE_SEATED_DOWN_ALPHA = 0.002f;
constexpr uint32_t RANGE_EMPTY_DELAY_MS = 60000UL;
// Ближнее расстояние пустого места только уменьшается (доля за один такт).
constexpr float RANGE_EMPTY_DOWN_ALPHA = 0.002f;
// Это условие не даёт принять измерение во время ухода: выход невозможен
// раньше, чем через PIR_EXIT_IDLE_MS после движения.
static_assert(RANGE_LEARN_CONFIRM_MS < PIR_EXIT_IDLE_MS,
              "RANGE_LEARN_CONFIRM_MS must be less than PIR_EXIT_IDLE_MS");

/* ==================== УЧЁТ ВРЕМЕНИ ==================== */

// Отсутствие короче этого времени не заканчивает сеанс.
constexpr uint32_t SESSION_BREAK_MS = 2UL * 60UL * 1000UL;

// Устройство не имеет часов реального времени. Новый день начинается,
// когда отсутствие непрерывно длится это время.
constexpr uint32_t DAY_RESET_ABSENCE_MS = 6UL * 60UL * 60UL * 1000UL;

// С часами (ENABLE_RTC): новый день начинается в этот час (0…23).
// Выберите час, когда вы не работаете.
constexpr uint8_t DAY_START_HOUR = 4;
// Период чтения часов.
constexpr uint32_t RTC_POLL_MS = 10000UL;

constexpr uint32_t EEPROM_SAVE_INTERVAL_MS = 600000UL;  // 10 минут

/* ==================== НАПОМИНАНИЯ ==================== */

constexpr uint32_t MINUTE_MS = 60000UL;

// Периодические напоминания: интервал и длительность перерыва.
constexpr uint32_t LOOK_INTERVAL_MS = 20UL * MINUTE_MS;
constexpr uint32_t LOOK_DURATION_MS = 20000UL;
constexpr uint32_t MICRO_INTERVAL_MS = 45UL * MINUTE_MS;
constexpr uint32_t MICRO_DURATION_MS = 2UL * MINUTE_MS;
constexpr uint32_t ACTIVE_INTERVAL_MS = 90UL * MINUTE_MS;
constexpr uint32_t ACTIVE_DURATION_MS = 5UL * MINUTE_MS;

// Напоминания по времени сидения за день.
constexpr uint32_t LONG1_TOTAL_MS = 180UL * MINUTE_MS;  // 3 часа
constexpr uint32_t LONG2_TOTAL_MS = 360UL * MINUTE_MS;  // 6 часов
constexpr uint32_t LIMIT_TOTAL_MS = 480UL * MINUTE_MS;  // 8 часов
constexpr uint32_t LONG_DURATION_MS = 15UL * MINUTE_MS;
constexpr uint32_t LIMIT_DURATION_MS = 1UL * MINUTE_MS;

// Кнопка «отложить»: то же напоминание начнётся снова через это время.
constexpr uint32_t POSTPONE_MS = 5UL * MINUTE_MS;
// Режим «не беспокоить»: напоминаний нет в течение этого времени.
constexpr uint32_t QUIET_MS = 30UL * MINUTE_MS;

// Правило объединения: устройство не начинает напоминание, если старшее
// напоминание начнётся в течение этого времени.
constexpr uint32_t REMIND_MERGE_WINDOW_MS = 10UL * MINUTE_MS;
static_assert(REMIND_MERGE_WINDOW_MS < LOOK_INTERVAL_MS,
              "REMIND_MERGE_WINDOW_MS must be less than LOOK_INTERVAL_MS");

// Этапы напоминания перед отсчётом.
constexpr uint32_t TYPE_DISPLAY_MS = 2000UL;  // Дисплей показывает номер
constexpr uint32_t PREPARE_MS = 5000UL;       // Отсчёт подготовки 5…1

/* ==================== ЗВУК ==================== */

constexpr uint16_t BEEP_FREQ_HZ = 2000;
constexpr uint16_t BEEP_SHORT_MS = 200;
constexpr uint16_t BEEP_LONG_MS = 500;
constexpr uint16_t BEEP_PAUSE_MS = 150;
constexpr uint16_t BEEP_CLICK_MS = 30;  // Подтверждение нажатия кнопки

/* ==================== КНОПКА ==================== */

constexpr uint32_t BUTTON_DEBOUNCE_MS = 50UL;
constexpr uint32_t LONG_PRESS_MS = 1500UL;

/* ==================== ДИСПЛЕЙ И ДИАГНОСТИКА ==================== */

constexpr uint32_t DISPLAY_REFRESH_MS = 100UL;        // Обновление значения
constexpr uint32_t DISPLAY_SWITCH_MS = 3000UL;        // Показ разброса и расстояния
constexpr uint32_t DISPLAY_SESSION_MS = 5000UL;       // Показ времени сеанса
constexpr uint32_t LCD_PAGE_MS = 4000UL;              // 1602A: смена второй строки
// 1602A: период повторной настройки экрана. Экран восстанавливается
// после помехи или потери контакта без перезапуска устройства.
// Настройка занимает примерно 65 мс.
constexpr uint32_t LCD_REINIT_MS = 60000UL;
// После включения дисплей показывает сохранённое время за день.
// Нажатие кнопки в течение этого времени начинает новый день.
constexpr uint32_t BOOT_PROMPT_MS = 10000UL;
constexpr uint32_t TELEMETRY_MS = 5000UL;             // Период телеметрии
constexpr uint32_t SERIAL_BAUD = 115200UL;

/* ==================== ОБЩИЕ ФУНКЦИИ ==================== */

// Печатает начало строки события: "E,<секунды>,<имя>".
// Вызывающий код печатает остальные поля и конец строки.
inline void logEventStart(uint32_t now, const __FlashStringHelper* name) {
  Serial.print(F("E,"));
  Serial.print(now / 1000UL);
  Serial.print(',');
  Serial.print(name);
}
