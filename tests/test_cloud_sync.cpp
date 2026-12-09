#include <ArduinoJson.h>
#include <cassert>
#include <cstdio>
#include <cstring>

#include "cloud_sync.h"
#include "storage.h"

static void testBuildSyncPayloadMatchesZodContract() {
  TelemetrySnapshot tel{};
  tel.tempC            = 29.4f;
  tel.tempValid        = true;
  tel.tempInitDone     = true;
  tel.waterLow         = false;
  tel.pumpOn           = true;
  tel.mode             = SprayerMode::INTERVAL;
  tel.sprayingActive   = true;
  tel.manualActive     = false;
  tel.remainingSec     = 180;
  tel.manualElapsedSec = 0;
  tel.nextSlotIndex    = -1;
  tel.uptimeSec        = 45210;
  tel.epochTime        = 1796784000;

  NetworkState net{};
  net.wifiConnected = true;
  net.timeSynced    = true;
  strcpy(net.ssid, "KebunWiFi");
  strcpy(net.ipStr, "192.168.1.42");
  strcpy(net.tzLabel, "WIB+07");
  net.tzOffsetSec = 25200;

  SprayerConfig cfg = makeDefaultConfig();
  cfg.mode              = SprayerMode::INTERVAL;
  cfg.intervalDelaySec  = 3600;
  cfg.intervalActiveSec = 300;
  cfg.scheduleCount     = 2;
  sanitizeConfig(cfg);

  HardwareEvent events[1] = {{HardwareEventType::AUTO_STARTED, 45100}};
  CommandAck acks[1]      = {{42, true, "OK"}};

  char out[1536];
  size_t len = buildSyncPayloadJson(tel, net, cfg, true, events, 1, acks, 1, out, sizeof(out));
  assert(len > 0 && len < 1228);

  JsonDocument doc;
  assert(deserializeJson(doc, out) == DeserializationError::Ok);
  assert(strcmp(doc["deviceId"] | "", "SPRAYER-01") == 0);
  assert(strcmp(doc["firmwareVersion"] | "", "2.0.0") == 0);
  assert(doc["telemetry"]["tempValid"] == true);
  assert(doc["telemetry"]["pumpOn"] == true);
  assert(strcmp(doc["telemetry"]["mode"] | "", "INTERVAL") == 0);
  assert(doc["telemetry"]["nextSlotIndex"] == -1);
  assert(doc["config"]["slots"].size() == 4);
  assert(doc["config"]["localChanged"] == true);
  assert(doc["events"].size() == 1);
  assert(strcmp(doc["events"][0]["type"] | "", "AUTO_STARTED") == 0);
  assert(doc["commandAcks"].size() == 1);
  assert(doc["commandAcks"][0]["id"] == 42);
  assert(strcmp(doc["commandAcks"][0]["status"] | "", "ACKED") == 0);

  // Invalid temperature must serialize as JSON null
  tel.tempValid = false;
  tel.tempC     = -127.0f;
  len = buildSyncPayloadJson(tel, net, cfg, false, nullptr, 0, nullptr, 0, out, sizeof(out));
  assert(len > 0);
  doc.clear();
  assert(deserializeJson(doc, out) == DeserializationError::Ok);
  assert(doc["telemetry"]["tempC"].isNull());
  assert(doc["telemetry"]["tempValid"] == false);
}

static void testParseSyncResponseCommands() {
  const char* resp =
      R"({"ok":true,"serverTime":1796784000,"recommendedIntervalMs":2000,"commands":[)"
      R"({"id":10,"type":"START_MANUAL","payload":{}},)"
      R"({"id":11,"type":"STOP_MANUAL","payload":{}},)"
      R"({"id":12,"type":"EMERGENCY_STOP","payload":{}},)"
      R"({"id":13,"type":"SET_MODE","payload":{"mode":"SCHEDULE"}},)"
      R"({"id":14,"type":"UPDATE_CONFIG","payload":{"mode":"INTERVAL","intervalDelaySec":7200,"intervalActiveSec":120,"scheduleCount":2,"slots":[)"
      R"({"hour":6,"minute":30,"activeSec":60},{"hour":18,"minute":0,"activeSec":90},{"hour":12,"minute":0,"activeSec":300},{"hour":20,"minute":0,"activeSec":300}]}}]})";

  CloudSyncResponse parsed{};
  assert(parseSyncResponseJson(resp, parsed));
  assert(parsed.ok == true);
  assert(parsed.recommendedIntervalMs == 2000);
  assert(parsed.commandCount == 5);
  assert(parsed.commands[0].type == ControlCmdType::SET_MANUAL_PUMP && parsed.commands[0].boolArg == true && parsed.commands[0].cmdId == 10);
  assert(parsed.commands[1].type == ControlCmdType::SET_MANUAL_PUMP && parsed.commands[1].boolArg == false && parsed.commands[1].cmdId == 11);
  assert(parsed.commands[2].type == ControlCmdType::EMERGENCY_STOP && parsed.commands[2].cmdId == 12);
  assert(parsed.commands[3].type == ControlCmdType::SET_MODE && parsed.commands[3].modeArg == SprayerMode::SCHEDULE && parsed.commands[3].cmdId == 13);
  assert(parsed.commands[4].type == ControlCmdType::APPLY_CONFIG && parsed.commands[4].cmdId == 14);
  assert(parsed.commands[4].configArg.intervalDelaySec == 7200);
  assert(parsed.commands[4].configArg.intervalActiveSec == 120);
  assert(parsed.commands[4].configArg.slots[0].hour == 6 && parsed.commands[4].configArg.slots[0].minute == 30);

  // Malformed JSON rejected
  assert(!parseSyncResponseJson("{bad json", parsed));
}

static void testCommandDedupRingAndBackoff() {
  CommandDedupRing dedup;
  assert(!dedup.contains(100));
  dedup.remember(100);
  assert(dedup.contains(100));

  for (int32_t i = 1; i <= 8; ++i) {
    dedup.remember(200 + i);
  }
  assert(!dedup.contains(100));  // evicted after 8 newer IDs
  assert(dedup.contains(201));
  assert(dedup.contains(208));

  // Backoff progression: 5s -> 10s -> 20s -> 30s -> 30s
  assert(computeNextSyncDelayMs(true, 5000, false, false, 0) == 5000);
  assert(computeNextSyncDelayMs(true, 5000, true, false, 0) == 2000);
  assert(computeNextSyncDelayMs(true, 5000, false, true, 0) == 2000);
  assert(computeNextSyncDelayMs(false, 5000, false, false, 1) == 5000);
  assert(computeNextSyncDelayMs(false, 5000, false, false, 2) == 10000);
  assert(computeNextSyncDelayMs(false, 5000, false, false, 3) == 20000);
  assert(computeNextSyncDelayMs(false, 5000, false, false, 4) == 30000);
  assert(computeNextSyncDelayMs(false, 5000, false, false, 9) == 30000);
}

int main() {
  testBuildSyncPayloadMatchesZodContract();
  testParseSyncResponseCommands();
  testCommandDedupRingAndBackoff();
  printf("test_cloud_sync: ALL PASSED\n");
  return 0;
}
