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

static void testOverflowingTextScrollsRight() {
  SprayerConfig cfg = makeDefaultConfig();
  SprayerEngine eng;
  eng.init(cfg, 100);

  NetworkState net{};
  net.wifiConnected = true;
  net.timeSynced    = true;
  strcpy(net.ssid, "KebunPestisidaUtama01");  // 21 chars (> 11-char SSID window)
  strcpy(net.tzLabel, "WIB+07");

  UiController ui;
  ui.init(0);

  struct tm now = makeTm(2026, 12, 9, 14, 32);
  TelemetrySnapshot tel = eng.buildTelemetry(28.5f, true, true, false, 100, 1796797920, true, &now);
  LcdFrame f{};

  // Move to Home Page 2 at t=1000
  ui.handleButton(ButtonEvent{ButtonId::BOTTOM, ButtonEventType::SHORT_RELEASE, 1}, eng, net, false, 1000);

  // During initial 800ms pause -> offset 0 ("KebunPestis")
  ui.renderFrame(eng, tel, net, &now, 1000, f);
  assertFrame16(f);
  assert(strcmp(f.row1, "WiFi:KebunPestis") == 0);

  ui.renderFrame(eng, tel, net, &now, 1700, f);
  assert(strcmp(f.row1, "WiFi:KebunPestis") == 0);

  // After initial pause + 1 step (800 + 350 = 1150ms -> t=2150) -> offset 1 ("ebunPestisi")
  ui.renderFrame(eng, tel, net, &now, 2150, f);
  assertFrame16(f);
  assert(strcmp(f.row1, "WiFi:ebunPestisi") == 0);

  // At maxOffset = 21 - 11 = 10 steps (800 + 10*350 = 4300ms -> t=5300) -> end visible ("sidaUtama01")
  ui.renderFrame(eng, tel, net, &now, 5300, f);
  assertFrame16(f);
  assert(strcmp(f.row1, "WiFi:sidaUtama01") == 0);

  // Still holding at end during 1000ms end pause (t=6200)
  ui.renderFrame(eng, tel, net, &now, 6200, f);
  assert(strcmp(f.row1, "WiFi:sidaUtama01") == 0);

  // Wraps cleanly back to offset 0 after end pause (800 + 10*350 + 1000 = 5300ms -> t=6300)
  ui.renderFrame(eng, tel, net, &now, 6300, f);
  assert(strcmp(f.row1, "WiFi:KebunPestis") == 0);

  // Short SSID stays static at any time
  strcpy(net.ssid, "KebunWiFi");
  ui.renderFrame(eng, tel, net, &now, 5300, f);
  assert(strcmp(f.row1, "WiFi:KebunWiFi  ") == 0);

  // Long toast (> 16 chars) also scrolls smoothly
  ui.showToast("TERHUBUNG!", "KebunPestisidaUtama01", 7000, 6000);
  ui.renderFrame(eng, tel, net, &now, 7000, f);
  assertFrame16(f);
  assert(strcmp(f.row1, "KebunPestisidaUt") == 0);
  // maxOffset = 21 - 16 = 5 steps -> 800 + 5*350 = 2550ms -> t=9550
  ui.renderFrame(eng, tel, net, &now, 9550, f);
  assertFrame16(f);
  assert(strcmp(f.row1, "PestisidaUtama01") == 0);
}

