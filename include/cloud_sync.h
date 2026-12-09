#pragma once

#include <cstddef>
#include <cstdint>

#include "config.h"

constexpr uint8_t MAX_COMMANDS_PER_SYNC = 8;

struct CloudSyncResponse {
  bool           ok;
  uint32_t       recommendedIntervalMs;
  uint8_t        commandCount;
  ControlCommand commands[MAX_COMMANDS_PER_SYNC];
};

class CommandDedupRing {
 public:
  bool contains(int32_t id) const;
  void remember(int32_t id);

 private:
  int32_t ids_[CLOUD_DEDUP_RING_SIZE] = {0};
  uint8_t writeIdx_                   = 0;
};

const char* sprayerModeToStr(SprayerMode mode);
bool        strToSprayerMode(const char* str, SprayerMode& outMode);
const char* hardwareEventTypeToStr(HardwareEventType type);

size_t buildSyncPayloadJson(const TelemetrySnapshot& tel,
                            const NetworkState& net,
                            const SprayerConfig& cfg,
                            bool localChanged,
                            const HardwareEvent* events,
                            uint8_t eventCount,
                            const CommandAck* acks,
                            uint8_t ackCount,
                            char* outBuf,
                            size_t outSize);

bool parseSyncResponseJson(const char* jsonBody, CloudSyncResponse& outResp);

uint32_t computeNextSyncDelayMs(bool lastOk,
                                uint32_t recommendedIntervalMs,
                                bool pumpOn,
                                bool hasPendingAcks,
                                uint8_t consecutiveFailures);

#ifdef ARDUINO
int cloudSyncPost(const char* serverBaseUrl,
                  const char* deviceKey,
                  const char* jsonBody,
                  size_t jsonLen,
                  CloudSyncResponse& outResp);
#endif
