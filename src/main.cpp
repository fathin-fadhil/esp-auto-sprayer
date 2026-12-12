/*
 * ESP32 Auto-Sprayer — Full Production Firmware
 *
 * Board: DOIT ESP32 DevKit V1 (PlatformIO, espressif32 Arduino framework)
 * Managed Libraries (platformio.ini):
 *   - paulstoffregen/OneWire
 *   - milesburton/DallasTemperature
 *   - marcoschwartz/LiquidCrystal_I2C
 *
 * Architecture (FreeRTOS Dual-Task):
 *   - ControlTask (Core 1, Priority 3, 20ms): Relay, float-switch dry-run
 *     interlock, 3 vertical buttons, async DS18B20, 16x2 Indonesian LCD, TWDT.
 *   - NetworkTask (Core 0, Priority 1, 20ms): Wi-Fi STA reconnect, Setup Mode
 *     AP + DNS captive portal, NTP sync, IP geolocation timezone (WIB fallback).
 *
 * See WIRING.md for full hardware pinout and usage guide.
 */

#include <Arduino.h>
#include <driver/gpio.h>
#include <esp_idf_version.h>
#include <esp_system.h>
#include <esp_task_wdt.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <sys/time.h>
#include <cstdlib>
#include <ctime>

#include "config.h"
#include "net_time.h"
#include "rtc_ds1307.h"
#include "sensors.h"
#include "sprayer.h"
#include "storage.h"
#include "tz_utils.h"
#include "ui_lcd.h"

// ============================================================================
// Shared RTOS Primitives & State
// ============================================================================
static SemaphoreHandle_t gStateMutex     = nullptr;
static QueueHandle_t     gCtrlQueue      = nullptr;
static QueueHandle_t     gNetQueue       = nullptr;
static QueueHandle_t     gEventQueue     = nullptr;
static QueueHandle_t     gAckQueue       = nullptr;
static TaskHandle_t      gControlTaskHdl = nullptr;
static TaskHandle_t      gNetworkTaskHdl = nullptr;

static NetworkState      gSharedNetState{};
static TelemetrySnapshot gSharedTelemetry{};
static SprayerConfig     gSharedSprayerCfg{};
static uint32_t          gLocalChangeSeq = 0;

static SprayerEngine gSprayer;
static UiController  gUi;
static bool          gRelayState = false;

// ============================================================================
// Hardware Relay Control (Active-HIGH, Safe Boot)
// ============================================================================
static void initRelaySafe() {
  gpio_set_level(static_cast<gpio_num_t>(RELAY_PIN), RELAY_OFF_LEVEL);
  pinMode(RELAY_PIN, OUTPUT);
  digitalWrite(RELAY_PIN, RELAY_OFF_LEVEL);
  gRelayState = false;
}

static void setRelay(bool on) {
  if (on != gRelayState) {
    gRelayState = on;
    digitalWrite(RELAY_PIN, gRelayState ? RELAY_ON_LEVEL : RELAY_OFF_LEVEL);
    Serial.print("[CTRL] Relay -> ");
    Serial.println(gRelayState ? "ON" : "OFF");
  }
}

static uint64_t monotonicSec() {
  return static_cast<uint64_t>(esp_timer_get_time() / 1000000ULL);
}

static void applySystemPosixTz(int32_t tzOffsetSec) {
  char posixTz[24];
  buildPosixTzFromOffsetSec(tzOffsetSec, posixTz, sizeof(posixTz));
  setenv("TZ", posixTz, 1);
  tzset();
}

static void setSystemEpochUtc(int64_t utcEpoch) {
  struct timeval tv{};
  tv.tv_sec  = static_cast<time_t>(utcEpoch);
  tv.tv_usec = 0;
  settimeofday(&tv, nullptr);
}

// ============================================================================
// Future Server Integration Hooks (Thread-Safe)
// ============================================================================
TelemetrySnapshot sprayerGetTelemetrySnapshot() {
  TelemetrySnapshot copy{};
  if (gStateMutex != nullptr && xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(10)) == pdTRUE) {
    copy = gSharedTelemetry;
    xSemaphoreGive(gStateMutex);
  }
  return copy;
}

bool sprayerSubmitControlCommand(const ControlCommand& cmd) {
  if (gCtrlQueue == nullptr) return false;
  return (xQueueSend(gCtrlQueue, &cmd, pdMS_TO_TICKS(10)) == pdTRUE);
}

