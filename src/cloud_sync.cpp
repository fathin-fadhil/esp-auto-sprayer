#include "cloud_sync.h"

#include <ArduinoJson.h>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "storage.h"

#ifdef ARDUINO
#include <Arduino.h>
#include <HTTPClient.h>
#include <WiFiClient.h>
#include <WiFiClientSecure.h>
#endif

// ============================================================================
// Pure Protocol Helpers (Host-Testable)
// ============================================================================
bool CommandDedupRing::contains(int32_t id) const {
  if (id <= 0) return false;
  for (uint8_t i = 0; i < CLOUD_DEDUP_RING_SIZE; ++i) {
    if (ids_[i] == id) return true;
  }
  return false;
}

void CommandDedupRing::remember(int32_t id) {
  if (id <= 0 || contains(id)) return;
  ids_[writeIdx_] = id;
  writeIdx_       = static_cast<uint8_t>((writeIdx_ + 1) % CLOUD_DEDUP_RING_SIZE);
}

const char* sprayerModeToStr(SprayerMode mode) {
  switch (mode) {
    case SprayerMode::INTERVAL: return "INTERVAL";
    case SprayerMode::SCHEDULE: return "SCHEDULE";
    case SprayerMode::OFF:
    default:                    return "OFF";
  }
}

bool strToSprayerMode(const char* str, SprayerMode& outMode) {
  if (str == nullptr) return false;
  if (strcmp(str, "OFF") == 0) {
    outMode = SprayerMode::OFF;
    return true;
  }
  if (strcmp(str, "INTERVAL") == 0) {
    outMode = SprayerMode::INTERVAL;
    return true;
  }
  if (strcmp(str, "SCHEDULE") == 0) {
    outMode = SprayerMode::SCHEDULE;
    return true;
  }
  return false;
}

const char* hardwareEventTypeToStr(HardwareEventType type) {
  switch (type) {
    case HardwareEventType::AUTO_STARTED:         return "AUTO_STARTED";
    case HardwareEventType::AUTO_FINISHED:        return "AUTO_FINISHED";
    case HardwareEventType::MANUAL_STARTED:       return "MANUAL_STARTED";
    case HardwareEventType::MANUAL_STOPPED:       return "MANUAL_STOPPED";
    case HardwareEventType::ABORTED_WATER_LOW:    return "ABORTED_WATER_LOW";
    case HardwareEventType::BLOCKED_WATER_LOW:    return "BLOCKED_WATER_LOW";
    case HardwareEventType::EMERGENCY_STOPPED:    return "EMERGENCY_STOPPED";
    case HardwareEventType::LOCAL_CONFIG_CHANGED: return "LOCAL_CONFIG_CHANGED";
    case HardwareEventType::NONE:
    default:                                      return nullptr;
  }
}

