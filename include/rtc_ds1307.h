#pragma once

#include <cstdint>

struct RtcDateTime {
  uint16_t year;    // 2024..2099
  uint8_t  month;   // 1..12
  uint8_t  day;     // 1..31
  uint8_t  hour;    // 0..23
  uint8_t  minute;  // 0..59
  uint8_t  second;  // 0..59
};

// Pure host-testable calendar, BCD, and NTP-sync helpers
uint8_t daysInMonth(uint16_t year, uint8_t month);
bool    isValidDateTime(const RtcDateTime& dt);
uint8_t dayOfWeekIso(uint16_t year, uint8_t month, uint8_t day);  // 1=Mon .. 7=Sun
int64_t civilToUnixEpoch(const RtcDateTime& utc);
void    unixEpochToCivil(int64_t epoch, RtcDateTime& outUtc);

bool ds1307EncodeRegs(const RtcDateTime& utc, uint8_t outRegs[7]);
bool ds1307DecodeRegs(const uint8_t regs[7], RtcDateTime& outUtc);

bool shouldSyncRtcFromNtp(bool hasSyncedOnce,
                          uint64_t nowUptimeSec,
                          uint64_t lastSyncUptimeSec,
                          bool rtcReadOk,
                          int64_t ntpEpoch,
                          int64_t rtcEpoch);

#ifdef ARDUINO
// Hardware driver on dedicated Wire1 (owned by setup() then ControlTask)
bool rtcHwInit(uint8_t sdaPin, uint8_t sclPin, uint32_t freqHz);
bool rtcHwIsPresent();
bool rtcHwReadEpoch(int64_t& outUtcEpoch);
bool rtcHwWriteEpoch(int64_t utcEpoch);
#endif
