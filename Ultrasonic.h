/*
  Ultrasonic.h — драйвер датчика расстояния HC-SR04.

  Драйвер не останавливает главный цикл на время ожидания эха.
  Прерывание PCINT1 записывает время фронта и время спада сигнала ECHO.
  Поэтому точность не зависит от длительности главного цикла.
  Разрешение измерения: 4 мкс (примерно 0,7 мм).

  Подключайте этот файл только в PresenceMonitor.ino.
*/
#pragma once

#include <util/atomic.h>
#include "Config.h"

// Прерывание PCINT10 относится только к выводу A2 (PC2).
static_assert(ECHO_PIN == A2, "Echo capture uses PCINT10. ECHO_PIN must be A2");

/* Данные, общие для прерывания и главного цикла. */
namespace echo_capture {
enum Stage : uint8_t {
  STAGE_OFF,        // Измерение не идёт. Прерывание ничего не делает.
  STAGE_WAIT_RISE,  // Импульс TRIG отправлен. Ожидание фронта ECHO.
  STAGE_WAIT_FALL,  // Фронт записан. Ожидание спада ECHO.
  STAGE_DONE        // Длительность эха готова.
};

volatile uint8_t stage = STAGE_OFF;
volatile uint32_t riseUs = 0;
volatile uint32_t widthUs = 0;
}  // namespace echo_capture

ISR(PCINT1_vect) {
  using namespace echo_capture;
  const uint32_t nowUs = micros();
  const bool isHigh = (PINC & _BV(PC2)) != 0;

  if (stage == STAGE_WAIT_RISE && isHigh) {
    riseUs = nowUs;
    stage = STAGE_WAIT_FALL;
  } else if (stage == STAGE_WAIT_FALL && !isHigh) {
    widthUs = nowUs - riseUs;
    stage = STAGE_DONE;
  }
}

class UltrasonicSensor {
public:
  static constexpr int16_t NO_ECHO = -1;

  void begin() {
    pinMode(TRIG_PIN, OUTPUT);
    digitalWrite(TRIG_PIN, LOW);
    pinMode(ECHO_PIN, INPUT);

    PCMSK1 |= _BV(PCINT10);  // Только вывод A2
    PCICR |= _BV(PCIE1);     // Группа PCINT8…14 (порт C)
  }

  // Результат последнего измерения в миллиметрах.
  // NO_ECHO = датчик не дал результат.
  int16_t distanceMm() const {
    return lastDistanceMm_;
  }

  // Вызывайте в каждом проходе главного цикла.
  void update() {
    const uint32_t nowUs = micros();

    if (!measuring_) {
      if ((nowUs - lastFinishUs_) < US_CYCLE_INTERVAL_US) return;

      // Сигнал ECHO должен быть LOW перед новым измерением.
      // HIGH показывает, что датчик занят или не подключён.
      if (digitalRead(ECHO_PIN) == HIGH) {
        finish(NO_ECHO, nowUs);
        return;
      }

      echo_capture::stage = echo_capture::STAGE_WAIT_RISE;
      digitalWrite(TRIG_PIN, HIGH);
      delayMicroseconds(US_TRIGGER_PULSE_US);
      digitalWrite(TRIG_PIN, LOW);

      triggerUs_ = micros();
      measuring_ = true;
      return;
    }

    uint8_t stage;
    uint32_t widthUs;
    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
      stage = echo_capture::stage;
      widthUs = echo_capture::widthUs;
    }

    if (stage == echo_capture::STAGE_DONE) {
      finish(toDistanceMm(widthUs), nowUs);
    } else if ((nowUs - triggerUs_) >= US_TIMEOUT_US) {
      finish(NO_ECHO, nowUs);
    }
  }

private:
  // Звук проходит 1 см туда и обратно за 58 мкс (примерно при 20 °C).
  static constexpr uint32_t ECHO_US_PER_CM = 58UL;

  static int16_t toDistanceMm(uint32_t widthUs) {
    const uint32_t mm = (widthUs * 10UL) / ECHO_US_PER_CM;
    if (mm < (uint32_t)US_MIN_DISTANCE_MM) return NO_ECHO;
    if (mm > (uint32_t)US_MAX_DISTANCE_MM) return NO_ECHO;
    return (int16_t)mm;
  }

  void finish(int16_t distanceMm, uint32_t nowUs) {
    echo_capture::stage = echo_capture::STAGE_OFF;
    lastDistanceMm_ = distanceMm;
    lastFinishUs_ = nowUs;
    measuring_ = false;
  }

  bool measuring_ = false;
  uint32_t triggerUs_ = 0;
  uint32_t lastFinishUs_ = 0;
  int16_t lastDistanceMm_ = NO_ECHO;
};