size_t buildSyncPayloadJson(const TelemetrySnapshot& tel,
                            const NetworkState& net,
                            const SprayerConfig& cfg,
                            bool localChanged,
                            const HardwareEvent* events,
                            uint8_t eventCount,
                            const CommandAck* acks,
                            uint8_t ackCount,
                            char* outBuf,
                            size_t outSize) {
  if (outBuf == nullptr || outSize == 0) return 0;

  JsonDocument doc;
  doc["deviceId"]        = DEVICE_ID;
  doc["firmwareVersion"] = FIRMWARE_VERSION;

  JsonObject t = doc["telemetry"].to<JsonObject>();
  if (tel.tempValid && !std::isnan(tel.tempC) && tel.tempC >= -55.0f && tel.tempC <= 125.0f) {
    t["tempC"] = std::round(tel.tempC * 10.0f) / 10.0f;
  } else {
    t["tempC"] = nullptr;
  }
  t["tempValid"]        = tel.tempValid;
  t["waterLow"]         = tel.waterLow;
  t["pumpOn"]           = tel.pumpOn;
  t["sprayingActive"]   = tel.sprayingActive;
  t["manualActive"]     = tel.manualActive;
  t["mode"]             = sprayerModeToStr(tel.mode);
  t["remainingSec"]     = tel.remainingSec;
  t["manualElapsedSec"] = tel.manualElapsedSec;
  t["nextSlotIndex"]    = tel.nextSlotIndex;
  t["uptimeSec"]        = tel.uptimeSec;
  if (tel.epochTime >= 0) {
    t["epochTime"] = tel.epochTime;
  }

  JsonObject n = doc["network"].to<JsonObject>();
  n["ssid"]        = net.ssid;
  n["ip"]          = net.ipStr;
  n["tzLabel"]     = net.tzLabel;
  n["tzOffsetSec"] = net.tzOffsetSec;
  n["timeSynced"]  = net.timeSynced;

  JsonObject c = doc["config"].to<JsonObject>();
  c["mode"]              = sprayerModeToStr(cfg.mode);
  c["intervalDelaySec"]  = cfg.intervalDelaySec;
  c["intervalActiveSec"] = cfg.intervalActiveSec;
  c["scheduleCount"]     = cfg.scheduleCount;

  JsonArray slots = c["slots"].to<JsonArray>();
  for (uint8_t i = 0; i < MAX_SCHEDULE_SLOTS; ++i) {
    JsonObject sl = slots.add<JsonObject>();
    sl["hour"]      = cfg.slots[i].hour;
    sl["minute"]    = cfg.slots[i].minute;
    sl["activeSec"] = cfg.slots[i].activeSec;
  }

  char hexBuf[12];
  snprintf(hexBuf, sizeof(hexBuf), "%08lx", static_cast<unsigned long>(cfg.checksum));
  c["checksum"]     = hexBuf;
  c["localChanged"] = localChanged;

  JsonArray evArr = doc["events"].to<JsonArray>();
  if (events != nullptr) {
    for (uint8_t i = 0; i < eventCount; ++i) {
      const char* name = hardwareEventTypeToStr(events[i].type);
      if (name == nullptr) continue;
      JsonObject ev = evArr.add<JsonObject>();
      ev["type"]      = name;
      ev["uptimeSec"] = events[i].uptimeSec;
    }
  }

  JsonArray ackArr = doc["commandAcks"].to<JsonArray>();
  if (acks != nullptr) {
    for (uint8_t i = 0; i < ackCount; ++i) {
      if (acks[i].id <= 0) continue;
      JsonObject ak = ackArr.add<JsonObject>();
      ak["id"]      = acks[i].id;
      ak["status"]  = acks[i].acked ? "ACKED" : "REJECTED";
      if (acks[i].message[0] != '\0') {
        ak["message"] = acks[i].message;
      }
    }
  }

  size_t needed = measureJson(doc);
  if (needed + 1 > outSize) {
    outBuf[0] = '\0';
    return 0;
  }
  size_t written = serializeJson(doc, outBuf, outSize);
  outBuf[written] = '\0';
  return written;
}

