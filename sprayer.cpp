#include "sprayer.h"

#include <cstring>

#include "storage.h"

static int32_t makeDayKey(const struct tm* localNow) {
  int32_t year  = localNow->tm_year + 1900;
  int32_t month = localNow->tm_mon + 1;
  int32_t day   = localNow->tm_mday;
  return year * 10000 + month * 100 + day;
}

void SprayerEngine::resetIntervalCountdown(uint64_t nowSec) {
  nextIntervalAt_ = nowSec + static_cast<uint64_t>(cfg_.intervalDelaySec);
}

void SprayerEngine::init(const SprayerConfig& cfg, uint64_t nowSec) {
  cfg_ = cfg;
  sanitizeConfig(cfg_);
  autoSpraying_    = false;
  manualActive_    = false;
  setupModeActive_ = false;
  menuActive_      = false;
  configDirty_     = false;
  sprayEndAt_      = 0;
  manualStartAt_   = 0;
  memset(lastTriggeredDayKey_, 0, sizeof(lastTriggeredDayKey_));
  resetIntervalCountdown(nowSec);
}

void SprayerEngine::applyConfig(const SprayerConfig& cfg, uint64_t nowSec) {
  SprayerConfig clean = cfg;
  sanitizeConfig(clean);
  mergeSprayerFields(cfg_, clean);
  autoSpraying_ = false;
  sprayEndAt_   = 0;
  memset(lastTriggeredDayKey_, 0, sizeof(lastTriggeredDayKey_));
  resetIntervalCountdown(nowSec);
}

void SprayerEngine::setMode(SprayerMode mode, uint64_t nowSec) {
  cfg_.mode     = mode;
  sanitizeConfig(cfg_);
  autoSpraying_ = false;
  sprayEndAt_   = 0;
  resetIntervalCountdown(nowSec);
}

void SprayerEngine::setSetupModeActive(bool active, uint64_t nowSec) {
  if (active == setupModeActive_) return;
  setupModeActive_ = active;
  if (active) {
    autoSpraying_ = false;
    manualActive_ = false;
    sprayEndAt_   = 0;
  } else {
    resetIntervalCountdown(nowSec);
  }
}

void SprayerEngine::setMenuActive(bool active) {
  menuActive_ = active;
}

SprayerEvent SprayerEngine::startManualSpray(bool waterLow, uint64_t nowSec) {
  if (waterLow || setupModeActive_) {
    return SprayerEvent::BLOCKED_WATER_LOW;
  }
  autoSpraying_  = false;
  sprayEndAt_    = 0;
  manualActive_  = true;
  manualStartAt_ = nowSec;
  return SprayerEvent::MANUAL_STARTED;
}

SprayerEvent SprayerEngine::stopManualSpray(uint64_t nowSec) {
  if (!manualActive_) {
    return SprayerEvent::NONE;
  }
  manualActive_ = false;
  resetIntervalCountdown(nowSec);
  return SprayerEvent::MANUAL_STOPPED;
}

SprayerEvent SprayerEngine::emergencyStop(uint64_t nowSec) {
  if (!isPumpOn()) {
    return SprayerEvent::NONE;
  }
  autoSpraying_ = false;
  manualActive_ = false;
  sprayEndAt_   = 0;
  cfg_.mode     = SprayerMode::OFF;
  sanitizeConfig(cfg_);
  configDirty_  = true;
  resetIntervalCountdown(nowSec);
  return SprayerEvent::EMERGENCY_STOPPED;
}

