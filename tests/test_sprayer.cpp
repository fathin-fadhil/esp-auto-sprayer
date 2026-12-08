#include <cassert>
#include <cstdio>
#include <ctime>

#include "sprayer.h"
#include "storage.h"

static struct tm makeTm(int year, int month, int day, int hour, int minute, int sec) {
  struct tm t{};
  t.tm_year = year - 1900;
  t.tm_mon  = month - 1;
  t.tm_mday = day;
  t.tm_hour = hour;
  t.tm_min  = minute;
  t.tm_sec  = sec;
  return t;
}

static void testInterval64BitFullCycle() {
  SprayerConfig cfg = makeDefaultConfig();
  cfg.mode              = SprayerMode::INTERVAL;
  cfg.intervalDelaySec  = MAX_INTERVAL_DELAY_SEC;  // 999h 59m 59s = 3,599,999s
  cfg.intervalActiveSec = 30;

  SprayerEngine eng;
  const uint64_t t0 = 5000000ULL;  // > 57 days (> UINT32_MAX ms)
  eng.init(cfg, t0);
  assert(!eng.isPumpOn());
  assert(eng.getRemainingSec(t0) == MAX_INTERVAL_DELAY_SEC);

  // Just before expiry
  assert(eng.tick(t0 + MAX_INTERVAL_DELAY_SEC - 1, false, false, nullptr) == SprayerEvent::NONE);
  assert(!eng.isPumpOn());
  assert(eng.getRemainingSec(t0 + MAX_INTERVAL_DELAY_SEC - 1) == 1);

  // Exact expiry -> auto spray starts
  uint64_t tStart = t0 + MAX_INTERVAL_DELAY_SEC;
  assert(eng.tick(tStart, false, false, nullptr) == SprayerEvent::AUTO_STARTED);
  assert(eng.isPumpOn());
  assert(eng.isAutoSpraying());
  assert(eng.getRemainingSec(tStart + 10) == 20);

  // Active finishes -> pump OFF, delay restarts full
  uint64_t tEnd = tStart + 30;
  assert(eng.tick(tEnd, false, false, nullptr) == SprayerEvent::AUTO_FINISHED);
  assert(!eng.isPumpOn());
  assert(!eng.isAutoSpraying());
  assert(eng.getRemainingSec(tEnd) == MAX_INTERVAL_DELAY_SEC);
}

static void testIntervalWaterLowMidSprayAndAtExpiry() {
  SprayerConfig cfg = makeDefaultConfig();
  cfg.mode              = SprayerMode::INTERVAL;
  cfg.intervalDelaySec  = 100;
  cfg.intervalActiveSec = 30;

  SprayerEngine eng;
  eng.init(cfg, 1000);

  // Start spray at t=1100
  assert(eng.tick(1100, false, false, nullptr) == SprayerEvent::AUTO_STARTED);
  assert(eng.isPumpOn());

  // Water drops low mid-spray at t=1110 -> immediate abort + delay resets to full 100s
  assert(eng.tick(1110, true, false, nullptr) == SprayerEvent::ABORTED_WATER_LOW);
  assert(!eng.isPumpOn());
  assert(eng.getRemainingSec(1110) == 100);

  // Countdown reaches 000:00:00 at t=1210 while water is STILL LOW -> skip & reset delay!
  assert(eng.tick(1210, true, false, nullptr) == SprayerEvent::BLOCKED_WATER_LOW);
  assert(!eng.isPumpOn());
  assert(eng.getRemainingSec(1210) == 100);

  // Refilling 1s later must NOT trigger surprise spray!
  assert(eng.tick(1211, false, false, nullptr) == SprayerEvent::NONE);
  assert(!eng.isPumpOn());
  assert(eng.getRemainingSec(1211) == 99);
}

