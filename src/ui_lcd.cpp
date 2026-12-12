#include "ui_lcd.h"

#include <cstdio>
#include <cstring>

#include "storage.h"
#include "tz_utils.h"

#ifdef ARDUINO
#include <Arduino.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#endif

static void pad16(char* dst, const char* src) {
  size_t i = 0;
  if (src != nullptr) {
    while (i < 16 && src[i] != '\0') {
      dst[i] = src[i];
      ++i;
    }
  }
  while (i < 16) {
    dst[i++] = ' ';
  }
  dst[16] = '\0';
}

static void formatScrollWindow(char* dst, size_t width, const char* src, uint32_t elapsedMs) {
  constexpr uint32_t kStartPauseMs = 800;
  constexpr uint32_t kStepMs       = 350;
  constexpr uint32_t kEndPauseMs   = 1000;

  if (dst == nullptr || width == 0) return;
  size_t len = (src != nullptr) ? strlen(src) : 0;

  size_t offset = 0;
  if (len > width) {
    size_t   maxOffset = len - width;
    uint32_t moveMs    = static_cast<uint32_t>(maxOffset) * kStepMs;
    uint32_t cycleMs   = kStartPauseMs + moveMs + kEndPauseMs;
    uint32_t phase     = elapsedMs % cycleMs;
    if (phase < kStartPauseMs) {
      offset = 0;
    } else if (phase < kStartPauseMs + moveMs) {
      offset = static_cast<size_t>((phase - kStartPauseMs) / kStepMs);
    } else {
      offset = maxOffset;
    }
  }

  size_t i = 0;
  while (i < width && (offset + i) < len) {
    dst[i] = src[offset + i];
    ++i;
  }
  while (i < width) {
    dst[i++] = ' ';
  }
  dst[width] = '\0';
}

static int32_t wrapAdjust(int32_t val, int32_t minVal, int32_t maxVal, int32_t delta) {
  int32_t span = maxVal - minVal + 1;
  int32_t offset = ((val - minVal) + delta) % span;
  if (offset < 0) offset += span;
  return minVal + offset;
}

void UiController::init(uint32_t nowMs) {
  screen_          = Screen::HOME;
  homePage_        = 0;
  menuCursor_      = 0;
  backlightOn_     = true;
  setupActive_     = false;
  waterBlinkPhase_ = false;
  lastActivityMs_  = nowMs;
  lastPageMoveMs_  = nowMs;
  lastEditStepMs_  = nowMs;
  lastBlinkMs_     = nowMs;
  toastActive_     = false;
}

void UiController::showToast(const char* line0, const char* line1, uint32_t nowMs, uint32_t durationMs) {
  snprintf(toastRow0_, sizeof(toastRow0_), "%s", (line0 != nullptr) ? line0 : "");
  snprintf(toastRow1_, sizeof(toastRow1_), "%s", (line1 != nullptr) ? line1 : "");
  toastActive_    = true;
  toastStartMs_   = nowMs;
  toastEndMs_     = nowMs + durationMs;
  backlightOn_    = true;
  lastActivityMs_ = nowMs;
}

void UiController::wakeBacklight(uint32_t nowMs) {
  backlightOn_    = true;
  lastActivityMs_ = nowMs;
}

bool UiController::isNumericEditActive() const {
  return screen_ == Screen::EDIT_INT_DELAY ||
         screen_ == Screen::EDIT_INT_ACTIVE ||
         screen_ == Screen::EDIT_SCH_COUNT ||
         screen_ == Screen::EDIT_SCH_TIME ||
         screen_ == Screen::EDIT_SCH_ACTIVE ||
         screen_ == Screen::EDIT_TIME_DATE ||
         screen_ == Screen::EDIT_TIME_CLOCK;
}

void UiController::enterMainMenu(uint32_t nowMs, bool resetCursor) {
  screen_ = Screen::MAIN_MENU;
  if (resetCursor) {
    menuCursor_ = 0;
  }
  lastActivityMs_ = nowMs;
}

void UiController::returnHome(uint32_t nowMs) {
  screen_         = Screen::HOME;
  homePage_       = 0;
  lastActivityMs_ = nowMs;
}

void UiController::tick(uint32_t nowMs, bool setupModeActive, bool pumpOn, bool waterLow) {
  (void)pumpOn;
  setupActive_ = setupModeActive;

  if (toastActive_ && static_cast<int32_t>(nowMs - toastEndMs_) >= 0) {
    toastActive_ = false;
  }

  if (waterLow) {
    if (nowMs - lastBlinkMs_ >= WATER_ALERT_BLINK_MS) {
      lastBlinkMs_     = nowMs;
      waterBlinkPhase_ = !waterBlinkPhase_;
    }
  } else {
    waterBlinkPhase_ = false;
  }

  if (setupActive_) {
    backlightOn_    = true;
    lastActivityMs_ = nowMs;
    if (screen_ != Screen::HOME) {
      screen_ = Screen::HOME;
    }
    return;
  }

  if (screen_ == Screen::HOME && homePage_ != 0 && (nowMs - lastPageMoveMs_ >= HOME_PAGE_RETURN_MS)) {
    homePage_ = 0;
  }

  if (screen_ != Screen::HOME && (nowMs - lastActivityMs_ >= MENU_AUTO_EXIT_MS)) {
    screen_   = Screen::HOME;
    homePage_ = 0;
  }

  if (backlightOn_ && !toastActive_ && (nowMs - lastActivityMs_ >= BACKLIGHT_SLEEP_MS)) {
    backlightOn_ = false;
  }
}