// ============================================================================
// Watchdog Configuration (ESP-IDF 4.x & 5.x Portable)
// ============================================================================
static void initWatchdog() {
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 0, 0)
  esp_task_wdt_config_t wdtCfg{};
  wdtCfg.timeout_ms     = WDT_TIMEOUT_SEC * 1000;
  wdtCfg.idle_core_mask = 0;
  wdtCfg.trigger_panic  = true;
  esp_err_t err = esp_task_wdt_reconfigure(&wdtCfg);
  if (err == ESP_ERR_INVALID_STATE) {
    esp_task_wdt_init(&wdtCfg);
  }
#else
  esp_task_wdt_init(WDT_TIMEOUT_SEC, true);
#endif
}

// ============================================================================
// ControlTask (Core 1, Priority 3, Deterministic 20ms Period)
// ============================================================================
static void pushHardwareEvent(HardwareEventType type, uint64_t nowSec) {
  if (gEventQueue == nullptr || type == HardwareEventType::NONE) return;
  HardwareEvent ev{type, nowSec};
  xQueueSend(gEventQueue, &ev, 0);
}

static void pushCommandAck(int32_t cmdId, bool acked, const char* msg) {
  if (gAckQueue == nullptr || cmdId <= 0) return;
  CommandAck ak{};
  ak.id    = cmdId;
  ak.acked = acked;
  if (msg != nullptr) {
    snprintf(ak.message, sizeof(ak.message), "%s", msg);
  }
  xQueueSend(gAckQueue, &ak, 0);
}

static void publishSprayerConfig(bool markLocalChanged) {
  if (gStateMutex != nullptr && xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(10)) == pdTRUE) {
    gSharedSprayerCfg = gSprayer.getConfig();
    if (markLocalChanged) {
      ++gLocalChangeSeq;
    }
    xSemaphoreGive(gStateMutex);
  }
}

static void handleSprayerEvent(SprayerEvent ev, uint32_t nowMs, uint64_t nowSec) {
  switch (ev) {
    case SprayerEvent::AUTO_STARTED:
      gUi.wakeBacklight(nowMs);
      pushHardwareEvent(HardwareEventType::AUTO_STARTED, nowSec);
      Serial.println("[CTRL] Auto spray started");
      break;
    case SprayerEvent::AUTO_FINISHED:
      pushHardwareEvent(HardwareEventType::AUTO_FINISHED, nowSec);
      Serial.println("[CTRL] Auto spray finished");
      break;
    case SprayerEvent::MANUAL_STARTED:
      gUi.wakeBacklight(nowMs);
      pushHardwareEvent(HardwareEventType::MANUAL_STARTED, nowSec);
      Serial.println("[CTRL] Manual spray started");
      break;
    case SprayerEvent::MANUAL_STOPPED:
      pushHardwareEvent(HardwareEventType::MANUAL_STOPPED, nowSec);
      Serial.println("[CTRL] Manual spray stopped");
      break;
    case SprayerEvent::ABORTED_WATER_LOW:
      gUi.wakeBacklight(nowMs);
      gUi.showToast(LcdText::TOAST_WATER_LOW, LcdText::TOAST_PUMP_STOP, nowMs, 2000);
      pushHardwareEvent(HardwareEventType::ABORTED_WATER_LOW, nowSec);
      Serial.println("[SAFE] Pump aborted: WATER LOW");
      break;
    case SprayerEvent::BLOCKED_WATER_LOW:
      gUi.wakeBacklight(nowMs);
      gUi.showToast(LcdText::TOAST_WATER_LOW, "", nowMs, 1500);
      pushHardwareEvent(HardwareEventType::BLOCKED_WATER_LOW, nowSec);
      Serial.println("[SAFE] Spray blocked: WATER LOW");
      break;
    case SprayerEvent::EMERGENCY_STOPPED:
      gUi.wakeBacklight(nowMs);
      gUi.showToast(LcdText::TOAST_PUMP_STOP, "MODE: MATI", nowMs, 2000);
      pushHardwareEvent(HardwareEventType::EMERGENCY_STOPPED, nowSec);
      Serial.println("[SAFE] Emergency stop triggered -> MODE OFF");
      break;
    case SprayerEvent::NONE:
    default:
      break;
  }
}

