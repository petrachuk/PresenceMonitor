/*
  Reminders.h — напоминания о перерывах.

  Виды напоминаний:
    1 LOOK20 — каждые 20 минут сеанса, смотреть вдаль 20 секунд;
    2 MICRO  — каждые 45 минут сеанса, перерыв 2 минуты;
    3 ACTIVE — каждые 90 минут сеанса, активный перерыв 5 минут;
    4 LONG1  — 3 часа сидения за день, перерыв 15 минут;
    5 LONG2  — 6 часов сидения за день, перерыв 15 минут;
    6 LIMIT  — 8 часов сидения за день, предупреждение 1 минута.

  Этапы одного напоминания:
    SHOW_TYPE — звуковой сигнал, дисплей показывает номер (TYPE_DISPLAY_MS);
    PREPARE   — отсчёт подготовки (PREPARE_MS);
    RUN       — отсчёт перерыва (длительность зависит от вида).
  После этапа RUN звучит сигнал DONE.

  Правило старшинства: напоминание с большим номером заменяет
  напоминания с меньшим номером. Когда напоминание закончилось, интервалы
  этого вида и всех младших видов начинаются заново.

  Правило объединения: устройство не начинает напоминание, если старшее
  напоминание начнётся в течение REMIND_MERGE_WINDOW_MS.

  Эти два правила не дают напоминаниям идти одно сразу после другого.

  Учёт отсутствия. Интервалы считают время сидения. Когда человек
  вернулся, время отсутствия не входит в интервалы. Отсутствие — это
  также перерыв:
    - не меньше LOOK_DURATION_MS   — интервал LOOK20 начинается заново;
    - не меньше MICRO_DURATION_MS  — также интервал MICRO;
    - не меньше ACTIVE_DURATION_MS — также интервал ACTIVE.

  Когда человек уходит во время напоминания, отсчёт продолжается
  и заканчивается сигналом DONE. Перерывы ACTIVE, LONG1 и LONG2
  засчитаны, только если человек отсутствовал не меньше половины
  времени перерыва.
*/
#pragma once

#include "Beeper.h"
#include "Config.h"

enum class RemindType : uint8_t {
  NONE = 0,
  LOOK20 = 1,
  MICRO = 2,
  ACTIVE = 3,
  LONG1 = 4,
  LONG2 = 5,
  LIMIT = 6
};

// Номер напоминания равен номеру звукового сигнала.
static_assert((uint8_t)RemindType::LOOK20 == (uint8_t)Sound::LOOK20
                && (uint8_t)RemindType::LIMIT == (uint8_t)Sound::LIMIT,
              "RemindType values must be equal to Sound values");

enum class RemindPhase : uint8_t {
  IDLE,       // Напоминания нет
  SHOW_TYPE,
  PREPARE,
  RUN
};

class ReminderManager {
public:
  explicit ReminderManager(Beeper& beeper)
    : beeper_(beeper) {}

  /* ---------- События от главной программы ---------- */

  // Человек вернулся после отсутствия awayMs.
  void personReturned(uint32_t awayMs, uint32_t now) {
    // Интервалы считают время сидения: отсутствие в них не входит.
    excludeAbsence(lastLookMs_, awayMs, now);
    excludeAbsence(lastMicroMs_, awayMs, now);
    excludeAbsence(lastActiveMs_, awayMs, now);

    // Отсутствие — это перерыв такого вида.
    RemindType rest = RemindType::NONE;
    if (awayMs >= ACTIVE_DURATION_MS) {
      rest = RemindType::ACTIVE;
    } else if (awayMs >= MICRO_DURATION_MS) {
      rest = RemindType::MICRO;
    } else if (awayMs >= LOOK_DURATION_MS) {
      rest = RemindType::LOOK20;
    }
    if (rest == RemindType::NONE) return;
    restartIntervals(rest, now);

    // Человек сам сделал отложенный перерыв. Перерыв засчитан.
    // Отложенное напоминание по времени за день остаётся.
    if (postponed_ != RemindType::NONE && postponed_ <= rest) {
      postponed_ = RemindType::NONE;
      countTaken();
    }
  }

  // Человек ушёл. Детектор сообщает об уходе с задержкой seenAgoMs.
  // Напоминание продолжается. Время задержки — это время отсутствия.
  void personLeft(uint32_t seenAgoMs, uint32_t now) {
    if (active_ == RemindType::NONE) return;
    awayMs_ += min(seenAgoMs, now - startMs_);
  }

