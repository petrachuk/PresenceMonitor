/*
  Beeper.h — звуковые сигналы без остановки главного цикла.

  Сигнал — это последовательность шагов. Шаги с чётным номером (0, 2, 4)
  звучат. Шаги с нечётным номером (1, 3) — паузы.
  Функция tone() использует таймер 2.
*/
#pragma once

#include <avr/pgmspace.h>
#include "Config.h"

// Значения 1…6 равны номерам напоминаний (RemindType).
enum class Sound : uint8_t {
  NONE = 0,
  LOOK20 = 1,  // 1 короткий
  MICRO = 2,   // 2 коротких
  ACTIVE = 3,  // 3 коротких
  LONG1 = 4,   // длинный + короткий
  LONG2 = 5,   // длинный + 2 коротких
  LIMIT = 6,   // 3 длинных
  DONE = 7,    // Конец напоминания: 2 коротких
  CLICK = 8,   // Короткое нажатие кнопки принято: 1 щелчок
  ACK = 9,     // Длинное нажатие кнопки принято: 3 щелчка
  COUNT = 10
};

namespace beeper_detail {
constexpr uint8_t MAX_STEPS = 5;

struct Pattern {
  uint8_t stepCount;
  uint16_t stepsMs[MAX_STEPS];  // Длительность каждого шага
};

// Одна строка на каждое значение Sound. Порядок строк равен порядку Sound.
const Pattern PATTERNS[] PROGMEM = {
  { 0, {} },                                                                             // NONE
  { 1, { BEEP_SHORT_MS } },                                                              // LOOK20
  { 3, { BEEP_SHORT_MS, BEEP_PAUSE_MS, BEEP_SHORT_MS } },                                // MICRO
  { 5, { BEEP_SHORT_MS, BEEP_PAUSE_MS, BEEP_SHORT_MS, BEEP_PAUSE_MS, BEEP_SHORT_MS } },  // ACTIVE
  { 3, { BEEP_LONG_MS, BEEP_PAUSE_MS, BEEP_SHORT_MS } },                                 // LONG1
  { 5, { BEEP_LONG_MS, BEEP_PAUSE_MS, BEEP_SHORT_MS, BEEP_PAUSE_MS, BEEP_SHORT_MS } },   // LONG2
  { 5, { BEEP_LONG_MS, BEEP_PAUSE_MS, BEEP_LONG_MS, BEEP_PAUSE_MS, BEEP_LONG_MS } },     // LIMIT
  { 3, { BEEP_SHORT_MS, BEEP_PAUSE_MS, BEEP_SHORT_MS } },                                // DONE
  { 1, { BEEP_CLICK_MS } },                                                              // CLICK
  { 5, { BEEP_CLICK_MS, 2 * BEEP_CLICK_MS, BEEP_CLICK_MS, 2 * BEEP_CLICK_MS, BEEP_CLICK_MS } }  // ACK
};

static_assert(sizeof(PATTERNS) / sizeof(PATTERNS[0]) == (uint8_t)Sound::COUNT,
              "PATTERNS must have one entry for each Sound");
}  // namespace beeper_detail

class Beeper {
public:
  void begin() {
    pinMode(BUZZER_PIN, OUTPUT);
    digitalWrite(BUZZER_PIN, LOW);
  }

  // Начинает сигнал. Текущий сигнал прекращается.
  void play(Sound sound, uint32_t now) {
    const uint8_t index = (uint8_t)sound;
    if (sound == Sound::NONE || index >= (uint8_t)Sound::COUNT) return;

    pattern_ = index;
    stepCount_ = pgm_read_byte(&beeper_detail::PATTERNS[index].stepCount);
    step_ = 0;
    active_ = true;
    startStep(now);
  }

  // true = сигнал сейчас звучит.
  bool isPlaying() const {
    return active_;
  }

  void stop() {
    noTone(BUZZER_PIN);
    active_ = false;
  }

  // Вызывайте в каждом проходе главного цикла.
  void update(uint32_t now) {
    if (!active_) return;
    if ((now - stepStartMs_) < stepDurationMs_) return;

    step_++;
    if (step_ >= stepCount_) {
      stop();
      return;
    }
    startStep(now);
  }

private:
  void startStep(uint32_t now) {
    stepStartMs_ = now;
    stepDurationMs_ = pgm_read_word(&beeper_detail::PATTERNS[pattern_].stepsMs[step_]);
    if (step_ % 2 == 0) {
      tone(BUZZER_PIN, BEEP_FREQ_HZ);
    } else {
      noTone(BUZZER_PIN);
    }
  }

  bool active_ = false;
  uint8_t pattern_ = 0;
  uint8_t step_ = 0;
  uint8_t stepCount_ = 0;
  uint32_t stepStartMs_ = 0;
  uint16_t stepDurationMs_ = 0;
};