static void testManualTimeEditorPrefillClampCancelAndSave() {
  SprayerConfig cfg = makeDefaultConfig();
  SprayerEngine eng;
  eng.init(cfg, 100);

  NetworkState net{};
  net.timeSynced = true;
  strcpy(net.tzLabel, "WIB+07");

  UiController ui;
  ui.init(0);

  ButtonEvent upPress{ButtonId::TOP, ButtonEventType::PRESS, 1};
  ButtonEvent dnPress{ButtonId::BOTTOM, ButtonEventType::PRESS, 1};
  ButtonEvent dnClick{ButtonId::BOTTOM, ButtonEventType::SHORT_RELEASE, 1};
  ButtonEvent okClick{ButtonId::CENTER, ButtonEventType::SHORT_RELEASE, 1};
  ButtonEvent okLong{ButtonId::CENTER, ButtonEventType::LONG_1S, 1};

  struct tm jan31 = makeTm(2026, 1, 31, 14, 32);
  TelemetrySnapshot tel = eng.buildTelemetry(28.5f, true, true, false, 100, 1769844720, true, &jan31);
  LcdFrame f{};

  // Open Main Menu -> 4x down lands on Atur Waktu -> enter Time Submenu -> select Atur Manual
  ui.handleButton(okClick, eng, net, false, 100, &jan31);
  ui.handleButton(dnClick, eng, net, false, 200, &jan31);
  ui.handleButton(dnClick, eng, net, false, 300, &jan31);
  ui.handleButton(dnClick, eng, net, false, 400, &jan31);
  ui.handleButton(dnClick, eng, net, false, 500, &jan31);
  ui.renderFrame(eng, tel, net, &jan31, 500, f);
  assertFrame16(f);
  assert(strstr(f.row0, "Atur Waktu") != nullptr);

  // Enter Time Submenu: Row 0 = Sinkron NTP, Row 1 = Atur Manual
  ui.handleButton(okClick, eng, net, false, 550, &jan31);
  ui.renderFrame(eng, tel, net, &jan31, 550, f);
  assertFrame16(f);
  assert(strstr(f.row0, "Sinkron NTP") != nullptr);
  assert(strstr(f.row1, "Atur Manual") != nullptr);

  // Move down to Atur Manual -> enter EDIT_TIME_DATE
  ui.handleButton(dnClick, eng, net, false, 575, &jan31);
  ui.handleButton(okClick, eng, net, false, 600, &jan31);
  assert(ui.isNumericEditActive());
  ui.renderFrame(eng, tel, net, &jan31, 600, f);
  assertFrame16(f);
  assert(strstr(f.row0, "Tgl: HH/BB/TT") != nullptr);
  assert(strstr(f.row1, "31/01/26") != nullptr);

  // Advance DD -> MM, increment MM 01 -> 02: day must clamp 31 -> 28
  ui.handleButton(okClick, eng, net, false, 700, &jan31);
  ui.handleButton(upPress, eng, net, false, 800, &jan31);
  ui.renderFrame(eng, tel, net, &jan31, 800, f);
  assertFrame16(f);
  assert(strstr(f.row1, "28/02/26") != nullptr);

  // BTN2 LONG_1S cancels without setting time (returns to Main Menu)
  UiActions a = ui.handleButton(okLong, eng, net, false, 900, &jan31);
  assert(!a.setManualTime);
  assert(!ui.isNumericEditActive());
  assert(ui.isInMenu());

  // Re-enter Atur Waktu -> Atur Manual with timeSynced=false -> defaults to 01/01/26 07:00
  net.timeSynced = false;
  ui.handleButton(okClick, eng, net, false, 950, nullptr);   // Main Menu (cursor=4) -> Time Submenu
  ui.handleButton(dnClick, eng, net, false, 975, nullptr);   // Sinkron NTP -> Atur Manual
  ui.handleButton(okClick, eng, net, false, 1000, nullptr);  // Enter EDIT_TIME_DATE
  assert(ui.isNumericEditActive());
  ui.renderFrame(eng, tel, net, nullptr, 1000, f);
  assertFrame16(f);
  assert(strstr(f.row1, "01/01/26") != nullptr);
  ui.handleButton(okLong, eng, net, false, 1100, nullptr);

  // Leap-day year change clamp: enter with 2028-02-29 07:00, decrement year 28 -> 26 clamps day 29 -> 28
  net.timeSynced = true;
  struct tm leapDay = makeTm(2028, 2, 29, 7, 0);
  ui.handleButton(okClick, eng, net, false, 1150, &leapDay);  // Main Menu -> Time Submenu
  ui.handleButton(dnClick, eng, net, false, 1175, &leapDay);  // Sinkron NTP -> Atur Manual
  ui.handleButton(okClick, eng, net, false, 1200, &leapDay);  // Enter EDIT_TIME_DATE
  ui.handleButton(okClick, eng, net, false, 1300, &leapDay);  // DD -> MM
  ui.handleButton(okClick, eng, net, false, 1400, &leapDay);  // MM -> YY
  ui.handleButton(dnPress, eng, net, false, 1500, &leapDay);  // 2028 -> 2027
  ui.handleButton(dnPress, eng, net, false, 1600, &leapDay);  // 2027 -> 2026
  ui.handleButton(okClick, eng, net, false, 1700, &leapDay);  // YY -> Jam HH
  ui.renderFrame(eng, tel, net, &leapDay, 1700, f);
  assertFrame16(f);
  assert(strstr(f.row0, "Jam: JJ:MM") != nullptr);
  assert(strstr(f.row1, "07:00") != nullptr);

  ui.handleButton(upPress, eng, net, false, 1800, &leapDay);  // HH: 07 -> 08
  ui.handleButton(okClick, eng, net, false, 1900, &leapDay);  // HH -> MM
  ui.handleButton(ButtonEvent{ButtonId::TOP, ButtonEventType::HOLD_REPEAT, 10}, eng, net, false, 2000, &leapDay);  // MM: 0 -> 10
  for (int i = 0; i < 5; ++i) {
    ui.handleButton(upPress, eng, net, false, 2100 + i * 50, &leapDay);  // MM: 10 -> 15
  }
  a = ui.handleButton(okClick, eng, net, false, 2500, &leapDay);  // Save!
  assert(a.setManualTime);
  assert(a.manualLocalTime.year == 2026);
  assert(a.manualLocalTime.month == 2);
  assert(a.manualLocalTime.day == 28);
  assert(a.manualLocalTime.hour == 8);
  assert(a.manualLocalTime.minute == 15);
  assert(a.manualLocalTime.second == 0);
  assert(!ui.isNumericEditActive());
}

