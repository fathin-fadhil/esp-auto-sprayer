#pragma once

#include <cstddef>
#include <cstdint>

// ============================================================================
// Hardware Pinout (ESP32 DevKit V1 — matches WIRING.md)
// ============================================================================
constexpr uint8_t LCD_SDA_PIN      = 21;
constexpr uint8_t LCD_SCL_PIN      = 22;
constexpr uint8_t RTC_SDA_PIN      = 18;
constexpr uint8_t RTC_SCL_PIN      = 19;
constexpr uint8_t RTC_I2C_ADDR     = 0x68;
constexpr uint32_t RTC_I2C_FREQ_HZ = 25000;
constexpr uint16_t RTC_I2C_TIMEOUT_MS = 50;
constexpr uint8_t ONE_WIRE_BUS_PIN = 4;
constexpr uint8_t FLOAT_SWITCH_PIN = 16;
constexpr uint8_t RELAY_PIN        = 27;
constexpr uint8_t BTN1_PIN         = 32;  // Top    (UP / +)
constexpr uint8_t BTN2_PIN         = 33;  // Center (OK / SELECT)
constexpr uint8_t BTN3_PIN         = 25;  // Bottom (DOWN / - / BACK)

constexpr bool    RELAY_ACTIVE_HIGH = true;
constexpr uint8_t RELAY_ON_LEVEL    = RELAY_ACTIVE_HIGH ? 1 : 0;
constexpr uint8_t RELAY_OFF_LEVEL   = RELAY_ACTIVE_HIGH ? 0 : 1;

// ============================================================================
// Timing, Bounds & RTOS Configuration
// ============================================================================
constexpr uint32_t SERIAL_BAUD            = 115200;
constexpr uint32_t CONTROL_TICK_MS        = 20;
constexpr uint32_t NETWORK_TICK_MS        = 20;
constexpr uint32_t BTN_DEBOUNCE_MS        = 50;
constexpr uint32_t FLOAT_DEBOUNCE_MS      = 250;
constexpr uint32_t BTN_REPEAT_DELAY_MS    = 500;
constexpr uint32_t BTN_REPEAT_PERIOD_MS   = 150;
constexpr uint32_t BTN_ACCEL_DELAY_MS     = 2000;
constexpr uint32_t BTN_LONG_1S_MS         = 1000;
constexpr uint32_t BTN_LONG_2S_MS         = 2000;
constexpr uint32_t TEMP_READ_INTERVAL_MS  = 1000;

constexpr uint32_t BACKLIGHT_SLEEP_MS     = 60000;
constexpr uint32_t MENU_AUTO_EXIT_MS      = 60000;
constexpr uint32_t HOME_PAGE_RETURN_MS    = 10000;
constexpr uint32_t WATER_ALERT_BLINK_MS   = 2000;
constexpr uint32_t SETUP_TIMEOUT_MS       = 300000;  // 5 minutes
constexpr uint32_t WIFI_RETRY_INTERVAL_MS = 5000;
constexpr uint32_t WIFI_CONNECT_TIMEOUT_MS = 15000;
constexpr uint32_t TZ_RETRY_INTERVAL_MS   = 600000;  // 10 minutes
constexpr uint32_t DIAG_LOG_INTERVAL_MS   = 60000;

constexpr uint32_t CONTROL_TASK_STACK_BYTES = 6144;
constexpr uint32_t NETWORK_TASK_STACK_BYTES = 12288;
constexpr uint8_t  CONTROL_TASK_PRIO        = 3;
constexpr uint8_t  NETWORK_TASK_PRIO        = 1;
constexpr uint32_t WDT_TIMEOUT_SEC          = 8;

constexpr uint8_t  CONFIG_VERSION         = 2;
constexpr uint8_t  MAX_SCHEDULE_SLOTS     = 4;
constexpr uint32_t MIN_INTERVAL_DELAY_SEC = 1;
constexpr uint32_t MAX_INTERVAL_DELAY_SEC = 999UL * 3600UL + 59UL * 60UL + 59UL;  // 3599999
constexpr uint16_t MIN_ACTIVE_SEC         = 1;
constexpr uint16_t MAX_ACTIVE_SEC         = 60U * 60U + 59U;  // 3659 (60m 59s)
constexpr uint32_t MANUAL_MAX_SEC         = 3600;             // 60m safety cap

