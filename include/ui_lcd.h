#pragma once

#include <cstdint>
#include <ctime>

#include "config.h"
#include "rtc_ds1307.h"
#include "sensors.h"
#include "sprayer.h"

// Custom HD44780 glyph indices (1..5; avoid 0 so C-strings never truncate)
constexpr char GLYPH_DROP    = '\x01';
constexpr char GLYPH_WIFI_OK = '\x02';
constexpr char GLYPH_WIFI_NO = '\x03';
constexpr char GLYPH_SPRAY   = '\x04';
constexpr char GLYPH_CURSOR  = '\x05';

struct LcdFrame {
  char row0[17];
  char row1[17];
  bool backlightOn;
};

struct UiActions {
  bool          saveConfig           = false;
  bool          setManualTime        = false;
  bool          requestNtpSync       = false;
  bool          requestEnterSetup    = false;
  bool          requestExitSetup     = false;
  bool          requestManualStart   = false;
  bool          requestManualStop    = false;
  bool          requestEmergencyStop = false;
  bool          modeChanged          = false;
  SprayerMode   newMode              = SprayerMode::OFF;
  SprayerConfig editedConfig{};
  RtcDateTime   manualLocalTime{};
};

class UiController {
 public:
  void init(uint32_t nowMs);
  void showToast(const char* line0, const char* line1, uint32_t nowMs, uint32_t durationMs = 1500);
  void wakeBacklight(uint32_t nowMs);

  bool isInMenu() const { return screen_ != Screen::HOME; }
  bool isNumericEditActive() const;

  UiActions handleButton(const ButtonEvent& ev,
                         const SprayerEngine& engine,
                         const NetworkState& net,
                         bool waterLow,
                         uint32_t nowMs,
                         const struct tm* localNow = nullptr);

  void tick(uint32_t nowMs, bool setupModeActive, bool pumpOn, bool waterLow);

  void renderFrame(const SprayerEngine& engine,
                   const TelemetrySnapshot& tel,
                   const NetworkState& net,
                   const struct tm* localNow,
                   uint32_t nowMs,
                   LcdFrame& out) const;

 private:
  enum class Screen : uint8_t {
    HOME = 0,
    MAIN_MENU,
    MODE_MENU,
    EDIT_INT_DELAY,
    EDIT_INT_ACTIVE,
    EDIT_SCH_COUNT,
    EDIT_SCH_TIME,
    EDIT_SCH_ACTIVE,
    TIME_MENU,
    EDIT_TIME_DATE,
    EDIT_TIME_CLOCK,
    MANUAL_CONFIRM
  };

  void enterMainMenu(uint32_t nowMs, bool resetCursor);
  void returnHome(uint32_t nowMs);

  Screen        screen_          = Screen::HOME;
  uint8_t       homePage_        = 0;  // 0..2
  uint8_t       menuCursor_      = 0;
  uint8_t       editField_       = 0;  // 0=H/M, 1=M/S, 2=S
  uint8_t       editSlotIdx_     = 0;  // 0..3
  SprayerConfig draftCfg_{};
  uint16_t      draftDelayH_     = 0;
  uint8_t       draftDelayM_     = 0;
  uint8_t       draftDelayS_     = 0;
  uint8_t       draftActM_       = 0;
  uint8_t       draftActS_       = 0;
  RtcDateTime   draftTime_{2026, 1, 1, 7, 0, 0};
  uint8_t       manualChoice_    = 1;  // 0=Ya, 1=Tidak (safe default)

  bool          backlightOn_     = true;
  bool          setupActive_     = false;
  bool          waterBlinkPhase_ = false;
  uint32_t      lastActivityMs_  = 0;
  uint32_t      lastPageMoveMs_  = 0;
  uint32_t      lastEditStepMs_  = 0;
  uint32_t      lastBlinkMs_     = 0;

  bool          toastActive_     = false;
  uint32_t      toastStartMs_    = 0;
  uint32_t      toastEndMs_      = 0;
  char          toastRow0_[48]   = "";
  char          toastRow1_[48]   = "";
};

#ifdef ARDUINO
void lcdHwInit(uint8_t sdaPin, uint8_t sclPin);
void lcdHwApply(const LcdFrame& frame, bool force = false);
#endif
