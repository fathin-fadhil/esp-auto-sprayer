#include <cassert>
#include <cstdio>
#include <cstring>

#include "config.h"
#include "storage.h"

static void testDefaults() {
  SprayerConfig cfg = makeDefaultConfig();
  assert(cfg.version == CONFIG_VERSION);
  assert(cfg.mode == SprayerMode::OFF);
  assert(cfg.intervalDelaySec == 3600);
  assert(cfg.intervalActiveSec == 300);
  assert(cfg.scheduleCount == 1);
  assert(cfg.slots[0].hour == 7);
  assert(cfg.slots[0].minute == 0);
  assert(cfg.slots[0].activeSec == 300);
  assert(cfg.tzMode == TzMode::AUTO);
  assert(cfg.tzOffsetSec == DEFAULT_TZ_OFFSET_SEC);
  assert(cfg.wifiSetupSkipped == false);
  assert(cfg.wifiSsid[0] == '\0');
  assert(cfg.wifiPass[0] == '\0');
  assert(isConfigStructValid(cfg));
}

static void testSanitizeClamping() {
  SprayerConfig cfg = makeDefaultConfig();
  cfg.intervalDelaySec = 0;
  cfg.intervalActiveSec = 0;
  cfg.scheduleCount = 0;
  cfg.slots[0].hour = 25;
  cfg.slots[0].minute = 99;
  cfg.slots[0].activeSec = 0;
  cfg.slots[1].activeSec = 9999;
  cfg.tzOffsetSec = 99999;
  memset(cfg.wifiSsid, 'A', sizeof(cfg.wifiSsid));
  memset(cfg.wifiPass, 'B', sizeof(cfg.wifiPass));

  bool modified = sanitizeConfig(cfg);
  assert(modified);
  assert(cfg.intervalDelaySec == MIN_INTERVAL_DELAY_SEC);
  assert(cfg.intervalActiveSec == MIN_ACTIVE_SEC);
  assert(cfg.scheduleCount == 1);
  assert(cfg.slots[0].hour == 23);
  assert(cfg.slots[0].minute == 59);
  assert(cfg.slots[0].activeSec == MIN_ACTIVE_SEC);
  assert(cfg.slots[1].activeSec == MAX_ACTIVE_SEC);
  assert(cfg.tzOffsetSec == MAX_TZ_OFFSET_SEC);
  assert(cfg.wifiSsid[sizeof(cfg.wifiSsid) - 1] == '\0');
  assert(cfg.wifiPass[sizeof(cfg.wifiPass) - 1] == '\0');
  assert(isConfigStructValid(cfg));

  // Upper bounds
  cfg.intervalDelaySec = 9999999;
  cfg.scheduleCount = 9;
  cfg.tzOffsetSec = -99999;
  assert(sanitizeConfig(cfg));
  assert(cfg.intervalDelaySec == MAX_INTERVAL_DELAY_SEC);
  assert(cfg.scheduleCount == MAX_SCHEDULE_SLOTS);
  assert(cfg.tzOffsetSec == MIN_TZ_OFFSET_SEC);
  assert(isConfigStructValid(cfg));
}

static void testChecksumAndVersionRejection() {
  SprayerConfig cfg = makeDefaultConfig();
  assert(isConfigStructValid(cfg));

  // Flip 1 bit in payload
  cfg.intervalDelaySec ^= 1U;
  assert(!isConfigStructValid(cfg));

  // Restore and test bad version
  cfg = makeDefaultConfig();
  cfg.version = 0;
  cfg.checksum = computeConfigChecksum(cfg);
  assert(!isConfigStructValid(cfg));

  cfg.version = 99;
  cfg.checksum = computeConfigChecksum(cfg);
  assert(!isConfigStructValid(cfg));
}

