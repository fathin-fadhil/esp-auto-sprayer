#include <cassert>
#include <cstdio>
#include <cstring>
#include <ctime>

#include "sprayer.h"
#include "storage.h"
#include "ui_lcd.h"

static struct tm makeTm(int year, int month, int day, int hour, int minute) {
  struct tm t{};
  t.tm_year = year - 1900;
  t.tm_mon  = month - 1;
  t.tm_mday = day;
  t.tm_hour = hour;
  t.tm_min  = minute;
  return t;
}

static void assertFrame16(const LcdFrame& f) {
  assert(strlen(f.row0) == 16);
  assert(strlen(f.row1) == 16);
}

static void testBacklightSleepSwallowsFirstPressAndMenuTimeout() {
  SprayerConfig cfg = makeDefaultConfig();
  SprayerEngine eng;
  eng.init(cfg, 100);

  NetworkState net{};
  net.wifiConnected = true;
  net.timeSynced    = true;
  strcpy(net.ssid, "KebunWiFi");
  strcpy(net.tzLabel, "WIB+07");

  UiController ui;
  ui.init(0);

  struct tm now = makeTm(2026, 12, 9, 14, 32);
  TelemetrySnapshot tel = eng.buildTelemetry(28.5f, true, true, false, 100, 1796797920, true, &now);
  LcdFrame frame{};

  // Backlight ON initially, turns OFF after 60000ms idle
  ui.tick(59999, false, false, false);
  ui.renderFrame(eng, tel, net, &now, 59999, frame);
  assertFrame16(frame);
  assert(frame.backlightOn == true);

  ui.tick(60000, false, false, false);
  ui.renderFrame(eng, tel, net, &now, 60000, frame);
  assert(frame.backlightOn == false);

  // First BTN2 press ONLY wakes backlight (does NOT open menu!)
  ButtonEvent okClick{ButtonId::CENTER, ButtonEventType::SHORT_RELEASE, 1};
  ui.handleButton(okClick, eng, net, false, 61000);
  assert(!ui.isInMenu());
  ui.renderFrame(eng, tel, net, &now, 61000, frame);
  assert(frame.backlightOn == true);

  // Second BTN2 press opens Main Menu
  ui.handleButton(okClick, eng, net, false, 61500);
  assert(ui.isInMenu());
  ui.renderFrame(eng, tel, net, &now, 61500, frame);
  assertFrame16(frame);
  assert(strstr(frame.row0, "Mode Operasi") != nullptr);

  // 60s menu auto-exit returns to Home
  ui.tick(61500 + MENU_AUTO_EXIT_MS, false, false, false);
  assert(!ui.isInMenu());
}

static void testIntervalEditorAccelCancelAndSave() {
  SprayerConfig cfg = makeDefaultConfig();
  cfg.intervalDelaySec  = 3600;  // 001:00:00
  cfg.intervalActiveSec = 60;    // 01:00
  SprayerEngine eng;
  eng.init(cfg, 100);
  NetworkState net{};
  UiController ui;
  ui.init(0);

  ButtonEvent upPress{ButtonId::TOP, ButtonEventType::PRESS, 1};
  ButtonEvent upAccel{ButtonId::TOP, ButtonEventType::HOLD_REPEAT, 10};
  ButtonEvent dnClick{ButtonId::BOTTOM, ButtonEventType::SHORT_RELEASE, 1};
  ButtonEvent dnRepeat{ButtonId::BOTTOM, ButtonEventType::HOLD_REPEAT, 1};
  ButtonEvent okClick{ButtonId::CENTER, ButtonEventType::SHORT_RELEASE, 1};
  ButtonEvent okLong{ButtonId::CENTER, ButtonEventType::LONG_1S, 1};

  // Open menu -> move down to Atur Jeda -> enter
  ui.handleButton(okClick, eng, net, false, 100);
  ui.handleButton(dnClick, eng, net, false, 200);
  ui.handleButton(okClick, eng, net, false, 300);
  assert(ui.isNumericEditActive());

  // Accelerated +10 hours (1 -> 11) and decrement -1 (11 -> 10) without cancelling
  ui.handleButton(upAccel, eng, net, false, 400);
  UiActions a = ui.handleButton(dnRepeat, eng, net, false, 500);
  assert(ui.isNumericEditActive());
  assert(!a.saveConfig);

  // BTN2 LONG_1S cancels without saving
  a = ui.handleButton(okLong, eng, net, false, 600);
  assert(!a.saveConfig);
  assert(!ui.isNumericEditActive());
  assert(ui.isInMenu());

  // Re-enter Atur Jeda, set delay to 000:00:00 (must clamp to 1s) and active to 02:00
  ui.handleButton(okClick, eng, net, false, 700);
  assert(ui.isNumericEditActive());
  // Decrement hour 1 -> 0
  ui.handleButton(ButtonEvent{ButtonId::BOTTOM, ButtonEventType::PRESS, 1}, eng, net, false, 800);
  ui.handleButton(okClick, eng, net, false, 900);   // HHH -> MM
  ui.handleButton(okClick, eng, net, false, 1000);  // MM -> SS
  ui.handleButton(okClick, eng, net, false, 1100);  // SS -> Active MM
  ui.handleButton(upPress, eng, net, false, 1200);  // Active MM: 1 -> 2
  ui.handleButton(okClick, eng, net, false, 1300);  // Active MM -> Active SS
  a = ui.handleButton(okClick, eng, net, false, 1400);  // Save!
  assert(a.saveConfig);
  assert(a.editedConfig.intervalDelaySec == 1);     // clamped from 000:00:00
  assert(a.editedConfig.intervalActiveSec == 120);  // 02:00
}