bool parseSyncResponseJson(const char* jsonBody, CloudSyncResponse& outResp) {
  memset(&outResp, 0, sizeof(outResp));
  outResp.recommendedIntervalMs = CLOUD_SYNC_IDLE_MS;

  if (jsonBody == nullptr || jsonBody[0] == '\0') return false;

  JsonDocument doc;
  if (deserializeJson(doc, jsonBody) != DeserializationError::Ok) {
    return false;
  }

  outResp.ok = doc["ok"] | false;
  uint32_t recMs = doc["recommendedIntervalMs"] | CLOUD_SYNC_IDLE_MS;
  if (recMs < CLOUD_SYNC_ACTIVE_MS) recMs = CLOUD_SYNC_ACTIVE_MS;
  if (recMs > CLOUD_SYNC_MAX_BACKOFF_MS) recMs = CLOUD_SYNC_MAX_BACKOFF_MS;
  outResp.recommendedIntervalMs = recMs;

  JsonArrayConst cmds = doc["commands"].as<JsonArrayConst>();
  if (!cmds.isNull()) {
    for (JsonObjectConst item : cmds) {
      if (outResp.commandCount >= MAX_COMMANDS_PER_SYNC) break;

      int32_t id       = item["id"] | 0;
      const char* type = item["type"] | "";
      if (id <= 0 || type[0] == '\0') continue;

      ControlCommand cmd{};
      cmd.cmdId = id;

      if (strcmp(type, "START_MANUAL") == 0) {
        cmd.type    = ControlCmdType::SET_MANUAL_PUMP;
        cmd.boolArg = true;
      } else if (strcmp(type, "STOP_MANUAL") == 0) {
        cmd.type    = ControlCmdType::SET_MANUAL_PUMP;
        cmd.boolArg = false;
      } else if (strcmp(type, "EMERGENCY_STOP") == 0) {
        cmd.type = ControlCmdType::EMERGENCY_STOP;
      } else if (strcmp(type, "SET_MODE") == 0) {
        JsonObjectConst payload = item["payload"].as<JsonObjectConst>();
        SprayerMode m           = SprayerMode::OFF;
        if (!strToSprayerMode(payload["mode"] | "", m)) {
          cmd.type    = ControlCmdType::SET_MODE;
          cmd.boolArg = false;  // invalid mode -> ControlTask rejects
        } else {
          cmd.type    = ControlCmdType::SET_MODE;
          cmd.boolArg = true;
          cmd.modeArg = m;
        }
      } else if (strcmp(type, "UPDATE_CONFIG") == 0) {
        cmd.type                = ControlCmdType::APPLY_CONFIG;
        JsonObjectConst payload = item["payload"].as<JsonObjectConst>();
        SprayerConfig parsedCfg = makeDefaultConfig();
        SprayerMode m           = SprayerMode::OFF;
        JsonArrayConst slots    = payload["slots"].as<JsonArrayConst>();

        bool valid = strToSprayerMode(payload["mode"] | "", m) &&
                     !slots.isNull() && slots.size() == MAX_SCHEDULE_SLOTS;

        int64_t delaySec  = payload["intervalDelaySec"] | -1;
        int64_t activeSec = payload["intervalActiveSec"] | -1;
        int64_t schCount  = payload["scheduleCount"] | -1;
        if (delaySec < MIN_INTERVAL_DELAY_SEC || delaySec > MAX_INTERVAL_DELAY_SEC ||
            activeSec < MIN_ACTIVE_SEC || activeSec > MAX_ACTIVE_SEC ||
            schCount < 1 || schCount > MAX_SCHEDULE_SLOTS) {
          valid = false;
        }

        if (valid) {
          parsedCfg.mode              = m;
          parsedCfg.intervalDelaySec  = static_cast<uint32_t>(delaySec);
          parsedCfg.intervalActiveSec = static_cast<uint16_t>(activeSec);
          parsedCfg.scheduleCount     = static_cast<uint8_t>(schCount);

          for (uint8_t i = 0; i < MAX_SCHEDULE_SLOTS; ++i) {
            JsonObjectConst sl = slots[i].as<JsonObjectConst>();
            int32_t hr         = sl["hour"] | -1;
            int32_t mn         = sl["minute"] | -1;
            int32_t ac         = sl["activeSec"] | -1;
            if (hr < 0 || hr > 23 || mn < 0 || mn > 59 || ac < MIN_ACTIVE_SEC || ac > MAX_ACTIVE_SEC) {
              valid = false;
              break;
            }
            parsedCfg.slots[i].hour      = static_cast<uint8_t>(hr);
            parsedCfg.slots[i].minute    = static_cast<uint8_t>(mn);
            parsedCfg.slots[i].activeSec = static_cast<uint16_t>(ac);
          }
        }

        cmd.boolArg = valid;
        if (valid) {
          sanitizeConfig(parsedCfg);
          cmd.configArg = parsedCfg;
        }
      } else {
        continue;
      }

      outResp.commands[outResp.commandCount++] = cmd;
    }
  }

  return true;
}

uint32_t computeNextSyncDelayMs(bool lastOk,
                                uint32_t recommendedIntervalMs,
                                bool pumpOn,
                                bool hasPendingAcks,
                                uint8_t consecutiveFailures) {
  if (lastOk) {
    if (pumpOn || hasPendingAcks) {
      return CLOUD_SYNC_ACTIVE_MS;
    }
    if (recommendedIntervalMs < CLOUD_SYNC_ACTIVE_MS) return CLOUD_SYNC_ACTIVE_MS;
    if (recommendedIntervalMs > CLOUD_SYNC_MAX_BACKOFF_MS) return CLOUD_SYNC_MAX_BACKOFF_MS;
    return recommendedIntervalMs;
  }

  // Exponential backoff: 5s -> 10s -> 20s -> 30s (capped at 30s)
  if (consecutiveFailures <= 1) return 5000;
  if (consecutiveFailures == 2) return 10000;
  if (consecutiveFailures == 3) return 20000;
  return CLOUD_SYNC_MAX_BACKOFF_MS;
}

#ifdef ARDUINO