constexpr int32_t  DEFAULT_TZ_OFFSET_SEC  = 25200;   // Indonesia WIB (UTC+7)
constexpr int32_t  MIN_TZ_OFFSET_SEC      = -43200;  // UTC-12
constexpr int32_t  MAX_TZ_OFFSET_SEC      = 50400;   // UTC+14

constexpr uint16_t RTC_MIN_VALID_YEAR          = 2024;
constexpr uint16_t RTC_MAX_VALID_YEAR          = 2037;  // Safe ceiling for 32-bit time_t (ESP-IDF 4.x)
constexpr uint64_t RTC_RESYNC_PERIOD_SEC       = 86400; // 24 hours
constexpr uint64_t RTC_AUTO_NTP_RETRY_SEC      = 300;   // 5 min retry if 24h auto-sync gets no reply
constexpr uint32_t NTP_MANUAL_TIMEOUT_MS       = 10000; // 10 s timeout for manual Sinkron NTP
constexpr int64_t  RTC_DRIFT_SYNC_THRESHOLD_SEC = 2;

constexpr const char* AP_SSID             = "AutoSprayer";
constexpr const char* DEVICE_ID           = "SPRAYER-01";
constexpr const char* FIRMWARE_VERSION    = "2.0.0";

constexpr uint32_t CLOUD_SYNC_IDLE_MS     = 5000;
constexpr uint32_t CLOUD_SYNC_ACTIVE_MS   = 2000;
constexpr uint32_t CLOUD_SYNC_MAX_BACKOFF_MS = 30000;
constexpr uint32_t CLOUD_HTTP_CONNECT_MS  = 5000;
constexpr uint32_t CLOUD_HTTP_READ_MS     = 10000;
constexpr uint8_t  CLOUD_EVENT_QUEUE_MAX  = 16;
constexpr uint8_t  CLOUD_ACK_QUEUE_MAX    = 16;
constexpr uint8_t  CLOUD_DEDUP_RING_SIZE  = 8;

// ============================================================================
// Shared Enums & POD Structs
// ============================================================================
enum class SprayerMode : uint8_t {
  OFF      = 0,
  INTERVAL = 1,
  SCHEDULE = 2
};

enum class TzMode : uint8_t {
  AUTO   = 0,
  MANUAL = 1
};

struct ScheduleSlot {
  uint8_t  hour;       // 0..23
  uint8_t  minute;     // 0..59
  uint16_t activeSec;  // 1..3659
};

struct SprayerConfig {
  uint8_t      version;
  SprayerMode  mode;
  uint32_t     intervalDelaySec;
  uint16_t     intervalActiveSec;
  uint8_t      scheduleCount;
  ScheduleSlot slots[MAX_SCHEDULE_SLOTS];
  char         wifiSsid[33];
  char         wifiPass[65];
  bool         wifiSetupSkipped;
  TzMode       tzMode;
  int32_t      tzOffsetSec;
  char         serverUrl[129];
  char         deviceKey[65];
  uint32_t     checksum;
};

static_assert(MAX_SCHEDULE_SLOTS == 4, "MAX_SCHEDULE_SLOTS must be 4");
static_assert(sizeof(SprayerConfig) <= 512, "SprayerConfig too large for NVS budget");

struct TelemetrySnapshot {
  float       tempC;
  bool        tempValid;
  bool        tempInitDone;
  bool        waterLow;
  bool        pumpOn;
  SprayerMode mode;
  bool        sprayingActive;
  bool        manualActive;
  uint32_t    remainingSec;
  uint32_t    manualElapsedSec;
  int8_t      nextSlotIndex;
  uint64_t    uptimeSec;
  int64_t     epochTime;
};

struct NetworkState {
  bool    wifiConnected;
  bool    wifiConnecting;
  bool    setupModeActive;
  bool    timeSynced;
  bool    lastConnectFailed;
  char    ssid[33];
  char    ipStr[16];
  char    tzLabel[10];
  int32_t tzOffsetSec;
};

