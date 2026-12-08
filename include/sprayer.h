#pragma once

#include <cstdint>
#include <ctime>

#include "config.h"

enum class SprayerEvent : uint8_t {
  NONE = 0,
  AUTO_STARTED,
  AUTO_FINISHED,
  MANUAL_STARTED,
  MANUAL_STOPPED,
  ABORTED_WATER_LOW,
  BLOCKED_WATER_LOW,
  EMERGENCY_STOPPED
};

class SprayerEngine {
 public:
  void init(const SprayerConfig& cfg, uint64_t nowSec);
  void applyConfig(const SprayerConfig& cfg, uint64_t nowSec);
  void setMode(SprayerMode mode, uint64_t nowSec);
  void setSetupModeActive(bool active, uint64_t nowSec);
  void setMenuActive(bool active);

  SprayerEvent startManualSpray(bool waterLow, uint64_t nowSec);
  SprayerEvent stopManualSpray(uint64_t nowSec);
  SprayerEvent emergencyStop(uint64_t nowSec);
  SprayerEvent tick(uint64_t nowSec, bool waterLow, bool timeSynced, const struct tm* localNow);

  bool     isPumpOn() const { return autoSpraying_ || manualActive_; }
  bool     isManualActive() const { return manualActive_; }
  bool     isAutoSpraying() const { return autoSpraying_; }
  uint32_t getRemainingSec(uint64_t nowSec) const;
  uint32_t getManualElapsedSec(uint64_t nowSec) const;
  int8_t   findNextScheduleSlot(bool timeSynced, const struct tm* localNow) const;

  bool consumeConfigDirty();
  const SprayerConfig& getConfig() const { return cfg_; }

  TelemetrySnapshot buildTelemetry(float tempC,
                                   bool tempValid,
                                   bool tempInitDone,
                                   bool waterLow,
                                   uint64_t nowSec,
                                   int64_t epochTime,
                                   bool timeSynced,
                                   const struct tm* localNow) const;

 private:
  void resetIntervalCountdown(uint64_t nowSec);

  SprayerConfig cfg_{};
  bool          autoSpraying_     = false;
  bool          manualActive_     = false;
  bool          setupModeActive_  = false;
  bool          menuActive_       = false;
  bool          configDirty_      = false;
  uint64_t      nextIntervalAt_   = 0;
  uint64_t      sprayEndAt_       = 0;
  uint64_t      manualStartAt_    = 0;
  int32_t       lastTriggeredDayKey_[MAX_SCHEDULE_SLOTS] = {0, 0, 0, 0};
};