  // Прекращает напоминание без звука.
  void cancel() {
    if (active_ == RemindType::NONE) return;
    active_ = RemindType::NONE;
    beeper_.stop();
  }

  // Пользователь пропустил напоминание. Перерыв не засчитан.
  // Интервалы начинаются заново.
  void skip(uint32_t now) {
    if (active_ == RemindType::NONE) return;
    restartIntervals(active_, now);
    cancel();
    logEventStart(now, F("SKIP"));
    Serial.println();
  }

  // Пользователь отложил напоминание. То же напоминание начнётся
  // снова через POSTPONE_MS.
  void postpone(uint32_t now) {
    if (active_ == RemindType::NONE) return;
    postponed_ = active_;
    postponeStartMs_ = now;
    cancel();
    logEventStart(now, F("POSTPONE"));
    Serial.println();
  }

  // Включает или выключает режим «не беспокоить».
  // В этом режиме новые напоминания не начинаются. Время сидения считается.
  void toggleQuiet(uint32_t now) {
    quiet_ = !quiet_;
    quietStartMs_ = now;
    logEventStart(now, quiet_ ? F("QUIET_ON") : F("QUIET_OFF"));
    Serial.println();
  }

  // Начался новый день.
  void resetDaily() {
    long1Done_ = long2Done_ = limitDone_ = false;
    postponed_ = RemindType::NONE;
    offered_ = taken_ = 0;
  }

  // После включения: не повторять напоминания, время которых уже прошло.
  // Также восстановить счётчики перерывов.
  void restoreDaily(uint32_t totalSitMs, uint8_t offered = 0, uint8_t taken = 0) {
    offered_ = offered;
    taken_ = taken;
    long1Done_ = (totalSitMs >= LONG1_TOTAL_MS);
    long2Done_ = (totalSitMs >= LONG2_TOTAL_MS);
    limitDone_ = (totalSitMs >= LIMIT_TOTAL_MS);
  }

  /* ---------- Периодические вызовы ---------- */

  // Вызывайте в каждом проходе главного цикла.
  // Заканчивает напоминание, когда время перерыва прошло.
  // Заканчивает режим «не беспокоить», когда его время прошло.
  void update(uint32_t now) {
    if (quiet_ && (now - quietStartMs_) >= QUIET_MS) {
      quiet_ = false;
      logEventStart(now, F("QUIET_OFF"));
      Serial.println();
    }

    if (active_ == RemindType::NONE) return;
    if ((now - startMs_) < (RUN_START_MS + durationMs_)) return;

    if (isBreakTaken()) countTaken();
    restartIntervals(active_, now);
    active_ = RemindType::NONE;
    beeper_.play(Sound::DONE, now);
    logEventStart(now, F("REMIND_END"));
    Serial.println();
  }

  // Вызывайте один раз в такт. Начинает напоминание, когда пришло время.
  void check(bool present, uint32_t totalSitMs, uint32_t now) {
    if (active_ != RemindType::NONE) {
      // Время отсутствия во время напоминания.
      if (!present) awayMs_ += SENSOR_TICK_MS;
      return;
    }
    if (!present || quiet_) return;

    // Отложенное напоминание. Пока оно ждёт, другие не начинаются.
    if (postponed_ != RemindType::NONE) {
      if ((now - postponeStartMs_) < POSTPONE_MS) return;
      const RemindType type = postponed_;
      postponed_ = RemindType::NONE;
      start(type, now, true);
      return;
    }

    // 1. Напоминания по времени за день: от старшего к младшему.
    if (!limitDone_ && totalSitMs >= LIMIT_TOTAL_MS) {
      limitDone_ = long2Done_ = long1Done_ = true;
      start(RemindType::LIMIT, now);
      return;
    }
    if (!long2Done_ && totalSitMs >= LONG2_TOTAL_MS) {
      long2Done_ = long1Done_ = true;
      start(RemindType::LONG2, now);
      return;
    }
    if (!long1Done_ && totalSitMs >= LONG1_TOTAL_MS) {
      long1Done_ = true;
      start(RemindType::LONG1, now);
      return;
    }

    // 2. Периодические напоминания: от старшего к младшему.
    // Правило объединения: не начинать напоминание, если старшее
    // напоминание начнётся в течение REMIND_MERGE_WINDOW_MS.
    const uint32_t soonTotalMs = totalSitMs + REMIND_MERGE_WINDOW_MS;
    if ((!limitDone_ && soonTotalMs >= LIMIT_TOTAL_MS)
        || (!long2Done_ && soonTotalMs >= LONG2_TOTAL_MS)
        || (!long1Done_ && soonTotalMs >= LONG1_TOTAL_MS)) {
      return;
    }

    const uint32_t sinceActiveMs = now - lastActiveMs_;
    if (sinceActiveMs >= ACTIVE_INTERVAL_MS) {
      start(RemindType::ACTIVE, now);
      return;
    }
    if (sinceActiveMs + REMIND_MERGE_WINDOW_MS >= ACTIVE_INTERVAL_MS) return;

    const uint32_t sinceMicroMs = now - lastMicroMs_;
    if (sinceMicroMs >= MICRO_INTERVAL_MS) {
      start(RemindType::MICRO, now);
      return;
    }
    if (sinceMicroMs + REMIND_MERGE_WINDOW_MS >= MICRO_INTERVAL_MS) return;

    if ((now - lastLookMs_) >= LOOK_INTERVAL_MS) {
      start(RemindType::LOOK20, now);
    }
  }