static void controlTask(void* pvParameters) {
  (void)pvParameters;
  esp_task_wdt_add(NULL);

  TickType_t lastWake       = xTaskGetTickCount();
  const TickType_t period   = pdMS_TO_TICKS(CONTROL_TICK_MS);
  uint32_t lastDiagLogMs    = millis();
  bool prevWaterLow         = false;
  bool firstFrame           = true;
  bool setupEnterPending    = false;
  uint32_t setupPendingMs   = 0;
  bool rtcSyncedFromNtp     = false;
  uint64_t lastRtcNtpSyncSec = 0;

  for (;;) {
    esp_task_wdt_reset();

    uint32_t nowMs  = millis();
    uint64_t nowSec = monotonicSec();

    // 1. Snapshot network state
    NetworkState net{};
    if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(10)) == pdTRUE) {
      net = gSharedNetState;
      xSemaphoreGive(gStateMutex);
    }

    if (setupEnterPending && (net.setupModeActive || (nowMs - setupPendingMs >= 20000))) {
      setupEnterPending = false;
    }

    // 2. Poll sensors & buttons
    bool editRepeat = gUi.isNumericEditActive();
    ButtonEvent btnEvents[3];
    uint8_t btnCount = 0;
    SensorReadings readings{};
    sensorsPoll(nowMs, editRepeat, editRepeat, btnEvents, &btnCount, &readings);

    if (readings.waterLow && !prevWaterLow) {
      gUi.wakeBacklight(nowMs);
    }
    prevWaterLow = readings.waterLow;

    // 3. Process queued control commands (Setup notifications & future remote commands)
    ControlCommand ctrlCmd{};
    while (xQueueReceive(gCtrlQueue, &ctrlCmd, 0) == pdTRUE) {
      if (ctrlCmd.type == ControlCmdType::NOTIFY_SETUP_ENDED) {
        setupEnterPending = false;
        // Refresh network snapshot under mutex so ssid/lastConnectFailed are never stale
        if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(10)) == pdTRUE) {
          net = gSharedNetState;
          xSemaphoreGive(gStateMutex);
        }
        if (ctrlCmd.boolArg) {
          gUi.showToast(LcdText::TOAST_WIFI_OK, net.ssid, nowMs, 1800);
        } else if (net.lastConnectFailed) {
          gUi.showToast(LcdText::TOAST_WIFI_FAIL, "", nowMs, 1800);
        }
      } else if (ctrlCmd.type == ControlCmdType::SET_MANUAL_PUMP) {
        if (ctrlCmd.boolArg) {
          SprayerEvent ev = gSprayer.startManualSpray(readings.waterLow, nowSec);
          setRelay(gSprayer.isPumpOn());
          handleSprayerEvent(ev, nowMs, nowSec);
          if (ev == SprayerEvent::MANUAL_STARTED) {
            pushCommandAck(ctrlCmd.cmdId, true, "OK");
          } else {
            pushCommandAck(ctrlCmd.cmdId, false, readings.waterLow ? "AIR HABIS" : "SETUP_MODE");
          }
        } else {
          SprayerEvent ev = gSprayer.stopManualSpray(nowSec);
          setRelay(gSprayer.isPumpOn());
          handleSprayerEvent(ev, nowMs, nowSec);
          pushCommandAck(ctrlCmd.cmdId, true, "OK");
        }
      } else if (ctrlCmd.type == ControlCmdType::EMERGENCY_STOP) {
        SprayerEvent ev = gSprayer.emergencyStop(nowSec);
        if (ev == SprayerEvent::NONE) {
          // Even if pump was already OFF, force mode to OFF and persist
          gSprayer.setMode(SprayerMode::OFF, nowSec);
          ev = SprayerEvent::EMERGENCY_STOPPED;
        }
        setRelay(false);
        storageUpdateSprayerConfig(gSprayer.getConfig());
        publishSprayerConfig(false);
        handleSprayerEvent(ev, nowMs, nowSec);
        pushCommandAck(ctrlCmd.cmdId, true, "OK");
      } else if (ctrlCmd.type == ControlCmdType::SET_MODE) {
        if (!ctrlCmd.boolArg) {
          pushCommandAck(ctrlCmd.cmdId, false, "INVALID_MODE");
        } else {
          gSprayer.setMode(ctrlCmd.modeArg, nowSec);
          setRelay(gSprayer.isPumpOn());
          storageUpdateSprayerConfig(gSprayer.getConfig());
          publishSprayerConfig(false);
          pushCommandAck(ctrlCmd.cmdId, true, "OK");
          Serial.printf("[CTRL] Remote mode -> %d\n", static_cast<int>(ctrlCmd.modeArg));
        }
      } else if (ctrlCmd.type == ControlCmdType::APPLY_CONFIG) {
        if (!ctrlCmd.boolArg) {
          pushCommandAck(ctrlCmd.cmdId, false, "INVALID_CONFIG");
        } else {
          gSprayer.applyConfig(ctrlCmd.configArg, nowSec);
          setRelay(gSprayer.isPumpOn());
          storageUpdateSprayerConfig(gSprayer.getConfig());
          publishSprayerConfig(false);
          pushCommandAck(ctrlCmd.cmdId, true, "OK");
          Serial.println("[CTRL] Remote config applied & saved to NVS");
        }
      } else if (ctrlCmd.type == ControlCmdType::SYNC_RTC_FROM_SYSTEM) {
        bool   forceManual = ctrlCmd.boolArg;
        time_t sysEpoch    = 0;
        time(&sysEpoch);
        if (static_cast<int64_t>(sysEpoch) >= 1704067200LL) {  // >= 2024-01-01 UTC
          int64_t rtcEpoch  = 0;
          bool    rtcReadOk = forceManual ? false : rtcHwReadEpoch(rtcEpoch);
          if (forceManual ||
              shouldSyncRtcFromNtp(rtcSyncedFromNtp, nowSec, lastRtcNtpSyncSec,
                                   rtcReadOk, static_cast<int64_t>(sysEpoch), rtcEpoch)) {
            if (rtcHwWriteEpoch(static_cast<int64_t>(sysEpoch))) {
              rtcSyncedFromNtp  = true;
              lastRtcNtpSyncSec = nowSec;
              Serial.printf("[RTC] Synced DS1307 from NTP (epoch=%lld)\n",
                            static_cast<long long>(sysEpoch));
              if (forceManual) {
                gUi.showToast(LcdText::TOAST_NTP_OK, "", nowMs, 1800);
              }
            } else {
              Serial.println("[WARN] Failed to write NTP time to DS1307");
              if (forceManual) {
                gUi.showToast(LcdText::TOAST_RTC_ERR, "", nowMs, 2000);
              }
            }
          }
        }
      } else if (ctrlCmd.type == ControlCmdType::NOTIFY_NTP_RESULT) {
        if (!ctrlCmd.boolArg) {
          gUi.showToast(LcdText::TOAST_NTP_FAIL, LcdText::TOAST_CHECK_NET, nowMs, 2000);
        }
      }
    }

    // 4. Process button events through UI state machine
    time_t epochNow = 0;
    struct tm tmNow{};
    time(&epochNow);
    localtime_r(&epochNow, &tmNow);
    bool timeValid = (tmNow.tm_year > (2016 - 1900));

    NetworkState effectiveNet = net;
    effectiveNet.setupModeActive = net.setupModeActive || setupEnterPending;
    effectiveNet.timeSynced      = timeValid;

    for (uint8_t i = 0; i < btnCount; ++i) {
      UiActions act = gUi.handleButton(btnEvents[i], gSprayer, effectiveNet, readings.waterLow, nowMs, &tmNow);

      if (act.modeChanged) {
        gSprayer.setMode(act.newMode, nowSec);
        storageUpdateSprayerConfig(gSprayer.getConfig());
        publishSprayerConfig(true);
        pushHardwareEvent(HardwareEventType::LOCAL_CONFIG_CHANGED, nowSec);
        Serial.print("[UI] Mode changed -> ");
        Serial.println(static_cast<int>(act.newMode));
      }
      if (act.saveConfig) {
        gSprayer.applyConfig(act.editedConfig, nowSec);
        storageUpdateSprayerConfig(gSprayer.getConfig());
        publishSprayerConfig(true);
        pushHardwareEvent(HardwareEventType::LOCAL_CONFIG_CHANGED, nowSec);
        Serial.println("[UI] Schedule/Interval config saved to NVS");
      }
      if (act.setManualTime) {
        int32_t tzOff = (net.tzLabel[0] != '\0') ? net.tzOffsetSec : gSprayer.getConfig().tzOffsetSec;
        applySystemPosixTz(tzOff);
        int64_t utcEpoch = civilToUnixEpoch(act.manualLocalTime) - static_cast<int64_t>(tzOff);
        setSystemEpochUtc(utcEpoch);
        time(&epochNow);
        localtime_r(&epochNow, &tmNow);
        timeValid = (tmNow.tm_year > (2016 - 1900));
        effectiveNet.timeSynced = timeValid;
        if (rtcHwWriteEpoch(utcEpoch)) {
          Serial.printf("[RTC] Manual time saved to system + DS1307 (epoch=%lld)\n",
                        static_cast<long long>(utcEpoch));
        } else {
          gUi.showToast(LcdText::TOAST_RTC_ERR, "", nowMs, 2000);
          Serial.println("[WARN] Manual time set on ESP32, but DS1307 write failed");
        }
      }
      if (act.requestManualStart) {
        handleSprayerEvent(gSprayer.startManualSpray(readings.waterLow, nowSec), nowMs, nowSec);
      }
      if (act.requestManualStop) {
        handleSprayerEvent(gSprayer.stopManualSpray(nowSec), nowMs, nowSec);
      }
      if (act.requestEmergencyStop) {
        handleSprayerEvent(gSprayer.emergencyStop(nowSec), nowMs, nowSec);
      }
      if (act.requestNtpSync) {
        NetCommand ncmd{NetCmdType::FORCE_NTP_SYNC};
        xQueueSend(gNetQueue, &ncmd, pdMS_TO_TICKS(10));
      }
      if (act.requestEnterSetup) {
        setupEnterPending            = true;
        setupPendingMs               = nowMs;
        effectiveNet.setupModeActive = true;
        gSprayer.setSetupModeActive(true, nowSec);
        setRelay(false);
        NetCommand ncmd{NetCmdType::ENTER_SETUP};
        xQueueSend(gNetQueue, &ncmd, pdMS_TO_TICKS(10));
      }
      if (act.requestExitSetup) {
        NetCommand ncmd{NetCmdType::EXIT_SETUP};
        xQueueSend(gNetQueue, &ncmd, pdMS_TO_TICKS(10));
      }
    }

    // 5. Sync Setup/Menu guards and tick sprayer state machine
    bool effectiveSetup = net.setupModeActive || setupEnterPending;
    gSprayer.setSetupModeActive(effectiveSetup, nowSec);
    gSprayer.setMenuActive(gUi.isInMenu());

    SprayerEvent tickEv = gSprayer.tick(nowSec, readings.waterLow, timeValid, &tmNow);
    setRelay(gSprayer.isPumpOn());
    handleSprayerEvent(tickEv, nowMs, nowSec);

    if (gSprayer.consumeConfigDirty()) {
      storageUpdateSprayerConfig(gSprayer.getConfig());
      publishSprayerConfig(true);
    }

    // 6. Update UI & render 16x2 LCD
    gUi.tick(nowMs, effectiveSetup, gSprayer.isPumpOn(), readings.waterLow);
    TelemetrySnapshot tel = gSprayer.buildTelemetry(
        readings.tempC, readings.tempValid, readings.tempInitDone,
        readings.waterLow, nowSec, static_cast<int64_t>(epochNow),
        timeValid, &tmNow);

    effectiveNet.setupModeActive = effectiveSetup;
    effectiveNet.timeSynced      = timeValid;
    LcdFrame frame{};
    gUi.renderFrame(gSprayer, tel, effectiveNet, &tmNow, nowMs, frame);
    lcdHwApply(frame, firstFrame);
    firstFrame = false;

    // 7. Publish telemetry snapshot
    if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(10)) == pdTRUE) {
      gSharedTelemetry = tel;
      xSemaphoreGive(gStateMutex);
    }

    // 8. Periodic resource diagnostics (heap + stack high-water marks)
    if (nowMs - lastDiagLogMs >= DIAG_LOG_INTERVAL_MS) {
      lastDiagLogMs = nowMs;
      UBaseType_t ctrlHwm = uxTaskGetStackHighWaterMark(NULL);
      UBaseType_t netHwm  = (gNetworkTaskHdl != nullptr)
                                ? uxTaskGetStackHighWaterMark(gNetworkTaskHdl)
                                : 0;
      Serial.printf("[DIAG] HeapFree=%u MinHeap=%u CtrlStackHWM=%u NetStackHWM=%u Temp=%.1fC Wtr=%s Pump=%s\n",
                    static_cast<unsigned>(ESP.getFreeHeap()),
                    static_cast<unsigned>(ESP.getMinFreeHeap()),
                    static_cast<unsigned>(ctrlHwm),
                    static_cast<unsigned>(netHwm),
                    readings.tempValid ? readings.tempC : -127.0f,
                    readings.waterLow ? "LOW" : "OK",
                    gSprayer.isPumpOn() ? "ON" : "OFF");
    }

    vTaskDelayUntil(&lastWake, period);
  }
}

