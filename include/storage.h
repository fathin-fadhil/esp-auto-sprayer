#pragma once

#include "config.h"

// Pure config helpers (host-testable, zero Arduino dependency)
SprayerConfig makeDefaultConfig();
uint32_t computeConfigChecksum(const SprayerConfig& cfg);
bool sanitizeConfig(SprayerConfig& cfg);
bool isConfigStructValid(const SprayerConfig& cfg);
void mergeSprayerFields(SprayerConfig& dst, const SprayerConfig& src);
void mergeNetworkFields(SprayerConfig& dst, const SprayerConfig& src);

#ifdef ARDUINO
void storageInit();
bool storageLoadConfig(SprayerConfig& outCfg);
bool storageSaveConfig(const SprayerConfig& cfg);
bool storageUpdateSprayerConfig(const SprayerConfig& src);
bool storageUpdateNetworkConfig(const SprayerConfig& src);
#endif