// Combined Root CA PEM bundle: Google Trust Services GTS Root R1 + Let's Encrypt ISRG Root X1
// Covers Vercel's active TLS root CAs across automatic certificate rotation.
static const char kVercelRootCas[] PROGMEM =
    "-----BEGIN CERTIFICATE-----\n"
    "MIIFVzCCAz+gAwIBAgINAgPlk28xsBNJiGuiFzANBgkqhkiG9w0BAQwFADBHMQsw\n"
    "CQYDVQQGEwJVUzEiMCAGA1UEChMZR29vZ2xlIFRydXN0IFNlcnZpY2VzIExMQzEU\n"
    "MBIGA1UEAxMLR1RTIFJvb3QgUjEwHhcNMTYwNjIyMDAwMDAwWhcNMzYwNjIyMDAw\n"
    "MDAwWjBHMQswCQYDVQQGEwJVUzEiMCAGA1UEChMZR29vZ2xlIFRydXN0IFNlcnZp\n"
    "Y2VzIExMQzEUMBIGA1UEAxMLR1RTIFJvb3QgUjEwggIiMA0GCSqGSIb3DQEBAQUA\n"
    "A4ICDwAwggIKAoICAQC2EQKLHuOhd5s73L+UPreVp0A8of2C+X0yBoJx9vaMf/vo\n"
    "27xqLpeXo4xL+Sv2sfnOhB2x+cWX3u+58qPpvBKJXqeqUqv4IyfLpLGcY9vXmX7w\n"
    "Cl7raKb0xlpHDU0QM+NOsROjyBhsS+z8CZDfnWQpJSMHobTSPS5g4M/SCYe7zUjw\n"
    "TcLCeoiKu7rPWRnWr4+wB7CeMfGCwcDfLqZtbBkOtdh+JhpFAz2weaSUKK0Pfybl\n"
    "qAj+lug8aJRT7oM6iCsVlgmy4HqMLnXWnOunVmSPlk9orj2XwoSPwLxAwAtcvfaH\n"
    "szVsrBhQf4TgTM2S0yDpM7xSma8ytSmzJSq0SPly4cpk9+aCEI3oncKKiPo4Zor8\n"
    "Y/kB+Xj9e1x3+naH+uzfsQ55lVe0vSbv1gHR6xYKu44LtcXFilWr06zqkUspzBmk\n"
    "MiVOKvFlRNACzqrOSbTqn3yDsEB750Orp2yjj32JgfpMpf/VjsPOS+C12LOORc92\n"
    "wO1AK/1TD7Cn1TsNsYqiA94xrcx36m97PtbfkSIS5r762DL8EGMUUXLeXdYWk70p\n"
    "aDPvOmbsB4om3xPXV2V4J95eSRQAogB/mqghtqmxlbCluQ0WEdrHbEg8QOB+DVrN\n"
    "VjzRlwW5y0vtOUucxD/SVRNuJLDWcfr0wbrM7Rv1/oFB2ACYPTrIrnqYNxgFlQID\n"
    "AQABo0IwQDAOBgNVHQ8BAf8EBAMCAYYwDwYDVR0TAQH/BAUwAwEB/zAdBgNVHQ4E\n"
    "FgQU5K8rJnEaK0gnhS9SZizv8IkTcT4wDQYJKoZIhvcNAQEMBQADggIBAJ+qQibb\n"
    "C5u+/x6Wki4+omVKapi6Ist9wTrYggoGxval3sBOh2Z5ofmmWJyq+bXmYOfg6LEe\n"
    "QkEzCzc9zolwFcq1JKjPa7XSQCGYzyI0zzvFIoTgxQ6KfF2I5DUkzps+GlQebtuy\n"
    "h6f88/qBVRRiClmpIgUxPoLW7ttXNLwzldMXG+gnoot7TiYaelpkttGsN/H9oPM4\n"
    "7HLwEXWdyzRSjeZ2axfG34arJ45JK3VmgRAhpuo+9K4l/3wV3s6MJT/KYnAK9y8J\n"
    "ZgfIPxz88NtFMN9iiMG1D53Dn0reWVlHxYciNuaCp+0KueIHoI17eko8cdLiA6Ef\n"
    "MgfdG+RCzgwARWGAtQsgWSl4vflVy2PFPEz0tv/bal8xa5meLMFrUKTX5hgUvYU/\n"
    "Z6tGn6D/Qqc6f1zLXbBwHSs09dR2CQzreExZBfMzQsNhFRAbd03OIozUhfJFfbdT\n"
    "6u9AWpQKXCBfTkBdYiJ23//OYb2MI3jSNwLgjt7RETeJ9r/tSQdirpLsQBqvFAnZ\n"
    "0E6yove+7u7Y/9waLd64NnHi/Hm3lCXRSHNboTXns5lndcEZOitHTtNCjv0xyBZm\n"
    "2tIMPNuzjsmhDYAPexZ3FL//2wmUspO8IFgV6dtxQ/PeEMMA3KgqlbbC1j+Qa3bb\n"
    "bP6MvPJwNQzcmRk13NfIRmPVNnGuV/u3gm3c\n"
    "-----END CERTIFICATE-----\n"
    "-----BEGIN CERTIFICATE-----\n"
    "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\n"
    "-----END CERTIFICATE-----\n";