// ============================================================================
// Arduino Entry Points
// ============================================================================
void setup() {
  // 1. Force pump relay OFF before anything else
  initRelaySafe();

  // 2. Serial diagnostics
  Serial.begin(SERIAL_BAUD);
  delay(200);
  Serial.println();
  Serial.println("=== ESP32 Auto-Sprayer Firmware ===");
  Serial.print("[BOOT] Reset reason: ");
  Serial.println(static_cast<int>(esp_reset_reason()));

  // 3. Persistent NVS config & offline timezone + DS1307 boot clock seed
  storageInit();
  SprayerConfig cfg{};
  bool loadedFromNvs = storageLoadConfig(cfg);
  Serial.println(loadedFromNvs ? "[BOOT] Loaded config from NVS"
                               : "[BOOT] No valid NVS config; using defaults");
  applySystemPosixTz(cfg.tzOffsetSec);

  if (rtcHwInit(RTC_SDA_PIN, RTC_SCL_PIN, RTC_I2C_FREQ_HZ)) {
    int64_t rtcEpoch = 0;
    if (rtcHwReadEpoch(rtcEpoch)) {
      setSystemEpochUtc(rtcEpoch);
      Serial.printf("[BOOT] Clock seeded from DS1307 (epoch=%lld)\n",
                    static_cast<long long>(rtcEpoch));
    } else {
      Serial.println("[WARN] DS1307 present but halted/unset; awaiting NTP or Atur Waktu");
    }
  } else {
    Serial.println("[WARN] DS1307 not detected on GPIO 18/19");
  }

  // 4. Hardware peripherals & controllers
  sensorsInit();
  lcdHwInit(LCD_SDA_PIN, LCD_SCL_PIN);
  gSprayer.init(cfg, monotonicSec());
  gUi.init(millis());

  // 5. Synchronization primitives
  gStateMutex = xSemaphoreCreateMutex();
  gCtrlQueue  = xQueueCreate(8, sizeof(ControlCommand));
  gNetQueue   = xQueueCreate(4, sizeof(NetCommand));
  gEventQueue = xQueueCreate(CLOUD_EVENT_QUEUE_MAX, sizeof(HardwareEvent));
  gAckQueue   = xQueueCreate(CLOUD_ACK_QUEUE_MAX, sizeof(CommandAck));
  configASSERT(gStateMutex != nullptr);
  configASSERT(gCtrlQueue != nullptr);
  configASSERT(gNetQueue != nullptr);
  configASSERT(gEventQueue != nullptr);
  configASSERT(gAckQueue != nullptr);

  gSharedSprayerCfg = gSprayer.getConfig();

  netTimeInit(gStateMutex, gNetQueue, gCtrlQueue, gEventQueue, gAckQueue,
              &gSharedNetState, &gSharedTelemetry, &gSharedSprayerCfg, &gLocalChangeSeq);

  // 6. Watchdog & FreeRTOS tasks
  initWatchdog();

  xTaskCreatePinnedToCore(
      controlTask,
      "ControlTask",
      CONTROL_TASK_STACK_BYTES,
      nullptr,
      CONTROL_TASK_PRIO,
      &gControlTaskHdl,
      1);  // Core 1

  xTaskCreatePinnedToCore(
      netTimeTask,
      "NetworkTask",
      NETWORK_TASK_STACK_BYTES,
      nullptr,
      NETWORK_TASK_PRIO,
      &gNetworkTaskHdl,
      0);  // Core 0

  Serial.println("[BOOT] RTOS tasks started (ControlTask@Core1, NetworkTask@Core0)");
}

void loop() {
  // All application logic runs inside ControlTask and NetworkTask
  vTaskDelay(portMAX_DELAY);
}