SprayerEvent SprayerEngine::tick(uint64_t nowSec,
                                 bool waterLow,
                                 bool timeSynced,
                                 const struct tm* localNow) {
  // 1. Setup Mode forces pump OFF and pauses all automatic logic
  if (setupModeActive_) {
    autoSpraying_ = false;
    manualActive_ = false;
    return SprayerEvent::NONE;
  }

  // 2. Strict dry-run interlock for active sprays
  if (waterLow && isPumpOn()) {
    autoSpraying_ = false;
    manualActive_ = false;
    sprayEndAt_   = 0;
    resetIntervalCountdown(nowSec);
    return SprayerEvent::ABORTED_WATER_LOW;
  }

  // 3. Manual spray active
  if (manualActive_) {
    if (nowSec >= manualStartAt_ + MANUAL_MAX_SEC) {
      manualActive_ = false;
      resetIntervalCountdown(nowSec);
      return SprayerEvent::MANUAL_STOPPED;
    }
    return SprayerEvent::NONE;
  }

  // 4. Auto spray active
  if (autoSpraying_) {
    if (nowSec >= sprayEndAt_) {
      autoSpraying_ = false;
      sprayEndAt_   = 0;
      resetIntervalCountdown(nowSec);
      return SprayerEvent::AUTO_FINISHED;
    }
    return SprayerEvent::NONE;
  }

  // 5. Do not start new automatic sprays while operator is navigating menus
  if (menuActive_) {
    return SprayerEvent::NONE;
  }

  // 6. Mode-specific trigger logic
  if (cfg_.mode == SprayerMode::INTERVAL) {
    if (nowSec >= nextIntervalAt_) {
      if (waterLow) {
        resetIntervalCountdown(nowSec);
        return SprayerEvent::BLOCKED_WATER_LOW;
      }
      autoSpraying_ = true;
      sprayEndAt_   = nowSec + static_cast<uint64_t>(cfg_.intervalActiveSec);
      return SprayerEvent::AUTO_STARTED;
    }
  } else if (cfg_.mode == SprayerMode::SCHEDULE) {
    if (!timeSynced || localNow == nullptr) {
      return SprayerEvent::NONE;
    }
    int32_t dayKey = makeDayKey(localNow);
    for (uint8_t i = 0; i < cfg_.scheduleCount && i < MAX_SCHEDULE_SLOTS; ++i) {
      const ScheduleSlot& slot = cfg_.slots[i];
      if (localNow->tm_hour == slot.hour && localNow->tm_min == slot.minute) {
        if (lastTriggeredDayKey_[i] == dayKey) {
          continue;
        }
        lastTriggeredDayKey_[i] = dayKey;
        if (waterLow) {
          return SprayerEvent::BLOCKED_WATER_LOW;
        }
        autoSpraying_ = true;
        sprayEndAt_   = nowSec + static_cast<uint64_t>(slot.activeSec);
        return SprayerEvent::AUTO_STARTED;
      }
    }
  }

  return SprayerEvent::NONE;
}

uint32_t SprayerEngine::getRemainingSec(uint64_t nowSec) const {
  if (autoSpraying_) {
    return (sprayEndAt_ > nowSec) ? static_cast<uint32_t>(sprayEndAt_ - nowSec) : 0;
  }
  if (cfg_.mode == SprayerMode::INTERVAL && !manualActive_ && !setupModeActive_) {
    return (nextIntervalAt_ > nowSec) ? static_cast<uint32_t>(nextIntervalAt_ - nowSec) : 0;
  }
  return 0;
}

uint32_t SprayerEngine::getManualElapsedSec(uint64_t nowSec) const {
  if (!manualActive_ || nowSec < manualStartAt_) return 0;
  return static_cast<uint32_t>(nowSec - manualStartAt_);
}

int8_t SprayerEngine::findNextScheduleSlot(bool timeSynced, const struct tm* localNow) const {
  if (!timeSynced || localNow == nullptr || cfg_.scheduleCount == 0) {
    return -1;
  }
  int nowMin      = localNow->tm_hour * 60 + localNow->tm_min;
  int bestDelta   = 24 * 60 + 1;
  int8_t bestIdx  = 0;

  for (uint8_t i = 0; i < cfg_.scheduleCount && i < MAX_SCHEDULE_SLOTS; ++i) {
    int slotMin = static_cast<int>(cfg_.slots[i].hour) * 60 + static_cast<int>(cfg_.slots[i].minute);
    int delta   = slotMin - nowMin;
    if (delta <= 0) {
      delta += 24 * 60;  // Next occurrence is tomorrow
    }
    if (delta < bestDelta) {
      bestDelta = delta;
      bestIdx   = static_cast<int8_t>(i);
    }
  }
  return bestIdx;
}

bool SprayerEngine::consumeConfigDirty() {
  bool dirty   = configDirty_;
  configDirty_ = false;
  return dirty;
}

TelemetrySnapshot SprayerEngine::buildTelemetry(float tempC,
                                                bool tempValid,
                                                bool tempInitDone,
                                                bool waterLow,
                                                uint64_t nowSec,
                                                int64_t epochTime,
                                                bool timeSynced,
                                                const struct tm* localNow) const {
  TelemetrySnapshot snap{};
  snap.tempC            = tempC;
  snap.tempValid        = tempValid;
  snap.tempInitDone     = tempInitDone;
  snap.waterLow         = waterLow;
  snap.pumpOn           = isPumpOn();
  snap.mode             = cfg_.mode;
  snap.sprayingActive   = autoSpraying_;
  snap.manualActive     = manualActive_;
  snap.remainingSec     = getRemainingSec(nowSec);
  snap.manualElapsedSec = getManualElapsedSec(nowSec);
  snap.nextSlotIndex    = findNextScheduleSlot(timeSynced, localNow);
  snap.uptimeSec        = nowSec;
  snap.epochTime        = epochTime;
  return snap;
}
