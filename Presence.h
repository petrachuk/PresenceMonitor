/*
  Presence.h — обнаружение присутствия человека за столом.

  Источники данных:
    1. Датчик расстояния. Человек двигается, поэтому разброс расстояния
       большой. Пустое место неподвижно, поэтому разброс малый.
    2. Датчик движения (PIR). Он подтверждает вход и запрещает выход.

  Правила входа (все условия должны быть истинны ENTRY_CONFIRM_MS):
    - среднее расстояние не больше ENTRY_MAX_DISTANCE_MM;
    - разброс не меньше ENTRY_STDDEV_MM ИЛИ датчик движения сработал
      не раньше, чем PIR_ENTRY_WINDOW_MS назад.

  Правила выхода (датчик движения должен молчать PIR_EXIT_IDLE_MS):
    - "miss": датчик расстояния потерян (US_LOST_MS без результата);
    - "far":  среднее расстояние больше опорного на EXIT_FAR_DELTA_MM;
    - "calm": разброс не больше CALM_STDDEV_MM.

  Ограничение метода: устройство не отличает неподвижного человека
  от пустого кресла на том же расстоянии.
*/
#pragma once

#include "Config.h"

/* ==================== ОКНО РАССТОЯНИЙ ==================== */

// Хранит последние WINDOW_SIZE измерений. Считает среднее и разброс.
// Расчёт идёт по всему окну в каждом такте. Поэтому ошибка округления
// не накапливается.
class DistanceWindow {
public:
  void clear() {
    head_ = 0;
    count_ = 0;
    meanMm_ = 0.0f;
    stddevMm_ = 0.0f;
  }

  void add(int16_t distanceMm) {
    samples_[head_] = distanceMm;
    head_ = (uint8_t)((head_ + 1) % WINDOW_SIZE);
    if (count_ < WINDOW_SIZE) count_++;
    recalculate();
  }

  bool hasData() const {
    return count_ > 0;
  }

  // Разброс достоверен, когда окно заполнено не меньше чем наполовину.
  bool isReady() const {
    return count_ >= (WINDOW_SIZE / 2);
  }

  float meanMm() const {
    return meanMm_;
  }

  float stddevMm() const {
    return stddevMm_;
  }

private:
  void recalculate() {
    // Достоверные измерения всегда находятся в samples_[0 … count_-1].
    int32_t sum = 0;
    for (uint8_t i = 0; i < count_; i++) sum += samples_[i];

    // Отклонения считаются от целой части среднего. Это даёт точный
    // целочисленный расчёт. Поправка на дробную часть — remainder.
    const int16_t meanFloor = (int16_t)(sum / count_);
    const int16_t remainder = (int16_t)(sum - (int32_t)meanFloor * count_);

    uint32_t squares = 0;
    for (uint8_t i = 0; i < count_; i++) {
      const int32_t deviation = (int32_t)samples_[i] - meanFloor;
      squares += (uint32_t)(deviation * deviation);
    }

    const float n = (float)count_;
    const float variance = ((float)squares - (float)remainder * remainder / n) / n;

    meanMm_ = (float)meanFloor + (float)remainder / n;
    stddevMm_ = (variance > 0.0f) ? sqrtf(variance) : 0.0f;
  }

  int16_t samples_[WINDOW_SIZE];
  uint8_t head_ = 0;
  uint8_t count_ = 0;
  float meanMm_ = 0.0f;
  float stddevMm_ = 0.0f;
};

/* ==================== МЕДИАННЫЙ ФИЛЬТР ==================== */

// Удаляет короткие выбросы разброса.
class MedianFilter {
public:
  void clear() {
    head_ = 0;
    count_ = 0;
  }

  // Добавляет значение. Возвращает медиану последних MEDIAN_SIZE значений.
  float add(float value) {
    history_[head_] = value;
    head_ = (uint8_t)((head_ + 1) % MEDIAN_SIZE);
    if (count_ < MEDIAN_SIZE) count_++;
    if (count_ < 3) return value;

    float sorted[MEDIAN_SIZE];
    for (uint8_t i = 0; i < count_; i++) sorted[i] = history_[i];

    // Сортировка вставками. Массив очень короткий.
    for (uint8_t i = 1; i < count_; i++) {
      const float key = sorted[i];
      int8_t j = (int8_t)(i - 1);
      while (j >= 0 && sorted[j] > key) {
        sorted[j + 1] = sorted[j];
        j--;
      }
      sorted[j + 1] = key;
    }
    return sorted[count_ / 2];
  }

private:
  float history_[MEDIAN_SIZE];
  uint8_t head_ = 0;
  uint8_t count_ = 0;
};

/* ==================== ДАТЧИК ДВИЖЕНИЯ ==================== */

// Считает такты после последнего движения. Счётчик останавливается
// на максимуме. Поэтому переполнение millis() на него не влияет.
class PirSensor {
public:
  void begin() {
    // Активный уровень LOW: выход с открытым коллектором, нужна подтяжка.
    pinMode(PIR_PIN, (PIR_ACTIVE_LEVEL == LOW) ? INPUT_PULLUP : INPUT);
  }

