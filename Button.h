/*
  Button.h — кнопка с подавлением дребезга.

  Кнопка соединяет вывод с GND. Нажатая кнопка даёт уровень LOW.
    SHORT_PRESS — кнопку отпустили раньше LONG_PRESS_MS.
    LONG_PRESS  — кнопку держат LONG_PRESS_MS. Событие приходит один раз,
                  пока кнопка ещё нажата.
*/
#pragma once

#include "Config.h"

class Button {
public:
  enum class Event : uint8_t {
    NONE,
    SHORT_PRESS,
    LONG_PRESS
  };

  void begin() {
    pinMode(BUTTON_PIN, INPUT_PULLUP);
  }

  // Вызывайте в каждом проходе главного цикла.
  Event update(uint32_t now) {
    const bool rawDown = (digitalRead(BUTTON_PIN) == LOW);

    if (rawDown != lastRawDown_) {
      lastRawDown_ = rawDown;
      lastChangeMs_ = now;
    }
    // Уровень должен быть стабильным в течение BUTTON_DEBOUNCE_MS.
    if ((now - lastChangeMs_) < BUTTON_DEBOUNCE_MS) return Event::NONE;

    if (rawDown && !down_) {
      down_ = true;
      downMs_ = now;
      longReported_ = false;
    } else if (rawDown && !longReported_ && (now - downMs_) >= LONG_PRESS_MS) {
      longReported_ = true;
      return Event::LONG_PRESS;
    } else if (!rawDown && down_) {
      down_ = false;
      if (!longReported_) return Event::SHORT_PRESS;
    }
    return Event::NONE;
  }

private:
  bool lastRawDown_ = false;
  bool down_ = false;
  bool longReported_ = false;
  uint32_t lastChangeMs_ = 0;
  uint32_t downMs_ = 0;
};
