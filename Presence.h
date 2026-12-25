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
    - "far":  среднее расстояние больше границы «far». Устройство
              настраивает эту границу само (класс RangeCalibrator);
    - "calm": разброс не больше CALM_STDDEV_MM. Если устройство знает,
              что пустое место дальше границы «far», подтверждение
              длится EXIT_CALM_SEATED_CONFIRM_MS.

  Детектор сообщает об уходе с задержкой (время подтверждения и время
  молчания датчика движения). Функция msSinceSeen() даёт эту задержку.
  По ней учёт времени исправляет время сидения.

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

/* ==================== НАСТРОЙКА ГРАНИЦЫ «FAR» ==================== */

// Измеряет дальнее расстояние сидения и ближнее расстояние пустого места.
// По ним считает границу выхода «far». Правила — в Config.h (RANGE_*).
// Значения хранятся только в памяти. После включения измерение начинается
// заново, до этого граница равна ENTRY_MAX_DISTANCE_MM.
class RangeCalibrator {
public:
  // Человек сидит на расстоянии meanMm. Датчик движения это подтвердил.
  void learnSeated(float meanMm) {
    if (seatedFarMm_ <= 0.0f) {
      seatedFarMm_ = meanMm;
      return;
    }
    const float alpha = (meanMm > seatedFarMm_) ? RANGE_SEATED_UP_ALPHA : RANGE_SEATED_DOWN_ALPHA;
    seatedFarMm_ += alpha * (meanMm - seatedFarMm_);
  }

  // Человека нет. Пустое место находится на расстоянии meanMm.
  void learnEmpty(float meanMm) {
    if (emptyNearMm_ <= 0.0f) {
      emptyNearMm_ = meanMm;
    } else if (meanMm < emptyNearMm_) {
      emptyNearMm_ += RANGE_EMPTY_DOWN_ALPHA * (meanMm - emptyNearMm_);
    }
  }

  // Граница выхода «far»: среднее расстояние больше — человека нет.
  float farLimitMm() const {
    if (seatedFarMm_ <= 0.0f) return ENTRY_MAX_DISTANCE_MM;

    // Граница не меньше ENTRY_MAX_DISTANCE_MM. В начале работы дальнее
    // расстояние сидения ещё неточное, и это правило не даёт ложный
    // выход, когда человек сел дальше.
    float limitMm = max(seatedFarMm_ + RANGE_MARGIN_MM, (float)ENTRY_MAX_DISTANCE_MM);

    // Пустое место близко: граница не дальше середины между расстоянием
    // сидения и расстоянием пустого места. Только это правило может
    // сделать границу меньше ENTRY_MAX_DISTANCE_MM.
    if (isEmptyKnown()) {
      const float middleMm = (seatedFarMm_ + emptyNearMm_) / 2.0f;
      if (limitMm > middleMm) limitMm = middleMm;
    }
    return limitMm;
  }

  // true = расстояние пустого места измерено и оно больше расстояния
  // сидения. Если оно не больше, значение неверное (например, предмет
  // на кресле или кресло стоит на месте человека). Тогда его
  // не использовать.
  bool isEmptyKnown() const {
    return (seatedFarMm_ > 0.0f) && (emptyNearMm_ > seatedFarMm_);
  }

  // 0 = значение ещё не измерено.
  float seatedFarMm() const {
    return seatedFarMm_;
  }
  float emptyNearMm() const {
    return emptyNearMm_;
  }

private:
  float seatedFarMm_ = 0.0f;
  float emptyNearMm_ = 0.0f;
};

/* ==================== ДЕТЕКТОР ПРИСУТСТВИЯ ==================== */

enum class PresenceEvent : uint8_t {
  NONE,
  ENTERED,  // Человек пришёл
  LEFT      // Человек ушёл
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
      // Пустое место. Первое время после ухода сцена ещё изменяется.
      if (absentTicks_ < RANGE_EMPTY_DELAY_TICKS) {
        absentTicks_++;
      } else if (!sensorLost && window_.isReady()) {
        range_.learnEmpty(meanMm);
      }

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
    const bool isFar = (meanMm > range_.farLimitMm());