UiActions UiController::handleButton(const ButtonEvent& ev,
                                     const SprayerEngine& engine,
                                     const NetworkState& net,
                                     bool waterLow,
                                     uint32_t nowMs,
                                     const struct tm* localNow) {
  UiActions act;
  if (ev.type == ButtonEventType::NONE) {
    return act;
  }

  // First button press while backlight is asleep ONLY wakes the backlight
  if (!backlightOn_) {
    backlightOn_    = true;
    lastActivityMs_ = nowMs;
    return act;
  }

  lastActivityMs_ = nowMs;

  // Dismiss toast immediately on Center click, ignore other presses during toast
  if (toastActive_) {
    if (ev.id == ButtonId::CENTER && ev.type == ButtonEventType::SHORT_RELEASE) {
      toastActive_ = false;
    }
    return act;
  }

  // Setup Mode: BTN3 exits Setup Mode
  if (net.setupModeActive || setupActive_) {
    if (ev.id == ButtonId::BOTTOM &&
        (ev.type == ButtonEventType::SHORT_RELEASE || ev.type == ButtonEventType::LONG_1S)) {
      act.requestExitSetup = true;
    }
    return act;
  }

  // --------------------------------------------------------------------------
  // HOME SCREEN
  // --------------------------------------------------------------------------
  if (screen_ == Screen::HOME) {
    if (ev.id == ButtonId::BOTTOM && ev.type == ButtonEventType::LONG_2S) {
      if (engine.isPumpOn()) {
        act.requestEmergencyStop = true;
      }
      return act;
    }
    if (ev.id == ButtonId::CENTER && ev.type == ButtonEventType::SHORT_RELEASE) {
      enterMainMenu(nowMs, true);
      return act;
    }
    if (ev.id == ButtonId::TOP && ev.type == ButtonEventType::SHORT_RELEASE) {
      homePage_       = (homePage_ == 0) ? 2 : static_cast<uint8_t>(homePage_ - 1);
      lastPageMoveMs_ = nowMs;
      return act;
    }
    if (ev.id == ButtonId::BOTTOM && ev.type == ButtonEventType::SHORT_RELEASE) {
      homePage_       = static_cast<uint8_t>((homePage_ + 1) % 3);
      lastPageMoveMs_ = nowMs;
      return act;
    }
    return act;
  }

  // --------------------------------------------------------------------------
  // MAIN MENU (7 items: 0..6)
  // --------------------------------------------------------------------------
  if (screen_ == Screen::MAIN_MENU) {
    if (ev.id == ButtonId::BOTTOM && ev.type == ButtonEventType::LONG_1S) {
      returnHome(nowMs);
      return act;
    }
    if (ev.id == ButtonId::TOP && ev.type == ButtonEventType::SHORT_RELEASE) {
      menuCursor_ = (menuCursor_ == 0) ? 6 : static_cast<uint8_t>(menuCursor_ - 1);
      return act;
    }
    if (ev.id == ButtonId::BOTTOM && ev.type == ButtonEventType::SHORT_RELEASE) {
      menuCursor_ = static_cast<uint8_t>((menuCursor_ + 1) % 7);
      return act;
    }
    if (ev.id == ButtonId::CENTER && ev.type == ButtonEventType::SHORT_RELEASE) {
      switch (menuCursor_) {
        case 0:  // Mode Operasi
          screen_     = Screen::MODE_MENU;
          menuCursor_ = static_cast<uint8_t>(engine.getConfig().mode);
          break;
        case 1: {  // Atur Jeda
          draftCfg_       = engine.getConfig();
          uint32_t d      = draftCfg_.intervalDelaySec;
          draftDelayH_    = static_cast<uint16_t>(d / 3600UL);
          draftDelayM_    = static_cast<uint8_t>((d % 3600UL) / 60UL);
          draftDelayS_    = static_cast<uint8_t>(d % 60UL);
          draftActM_      = static_cast<uint8_t>(draftCfg_.intervalActiveSec / 60U);
          draftActS_      = static_cast<uint8_t>(draftCfg_.intervalActiveSec % 60U);
          editField_      = 0;
          lastEditStepMs_ = nowMs;
          screen_         = Screen::EDIT_INT_DELAY;
          break;
        }
        case 2:  // Atur Jadwal
          draftCfg_       = engine.getConfig();
          editSlotIdx_    = 0;
          editField_      = 0;
          lastEditStepMs_ = nowMs;
          screen_         = Screen::EDIT_SCH_COUNT;
          break;
        case 3:  // Pompa Manual
          manualChoice_ = 1;  // Default "Tidak"
          screen_       = Screen::MANUAL_CONFIRM;
          break;
        case 4:  // Atur Waktu
          screen_     = Screen::TIME_MENU;
          menuCursor_ = 0;
          break;
        case 5:  // Atur Wi-Fi
          act.requestEnterSetup = true;
          returnHome(nowMs);
          break;
        case 6:  // < Keluar
        default:
          returnHome(nowMs);
          break;
      }
    }
    return act;
  }

  // --------------------------------------------------------------------------
  // MODE SUBMENU (0=Mati, 1=Jeda Waktu, 2=Jadwal Harian, 3=< Kembali)
  // --------------------------------------------------------------------------
  if (screen_ == Screen::MODE_MENU) {
    if (ev.id == ButtonId::BOTTOM && ev.type == ButtonEventType::LONG_1S) {
      enterMainMenu(nowMs, true);
      return act;
    }
    if (ev.id == ButtonId::TOP && ev.type == ButtonEventType::SHORT_RELEASE) {
      menuCursor_ = (menuCursor_ == 0) ? 3 : static_cast<uint8_t>(menuCursor_ - 1);
      return act;
    }
    if (ev.id == ButtonId::BOTTOM && ev.type == ButtonEventType::SHORT_RELEASE) {
      menuCursor_ = static_cast<uint8_t>((menuCursor_ + 1) % 4);
      return act;
    }
    if (ev.id == ButtonId::CENTER && ev.type == ButtonEventType::SHORT_RELEASE) {
      if (menuCursor_ < 3) {
        act.modeChanged = true;
        act.newMode     = static_cast<SprayerMode>(menuCursor_);
        showToast(LcdText::TOAST_SAVED, "", nowMs, 1000);
      }
      enterMainMenu(nowMs, true);
    }
    return act;
  }

  // --------------------------------------------------------------------------
  // TIME SUBMENU (0=Sinkron NTP, 1=Atur Manual, 2=< Kembali)
  // --------------------------------------------------------------------------
  if (screen_ == Screen::TIME_MENU) {
    if (ev.id == ButtonId::BOTTOM && ev.type == ButtonEventType::LONG_1S) {
      menuCursor_ = 4;
      enterMainMenu(nowMs, false);
      return act;
    }
    if (ev.id == ButtonId::TOP && ev.type == ButtonEventType::SHORT_RELEASE) {
      menuCursor_ = (menuCursor_ == 0) ? 2 : static_cast<uint8_t>(menuCursor_ - 1);
      return act;
    }
    if (ev.id == ButtonId::BOTTOM && ev.type == ButtonEventType::SHORT_RELEASE) {
      menuCursor_ = static_cast<uint8_t>((menuCursor_ + 1) % 3);
      return act;
    }
    if (ev.id == ButtonId::CENTER && ev.type == ButtonEventType::SHORT_RELEASE) {
      if (menuCursor_ == 0) {  // Sinkron NTP
        menuCursor_ = 4;
        if (!net.wifiConnected) {
          showToast(LcdText::TOAST_WIFI_OFF, LcdText::TOAST_SYNC_CANCEL, nowMs, 2000);
        } else {
          act.requestNtpSync = true;
          showToast(LcdText::TOAST_NTP_SYNCING, "", nowMs, 1500);
        }
        enterMainMenu(nowMs, false);
      } else if (menuCursor_ == 1) {  // Atur Manual
        int yr = (localNow != nullptr) ? (localNow->tm_year + 1900) : 0;
        if (net.timeSynced && localNow != nullptr &&
            yr >= static_cast<int>(RTC_MIN_VALID_YEAR) &&
            yr <= static_cast<int>(RTC_MAX_VALID_YEAR)) {
          draftTime_.year   = static_cast<uint16_t>(yr);
          draftTime_.month  = static_cast<uint8_t>(localNow->tm_mon + 1);
          draftTime_.day    = static_cast<uint8_t>(localNow->tm_mday);
          draftTime_.hour   = static_cast<uint8_t>(localNow->tm_hour);
          draftTime_.minute = static_cast<uint8_t>(localNow->tm_min);
          draftTime_.second = 0;
        } else {
          draftTime_ = {2026, 1, 1, 7, 0, 0};
        }
        menuCursor_     = 4;
        editField_      = 0;
        lastEditStepMs_ = nowMs;
        screen_         = Screen::EDIT_TIME_DATE;
      } else {  // < Kembali
        menuCursor_ = 4;
        enterMainMenu(nowMs, false);
      }
    }
    return act;
  }

  // --------------------------------------------------------------------------
  // MANUAL PUMP CONFIRM (0=Ya, 1=Tidak)
  // --------------------------------------------------------------------------
  if (screen_ == Screen::MANUAL_CONFIRM) {
    if (ev.id == ButtonId::BOTTOM && ev.type == ButtonEventType::LONG_1S) {
      enterMainMenu(nowMs, false);
      return act;
    }
    if ((ev.id == ButtonId::TOP || ev.id == ButtonId::BOTTOM) &&
        ev.type == ButtonEventType::SHORT_RELEASE) {
      manualChoice_ = (manualChoice_ == 0) ? 1 : 0;
      return act;
    }
    if (ev.id == ButtonId::CENTER && ev.type == ButtonEventType::SHORT_RELEASE) {
      if (manualChoice_ == 0) {  // Ya
        if (engine.isManualActive()) {
          act.requestManualStop = true;
          returnHome(nowMs);
        } else if (waterLow) {
          showToast(LcdText::TOAST_WATER_LOW, "", nowMs, 1500);
          enterMainMenu(nowMs, false);
        } else {
          act.requestManualStart = true;
          returnHome(nowMs);
        }
      } else {
        enterMainMenu(nowMs, false);
      }
    }
    return act;
  }

  // --------------------------------------------------------------------------
  // NUMERIC EDITORS (BTN2 LONG_1S = Cancel, BTN2 SHORT = Next/Save,
  //                  BTN1 = +step, BTN3 = -step)
  // --------------------------------------------------------------------------
  if (ev.id == ButtonId::CENTER && ev.type == ButtonEventType::LONG_1S) {
    enterMainMenu(nowMs, false);
    return act;
  }

  int32_t delta = 0;
  if (ev.type == ButtonEventType::PRESS || ev.type == ButtonEventType::HOLD_REPEAT) {
    if (ev.id == ButtonId::TOP) {
      delta = static_cast<int32_t>(ev.stepMultiplier);
    } else if (ev.id == ButtonId::BOTTOM) {
      delta = -static_cast<int32_t>(ev.stepMultiplier);
    }
  }

  if (delta != 0) {
    lastEditStepMs_ = nowMs;
  }

  if (screen_ == Screen::EDIT_INT_DELAY) {
    if (delta != 0) {
      if (editField_ == 0) {
        draftDelayH_ = static_cast<uint16_t>(wrapAdjust(draftDelayH_, 0, 999, delta));
      } else if (editField_ == 1) {
        draftDelayM_ = static_cast<uint8_t>(wrapAdjust(draftDelayM_, 0, 59, delta));
      } else {
        draftDelayS_ = static_cast<uint8_t>(wrapAdjust(draftDelayS_, 0, 59, delta));
      }
    } else if (ev.id == ButtonId::CENTER && ev.type == ButtonEventType::SHORT_RELEASE) {
      if (editField_ < 2) {
        ++editField_;
        lastEditStepMs_ = nowMs;
      } else {
        uint32_t total = static_cast<uint32_t>(draftDelayH_) * 3600UL +
                         static_cast<uint32_t>(draftDelayM_) * 60UL +
                         static_cast<uint32_t>(draftDelayS_);
        if (total < MIN_INTERVAL_DELAY_SEC) total = MIN_INTERVAL_DELAY_SEC;
        draftCfg_.intervalDelaySec = total;
        editField_                 = 0;
        lastEditStepMs_            = nowMs;
        screen_                    = Screen::EDIT_INT_ACTIVE;
      }
    }
    return act;
  }

  if (screen_ == Screen::EDIT_INT_ACTIVE) {
    if (delta != 0) {
      if (editField_ == 0) {
        draftActM_ = static_cast<uint8_t>(wrapAdjust(draftActM_, 0, 60, delta));
      } else {
        draftActS_ = static_cast<uint8_t>(wrapAdjust(draftActS_, 0, 59, delta));
      }
    } else if (ev.id == ButtonId::CENTER && ev.type == ButtonEventType::SHORT_RELEASE) {
      if (editField_ == 0) {
        editField_      = 1;
        lastEditStepMs_ = nowMs;
      } else {
        uint16_t total = static_cast<uint16_t>(draftActM_) * 60U + static_cast<uint16_t>(draftActS_);
        if (total < MIN_ACTIVE_SEC) total = MIN_ACTIVE_SEC;
        draftCfg_.intervalActiveSec = total;
        sanitizeConfig(draftCfg_);
        act.saveConfig   = true;
        act.editedConfig = draftCfg_;
        showToast(LcdText::TOAST_SAVED, "", nowMs, 1000);
        enterMainMenu(nowMs, false);
      }
    }
    return act;
  }

  if (screen_ == Screen::EDIT_SCH_COUNT) {
    if (delta != 0) {
      int32_t step = (delta > 0) ? 1 : -1;
      draftCfg_.scheduleCount = static_cast<uint8_t>(
          wrapAdjust(draftCfg_.scheduleCount, 1, MAX_SCHEDULE_SLOTS, step));
    } else if (ev.id == ButtonId::CENTER && ev.type == ButtonEventType::SHORT_RELEASE) {
      editSlotIdx_    = 0;
      editField_      = 0;
      lastEditStepMs_ = nowMs;
      screen_         = Screen::EDIT_SCH_TIME;
    }
    return act;
  }

  if (screen_ == Screen::EDIT_SCH_TIME) {
    ScheduleSlot& slot = draftCfg_.slots[editSlotIdx_];
    if (delta != 0) {
      if (editField_ == 0) {
        slot.hour = static_cast<uint8_t>(wrapAdjust(slot.hour, 0, 23, delta));
      } else {
        slot.minute = static_cast<uint8_t>(wrapAdjust(slot.minute, 0, 59, delta));
      }
    } else if (ev.id == ButtonId::CENTER && ev.type == ButtonEventType::SHORT_RELEASE) {
      if (editField_ == 0) {
        editField_      = 1;
        lastEditStepMs_ = nowMs;
      } else {
        draftActM_      = static_cast<uint8_t>(slot.activeSec / 60U);
        draftActS_      = static_cast<uint8_t>(slot.activeSec % 60U);
        editField_      = 0;
        lastEditStepMs_ = nowMs;
        screen_         = Screen::EDIT_SCH_ACTIVE;
      }
    }
    return act;
  }

  if (screen_ == Screen::EDIT_SCH_ACTIVE) {
    if (delta != 0) {
      if (editField_ == 0) {
        draftActM_ = static_cast<uint8_t>(wrapAdjust(draftActM_, 0, 60, delta));
      } else {
        draftActS_ = static_cast<uint8_t>(wrapAdjust(draftActS_, 0, 59, delta));
      }
    } else if (ev.id == ButtonId::CENTER && ev.type == ButtonEventType::SHORT_RELEASE) {
      if (editField_ == 0) {
        editField_      = 1;
        lastEditStepMs_ = nowMs;
      } else {
        uint16_t total = static_cast<uint16_t>(draftActM_) * 60U + static_cast<uint16_t>(draftActS_);
        if (total < MIN_ACTIVE_SEC) total = MIN_ACTIVE_SEC;
        draftCfg_.slots[editSlotIdx_].activeSec = total;
        if (editSlotIdx_ + 1 < draftCfg_.scheduleCount) {
          ++editSlotIdx_;
          editField_      = 0;
          lastEditStepMs_ = nowMs;
          screen_         = Screen::EDIT_SCH_TIME;
        } else {
          sanitizeConfig(draftCfg_);
          act.saveConfig   = true;
          act.editedConfig = draftCfg_;
          showToast(LcdText::TOAST_SAVED, "", nowMs, 1000);
          enterMainMenu(nowMs, false);
        }
      }
    }
    return act;
  }

  if (screen_ == Screen::EDIT_TIME_DATE) {
    if (delta != 0) {
      if (editField_ == 0) {
        uint8_t maxD   = daysInMonth(draftTime_.year, draftTime_.month);
        draftTime_.day = static_cast<uint8_t>(wrapAdjust(draftTime_.day, 1, maxD, delta));
      } else if (editField_ == 1) {
        draftTime_.month = static_cast<uint8_t>(wrapAdjust(draftTime_.month, 1, 12, delta));
        uint8_t maxD     = daysInMonth(draftTime_.year, draftTime_.month);
        if (draftTime_.day > maxD) draftTime_.day = maxD;
      } else {
        draftTime_.year = static_cast<uint16_t>(
            wrapAdjust(draftTime_.year, RTC_MIN_VALID_YEAR, RTC_MAX_VALID_YEAR, delta));
        uint8_t maxD = daysInMonth(draftTime_.year, draftTime_.month);
        if (draftTime_.day > maxD) draftTime_.day = maxD;
      }
    } else if (ev.id == ButtonId::CENTER && ev.type == ButtonEventType::SHORT_RELEASE) {
      if (editField_ < 2) {
        ++editField_;
        lastEditStepMs_ = nowMs;
      } else {
        editField_      = 0;
        lastEditStepMs_ = nowMs;
        screen_         = Screen::EDIT_TIME_CLOCK;
      }
    }
    return act;
  }

  if (screen_ == Screen::EDIT_TIME_CLOCK) {
    if (delta != 0) {
      if (editField_ == 0) {
        draftTime_.hour = static_cast<uint8_t>(wrapAdjust(draftTime_.hour, 0, 23, delta));
      } else {
        draftTime_.minute = static_cast<uint8_t>(wrapAdjust(draftTime_.minute, 0, 59, delta));
      }
    } else if (ev.id == ButtonId::CENTER && ev.type == ButtonEventType::SHORT_RELEASE) {
      if (editField_ == 0) {
        editField_      = 1;
        lastEditStepMs_ = nowMs;
      } else {
        draftTime_.second   = 0;
        act.setManualTime   = true;
        act.manualLocalTime = draftTime_;
        showToast(LcdText::TOAST_SAVED, "", nowMs, 1000);
        enterMainMenu(nowMs, false);
      }
    }
    return act;
  }

  return act;
}

