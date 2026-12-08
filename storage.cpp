#include "storage.h"

#include <cstddef>
#include <cstring>

#ifdef ARDUINO
#include <Arduino.h>
#include <Preferences.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#endif

static void fnvUpdate(uint32_t& hash, const void* data, size_t len) {
  const uint8_t* p = reinterpret_cast<const uint8_t*>(data);
  for (size_t i = 0; i < len; ++i) {
    hash ^= static_cast<uint32_t>(p[i]);
    hash *= 16777619UL;
  }
}

uint32_t computeConfigChecksum(const SprayerConfig& cfg) {
  uint32_t hash = 2166136261UL;
  fnvUpdate(hash, &cfg.version, sizeof(cfg.version));
  fnvUpdate(hash, &cfg.mode, sizeof(cfg.mode));
  fnvUpdate(hash, &cfg.intervalDelaySec, sizeof(cfg.intervalDelaySec));
  fnvUpdate(hash, &cfg.intervalActiveSec, sizeof(cfg.intervalActiveSec));
  fnvUpdate(hash, &cfg.scheduleCount, sizeof(cfg.scheduleCount));
  for (uint8_t i = 0; i < MAX_SCHEDULE_SLOTS; ++i) {
    fnvUpdate(hash, &cfg.slots[i].hour, sizeof(cfg.slots[i].hour));
    fnvUpdate(hash, &cfg.slots[i].minute, sizeof(cfg.slots[i].minute));
    fnvUpdate(hash, &cfg.slots[i].activeSec, sizeof(cfg.slots[i].activeSec));
  }
  fnvUpdate(hash, cfg.wifiSsid, sizeof(cfg.wifiSsid));
  fnvUpdate(hash, cfg.wifiPass, sizeof(cfg.wifiPass));
  fnvUpdate(hash, &cfg.wifiSetupSkipped, sizeof(cfg.wifiSetupSkipped));
  fnvUpdate(hash, &cfg.tzMode, sizeof(cfg.tzMode));
  fnvUpdate(hash, &cfg.tzOffsetSec, sizeof(cfg.tzOffsetSec));
  return hash;
}

SprayerConfig makeDefaultConfig() {
  SprayerConfig cfg;
  memset(&cfg, 0, sizeof(cfg));
  cfg.version           = CONFIG_VERSION;
  cfg.mode              = SprayerMode::OFF;
  cfg.intervalDelaySec  = 3600;  // 1 hour
  cfg.intervalActiveSec = 300;   // 5 minutes
  cfg.scheduleCount     = 1;
  cfg.slots[0]          = {7, 0, 300};
  cfg.slots[1]          = {17, 0, 300};
  cfg.slots[2]          = {12, 0, 300};
  cfg.slots[3]          = {20, 0, 300};
  cfg.wifiSsid[0]       = '\0';
  cfg.wifiPass[0]       = '\0';
  cfg.wifiSetupSkipped  = false;
  cfg.tzMode            = TzMode::AUTO;
  cfg.tzOffsetSec       = DEFAULT_TZ_OFFSET_SEC;
  cfg.checksum          = computeConfigChecksum(cfg);
  return cfg;
}

bool sanitizeConfig(SprayerConfig& cfg) {
  bool modified = false;

  if (cfg.version != CONFIG_VERSION) {
    cfg.version = CONFIG_VERSION;
    modified = true;
  }

  uint8_t rawMode = static_cast<uint8_t>(cfg.mode);
  if (rawMode > static_cast<uint8_t>(SprayerMode::SCHEDULE)) {
    cfg.mode = SprayerMode::OFF;
    modified = true;
  }

  if (cfg.intervalDelaySec < MIN_INTERVAL_DELAY_SEC) {
    cfg.intervalDelaySec = MIN_INTERVAL_DELAY_SEC;
    modified = true;
  } else if (cfg.intervalDelaySec > MAX_INTERVAL_DELAY_SEC) {
    cfg.intervalDelaySec = MAX_INTERVAL_DELAY_SEC;
    modified = true;
  }

  if (cfg.intervalActiveSec < MIN_ACTIVE_SEC) {
    cfg.intervalActiveSec = MIN_ACTIVE_SEC;
    modified = true;
  } else if (cfg.intervalActiveSec > MAX_ACTIVE_SEC) {
    cfg.intervalActiveSec = MAX_ACTIVE_SEC;
    modified = true;
  }

  if (cfg.scheduleCount < 1) {
    cfg.scheduleCount = 1;
    modified = true;
  } else if (cfg.scheduleCount > MAX_SCHEDULE_SLOTS) {
    cfg.scheduleCount = MAX_SCHEDULE_SLOTS;
    modified = true;
  }

  for (uint8_t i = 0; i < MAX_SCHEDULE_SLOTS; ++i) {
    if (cfg.slots[i].hour > 23) {
      cfg.slots[i].hour = 23;
      modified = true;
    }
    if (cfg.slots[i].minute > 59) {
      cfg.slots[i].minute = 59;
      modified = true;
    }
    if (cfg.slots[i].activeSec < MIN_ACTIVE_SEC) {
      cfg.slots[i].activeSec = MIN_ACTIVE_SEC;
      modified = true;
    } else if (cfg.slots[i].activeSec > MAX_ACTIVE_SEC) {
      cfg.slots[i].activeSec = MAX_ACTIVE_SEC;
      modified = true;
    }
  }

  if (cfg.wifiSsid[sizeof(cfg.wifiSsid) - 1] != '\0') {
    cfg.wifiSsid[sizeof(cfg.wifiSsid) - 1] = '\0';
    modified = true;
  }
  if (cfg.wifiPass[sizeof(cfg.wifiPass) - 1] != '\0') {
    cfg.wifiPass[sizeof(cfg.wifiPass) - 1] = '\0';
    modified = true;
  }

  uint8_t rawTz = static_cast<uint8_t>(cfg.tzMode);
  if (rawTz > static_cast<uint8_t>(TzMode::MANUAL)) {
    cfg.tzMode = TzMode::AUTO;
    modified = true;
  }

  if (cfg.tzOffsetSec < MIN_TZ_OFFSET_SEC) {
    cfg.tzOffsetSec = MIN_TZ_OFFSET_SEC;
    modified = true;
  } else if (cfg.tzOffsetSec > MAX_TZ_OFFSET_SEC) {
    cfg.tzOffsetSec = MAX_TZ_OFFSET_SEC;
    modified = true;
  }

  uint32_t expected = computeConfigChecksum(cfg);
  if (cfg.checksum != expected) {
    cfg.checksum = expected;
    modified = true;
  }

  return modified;
}

