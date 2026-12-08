/*
 * ESP32 Auto-Sprayer — Full Production Firmware
 *
 * Board: ESP32 DevKit V1 (Arduino IDE, Core 2.x / 3.x compatible)
 * Required Third-Party Libraries (already installed):
 *   - OneWire (Paul Stoffregen)
 *   - DallasTemperature (Miles Burton)
 *   - LiquidCrystal_I2C (Frank de Brabander)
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
#include <ctime>

#include "config.h"
#include "net_time.h"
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
static TaskHandle_t      gControlTaskHdl = nullptr;
static TaskHandle_t      gNetworkTaskHdl = nullptr;

static NetworkState      gSharedNetState{};
static TelemetrySnapshot gSharedTelemetry{};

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
static void handleSprayerEvent(SprayerEvent ev, uint32_t nowMs) {
  switch (ev) {
    case SprayerEvent::AUTO_STARTED:
      gUi.wakeBacklight(nowMs);
      Serial.println("[CTRL] Auto spray started");
      break;
    case SprayerEvent::AUTO_FINISHED:
      Serial.println("[CTRL] Auto spray finished");
      break;
    case SprayerEvent::MANUAL_STARTED:
      gUi.wakeBacklight(nowMs);
      Serial.println("[CTRL] Manual spray started");
      break;
    case SprayerEvent::MANUAL_STOPPED:
      Serial.println("[CTRL] Manual spray stopped");
      break;
    case SprayerEvent::ABORTED_WATER_LOW:
      gUi.wakeBacklight(nowMs);
      gUi.showToast(LcdText::TOAST_WATER_LOW, LcdText::TOAST_PUMP_STOP, nowMs, 2000);
      Serial.println("[SAFE] Pump aborted: WATER LOW");
      break;
    case SprayerEvent::BLOCKED_WATER_LOW:
      gUi.wakeBacklight(nowMs);
      gUi.showToast(LcdText::TOAST_WATER_LOW, "", nowMs, 1500);
      Serial.println("[SAFE] Spray blocked: WATER LOW");
      break;
    case SprayerEvent::EMERGENCY_STOPPED:
      gUi.wakeBacklight(nowMs);
      gUi.showToast(LcdText::TOAST_PUMP_STOP, "MODE: MATI", nowMs, 2000);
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
        SprayerEvent ev = ctrlCmd.boolArg
                              ? gSprayer.startManualSpray(readings.waterLow, nowSec)
                              : gSprayer.stopManualSpray(nowSec);
        handleSprayerEvent(ev, nowMs);
      } else if (ctrlCmd.type == ControlCmdType::SET_MODE) {
        gSprayer.setMode(ctrlCmd.modeArg, nowSec);
        storageUpdateSprayerConfig(gSprayer.getConfig());
      }
    }

    // 4. Process button events through UI state machine
    NetworkState effectiveNet = net;
    effectiveNet.setupModeActive = net.setupModeActive || setupEnterPending;

    for (uint8_t i = 0; i < btnCount; ++i) {
      UiActions act = gUi.handleButton(btnEvents[i], gSprayer, effectiveNet, readings.waterLow, nowMs);

      if (act.modeChanged) {
        gSprayer.setMode(act.newMode, nowSec);
        storageUpdateSprayerConfig(gSprayer.getConfig());
        Serial.print("[UI] Mode changed -> ");
        Serial.println(static_cast<int>(act.newMode));
      }
      if (act.saveConfig) {
        gSprayer.applyConfig(act.editedConfig, nowSec);
        storageUpdateSprayerConfig(gSprayer.getConfig());
        Serial.println("[UI] Schedule/Interval config saved to NVS");
      }
      if (act.requestManualStart) {
        handleSprayerEvent(gSprayer.startManualSpray(readings.waterLow, nowSec), nowMs);
      }
      if (act.requestManualStop) {
        handleSprayerEvent(gSprayer.stopManualSpray(nowSec), nowMs);
      }
      if (act.requestEmergencyStop) {
        handleSprayerEvent(gSprayer.emergencyStop(nowSec), nowMs);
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

    time_t epochNow = 0;
    struct tm tmNow{};
    time(&epochNow);
    localtime_r(&epochNow, &tmNow);

    SprayerEvent tickEv = gSprayer.tick(nowSec, readings.waterLow, net.timeSynced, &tmNow);
    setRelay(gSprayer.isPumpOn());
    handleSprayerEvent(tickEv, nowMs);

    if (gSprayer.consumeConfigDirty()) {
      storageUpdateSprayerConfig(gSprayer.getConfig());
    }

    // 6. Update UI & render 16x2 LCD
    gUi.tick(nowMs, effectiveSetup, gSprayer.isPumpOn(), readings.waterLow);
    TelemetrySnapshot tel = gSprayer.buildTelemetry(
        readings.tempC, readings.tempValid, readings.tempInitDone,
        readings.waterLow, nowSec, static_cast<int64_t>(epochNow),
        net.timeSynced, &tmNow);

    effectiveNet.setupModeActive = effectiveSetup;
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

  // 3. Persistent NVS config
  storageInit();
  SprayerConfig cfg{};
  bool loadedFromNvs = storageLoadConfig(cfg);
  Serial.println(loadedFromNvs ? "[BOOT] Loaded config from NVS"
                               : "[BOOT] No valid NVS config; using defaults");

  // 4. Hardware peripherals & controllers
  sensorsInit();
  lcdHwInit(LCD_SDA_PIN, LCD_SCL_PIN);
  gSprayer.init(cfg, monotonicSec());
  gUi.init(millis());

  // 5. Synchronization primitives
  gStateMutex = xSemaphoreCreateMutex();
  gCtrlQueue  = xQueueCreate(8, sizeof(ControlCommand));
  gNetQueue   = xQueueCreate(4, sizeof(NetCommand));
  configASSERT(gStateMutex != nullptr);
  configASSERT(gCtrlQueue != nullptr);
  configASSERT(gNetQueue != nullptr);

  netTimeInit(gStateMutex, gNetQueue, gCtrlQueue, &gSharedNetState);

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