static void renderTwoRowMenu(const char* const* items,
                             uint8_t count,
                             uint8_t cursor,
                             uint32_t elapsedMs,
                             LcdFrame& out) {
  uint8_t topIdx = (cursor + 1 < count) ? cursor : (count > 1 ? static_cast<uint8_t>(count - 2) : 0);
  char s0[16];
  char s1[16];
  char b0[17];
  char b1[17];
  formatScrollWindow(s0, 15, items[topIdx], (topIdx == cursor) ? elapsedMs : 0);
  snprintf(b0, sizeof(b0), "%c%s", (topIdx == cursor) ? GLYPH_CURSOR : ' ', s0);
  if (topIdx + 1 < count) {
    formatScrollWindow(s1, 15, items[topIdx + 1], (topIdx + 1 == cursor) ? elapsedMs : 0);
    snprintf(b1, sizeof(b1), "%c%s", (topIdx + 1 == cursor) ? GLYPH_CURSOR : ' ', s1);
  } else {
    b1[0] = '\0';
  }
  pad16(out.row0, b0);
  pad16(out.row1, b1);
}

void UiController::renderFrame(const SprayerEngine& engine,
                               const TelemetrySnapshot& tel,
                               const NetworkState& net,
                               const struct tm* localNow,
                               uint32_t nowMs,
                               LcdFrame& out) const {
  out.backlightOn = backlightOn_;

  if (toastActive_) {
    uint32_t elapsed = (nowMs >= toastStartMs_) ? (nowMs - toastStartMs_) : 0;
    formatScrollWindow(out.row0, 16, toastRow0_, elapsed);
    formatScrollWindow(out.row1, 16, toastRow1_, elapsed);
    return;
  }

  if (net.setupModeActive || setupActive_) {
    char r0[20];
    snprintf(r0, sizeof(r0), "AP: %-12.12s", AP_SSID);
    pad16(out.row0, r0);
    pad16(out.row1, "192.168.4.1 B3:X");
    return;
  }

  char r0[48];
  char r1[48];
  bool blinkHide = ((nowMs - lastEditStepMs_) > 400) && (((nowMs / 400) & 1U) == 1U);

  if (screen_ == Screen::HOME) {
    if (homePage_ == 0) {
      // Row 0: "28.5C \x01OK \x0214:32" (16 chars exact)
      char tempBuf[6];
      if (!tel.tempInitDone) {
        snprintf(tempBuf, sizeof(tempBuf), "--.-C");
      } else if (!tel.tempValid) {
        snprintf(tempBuf, sizeof(tempBuf), "T:ERR");
      } else if (tel.tempC >= 100.0f || tel.tempC < -9.9f) {
        snprintf(tempBuf, sizeof(tempBuf), "%4.0fC", tel.tempC);
      } else {
        snprintf(tempBuf, sizeof(tempBuf), "%4.1fC", tel.tempC);
      }

      char clkBuf[6];
      if (net.timeSynced && localNow != nullptr) {
        snprintf(clkBuf, sizeof(clkBuf), "%02d:%02d", localNow->tm_hour, localNow->tm_min);
      } else {
        snprintf(clkBuf, sizeof(clkBuf), "--:--");
      }

      snprintf(r0, sizeof(r0), "%-5.5s %c%s %c%5.5s",
               tempBuf,
               GLYPH_DROP,
               tel.waterLow ? "!!" : "OK",
               net.wifiConnected ? GLYPH_WIFI_OK : GLYPH_WIFI_NO,
               clkBuf);
      pad16(out.row0, r0);

      // Row 1 by live state
      if (tel.waterLow && waterBlinkPhase_) {
        pad16(out.row1, LcdText::WATER_LOW_ALERT);
      } else if (tel.manualActive) {
        uint32_t m = tel.manualElapsedSec / 60U;
        uint32_t s = tel.manualElapsedSec % 60U;
        snprintf(r1, sizeof(r1), "%cMANUAL   %02lu:%02lu",
                 GLYPH_SPRAY, static_cast<unsigned long>(m), static_cast<unsigned long>(s));
        pad16(out.row1, r1);
      } else if (tel.sprayingActive) {
        uint32_t m = tel.remainingSec / 60U;
        uint32_t s = tel.remainingSec % 60U;
        snprintf(r1, sizeof(r1), "%cSEMPROT  %02lu:%02lu",
                 GLYPH_SPRAY, static_cast<unsigned long>(m), static_cast<unsigned long>(s));
        pad16(out.row1, r1);
      } else if (tel.mode == SprayerMode::INTERVAL) {
        uint32_t h = tel.remainingSec / 3600UL;
        uint32_t m = (tel.remainingSec % 3600UL) / 60UL;
        uint32_t s = tel.remainingSec % 60UL;
        snprintf(r1, sizeof(r1), "JEDA  %03lu:%02lu:%02lu",
                 static_cast<unsigned long>(h),
                 static_cast<unsigned long>(m),
                 static_cast<unsigned long>(s));
        pad16(out.row1, r1);
      } else if (tel.mode == SprayerMode::SCHEDULE) {
        if (!net.timeSynced || tel.nextSlotIndex < 0) {
          pad16(out.row1, LcdText::WAIT_NTP);
        } else {
          const ScheduleSlot& sl = engine.getConfig().slots[tel.nextSlotIndex];
          uint16_t am = sl.activeSec / 60U;
          uint16_t as = sl.activeSec % 60U;
          snprintf(r1, sizeof(r1), "J%d>%02u:%02u  %02u:%02u",
                   static_cast<int>(tel.nextSlotIndex + 1),
                   sl.hour, sl.minute, am, as);
          pad16(out.row1, r1);
        }
      } else {
        pad16(out.row1, LcdText::MODE_OFF_HOME);
      }
      return;
    }

    if (homePage_ == 1) {
      // Page 2: Date, Timezone & Wi-Fi
      char tzBuf[10];
      if (net.tzLabel[0] != '\0') {
        snprintf(tzBuf, sizeof(tzBuf), "%s", net.tzLabel);
      } else {
        formatTzShortLabel(engine.getConfig().tzOffsetSec, tzBuf, sizeof(tzBuf));
      }
      if (net.timeSynced && localNow != nullptr) {
        snprintf(r0, sizeof(r0), "%02d/%02d/%02d %-7.7s",
                 localNow->tm_mday,
                 localNow->tm_mon + 1,
                 (localNow->tm_year + 1900) % 100,
                 tzBuf);
      } else {
        snprintf(r0, sizeof(r0), "--/--/-- %-7.7s", tzBuf);
      }
      pad16(out.row0, r0);

      if (net.wifiConnected) {
        char ssidWin[12];
        uint32_t elapsed = (nowMs >= lastPageMoveMs_) ? (nowMs - lastPageMoveMs_) : 0;
        formatScrollWindow(ssidWin, 11, net.ssid, elapsed);
        snprintf(r1, sizeof(r1), "WiFi:%s", ssidWin);
      } else if (net.wifiConnecting) {
        snprintf(r1, sizeof(r1), "WiFi:SAMBUNG...");
      } else if (net.ssid[0] == '\0' && engine.getConfig().wifiSsid[0] == '\0') {
        snprintf(r1, sizeof(r1), "WiFi:BELUM ATUR");
      } else {
        snprintf(r1, sizeof(r1), "WiFi:TERPUTUS");
      }
      pad16(out.row1, r1);
      return;
    }

    // Page 3: Active Configuration Summary
    const SprayerConfig& c = engine.getConfig();
    if (c.mode == SprayerMode::INTERVAL) {
      uint32_t h = c.intervalDelaySec / 3600UL;
      uint32_t m = (c.intervalDelaySec % 3600UL) / 60UL;
      uint32_t s = c.intervalDelaySec % 60UL;
      snprintf(r0, sizeof(r0), "JEDA: %03lu:%02lu:%02lu",
               static_cast<unsigned long>(h),
               static_cast<unsigned long>(m),
               static_cast<unsigned long>(s));
      snprintf(r1, sizeof(r1), "AKTIF: %02u:%02u",
               static_cast<unsigned>(c.intervalActiveSec / 60U),
               static_cast<unsigned>(c.intervalActiveSec % 60U));
      pad16(out.row0, r0);
      pad16(out.row1, r1);
    } else if (c.mode == SprayerMode::SCHEDULE) {
      snprintf(r0, sizeof(r0), "JADWAL (%u SLOT)", c.scheduleCount);
      uint8_t pairBase = (c.scheduleCount > 2 && ((nowMs / 2500U) & 1U)) ? 2 : 0;
      if (pairBase + 1 < c.scheduleCount) {
        snprintf(r1, sizeof(r1), "%02u:%02u  %02u:%02u",
                 c.slots[pairBase].hour, c.slots[pairBase].minute,
                 c.slots[pairBase + 1].hour, c.slots[pairBase + 1].minute);
      } else {
        snprintf(r1, sizeof(r1), "%02u:%02u",
                 c.slots[pairBase].hour, c.slots[pairBase].minute);
      }
      pad16(out.row0, r0);
      pad16(out.row1, r1);
    } else {
      pad16(out.row0, "MODE: MATI");
      pad16(out.row1, "OK=BUKA MENU");
    }
    return;
  }

  if (screen_ == Screen::MAIN_MENU) {
    static const char* const kMainItems[7] = {
        LcdText::MENU_MODE,
        LcdText::MENU_INTERVAL,
        LcdText::MENU_SCHEDULE,
        LcdText::MENU_MANUAL,
        LcdText::MENU_TIME,
        LcdText::MENU_WIFI,
        LcdText::MENU_EXIT};
    uint32_t elapsed = (nowMs >= lastActivityMs_) ? (nowMs - lastActivityMs_) : 0;
    renderTwoRowMenu(kMainItems, 7, menuCursor_, elapsed, out);
    return;
  }

  if (screen_ == Screen::MODE_MENU) {
    static const char* const kModeItems[4] = {
        LcdText::MODE_OFF_ITEM,
        LcdText::MODE_INT_ITEM,
        LcdText::MODE_SCH_ITEM,
        LcdText::MENU_BACK};
    uint32_t elapsed = (nowMs >= lastActivityMs_) ? (nowMs - lastActivityMs_) : 0;
    renderTwoRowMenu(kModeItems, 4, menuCursor_, elapsed, out);
    return;
  }

  if (screen_ == Screen::TIME_MENU) {
    static const char* const kTimeItems[3] = {
        LcdText::TIME_SYNC_NTP,
        LcdText::TIME_SET_MANUAL,
        LcdText::MENU_BACK};
    uint32_t elapsed = (nowMs >= lastActivityMs_) ? (nowMs - lastActivityMs_) : 0;
    renderTwoRowMenu(kTimeItems, 3, menuCursor_, elapsed, out);
    return;
  }

  if (screen_ == Screen::MANUAL_CONFIRM) {
    pad16(out.row0, engine.isManualActive() ? "Matikan Pompa?" : "Nyalakan Pompa?");
    snprintf(r1, sizeof(r1), "%cYa     %cTidak",
             (manualChoice_ == 0) ? GLYPH_CURSOR : ' ',
             (manualChoice_ == 1) ? GLYPH_CURSOR : ' ');
    pad16(out.row1, r1);
    return;
  }

  if (screen_ == Screen::EDIT_INT_DELAY) {
    pad16(out.row0, "Jeda: JJJ:MM:DD");
    char f0[4], f1[3], f2[3];
    snprintf(f0, sizeof(f0), (editField_ == 0 && blinkHide) ? "___" : "%03u", draftDelayH_);
    snprintf(f1, sizeof(f1), (editField_ == 1 && blinkHide) ? "__" : "%02u", draftDelayM_);
    snprintf(f2, sizeof(f2), (editField_ == 2 && blinkHide) ? "__" : "%02u", draftDelayS_);
    snprintf(r1, sizeof(r1), "   %s:%s:%s", f0, f1, f2);
    pad16(out.row1, r1);
    return;
  }

  if (screen_ == Screen::EDIT_INT_ACTIVE) {
    pad16(out.row0, "Aktif: MM:DD");
    char f0[3], f1[3];
    snprintf(f0, sizeof(f0), (editField_ == 0 && blinkHide) ? "__" : "%02u", draftActM_);
    snprintf(f1, sizeof(f1), (editField_ == 1 && blinkHide) ? "__" : "%02u", draftActS_);
    snprintf(r1, sizeof(r1), "     %s:%s", f0, f1);
    pad16(out.row1, r1);
    return;
  }

  if (screen_ == Screen::EDIT_SCH_COUNT) {
    pad16(out.row0, "Jml Jadwal (1-4)");
    snprintf(r1, sizeof(r1), "    Slot: %u", draftCfg_.scheduleCount);
    pad16(out.row1, r1);
    return;
  }

  if (screen_ == Screen::EDIT_SCH_TIME) {
    const ScheduleSlot& sl = draftCfg_.slots[editSlotIdx_];
    snprintf(r0, sizeof(r0), "Jadwal %u: JJ:MM", static_cast<unsigned>(editSlotIdx_ + 1));
    pad16(out.row0, r0);
    char f0[3], f1[3];
    snprintf(f0, sizeof(f0), (editField_ == 0 && blinkHide) ? "__" : "%02u", sl.hour);
    snprintf(f1, sizeof(f1), (editField_ == 1 && blinkHide) ? "__" : "%02u", sl.minute);
    snprintf(r1, sizeof(r1), "     %s:%s", f0, f1);
    pad16(out.row1, r1);
    return;
  }

  if (screen_ == Screen::EDIT_SCH_ACTIVE) {
    snprintf(r0, sizeof(r0), "Aktif %u: MM:DD", static_cast<unsigned>(editSlotIdx_ + 1));
    pad16(out.row0, r0);
    char f0[3], f1[3];
    snprintf(f0, sizeof(f0), (editField_ == 0 && blinkHide) ? "__" : "%02u", draftActM_);
    snprintf(f1, sizeof(f1), (editField_ == 1 && blinkHide) ? "__" : "%02u", draftActS_);
    snprintf(r1, sizeof(r1), "     %s:%s", f0, f1);
    pad16(out.row1, r1);
    return;
  }
  if (screen_ == Screen::EDIT_TIME_DATE) {
    pad16(out.row0, "Tgl: HH/BB/TT");
    char f0[3], f1[3], f2[3];
    snprintf(f0, sizeof(f0), (editField_ == 0 && blinkHide) ? "__" : "%02u", draftTime_.day);
    snprintf(f1, sizeof(f1), (editField_ == 1 && blinkHide) ? "__" : "%02u", draftTime_.month);
    snprintf(f2, sizeof(f2), (editField_ == 2 && blinkHide) ? "__" : "%02u",
             static_cast<unsigned>(draftTime_.year % 100U));
    snprintf(r1, sizeof(r1), "    %s/%s/%s", f0, f1, f2);
    pad16(out.row1, r1);
    return;
  }

  if (screen_ == Screen::EDIT_TIME_CLOCK) {
    pad16(out.row0, "Jam: JJ:MM");
    char f0[3], f1[3];
    snprintf(f0, sizeof(f0), (editField_ == 0 && blinkHide) ? "__" : "%02u", draftTime_.hour);
    snprintf(f1, sizeof(f1), (editField_ == 1 && blinkHide) ? "__" : "%02u", draftTime_.minute);
    snprintf(r1, sizeof(r1), "     %s:%s", f0, f1);
    pad16(out.row1, r1);
    return;
  }
}