static void testDailyScheduleDuplicateAndYearRollover() {
  SprayerConfig cfg = makeDefaultConfig();
  cfg.mode          = SprayerMode::SCHEDULE;
  cfg.scheduleCount = 2;
  cfg.slots[0]      = {7, 0, 45};
  cfg.slots[1]      = {17, 30, 120};

  SprayerEngine eng;
  eng.init(cfg, 100);

  // No NTP -> never triggers, nextSlot == -1
  struct tm tm0 = makeTm(2026, 12, 31, 7, 0, 0);
  assert(eng.tick(101, false, false, &tm0) == SprayerEvent::NONE);
  assert(!eng.isPumpOn());
  assert(eng.findNextScheduleSlot(false, &tm0) == -1);

  // Next slot lookups
  struct tm tmBefore0 = makeTm(2026, 12, 31, 6, 59, 0);
  assert(eng.findNextScheduleSlot(true, &tmBefore0) == 0);
  struct tm tmBetween = makeTm(2026, 12, 31, 7, 5, 0);
  assert(eng.findNextScheduleSlot(true, &tmBetween) == 1);
  struct tm tmAfterAll = makeTm(2026, 12, 31, 18, 0, 0);
  assert(eng.findNextScheduleSlot(true, &tmAfterAll) == 0);

  // Trigger Slot 0 at 2026-12-31 07:00:00 for 45s
  struct tm tmSlot0 = makeTm(2026, 12, 31, 7, 0, 0);
  assert(eng.tick(200, false, true, &tmSlot0) == SprayerEvent::AUTO_STARTED);
  assert(eng.isPumpOn());
  assert(eng.getRemainingSec(200) == 45);

  // Stops at 245 (07:00:45)
  struct tm tmSlot0End = makeTm(2026, 12, 31, 7, 0, 45);
  assert(eng.tick(245, false, true, &tmSlot0End) == SprayerEvent::AUTO_FINISHED);
  assert(!eng.isPumpOn());

  // Same minute (07:00:50) must NOT re-trigger
  struct tm tmSlot0SameMin = makeTm(2026, 12, 31, 7, 0, 50);
  assert(eng.tick(250, false, true, &tmSlot0SameMin) == SprayerEvent::NONE);
  assert(!eng.isPumpOn());

  // Slot 1 at 17:30:00 with waterLow -> skipped for today
  struct tm tmSlot1 = makeTm(2026, 12, 31, 17, 30, 0);
  assert(eng.tick(300, true, true, &tmSlot1) == SprayerEvent::BLOCKED_WATER_LOW);
  assert(!eng.isPumpOn());
  struct tm tmSlot1Clear = makeTm(2026, 12, 31, 17, 30, 10);
  assert(eng.tick(310, false, true, &tmSlot1Clear) == SprayerEvent::NONE);
  assert(!eng.isPumpOn());

  // Year rollover: 2027-01-01 07:00:00 triggers Slot 0 normally!
  struct tm tmNextYear = makeTm(2027, 1, 1, 7, 0, 0);
  assert(eng.tick(50000, false, true, &tmNextYear) == SprayerEvent::AUTO_STARTED);
  assert(eng.isPumpOn());
}

static void testManualEmergencyStopAndInhibits() {
  SprayerConfig cfg = makeDefaultConfig();
  cfg.mode              = SprayerMode::INTERVAL;
  cfg.intervalDelaySec  = 60;
  cfg.intervalActiveSec = 20;

  SprayerEngine eng;
  eng.init(cfg, 100);

  // Manual rejected on waterLow
  assert(eng.startManualSpray(true, 105) == SprayerEvent::BLOCKED_WATER_LOW);
  assert(!eng.isPumpOn());

  // Manual start succeeds, auto-caps at 3600s, resets interval delay on stop
  assert(eng.startManualSpray(false, 110) == SprayerEvent::MANUAL_STARTED);
  assert(eng.isPumpOn() && eng.isManualActive());
  assert(eng.getManualElapsedSec(125) == 15);
  assert(eng.tick(110 + MANUAL_MAX_SEC, false, false, nullptr) == SprayerEvent::MANUAL_STOPPED);
  assert(!eng.isPumpOn());
  assert(eng.getRemainingSec(110 + MANUAL_MAX_SEC) == 60);

  // Menu inhibit holds off auto start until menu closes
  uint64_t tBase = 110 + MANUAL_MAX_SEC;
  eng.setMenuActive(true);
  assert(eng.tick(tBase + 60, false, false, nullptr) == SprayerEvent::NONE);
  assert(!eng.isPumpOn());
  eng.setMenuActive(false);
  assert(eng.tick(tBase + 61, false, false, nullptr) == SprayerEvent::AUTO_STARTED);
  assert(eng.isPumpOn());

  // Setup Mode cuts off active pump and resets delay on exit
  eng.setSetupModeActive(true, tBase + 65);
  assert(!eng.isPumpOn());
  eng.setSetupModeActive(false, tBase + 100);
  assert(eng.getRemainingSec(tBase + 100) == 60);

  // Emergency Stop during active auto-spray -> stops pump AND switches mode to OFF + dirty
  assert(eng.tick(tBase + 160, false, false, nullptr) == SprayerEvent::AUTO_STARTED);
  assert(eng.isPumpOn());
  assert(eng.emergencyStop(tBase + 165) == SprayerEvent::EMERGENCY_STOPPED);
  assert(!eng.isPumpOn());
  assert(eng.getConfig().mode == SprayerMode::OFF);
  assert(eng.consumeConfigDirty() == true);
  assert(eng.consumeConfigDirty() == false);
  // Subsequent ticks never restart pump
  assert(eng.tick(tBase + 500, false, false, nullptr) == SprayerEvent::NONE);
  assert(!eng.isPumpOn());
}

int main() {
  testInterval64BitFullCycle();
  testIntervalWaterLowMidSprayAndAtExpiry();
  testDailyScheduleDuplicateAndYearRollover();
  testManualEmergencyStopAndInhibits();
  printf("test_sprayer: ALL PASSED\n");
  return 0;
}