static void testTimeSubmenuNtpSyncOfflineCancelsAndOnlineTriggers() {
  SprayerConfig cfg = makeDefaultConfig();
  SprayerEngine eng;
  eng.init(cfg, 100);

  NetworkState net{};
  net.wifiConnected = false;
  net.timeSynced    = false;

  UiController ui;
  ui.init(0);

  ButtonEvent dnClick{ButtonId::BOTTOM, ButtonEventType::SHORT_RELEASE, 1};
  ButtonEvent okClick{ButtonId::CENTER, ButtonEventType::SHORT_RELEASE, 1};
  TelemetrySnapshot tel = eng.buildTelemetry(28.5f, true, true, false, 100, 0, false, nullptr);
  LcdFrame f{};

  // Open Main Menu -> 4x down -> Atur Waktu -> enter Time Submenu
  ui.handleButton(okClick, eng, net, false, 100);
  for (int i = 0; i < 4; ++i) ui.handleButton(dnClick, eng, net, false, 200 + i * 50);
  ui.handleButton(okClick, eng, net, false, 500);  // Enter Time Submenu (cursor=0: Sinkron NTP)

  // Offline: selecting Sinkron NTP cancels, shows Wi-Fi unavailable toast, returns to menu
  UiActions a = ui.handleButton(okClick, eng, net, false, 600);
  assert(!a.requestNtpSync);
  assert(ui.isInMenu());
  ui.renderFrame(eng, tel, net, nullptr, 600, f);
  assertFrame16(f);
  assert(strstr(f.row0, "WI-FI TERPUTUS!") != nullptr);
  assert(strstr(f.row1, "SINKRON BATAL") != nullptr);

  // Wait for toast to expire -> back on Main Menu
  ui.tick(3000, false, false, false);
  ui.renderFrame(eng, tel, net, nullptr, 3000, f);
  assertFrame16(f);
  assert(strstr(f.row0, "Atur Waktu") != nullptr);

  // Online: selecting Sinkron NTP requests immediate NTP sync
  net.wifiConnected = true;
  ui.handleButton(okClick, eng, net, false, 3100);  // Main Menu -> Time Submenu
  a = ui.handleButton(okClick, eng, net, false, 3200);  // Select Sinkron NTP
  assert(a.requestNtpSync);
  assert(ui.isInMenu());
  ui.renderFrame(eng, tel, net, nullptr, 3200, f);
  assertFrame16(f);
  assert(strstr(f.row0, "SINKRON NTP...") != nullptr);
}

static void testScheduleUnsetTimeShowsAturWaktuOrNtp() {
  SprayerConfig cfg = makeDefaultConfig();
  cfg.mode = SprayerMode::SCHEDULE;
  SprayerEngine eng;
  eng.init(cfg, 100);

  NetworkState net{};
  net.timeSynced = false;

  UiController ui;
  ui.init(0);

  TelemetrySnapshot tel = eng.buildTelemetry(28.5f, true, true, false, 100, 0, false, nullptr);
  LcdFrame f{};
  ui.renderFrame(eng, tel, net, nullptr, 100, f);
  assertFrame16(f);
  assert(strcmp(f.row1, "ATUR WAKTU / NTP") == 0);
}

int main() {
  testBacklightSleepSwallowsFirstPressAndMenuTimeout();
  testIntervalEditorAccelCancelAndSave();
  testScheduleEditorPerSlotDurations();
  testEmergencyStopAndSetupModeExitAndAllFrames16();
  testOverflowingTextScrollsRight();
  testManualTimeEditorPrefillClampCancelAndSave();
  testTimeSubmenuNtpSyncOfflineCancelsAndOnlineTriggers();
  testScheduleUnsetTimeShowsAturWaktuOrNtp();
  printf("test_ui_lcd: ALL PASSED\n");
  return 0;
}