class BoundedBufferStream : public Stream {
 public:
  BoundedBufferStream(char* buf, size_t cap) : buf_(buf), cap_(cap), len_(0) {
    if (cap_ > 0) buf_[0] = '\0';
  }
  int available() override { return 0; }
  int read() override { return -1; }
  int peek() override { return -1; }
  size_t write(uint8_t c) override {
    if (len_ + 1 < cap_) {
      buf_[len_++] = static_cast<char>(c);
      buf_[len_]   = '\0';
    }
    return 1;  // Always consume stream bytes so Keep-Alive stays aligned
  }
  size_t write(const uint8_t* data, size_t size) override {
    size_t avail = (len_ + 1 < cap_) ? (cap_ - 1 - len_) : 0;
    size_t copy  = (size < avail) ? size : avail;
    if (copy > 0) {
      memcpy(buf_ + len_, data, copy);
      len_ += copy;
      buf_[len_] = '\0';
    }
    return size;
  }
  size_t length() const { return len_; }

 private:
  char*  buf_;
  size_t cap_;
  size_t len_;
};

int cloudSyncPost(const char* serverBaseUrl,
                  const char* deviceKey,
                  const char* jsonBody,
                  size_t jsonLen,
                  CloudSyncResponse& outResp) {
  memset(&outResp, 0, sizeof(outResp));
  outResp.recommendedIntervalMs = CLOUD_SYNC_IDLE_MS;

  if (serverBaseUrl == nullptr || serverBaseUrl[0] == '\0' ||
      deviceKey == nullptr || deviceKey[0] == '\0' ||
      jsonBody == nullptr || jsonLen == 0) {
    return -100;
  }

  char url[160];
  snprintf(url, sizeof(url), "%s/api/device/sync", serverBaseUrl);

  bool isHttps = (strncmp(url, "https://", 8) == 0);
  bool isHttp  = (strncmp(url, "http://", 7) == 0);
  if (!isHttps && !isHttp) {
    return -101;
  }

  static WiFiClient       sPlainClient;
  static WiFiClientSecure sSecureClient;
  static bool             sTlsConfigured = false;
  static HTTPClient       sHttp;

  sHttp.setConnectTimeout(CLOUD_HTTP_CONNECT_MS);
  sHttp.setTimeout(CLOUD_HTTP_READ_MS);
  sHttp.setReuse(true);

  bool begun = false;
  if (isHttps) {
    if (!sTlsConfigured) {
#ifdef CLOUD_SYNC_ALLOW_INSECURE_TLS
      sSecureClient.setInsecure();
#else
      sSecureClient.setCACert(kVercelRootCas);
#endif
      sSecureClient.setHandshakeTimeout(10);
      sTlsConfigured = true;
    }
    begun = sHttp.begin(sSecureClient, url);
  } else {
    begun = sHttp.begin(sPlainClient, url);
  }

  if (!begun) {
    return -102;
  }

  sHttp.addHeader("Content-Type", "application/json");
  sHttp.addHeader("x-device-key", deviceKey);

  uint32_t postStart = millis();
  int httpCode = sHttp.POST(reinterpret_cast<uint8_t*>(const_cast<char*>(jsonBody)), jsonLen);

  if (httpCode == 200) {
    static char sRespBuf[2048];
    BoundedBufferStream writer(sRespBuf, sizeof(sRespBuf));
    int written = sHttp.writeToStream(&writer);
    uint32_t elapsed = millis() - postStart;

    if (written < 0 || !parseSyncResponseJson(sRespBuf, outResp)) {
      Serial.printf("[SYNC] HTTP 200 (%lums, %uB) parse/stream err=%d\n",
                    static_cast<unsigned long>(elapsed),
                    static_cast<unsigned>(writer.length()),
                    written);
      sHttp.end();
      if (isHttps) sSecureClient.stop();
      else sPlainClient.stop();
      return -103;
    }
  } else if (httpCode > 0) {
    Serial.printf("[SYNC] HTTP %d (%lums) from %s\n",
                  httpCode, static_cast<unsigned long>(millis() - postStart), url);
    sHttp.end();
  } else {
    Serial.printf("[SYNC] Transport error %d (%s, %lums)\n",
                  httpCode, sHttp.errorToString(httpCode).c_str(),
                  static_cast<unsigned long>(millis() - postStart));
    sHttp.end();
    if (isHttps) sSecureClient.stop();
    else sPlainClient.stop();
    return httpCode;
  }

  sHttp.end();
  return httpCode;
}

#endif  // ARDUINO