  /* ---------- Состояние для дисплея ---------- */

  // Время до конца режима «не беспокоить». 0 = режим выключен.
  uint32_t quietMsLeft(uint32_t now) const {
    return quiet_ ? remainingMs(QUIET_MS, now - quietStartMs_) : 0;
  }

  // Количество напоминаний за день: все и те, после которых перерыв сделан.
  uint8_t breaksOffered() const {
    return offered_;
  }
  uint8_t breaksTaken() const {
    return taken_;
  }

  RemindType active() const {
    return active_;
  }

  RemindPhase phase(uint32_t now) const {
    if (active_ == RemindType::NONE) return RemindPhase::IDLE;
    const uint32_t elapsedMs = now - startMs_;
    if (elapsedMs < TYPE_DISPLAY_MS) return RemindPhase::SHOW_TYPE;
    if (elapsedMs < RUN_START_MS) return RemindPhase::PREPARE;
    return RemindPhase::RUN;
  }

  // Количество секунд до конца текущего этапа. Округление вверх.
  uint16_t phaseSecondsLeft(uint32_t now) const {
    if (active_ == RemindType::NONE) return 0;
    const uint32_t elapsedMs = now - startMs_;

    uint32_t phaseEndMs;
    if (elapsedMs < TYPE_DISPLAY_MS) {
      phaseEndMs = TYPE_DISPLAY_MS;
    } else if (elapsedMs < RUN_START_MS) {
      phaseEndMs = RUN_START_MS;
    } else {
      phaseEndMs = RUN_START_MS + durationMs_;
    }
    if (elapsedMs >= phaseEndMs) return 0;
    return (uint16_t)((phaseEndMs - elapsedMs + 999UL) / 1000UL);
  }

  // Время до следующего напоминания, если человек продолжает сидеть.
  // Функция повторяет правила функции check(). NO_REMINDER = напоминаний
  // больше нет.
  static constexpr uint32_t NO_REMINDER = 0xFFFFFFFFUL;

  uint32_t msToNext(uint32_t totalSitMs, uint32_t now) const {
    // Напоминания по времени за день.
    uint32_t milestoneMs = NO_REMINDER;
    if (!limitDone_) milestoneMs = min(milestoneMs, remainingMs(LIMIT_TOTAL_MS, totalSitMs));
    if (!long2Done_) milestoneMs = min(milestoneMs, remainingMs(LONG2_TOTAL_MS, totalSitMs));
    if (!long1Done_) milestoneMs = min(milestoneMs, remainingMs(LONG1_TOTAL_MS, totalSitMs));

    // Периодические напоминания. Правило объединения отменяет
    // напоминание, если старшее начнётся в течение REMIND_MERGE_WINDOW_MS.
    const uint32_t activeMs = remainingMs(ACTIVE_INTERVAL_MS, now - lastActiveMs_);
    const uint32_t microMs = remainingMs(MICRO_INTERVAL_MS, now - lastMicroMs_);
    const uint32_t lookMs = remainingMs(LOOK_INTERVAL_MS, now - lastLookMs_);

    uint32_t nextMs = milestoneMs;
    if (isBefore(activeMs, milestoneMs)) {
      nextMs = min(nextMs, activeMs);
    }
    if (isBefore(microMs, milestoneMs) && isBefore(microMs, activeMs)) {
      nextMs = min(nextMs, microMs);
    }
    if (isBefore(lookMs, milestoneMs) && isBefore(lookMs, activeMs) && isBefore(lookMs, microMs)) {
      nextMs = min(nextMs, lookMs);
    }

    if (postponed_ != RemindType::NONE) {
      nextMs = remainingMs(POSTPONE_MS, now - postponeStartMs_);
    }
    if (nextMs != NO_REMINDER) nextMs = max(nextMs, quietMsLeft(now));
    return nextMs;
  }

private:
  // Время от начала напоминания до начала отсчёта перерыва.
  static constexpr uint32_t RUN_START_MS = TYPE_DISPLAY_MS + PREPARE_MS;