  // Вызывайте один раз в такт.
  void update(uint32_t now) {
    // Во время прогрева AM312 даёт ложные сигналы.
    if (!warmedUp_) {
      if (now < PIR_WARMUP_MS) return;
      warmedUp_ = true;
    }

    motion_ = (digitalRead(PIR_PIN) == PIR_ACTIVE_LEVEL);
    if (motion_) {
      idleTicks_ = 0;
    } else if (idleTicks_ < NEVER) {
      idleTicks_++;
    }
  }

  bool isMotion() const {
    return motion_;
  }

  // Количество тактов без движения. NEVER = движения ещё не было.
  uint16_t idleTicks() const {
    return idleTicks_;
  }

  uint16_t idleSeconds() const {
    return (uint16_t)(((uint32_t)idleTicks_ * SENSOR_TICK_MS) / 1000UL);
  }

  static constexpr uint16_t NEVER = 0xFFFF;

private:
  bool warmedUp_ = false;
  bool motion_ = false;
  uint16_t idleTicks_ = NEVER;
};

/* ==================== ДЕТЕКТОР ПРИСУТСТВИЯ ==================== */

enum class PresenceEvent : uint8_t {
  NONE,
  ENTERED,  // Человек пришёл. Начался новый сеанс.
  LEFT      // Человек ушёл. Сеанс закончился.
};

class PresenceDetector {
public:
  // Вызывайте один раз в такт.
  // distanceMm < 0 = датчик расстояния не дал результат.
  PresenceEvent update(int16_t distanceMm, const PirSensor& pir, uint32_t now) {
    addSample(distanceMm);

    const bool sensorLost = (missTicks_ >= US_LOST_TICKS);
    const float meanMm = window_.meanMm();

    if (!present_) {
      const bool inRange = window_.hasData() && (meanMm <= ENTRY_MAX_DISTANCE_MM);
      const bool usMotion = window_.isReady() && (stddevMm_ >= ENTRY_STDDEV_MM);
      const bool pirMotion = (pir.idleTicks() < PIR_ENTRY_WINDOW_TICKS);

      if (!(inRange && (usMotion || pirMotion))) {
        entryTicks_ = 0;
        return PresenceEvent::NONE;
      }
      entryTicks_++;
      if (entryTicks_ < ENTRY_CONFIRM_TICKS) return PresenceEvent::NONE;

      enter(meanMm, usMotion, pirMotion, now);
      return PresenceEvent::ENTERED;
    }

    // Все правила выхода требуют, чтобы датчик движения молчал.
    const bool pirIdle = (pir.idleTicks() >= PIR_EXIT_IDLE_TICKS);

    if (sensorLost) {
      if (!pirIdle) return PresenceEvent::NONE;
      leave(F("miss"), now);
      return PresenceEvent::LEFT;
    }

    const bool exitAllowed = pirIdle && ((now - entryMs_) >= MIN_PRESENCE_LOCK_MS);
    const bool isCalm = (stddevMm_ <= CALM_STDDEV_MM);
    // Дальше этого расстояния человек сидеть не может (то же правило,
    // что для входа). Такое расстояние не изменяет опорное расстояние.
    const bool isOutOfRange = (meanMm > ENTRY_MAX_DISTANCE_MM);

    // В момент входа окно содержит также измерения пустого места.
    // Когда окно полностью обновилось, записать опорное расстояние заново.
    if (settleTicks_ > 0) {
      settleTicks_--;
      if (settleTicks_ == 0) seatedMeanMm_ = meanMm;
    } else if (isCalm && !isOutOfRange) {
      adaptSeatedMean(meanMm, now);
    }

    const bool isFar = isOutOfRange || ((meanMm - seatedMeanMm_) > EXIT_FAR_DELTA_MM);
    if (countTowards(farTicks_, isFar && exitAllowed, EXIT_FAR_TICKS)) {
      leave(F("far"), now);
      return PresenceEvent::LEFT;
    }
    if (countTowards(calmTicks_, isCalm && exitAllowed, EXIT_CALM_TICKS)) {
      leave(F("calm"), now);
      return PresenceEvent::LEFT;
    }
    return PresenceEvent::NONE;
  }

  bool isPresent() const {
    return present_;
  }

  // Разброс после медианного фильтра.
  float stddevMm() const {
    return stddevMm_;
  }

  // Разброс до медианного фильтра (для телеметрии).
  float rawStddevMm() const {
    return window_.stddevMm();
  }

  float meanMm() const {
    return window_.meanMm();
  }

  // Опорное расстояние. 0 = присутствия нет.
  float seatedMeanMm() const {
    return present_ ? seatedMeanMm_ : 0.0f;
  }

