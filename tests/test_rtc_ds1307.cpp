#include <cassert>
#include <cstdint>
#include <cstdio>

#include "rtc_ds1307.h"

static void testDaysInMonthAndValidation() {
  // Leap years & standard years
  assert(daysInMonth(2024, 2) == 29);
  assert(daysInMonth(2028, 2) == 29);
  assert(daysInMonth(2000, 2) == 29);
  assert(daysInMonth(2026, 2) == 28);
  assert(daysInMonth(2100, 2) == 28);

  // 30-day and 31-day months
  assert(daysInMonth(2026, 1) == 31);
  assert(daysInMonth(2026, 4) == 30);
  assert(daysInMonth(2026, 6) == 30);
  assert(daysInMonth(2026, 9) == 30);
  assert(daysInMonth(2026, 11) == 30);
  assert(daysInMonth(2026, 12) == 31);
  assert(daysInMonth(2026, 0) == 0);
  assert(daysInMonth(2026, 13) == 0);

  // Valid bounds (capped at 2037 for 32-bit time_t safety on ESP-IDF 4.x)
  assert(isValidDateTime({2024, 2, 29, 23, 59, 59}));
  assert(isValidDateTime({2037, 12, 31, 23, 59, 59}));

  // Reject out-of-range fields (including 2038+ 32-bit time_t overflow)
  assert(!isValidDateTime({2023, 12, 31, 23, 59, 59}));
  assert(!isValidDateTime({2038, 1, 1, 0, 0, 0}));
  assert(!isValidDateTime({2100, 1, 1, 0, 0, 0}));
  assert(!isValidDateTime({2026, 0, 1, 0, 0, 0}));
  assert(!isValidDateTime({2026, 13, 1, 0, 0, 0}));
  assert(!isValidDateTime({2026, 2, 29, 12, 0, 0}));
  assert(!isValidDateTime({2026, 4, 31, 12, 0, 0}));
  assert(!isValidDateTime({2026, 1, 0, 12, 0, 0}));
  assert(!isValidDateTime({2026, 1, 1, 24, 0, 0}));
  assert(!isValidDateTime({2026, 1, 1, 0, 60, 0}));
  assert(!isValidDateTime({2026, 1, 1, 0, 0, 60}));
}

static void testCivilEpochRoundTripAnd64Bit() {
  // 2026-12-13 02:14:00 UTC -> 1797128040
  RtcDateTime dt{2026, 12, 13, 2, 14, 0};
  int64_t ep = civilToUnixEpoch(dt);
  assert(ep == 1797128040LL);

  RtcDateTime back{};
  unixEpochToCivil(ep, back);
  assert(back.year == 2026 && back.month == 12 && back.day == 13);
  assert(back.hour == 2 && back.minute == 14 && back.second == 0);

  // Leap day round-trip
  RtcDateTime leap{2024, 2, 29, 12, 34, 56};
  int64_t leapEp = civilToUnixEpoch(leap);
  unixEpochToCivil(leapEp, back);
  assert(back.year == 2024 && back.month == 2 && back.day == 29);
  assert(back.hour == 12 && back.minute == 34 && back.second == 56);

  // Post-2038 64-bit round-trip
  RtcDateTime future{2050, 6, 15, 8, 30, 45};
  int64_t futEp = civilToUnixEpoch(future);
  assert(futEp > 2147483647LL);
  unixEpochToCivil(futEp, back);
  assert(back.year == 2050 && back.month == 6 && back.day == 15);
  assert(back.hour == 8 && back.minute == 30 && back.second == 45);

  // Day of week ISO (1=Mon .. 7=Sun): 2026-12-13 is Sunday, 2026-12-14 is Monday
  assert(dayOfWeekIso(2026, 12, 13) == 7);
  assert(dayOfWeekIso(2026, 12, 14) == 1);

  // WIB (UTC+7 = +25200s): 2026-12-13 09:14:00 WIB == 2026-12-13 02:14:00 UTC
  RtcDateTime wibLocal{2026, 12, 13, 9, 14, 0};
  assert(civilToUnixEpoch(wibLocal) - 25200LL == 1797128040LL);
}

