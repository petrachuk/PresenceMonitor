/*
  Storage.h — хранение данных дня в EEPROM.

  Запись идёт по кругу в SLOT_COUNT ячеек. Это уменьшает износ EEPROM
  в SLOT_COUNT раз. Каждая запись имеет номер (seq) и контрольную сумму.
  При чтении устройство выбирает исправную запись с наибольшим номером.

  Запись в EEPROM останавливает главный цикл примерно на 3,3 мс на байт
  (до 50 мс на запись). Дисплей в это время работает (прерывание).
*/
#pragma once

#include <stddef.h>
#include <EEPROM.h>
#include "Config.h"

// Данные дня, которые устройство хранит в EEPROM.
struct DayData {
  uint32_t totalSitMs = 0;    // Время сидения за день
  uint16_t dayStamp = 0;      // Номер дня (Rtc.h). 0 = дата неизвестна
  uint8_t breaksOffered = 0;  // Напоминания за день
  uint8_t breaksTaken = 0;    // Сделанные перерывы за день

  bool operator==(const DayData& other) const {
    return totalSitMs == other.totalSitMs && dayStamp == other.dayStamp
           && breaksOffered == other.breaksOffered && breaksTaken == other.breaksTaken;
  }
};

class Storage {
public:
  // Читает последние сохранённые данные.
  // Возвращает false, если исправной записи нет.
  bool load(DayData& data) {
    bool found = false;
    Record best{};

    for (uint8_t slot = 0; slot < SLOT_COUNT; slot++) {
      Record record{};
      EEPROM.get(slotAddress(slot), record);
      if (!isValid(record)) continue;
      if (!found || record.seq > best.seq) {
        best = record;
        slot_ = slot;
        found = true;
      }
    }
    if (!found) return false;

    seq_ = best.seq;
    saved_.totalSitMs = best.totalSitMs;
    saved_.dayStamp = best.dayStamp;
    saved_.breaksOffered = best.breaksOffered;
    saved_.breaksTaken = best.breaksTaken;
    data = saved_;
    return true;
  }

  // Сохраняет данные. Ничего не делает, если данные не изменились.
  void save(const DayData& data) {
    if (data == saved_) return;

    Record record{};
    record.magic = MAGIC;
    record.version = VERSION;
    record.seq = seq_ + 1;
    record.totalSitMs = data.totalSitMs;
    record.dayStamp = data.dayStamp;
    record.breaksOffered = data.breaksOffered;
    record.breaksTaken = data.breaksTaken;
    record.crc = crc8((const uint8_t*)&record, offsetof(Record, crc));

    slot_ = (uint8_t)((slot_ + 1) % SLOT_COUNT);
    EEPROM.put(slotAddress(slot_), record);  // put() пишет только изменённые байты

    seq_ = record.seq;
    saved_ = data;
  }

private:
  static constexpr uint8_t MAGIC = 0xC3;
  static constexpr uint8_t VERSION = 3;  // Увеличьте при изменении Record
  static constexpr uint8_t SLOT_COUNT = 8;
  static constexpr uint16_t BASE_ADDRESS = 0;

  struct __attribute__((packed)) Record {
    uint8_t magic;
    uint8_t version;
    uint32_t seq;
    uint32_t totalSitMs;
    uint16_t dayStamp;
    uint8_t breaksOffered;
    uint8_t breaksTaken;
    uint8_t crc;  // Должно быть последним полем
  };

  static uint16_t slotAddress(uint8_t slot) {
    return (uint16_t)(BASE_ADDRESS + slot * sizeof(Record));
  }

  static bool isValid(const Record& record) {
    if (record.magic != MAGIC || record.version != VERSION) return false;
    return record.crc == crc8((const uint8_t*)&record, offsetof(Record, crc));
  }

  // CRC-8, полином 0x07.
  static uint8_t crc8(const uint8_t* data, uint8_t length) {
    uint8_t crc = 0;
    for (uint8_t i = 0; i < length; i++) {
      crc ^= data[i];
      for (uint8_t bit = 0; bit < 8; bit++) {
        crc = (crc & 0x80) ? (uint8_t)((crc << 1) ^ 0x07) : (uint8_t)(crc << 1);
      }
    }
    return crc;
  }

  uint8_t slot_ = SLOT_COUNT - 1;  // Первая запись идёт в ячейку 0
  uint32_t seq_ = 0;
  DayData saved_;
};