static void testPartialMergesDoNotClobber() {
  SprayerConfig base = makeDefaultConfig();
  strncpy(base.wifiSsid, "FarmWiFi", sizeof(base.wifiSsid) - 1);
  strncpy(base.wifiPass, "secret123", sizeof(base.wifiPass) - 1);
  base.tzMode = TzMode::MANUAL;
  base.tzOffsetSec = 28800;
  base.mode = SprayerMode::OFF;
  base.intervalDelaySec = 3600;

  SprayerConfig sprayerEdit = makeDefaultConfig();
  sprayerEdit.mode = SprayerMode::INTERVAL;
  sprayerEdit.intervalDelaySec = 7200;
  sprayerEdit.intervalActiveSec = 90;
  sprayerEdit.scheduleCount = 2;
  sprayerEdit.slots[1] = {17, 30, 120};
  // sprayerEdit has empty Wi-Fi fields!

  SprayerConfig merged1 = base;
  mergeSprayerFields(merged1, sprayerEdit);
  assert(merged1.mode == SprayerMode::INTERVAL);
  assert(merged1.intervalDelaySec == 7200);
  assert(merged1.intervalActiveSec == 90);
  assert(merged1.scheduleCount == 2);
  assert(merged1.slots[1].hour == 17 && merged1.slots[1].minute == 30);
  assert(strcmp(merged1.wifiSsid, "FarmWiFi") == 0);
  assert(strcmp(merged1.wifiPass, "secret123") == 0);
  assert(merged1.tzMode == TzMode::MANUAL);
  assert(merged1.tzOffsetSec == 28800);

  SprayerConfig netEdit = makeDefaultConfig();
  strncpy(netEdit.wifiSsid, "NewNet", sizeof(netEdit.wifiSsid) - 1);
  strncpy(netEdit.wifiPass, "newpass", sizeof(netEdit.wifiPass) - 1);
  strncpy(netEdit.serverUrl, "https://example.vercel.app///", sizeof(netEdit.serverUrl) - 1);
  strncpy(netEdit.deviceKey, "my-secret-key", sizeof(netEdit.deviceKey) - 1);
  netEdit.wifiSetupSkipped = false;
  netEdit.tzMode = TzMode::AUTO;
  netEdit.tzOffsetSec = 25200;
  // netEdit has default OFF mode!

  SprayerConfig merged2 = merged1;
  mergeNetworkFields(merged2, netEdit);
  assert(strcmp(merged2.wifiSsid, "NewNet") == 0);
  assert(strcmp(merged2.wifiPass, "newpass") == 0);
  assert(strcmp(merged2.serverUrl, "https://example.vercel.app") == 0);
  assert(strcmp(merged2.deviceKey, "my-secret-key") == 0);
  assert(merged2.tzMode == TzMode::AUTO);
  assert(merged2.tzOffsetSec == 25200);
  assert(merged2.mode == SprayerMode::INTERVAL);
  assert(merged2.intervalDelaySec == 7200);
  assert(merged2.scheduleCount == 2);

  // Subsequent sprayer edit must NOT clobber serverUrl / deviceKey
  SprayerConfig merged3 = merged2;
  mergeSprayerFields(merged3, sprayerEdit);
  assert(strcmp(merged3.serverUrl, "https://example.vercel.app") == 0);
  assert(strcmp(merged3.deviceKey, "my-secret-key") == 0);
}

static void testChecksumIgnoresPoisonedPadding() {
  SprayerConfig poisoned;
  memset(&poisoned, 0xAA, sizeof(poisoned));
  SprayerConfig clean = makeDefaultConfig();
  mergeSprayerFields(poisoned, clean);
  mergeNetworkFields(poisoned, clean);
  assert(isConfigStructValid(poisoned));
  assert(computeConfigChecksum(poisoned) == computeConfigChecksum(clean));
}

int main() {
  testDefaults();
  testSanitizeClamping();
  testChecksumAndVersionRejection();
  testPartialMergesDoNotClobber();
  testChecksumIgnoresPoisonedPadding();
  printf("test_config_storage: ALL PASSED\n");
  return 0;
}