enum class HardwareEventType : uint8_t {
  NONE = 0,
  AUTO_STARTED,
  AUTO_FINISHED,
  MANUAL_STARTED,
  MANUAL_STOPPED,
  ABORTED_WATER_LOW,
  BLOCKED_WATER_LOW,
  EMERGENCY_STOPPED,
  LOCAL_CONFIG_CHANGED
};

struct HardwareEvent {
  HardwareEventType type;
  uint64_t          uptimeSec;
};

struct CommandAck {
  int32_t id;
  bool    acked;  // true = ACKED, false = REJECTED
  char    message[64];
};

enum class ControlCmdType : uint8_t {
  NONE = 0,
  SET_MANUAL_PUMP,
  SET_MODE,
  APPLY_CONFIG,
  EMERGENCY_STOP,
  NOTIFY_SETUP_ENDED,
  SYNC_RTC_FROM_SYSTEM,
  NOTIFY_NTP_RESULT
};

struct ControlCommand {
  ControlCmdType type;
  int32_t        cmdId;    // > 0 when originating from cloud server
  bool           boolArg;
  SprayerMode    modeArg;
  SprayerConfig  configArg;
};

enum class NetCmdType : uint8_t {
  NONE = 0,
  ENTER_SETUP,
  EXIT_SETUP,
  RECONNECT_STA,
  FORCE_NTP_SYNC
};

struct NetCommand {
  NetCmdType type;
};

// ============================================================================
// Bahasa Indonesia LCD String Constants (strictly <= 16 chars)
// ============================================================================
namespace LcdText {
  constexpr const char* WATER_LOW_ALERT  = "!  AIR HABIS  ! ";
  constexpr const char* WAIT_NTP         = "ATUR WAKTU / NTP";
  constexpr const char* MODE_OFF_HOME    = "MODE: MATI      ";
  constexpr const char* MENU_MODE        = "Mode Operasi";
  constexpr const char* MENU_INTERVAL    = "Atur Jeda";
  constexpr const char* MENU_SCHEDULE    = "Atur Jadwal";
  constexpr const char* MENU_MANUAL      = "Pompa Manual";
  constexpr const char* MENU_TIME        = "Atur Waktu";
  constexpr const char* MENU_WIFI        = "Atur Wi-Fi";
  constexpr const char* MENU_EXIT        = "< Keluar";
  constexpr const char* MENU_BACK        = "< Kembali";
  constexpr const char* MODE_OFF_ITEM    = "Mati";
  constexpr const char* MODE_INT_ITEM    = "Jeda Waktu";
  constexpr const char* MODE_SCH_ITEM    = "Jadwal Harian";
  constexpr const char* TIME_SYNC_NTP    = "Sinkron NTP";
  constexpr const char* TIME_SET_MANUAL  = "Atur Manual";
  constexpr const char* TOAST_SAVED      = "TERSIMPAN!";
  constexpr const char* TOAST_RTC_ERR    = "JAM OK, RTC ERR";
  constexpr const char* TOAST_WIFI_OFF   = "WI-FI TERPUTUS!";
  constexpr const char* TOAST_SYNC_CANCEL = "SINKRON BATAL";
  constexpr const char* TOAST_NTP_SYNCING = "SINKRON NTP...";
  constexpr const char* TOAST_NTP_OK     = "NTP TERSINKRON!";
  constexpr const char* TOAST_NTP_FAIL   = "GAGAL SINKRON!";
  constexpr const char* TOAST_CHECK_NET  = "CEK INTERNET";
  constexpr const char* TOAST_WATER_LOW  = "AIR HABIS!";
  constexpr const char* TOAST_PUMP_STOP  = "POMPA DIMATIKAN";
  constexpr const char* TOAST_WIFI_OK    = "TERHUBUNG!";
  constexpr const char* TOAST_WIFI_FAIL  = "GAGAL WI-FI!";
  constexpr const char* TOAST_CONNECTING = "MENGHUBUNGKAN...";
}  // namespace LcdText