    // В момент входа окно содержит также измерения пустого места.
    // Ждать, пока окно полностью обновится.
    if (settleTicks_ > 0) {
      settleTicks_--;
    } else {
      learnSeatedDistance(meanMm, pir.isMotion());
    }

    // Признак, что человек сейчас на месте: он не далеко и двигается.
    // Время последнего признака — это действительное время ухода.
    if (!isFar && (!isCalm || pir.isMotion())) lastSeenMs_ = now;

    if (countTowards(farTicks_, isFar && exitAllowed, EXIT_FAR_TICKS)) {
      leave(F("far"), now);
      return PresenceEvent::LEFT;
    }
    // Неподвижная сцена ближе границы «far», а пустое место дальше
    // границы: вероятно, это неподвижный человек, не пустое кресло.
    // Тогда выход «calm» требует долгого подтверждения.
    const uint16_t calmLimitTicks = (range_.isEmptyKnown() && !isFar) ? EXIT_CALM_SEATED_TICKS
                                                                      : EXIT_CALM_TICKS;
    if (countTowards(calmTicks_, isCalm && exitAllowed, calmLimitTicks)) {
      leave(F("calm"), now);
      return PresenceEvent::LEFT;
    }
    return PresenceEvent::NONE;
  }

  bool isPresent() const {
    return present_;
  }

  // Время после последнего признака присутствия. Сразу после события
  // LEFT это время показывает, как давно человек действительно ушёл.
  uint32_t msSinceSeen(uint32_t now) const {
    return now - lastSeenMs_;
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

  // Граница выхода «far» (автоматическая настройка).
  float farLimitMm() const {
    return range_.farLimitMm();
  }

  const RangeCalibrator& range() const {
    return range_;
  }

  uint16_t missTicks() const {
    return missTicks_;
  }

private:
  static constexpr uint16_t US_LOST_TICKS = msToTicks(US_LOST_MS);
  static constexpr uint16_t ENTRY_CONFIRM_TICKS = msToTicks(ENTRY_CONFIRM_MS);
  static constexpr uint16_t EXIT_CALM_TICKS = msToTicks(EXIT_CALM_CONFIRM_MS);
  static constexpr uint16_t EXIT_CALM_SEATED_TICKS = msToTicks(EXIT_CALM_SEATED_CONFIRM_MS);
  static constexpr uint16_t EXIT_FAR_TICKS = msToTicks(EXIT_FAR_CONFIRM_MS);
  static constexpr uint16_t PIR_ENTRY_WINDOW_TICKS = msToTicks(PIR_ENTRY_WINDOW_MS);
  static constexpr uint16_t PIR_EXIT_IDLE_TICKS = msToTicks(PIR_EXIT_IDLE_MS);
  static constexpr uint16_t RANGE_LEARN_CONFIRM_TICKS = msToTicks(RANGE_LEARN_CONFIRM_MS);
  static constexpr uint16_t RANGE_EMPTY_DELAY_TICKS = msToTicks(RANGE_EMPTY_DELAY_MS);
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

  // Измерение дальнего расстояния сидения. Шаг 1: датчик движения
  // сработал — запомнить расстояние. Шаг 2: через
  // RANGE_LEARN_CONFIRM_MS расстояние то же — принять измерение.
  // Когда человек уходит, расстояние за это время изменяется.
  // Поэтому измерение во время ухода не принимается.
  void learnSeatedDistance(float meanMm, bool pirMotion) {
    const bool inRange = (meanMm <= ENTRY_MAX_DISTANCE_MM);

    if (learnTicks_ == 0) {
      if (pirMotion && inRange) {
        learnMm_ = meanMm;
        learnTicks_ = RANGE_LEARN_CONFIRM_TICKS;
      }
      return;
    }
    learnTicks_--;
    if (learnTicks_ > 0) return;

    // Принять меньшее из двух значений: если человек начал уходить,
    // новое значение уже больше расстояния сидения.
    const float changeMm = fabsf(meanMm - learnMm_);
    if (inRange && changeMm <= RANGE_LEARN_TOLERANCE_MM) range_.learnSeated(min(meanMm, learnMm_));
  }

  void enter(float meanMm, bool usMotion, bool pirMotion, uint32_t now) {
    present_ = true;
    entryMs_ = now;
    lastSeenMs_ = now;
    settleTicks_ = WINDOW_SIZE;
    learnTicks_ = 0;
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
    absentTicks_ = 0;
    calmTicks_ = 0;
    farTicks_ = 0;

    logEventStart(now, F("LEAVE,"));
    Serial.print(reason);
    Serial.print(',');
    Serial.println(msSinceSeen(now) / 1000UL);  // Действительный уход, с назад
  }

  DistanceWindow window_;
  MedianFilter median_;
  RangeCalibrator range_;
  float stddevMm_ = 0.0f;

  bool present_ = false;
  uint32_t entryMs_ = 0;
  uint32_t lastSeenMs_ = 0;

  uint16_t missTicks_ = 0;
  uint16_t entryTicks_ = 0;
  uint16_t absentTicks_ = 0;
  uint16_t calmTicks_ = 0;
  uint16_t farTicks_ = 0;
  uint8_t settleTicks_ = 0;   // Такты, пока окно содержит измерения до входа
  uint16_t learnTicks_ = 0;   // Такты до конца измерения расстояния сидения
  float learnMm_ = 0.0f;      // Расстояние в начале измерения
};