bool isConfigStructValid(const SprayerConfig& cfg) {
  if (cfg.version != CONFIG_VERSION) return false;
  return cfg.checksum == computeConfigChecksum(cfg);
}

void mergeSprayerFields(SprayerConfig& dst, const SprayerConfig& src) {
  dst.mode              = src.mode;
  dst.intervalDelaySec  = src.intervalDelaySec;
  dst.intervalActiveSec = src.intervalActiveSec;
  dst.scheduleCount     = src.scheduleCount;
  memcpy(dst.slots, src.slots, sizeof(dst.slots));
  sanitizeConfig(dst);
}

void mergeNetworkFields(SprayerConfig& dst, const SprayerConfig& src) {
  memcpy(dst.wifiSsid, src.wifiSsid, sizeof(dst.wifiSsid));
  memcpy(dst.wifiPass, src.wifiPass, sizeof(dst.wifiPass));
  dst.wifiSsid[sizeof(dst.wifiSsid) - 1] = '\0';
  dst.wifiPass[sizeof(dst.wifiPass) - 1] = '\0';
  dst.wifiSetupSkipped = src.wifiSetupSkipped;
  dst.tzMode           = src.tzMode;
  dst.tzOffsetSec      = src.tzOffsetSec;
  sanitizeConfig(dst);
}

#ifdef ARDUINO

static SemaphoreHandle_t sNvsMutex = nullptr;
static constexpr const char* NVS_NAMESPACE = "sprayer";
static constexpr const char* NVS_KEY_BLOB  = "cfg_blob";

void storageInit() {
  if (sNvsMutex == nullptr) {
    sNvsMutex = xSemaphoreCreateMutex();
  }
}

static bool loadUnlocked(SprayerConfig& outCfg) {
  Preferences prefs;
  if (!prefs.begin(NVS_NAMESPACE, true)) {
    outCfg = makeDefaultConfig();
    return false;
  }

  SprayerConfig loaded;
  memset(&loaded, 0, sizeof(loaded));
  size_t len = prefs.getBytesLength(NVS_KEY_BLOB);
  bool ok = false;
  if (len == sizeof(SprayerConfig)) {
    size_t readBytes = prefs.getBytes(NVS_KEY_BLOB, &loaded, sizeof(SprayerConfig));
    if (readBytes == sizeof(SprayerConfig) && isConfigStructValid(loaded)) {
      sanitizeConfig(loaded);
      outCfg = loaded;
      ok = true;
    }
  }
  prefs.end();

  if (!ok) {
    outCfg = makeDefaultConfig();
  }
  return ok;
}

static bool saveUnlocked(const SprayerConfig& cfg) {
  SprayerConfig copy = cfg;
  sanitizeConfig(copy);

  Preferences prefs;
  if (!prefs.begin(NVS_NAMESPACE, false)) {
    return false;
  }
  size_t written = prefs.putBytes(NVS_KEY_BLOB, &copy, sizeof(SprayerConfig));
  prefs.end();
  return (written == sizeof(SprayerConfig));
}

bool storageLoadConfig(SprayerConfig& outCfg) {
  if (sNvsMutex != nullptr && xSemaphoreTake(sNvsMutex, pdMS_TO_TICKS(200)) == pdTRUE) {
    bool ok = loadUnlocked(outCfg);
    xSemaphoreGive(sNvsMutex);
    return ok;
  }
  outCfg = makeDefaultConfig();
  return false;
}

bool storageSaveConfig(const SprayerConfig& cfg) {
  if (sNvsMutex != nullptr && xSemaphoreTake(sNvsMutex, pdMS_TO_TICKS(200)) == pdTRUE) {
    bool ok = saveUnlocked(cfg);
    xSemaphoreGive(sNvsMutex);
    return ok;
  }
  return false;
}

bool storageUpdateSprayerConfig(const SprayerConfig& src) {
  if (sNvsMutex != nullptr && xSemaphoreTake(sNvsMutex, pdMS_TO_TICKS(200)) == pdTRUE) {
    SprayerConfig current;
    memset(&current, 0, sizeof(current));
    loadUnlocked(current);
    mergeSprayerFields(current, src);
    bool ok = saveUnlocked(current);
    xSemaphoreGive(sNvsMutex);
    return ok;
  }
  return false;
}

bool storageUpdateNetworkConfig(const SprayerConfig& src) {
  if (sNvsMutex != nullptr && xSemaphoreTake(sNvsMutex, pdMS_TO_TICKS(200)) == pdTRUE) {
    SprayerConfig current;
    memset(&current, 0, sizeof(current));
    loadUnlocked(current);
    mergeNetworkFields(current, src);
    bool ok = saveUnlocked(current);
    xSemaphoreGive(sNvsMutex);
    return ok;
  }
  return false;
}

#endif  // ARDUINO