static void testDs1307RegsEncodeDecodeAndFaults() {
  RtcDateTime dt{2026, 12, 13, 19, 14, 5};
  uint8_t regs[7] = {0};
  assert(ds1307EncodeRegs(dt, regs));

  assert(regs[0] == 0x05);  // sec=05, CH=0
  assert(regs[1] == 0x14);  // min=14
  assert(regs[2] == 0x19);  // hour=19, 24h mode (bit 6 = 0)
  assert(regs[3] == 0x07);  // Sunday = 7
  assert(regs[4] == 0x13);  // day=13
  assert(regs[5] == 0x12);  // month=12
  assert(regs[6] == 0x26);  // year=26 (2026)

  RtcDateTime decoded{};
  assert(ds1307DecodeRegs(regs, decoded));
  assert(decoded.year == 2026 && decoded.month == 12 && decoded.day == 13);
  assert(decoded.hour == 19 && decoded.minute == 14 && decoded.second == 5);

  // CH = 1 (Clock Halt) must be rejected
  uint8_t halted[7];
  for (int i = 0; i < 7; ++i) halted[i] = regs[i];
  halted[0] |= 0x80;
  assert(!ds1307DecodeRegs(halted, decoded));

  // 12-hour mode bit (bit 6 of reg 0x02) must be rejected
  uint8_t mode12[7];
  for (int i = 0; i < 7; ++i) mode12[i] = regs[i];
  mode12[2] |= 0x40;
  assert(!ds1307DecodeRegs(mode12, decoded));

  // All 0xFF or all 0x00 bus fault must be rejected
  uint8_t allFf[7] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
  uint8_t all00[7] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
  assert(!ds1307DecodeRegs(allFf, decoded));
  assert(!ds1307DecodeRegs(all00, decoded));

  // Corrupt BCD nibbles (> 9) must be rejected
  uint8_t badLow[7];
  for (int i = 0; i < 7; ++i) badLow[i] = regs[i];
  badLow[1] = 0x1A;
  assert(!ds1307DecodeRegs(badLow, decoded));

  uint8_t badHigh[7];
  for (int i = 0; i < 7; ++i) badHigh[i] = regs[i];
  badHigh[1] = 0xA0;
  assert(!ds1307DecodeRegs(badHigh, decoded));

  // Reserved-zero MSB glitches in regs 0x02..0x05 must be rejected (EMI guard)
  uint8_t badRes2[7];
  for (int i = 0; i < 7; ++i) badRes2[i] = regs[i];
  badRes2[2] |= 0x80;  // bit 7 reserved zero in hours reg
  assert(!ds1307DecodeRegs(badRes2, decoded));

  uint8_t badRes3[7];
  for (int i = 0; i < 7; ++i) badRes3[i] = regs[i];
  badRes3[3] |= 0x08;  // bits 7..3 reserved zero in dow reg
  assert(!ds1307DecodeRegs(badRes3, decoded));

  uint8_t badRes4[7];
  for (int i = 0; i < 7; ++i) badRes4[i] = regs[i];
  badRes4[4] |= 0x40;  // bits 7..6 reserved zero in day reg
  assert(!ds1307DecodeRegs(badRes4, decoded));

  uint8_t badRes5[7];
  for (int i = 0; i < 7; ++i) badRes5[i] = regs[i];
  badRes5[5] |= 0x20;  // bits 7..5 reserved zero in month reg
  assert(!ds1307DecodeRegs(badRes5, decoded));

  // Invalid calendar date 2026-02-29 must be rejected
  uint8_t badLeap[7] = {0x00, 0x00, 0x00, 0x01, 0x29, 0x02, 0x26};
  assert(!ds1307DecodeRegs(badLeap, decoded));

  // Encoding invalid date returns false
  assert(!ds1307EncodeRegs({2023, 1, 1, 0, 0, 0}, regs));
}

static void testSyncPolicy() {
  // First sync after boot always writes
  assert(shouldSyncRtcFromNtp(false, 100, 0, true, 1797128040LL, 1797128040LL));

  // Already synced, small drift (< 2s), recent (< 24h) -> skip
  assert(!shouldSyncRtcFromNtp(true, 200, 100, true, 1797128041LL, 1797128040LL));
  assert(!shouldSyncRtcFromNtp(true, 200, 100, true, 1797128039LL, 1797128040LL));
  assert(!shouldSyncRtcFromNtp(true, 100 + 86399, 100, true, 1797128040LL, 1797128040LL));

  // Drift >= 2s (+2 or -2) -> sync
  assert(shouldSyncRtcFromNtp(true, 200, 100, true, 1797128042LL, 1797128040LL));
  assert(shouldSyncRtcFromNtp(true, 200, 100, true, 1797128038LL, 1797128040LL));

  // Period >= 24h (86400s) even with 0 drift -> sync
  assert(shouldSyncRtcFromNtp(true, 100 + 86400, 100, true, 1797128040LL, 1797128040LL));

  // RTC read failed -> attempt recovery write
  assert(shouldSyncRtcFromNtp(true, 200, 100, false, 1797128040LL, 0));
}

int main() {
  testDaysInMonthAndValidation();
  testCivilEpochRoundTripAnd64Bit();
  testDs1307RegsEncodeDecodeAndFaults();
  testSyncPolicy();
  printf("test_rtc_ds1307: ALL PASSED\n");
  return 0;
}