  uint16_t missTicks() const {
    return missTicks_;
  }

private:
  static constexpr uint16_t US_LOST_TICKS = msToTicks(US_LOST_MS);
  static constexpr uint16_t ENTRY_CONFIRM_TICKS = msToTicks(ENTRY_CONFIRM_MS);
  static constexpr uint16_t EXIT_CALM_TICKS = msToTicks(EXIT_CALM_CONFIRM_MS);
  static constexpr uint16_t EXIT_FAR_TICKS = msToTicks(EXIT_FAR_CONFIRM_MS);
  static constexpr uint16_t PIR_ENTRY_WINDOW_TICKS = msToTicks(PIR_ENTRY_WINDOW_MS);
  static constexpr uint16_t PIR_EXIT_IDLE_TICKS = msToTicks(PIR_EXIT_IDLE_MS);
  static constexpr uint16_t MISS_TICKS_MAX = 0xFFFF;

  void addSample(int16_t distanceMm) {
    if (distanceMm < 0) {
      if (missTicks_ < MISS_TICKS_MAX) missTicks_++;
      // Датчик потерян. Старые данные больше не описывают сцену.
      // Удалить их, чтобы старый разброс не дал ложный вход.
      if (missTicks_ == US_LOST_TICKS) {
        window_.clear();
        median_.clear();
        stddevMm_ = 0.0f;
      }
      return;
    }
    missTicks_ = 0;
    window_.add(distanceMm);
    stddevMm_ = median_.add(window_.stddevMm());
  }

  // Счётчик с утечкой: +1, когда условие истинно, и -1, когда ложно.
  // Короткая помеха не сбрасывает счётчик полностью.
  // Возвращает true, когда счётчик достиг предела.
  static bool countTowards(uint16_t& counter, bool condition, uint16_t limit) {
    if (condition) {
      counter++;
      return counter >= limit;
    }
    if (counter > 0) counter--;
    return false;
  }

  void adaptSeatedMean(float meanMm, uint32_t now) {
    if ((now - lastAdaptMs_) < SEATED_MEAN_ADAPT_INTERVAL_MS) return;
    seatedMeanMm_ += SEATED_MEAN_ALPHA * (meanMm - seatedMeanMm_);
    lastAdaptMs_ = now;
  }

  void enter(float meanMm, bool usMotion, bool pirMotion, uint32_t now) {
    present_ = true;
    entryMs_ = now;
    seatedMeanMm_ = meanMm;
    settleTicks_ = WINDOW_SIZE;
    lastAdaptMs_ = now;
    calmTicks_ = 0;
    farTicks_ = 0;

    logEventStart(now, F("ENTER,"));
    if (usMotion) Serial.print(F("US"));
    if (usMotion && pirMotion) Serial.print('+');
    if (pirMotion) Serial.print(F("PIR"));
    Serial.print(',');
    Serial.println((int16_t)meanMm);
  }

  void leave(const __FlashStringHelper* reason, uint32_t now) {
    present_ = false;
    entryTicks_ = 0;
    calmTicks_ = 0;
    farTicks_ = 0;

    logEventStart(now, F("LEAVE,"));
    Serial.println(reason);
  }

  DistanceWindow window_;
  MedianFilter median_;
  float stddevMm_ = 0.0f;

  bool present_ = false;
  uint32_t entryMs_ = 0;
  float seatedMeanMm_ = 0.0f;
  uint32_t lastAdaptMs_ = 0;

  uint16_t missTicks_ = 0;
  uint16_t entryTicks_ = 0;
  uint16_t calmTicks_ = 0;
  uint16_t farTicks_ = 0;
  uint8_t settleTicks_ = 0;  // Такты до повторной записи опорного расстояния
};

/* ==================== УЧЁТ ВРЕМЕНИ СИДЕНИЯ ==================== */

class SitClock {
public:
  // Вызывайте один раз в такт.
  // Возвращает true один раз, когда начался новый день.
  bool update(bool present, uint32_t now) {
    const uint32_t elapsedMs = now - lastUpdateMs_;
    lastUpdateMs_ = now;

    if (present) {
      totalMs_ += elapsedMs;
      sessionMs_ += elapsedMs;
      absenceMs_ = 0;
      return false;
    }

    if (!absenceResetEnabled_) return false;
    if (absenceMs_ >= DAY_RESET_ABSENCE_MS) return false;  // День уже начат
    absenceMs_ += elapsedMs;
    if (absenceMs_ < DAY_RESET_ABSENCE_MS) return false;

    totalMs_ = 0;
    return true;
  }

  void startSession() {
    sessionMs_ = 0;
  }

  void setTotalMs(uint32_t totalMs) {
    totalMs_ = totalMs;
  }

  // false = долгое отсутствие не начинает новый день.
  // Используйте, когда новый день начинают часы реального времени.
  void setAbsenceResetEnabled(bool enabled) {
    absenceResetEnabled_ = enabled;
    absenceMs_ = 0;
  }

  // Время сидения за день.
  uint32_t totalMs() const {
    return totalMs_;
  }

  // Время сидения в текущем сеансе.
  uint32_t sessionMs() const {
    return sessionMs_;
  }

private:
  uint32_t lastUpdateMs_ = 0;
  uint32_t totalMs_ = 0;
  uint32_t sessionMs_ = 0;
  uint32_t absenceMs_ = 0;
  bool absenceResetEnabled_ = true;
};