/* ==================== УЧЁТ ВРЕМЕНИ СИДЕНИЯ ==================== */

// Считает время сидения за день и в сеансе. Сеанс — это время сидения
// без отсутствия длиннее SESSION_BREAK_MS.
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

    if (awayMs_ < AWAY_MAX_MS) awayMs_ += elapsedMs;

    if (!absenceResetEnabled_) return false;
    if (absenceMs_ >= DAY_RESET_ABSENCE_MS) return false;  // День уже начат
    absenceMs_ += elapsedMs;
    if (absenceMs_ < DAY_RESET_ABSENCE_MS) return false;

    totalMs_ = 0;
    return true;
  }

  // Человек ушёл. Детектор сообщает об уходе с задержкой seenAgoMs.
  // Это время не было временем сидения: вычесть его.
  void personLeft(uint32_t seenAgoMs) {
    const uint32_t extraMs = min(seenAgoMs, sessionMs_);
    sessionMs_ -= extraMs;
    totalMs_ -= min(extraMs, totalMs_);
    awayMs_ = seenAgoMs;
  }

  // Человек вернулся. Возвращает время отсутствия.
  // Если отсутствие длилось не меньше SESSION_BREAK_MS, начинается
  // новый сеанс.
  uint32_t personReturned() {
    const uint32_t awayMs = awayMs_;
    awayMs_ = 0;
    if (awayMs >= SESSION_BREAK_MS) sessionMs_ = 0;
    return awayMs;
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
  // Счётчик отсутствия останавливается на этом значении (около 24 суток).
  static constexpr uint32_t AWAY_MAX_MS = 0x7FFFFFFFUL;

  uint32_t lastUpdateMs_ = 0;
  uint32_t totalMs_ = 0;
  uint32_t sessionMs_ = 0;
  // Время текущего отсутствия. После включения отсутствие считается
  // долгим: первый вход начинает новый сеанс и все интервалы.
  uint32_t awayMs_ = DAY_RESET_ABSENCE_MS;
  uint32_t absenceMs_ = 0;  // То же время для правила нового дня
  bool absenceResetEnabled_ = true;
};