  static uint32_t remainingMs(uint32_t limitMs, uint32_t elapsedMs) {
    return (elapsedMs >= limitMs) ? 0 : (limitMs - elapsedMs);
  }

  // true = напоминание со временем timeMs не отменено старшим
  // напоминанием со временем seniorMs.
  static bool isBefore(uint32_t timeMs, uint32_t seniorMs) {
    return (seniorMs == NO_REMINDER) || ((timeMs + REMIND_MERGE_WINDOW_MS) < seniorMs);
  }

  static uint32_t durationOf(RemindType type) {
    switch (type) {
      case RemindType::LOOK20: return LOOK_DURATION_MS;
      case RemindType::MICRO: return MICRO_DURATION_MS;
      case RemindType::ACTIVE: return ACTIVE_DURATION_MS;
      case RemindType::LONG1: return LONG_DURATION_MS;
      case RemindType::LONG2: return LONG_DURATION_MS;
      case RemindType::LIMIT: return LIMIT_DURATION_MS;
      default: return 0;
    }
  }

  // isRepeat = true: напоминание было отложено и начинается снова.
  void start(RemindType type, uint32_t now, bool isRepeat = false) {
    if (!isRepeat && offered_ < UINT8_MAX) offered_++;
    active_ = type;
    startMs_ = now;
    durationMs_ = durationOf(type);
    awayMs_ = 0;
    beeper_.play((Sound)type, now);

    logEventStart(now, F("REMIND,"));
    Serial.println((uint8_t)type);
  }

  void countTaken() {
    if (taken_ < UINT8_MAX) taken_++;
  }

  // true = перерыв сделан. Перерывы ACTIVE, LONG1 и LONG2 требуют,
  // чтобы человек встал. Остальные можно сделать на месте.
  bool isBreakTaken() const {
    const bool needsAbsence = (active_ >= RemindType::ACTIVE) && (active_ <= RemindType::LONG2);
    return !needsAbsence || (awayMs_ >= durationMs_ / 2);
  }

  // Сдвигает начало интервала на время отсутствия.
  static void excludeAbsence(uint32_t& intervalStartMs, uint32_t awayMs, uint32_t now) {
    const uint32_t elapsedMs = now - intervalStartMs;
    intervalStartMs = (awayMs >= elapsedMs) ? now : (intervalStartMs + awayMs);
  }

  // Правило старшинства: начать заново интервалы этого вида
  // и всех младших видов.
  void restartIntervals(RemindType type, uint32_t now) {
    if (type >= RemindType::ACTIVE) lastActiveMs_ = now;
    if (type >= RemindType::MICRO) lastMicroMs_ = now;
    lastLookMs_ = now;
  }

  Beeper& beeper_;

  RemindType active_ = RemindType::NONE;
  uint32_t startMs_ = 0;
  uint32_t durationMs_ = 0;
  uint32_t awayMs_ = 0;  // Время отсутствия во время напоминания

  uint32_t lastLookMs_ = 0;
  uint32_t lastMicroMs_ = 0;
  uint32_t lastActiveMs_ = 0;

  bool long1Done_ = false;
  bool long2Done_ = false;
  bool limitDone_ = false;

  RemindType postponed_ = RemindType::NONE;
  uint32_t postponeStartMs_ = 0;

  bool quiet_ = false;
  uint32_t quietStartMs_ = 0;

  uint8_t offered_ = 0;
  uint8_t taken_ = 0;
};