#ifdef ARDUINO

static LiquidCrystal_I2C* sLcd = nullptr;
static char sLastRow0[17]      = "";
static char sLastRow1[17]      = "";
static bool sLastBacklight     = true;

static bool probeI2CAddress(uint8_t addr) {
  Wire.beginTransmission(addr);
  return (Wire.endTransmission() == 0);
}

static uint8_t scanI2CLcdAddress() {
  if (probeI2CAddress(0x27)) return 0x27;
  if (probeI2CAddress(0x3F)) return 0x3F;
  for (uint8_t addr = 0x20; addr <= 0x27; ++addr) {
    if (addr == 0x27) continue;
    if (probeI2CAddress(addr)) return addr;
  }
  for (uint8_t addr = 0x38; addr <= 0x3F; ++addr) {
    if (addr == 0x3F) continue;
    if (probeI2CAddress(addr)) return addr;
  }
  return 0;
}

void lcdHwInit(uint8_t sdaPin, uint8_t sclPin) {
  Wire.begin(sdaPin, sclPin);
  uint8_t addr = scanI2CLcdAddress();
  if (addr == 0) {
    Serial.println("[WARN] No I2C LCD found on GPIO 21/22. Running Serial-only.");
    return;
  }

  sLcd = new LiquidCrystal_I2C(addr, 16, 2);
  sLcd->init();
  sLcd->backlight();
  sLastBacklight = true;

  // 5 custom 5x8 glyphs (copied to mutable buffer for LiquidCrystal_I2C API)
  uint8_t glyphDrop[8]   = {0x04, 0x04, 0x0A, 0x0A, 0x11, 0x11, 0x0E, 0x00};
  uint8_t glyphWifiOk[8] = {0x00, 0x0E, 0x11, 0x04, 0x0A, 0x00, 0x04, 0x00};
  uint8_t glyphWifiNo[8] = {0x00, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x00, 0x00};
  uint8_t glyphSpray[8]  = {0x04, 0x0E, 0x1F, 0x04, 0x0A, 0x11, 0x00, 0x00};
  uint8_t glyphCursor[8] = {0x10, 0x18, 0x1C, 0x1E, 0x1C, 0x18, 0x10, 0x00};

  sLcd->createChar(static_cast<uint8_t>(GLYPH_DROP), glyphDrop);
  sLcd->createChar(static_cast<uint8_t>(GLYPH_WIFI_OK), glyphWifiOk);
  sLcd->createChar(static_cast<uint8_t>(GLYPH_WIFI_NO), glyphWifiNo);
  sLcd->createChar(static_cast<uint8_t>(GLYPH_SPRAY), glyphSpray);
  sLcd->createChar(static_cast<uint8_t>(GLYPH_CURSOR), glyphCursor);

  Serial.print("[BOOT] I2C LCD detected at 0x");
  if (addr < 0x10) Serial.print('0');
  Serial.println(addr, HEX);
}

void lcdHwApply(const LcdFrame& frame, bool force) {
  if (sLcd == nullptr) return;

  if (force || frame.backlightOn != sLastBacklight) {
    if (frame.backlightOn) {
      sLcd->backlight();
    } else {
      sLcd->noBacklight();
    }
    sLastBacklight = frame.backlightOn;
  }

  if (force || memcmp(frame.row0, sLastRow0, 16) != 0) {
    sLcd->setCursor(0, 0);
    sLcd->print(frame.row0);
    memcpy(sLastRow0, frame.row0, sizeof(sLastRow0));
  }

  if (force || memcmp(frame.row1, sLastRow1, 16) != 0) {
    sLcd->setCursor(0, 1);
    sLcd->print(frame.row1);
    memcpy(sLastRow1, frame.row1, sizeof(sLastRow1));
  }
}

#endif  // ARDUINO