static void testScheduleEditorPerSlotDurations() {
  SprayerConfig cfg = makeDefaultConfig();
  SprayerEngine eng;
  eng.init(cfg, 100);
  NetworkState net{};
  UiController ui;
  ui.init(0);

  ButtonEvent upPress{ButtonId::TOP, ButtonEventType::PRESS, 1};
  ButtonEvent dnClick{ButtonId::BOTTOM, ButtonEventType::SHORT_RELEASE, 1};
  ButtonEvent okClick{ButtonId::CENTER, ButtonEventType::SHORT_RELEASE, 1};

  // Open menu -> 2x down -> Atur Jadwal -> enter
  ui.handleButton(okClick, eng, net, false, 100);
  ui.handleButton(dnClick, eng, net, false, 200);
  ui.handleButton(dnClick, eng, net, false, 300);
  ui.handleButton(okClick, eng, net, false, 400);
  assert(ui.isNumericEditActive());

  // Set count 1 -> 2
  ui.handleButton(upPress, eng, net, false, 500);
  ui.handleButton(okClick, eng, net, false, 600);  // Enter Slot 1 Hour (default 7)
  ui.handleButton(upPress, eng, net, false, 700);  // Slot 1 Hour -> 8
  ui.handleButton(okClick, eng, net, false, 800);  // Slot 1 Min (0)
  ui.handleButton(okClick, eng, net, false, 900);  // Slot 1 Active Min (5)
  ui.handleButton(okClick, eng, net, false, 1000); // Slot 1 Active Sec (0)
  ui.handleButton(okClick, eng, net, false, 1100); // Enter Slot 2 Hour (default 17)
  ui.handleButton(okClick, eng, net, false, 1200); // Slot 2 Min (0)
  ui.handleButton(okClick, eng, net, false, 1300); // Slot 2 Active Min (5 -> +1 = 6)
  ui.handleButton(upPress, eng, net, false, 1400);
  ui.handleButton(okClick, eng, net, false, 1500); // Slot 2 Active Sec (0)
  UiActions a = ui.handleButton(okClick, eng, net, false, 1600);  // Save!
  assert(a.saveConfig);
  assert(a.editedConfig.scheduleCount == 2);
  assert(a.editedConfig.slots[0].hour == 8 && a.editedConfig.slots[0].activeSec == 300);
  assert(a.editedConfig.slots[1].hour == 17 && a.editedConfig.slots[1].activeSec == 360);
}

static void testEmergencyStopAndSetupModeExitAndAllFrames16() {
  SprayerConfig cfg = makeDefaultConfig();
  cfg.mode = SprayerMode::INTERVAL;
  SprayerEngine eng;
  eng.init(cfg, 100);
  NetworkState net{};
  net.wifiConnected = true;
  net.timeSynced    = true;
  strcpy(net.ssid, "KebunWiFi");
  strcpy(net.tzLabel, "WIB+07");

  UiController ui;
  ui.init(0);

  // BTN3 LONG_2S ignored when pump is OFF
  ButtonEvent emgHold{ButtonId::BOTTOM, ButtonEventType::LONG_2S, 1};
  UiActions a = ui.handleButton(emgHold, eng, net, false, 200);
  assert(!a.requestEmergencyStop);

  // Start manual pump -> BTN3 LONG_2S triggers Emergency Stop
  eng.startManualSpray(false, 200);
  a = ui.handleButton(emgHold, eng, net, false, 300);
  assert(a.requestEmergencyStop);

  // Setup mode screen & BTN3 exit
  net.setupModeActive = true;
  ui.tick(400, true, false, false);
  struct tm now = makeTm(2026, 12, 9, 14, 32);
  TelemetrySnapshot tel = eng.buildTelemetry(28.5f, true, true, true, 200, 1796797920, true, &now);
  LcdFrame f{};
  ui.renderFrame(eng, tel, net, &now, 400, f);
  assertFrame16(f);
  assert(strstr(f.row0, "AutoSprayer") != nullptr);

  a = ui.handleButton(ButtonEvent{ButtonId::BOTTOM, ButtonEventType::SHORT_RELEASE, 1}, eng, net, false, 500);
  assert(a.requestExitSetup);

  // Home Pages 1, 2, 3 all 16 chars
  net.setupModeActive = false;
  ui.tick(600, false, false, true);
  ui.renderFrame(eng, tel, net, &now, 600, f);
  assertFrame16(f);
  ui.handleButton(ButtonEvent{ButtonId::BOTTOM, ButtonEventType::SHORT_RELEASE, 1}, eng, net, true, 700);
  ui.renderFrame(eng, tel, net, &now, 700, f);
  assertFrame16(f);
  ui.handleButton(ButtonEvent{ButtonId::BOTTOM, ButtonEventType::SHORT_RELEASE, 1}, eng, net, true, 800);
  ui.renderFrame(eng, tel, net, &now, 800, f);
  assertFrame16(f);
}

int main() {
  testBacklightSleepSwallowsFirstPressAndMenuTimeout();
  testIntervalEditorAccelCancelAndSave();
  testScheduleEditorPerSlotDurations();
  testEmergencyStopAndSetupModeExitAndAllFrames16();
  printf("test_ui_lcd: ALL PASSED\n");
  return 0;
}
