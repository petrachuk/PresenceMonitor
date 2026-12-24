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
    сеанс     — один непрерывный период присутствия;
    опорное расстояние — среднее расстояние до человека в сеансе.
*/
#pragma once

#include <Arduino.h>

/* ==================== ФУНКЦИИ ПРОШИВКИ ==================== */

// 1 = напоминания включены. 0 = устройство только считает время.
#define ENABLE_REMINDERS 1

// 1 = устройство печатает строку телеметрии каждые TELEMETRY_MS.
// Используйте телеметрию, чтобы настроить пороги.
#define ENABLE_TELEMETRY 1

// 1 = сторожевой таймер включён (перезапуск при зависании, 2 с).
// ВНИМАНИЕ: старый загрузчик Arduino Nano (ATmegaBOOT) после срабатывания
// сторожевого таймера входит в бесконечный перезапуск. Включайте только
// с загрузчиком Optiboot.
#define ENABLE_WATCHDOG 0

// 1 = после включения устройство восстанавливает время сидения из EEPROM.
// 0 = каждое включение начинает новый день.
// Установите 0, если устройство выключено каждую ночь.
#define RESTORE_TOTAL_ON_BOOT 1

#define PM_VERSION "1.1.0"

/* ==================== ВЫВОДЫ ==================== */
// Не изменяйте выводы без изменения схемы.
// Выводы дисплея (D2–D13) заданы в файле Display.h.

constexpr uint8_t BUZZER_PIN = A0;  // Пассивный пьезоизлучатель
constexpr uint8_t TRIG_PIN = A1;    // HC-SR04 TRIG
constexpr uint8_t ECHO_PIN = A2;    // HC-SR04 ECHO (прерывание PCINT10)
constexpr uint8_t BUTTON_PIN = A3;  // Кнопка на GND (внутренняя подтяжка)
constexpr uint8_t PIR_PIN = A5;     // AM312, HIGH = движение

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
// больше, вход запрещён и работает выход «far».
constexpr int16_t ENTRY_MAX_DISTANCE_MM = 800;
// Выход «far» работает также, если среднее расстояние больше опорного
// на это значение.
constexpr int16_t EXIT_FAR_DELTA_MM = 300;

constexpr uint32_t ENTRY_CONFIRM_MS = 1000UL;      // Подтверждение входа
constexpr uint32_t EXIT_CALM_CONFIRM_MS = 30000UL; // Подтверждение выхода «calm»
constexpr uint32_t EXIT_FAR_CONFIRM_MS = 15000UL;  // Подтверждение выхода «far»
constexpr uint32_t MIN_PRESENCE_LOCK_MS = 5000UL;  // Запрет выхода после входа

// Датчик движения (PIR).
constexpr uint32_t PIR_WARMUP_MS = 15000UL;       // Прогрев AM312 после включения
constexpr uint32_t PIR_ENTRY_WINDOW_MS = 10000UL; // Движение не старше — вход разрешён
constexpr uint32_t PIR_EXIT_IDLE_MS = 30000UL;    // Нет движения дольше — выход разрешён
// Это условие не даёт устройству войти в присутствие сразу после выхода.
static_assert(PIR_ENTRY_WINDOW_MS < PIR_EXIT_IDLE_MS,
              "PIR_ENTRY_WINDOW_MS must be less than PIR_EXIT_IDLE_MS");

// Опорное расстояние медленно следует за средним расстоянием.
constexpr float SEATED_MEAN_ALPHA = 0.05f;               // Доля нового значения
constexpr uint32_t SEATED_MEAN_ADAPT_INTERVAL_MS = 30000UL;

/* ==================== УЧЁТ ВРЕМЕНИ ==================== */

// Устройство не имеет часов реального времени. Новый день начинается,
// когда отсутствие непрерывно длится это время.
constexpr uint32_t DAY_RESET_ABSENCE_MS = 6UL * 60UL * 60UL * 1000UL;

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

constexpr uint32_t SNOOZE_MS = 5UL * MINUTE_MS;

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
