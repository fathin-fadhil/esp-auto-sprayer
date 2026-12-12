#include "rtc_ds1307.h"

#include "config.h"

#ifdef ARDUINO
#include <Arduino.h>
#include <Wire.h>
#endif

static bool isLeapYear(uint16_t year) {
  return ((year % 4U == 0U) && (year % 100U != 0U)) || (year % 400U == 0U);
}

uint8_t daysInMonth(uint16_t year, uint8_t month) {
  static constexpr uint8_t kDays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  if (month < 1 || month > 12) return 0;
  if (month == 2 && isLeapYear(year)) return 29;
  return kDays[month - 1];
}

bool isValidDateTime(const RtcDateTime& dt) {
  if (dt.year < RTC_MIN_VALID_YEAR || dt.year > RTC_MAX_VALID_YEAR) return false;
  if (dt.month < 1 || dt.month > 12) return false;
  uint8_t maxDay = daysInMonth(dt.year, dt.month);
  if (dt.day < 1 || dt.day > maxDay) return false;
  if (dt.hour > 23 || dt.minute > 59 || dt.second > 59) return false;
  return true;
}

// Howard Hinnant's civil calendar algorithms (days since 1970-01-01)
static int64_t daysFromCivil(int64_t y, unsigned m, unsigned d) {
  y -= (m <= 2) ? 1 : 0;
  int64_t  era = (y >= 0 ? y : y - 399) / 400;
  unsigned yoe = static_cast<unsigned>(y - era * 400);
  unsigned doy = (153U * (m + (m > 2 ? static_cast<unsigned>(-3) : 9U)) + 2U) / 5U + d - 1U;
  unsigned doe = yoe * 365U + yoe / 4U - yoe / 100U + doy;
  return era * 146097LL + static_cast<int64_t>(doe) - 719468LL;
}

static void civilFromDays(int64_t z, uint16_t& outY, uint8_t& outM, uint8_t& outD) {
  z += 719468LL;
  int64_t  era = (z >= 0 ? z : z - 146096LL) / 146097LL;
  unsigned doe = static_cast<unsigned>(z - era * 146097LL);
  unsigned yoe = (doe - doe / 1460U + doe / 36524U - doe / 146096U) / 365U;
  int64_t  y   = static_cast<int64_t>(yoe) + era * 400LL;
  unsigned doy = doe - (365U * yoe + yoe / 4U - yoe / 100U);
  unsigned mp  = (5U * doy + 2U) / 153U;
  unsigned d   = doy - (153U * mp + 2U) / 5U + 1U;
  unsigned m   = mp + (mp < 10U ? 3U : static_cast<unsigned>(-9));
  y += (m <= 2U) ? 1 : 0;
  outY = static_cast<uint16_t>(y);
  outM = static_cast<uint8_t>(m);
  outD = static_cast<uint8_t>(d);
}

uint8_t dayOfWeekIso(uint16_t year, uint8_t month, uint8_t day) {
  // 1970-01-01 was Thursday (ISO 4)
  int64_t days = daysFromCivil(year, month, day);
  int64_t mod  = ((days + 3LL) % 7LL + 7LL) % 7LL;
  return static_cast<uint8_t>(mod + 1LL);  // 1=Mon .. 7=Sun
}

int64_t civilToUnixEpoch(const RtcDateTime& utc) {
  int64_t days = daysFromCivil(utc.year, utc.month, utc.day);
  return days * 86400LL +
         static_cast<int64_t>(utc.hour) * 3600LL +
         static_cast<int64_t>(utc.minute) * 60LL +
         static_cast<int64_t>(utc.second);
}

void unixEpochToCivil(int64_t epoch, RtcDateTime& outUtc) {
  int64_t days = epoch / 86400LL;
  int64_t rem  = epoch % 86400LL;
  if (rem < 0) {
    rem += 86400LL;
    --days;
  }
  civilFromDays(days, outUtc.year, outUtc.month, outUtc.day);
  outUtc.hour   = static_cast<uint8_t>(rem / 3600LL);
  outUtc.minute = static_cast<uint8_t>((rem % 3600LL) / 60LL);
  outUtc.second = static_cast<uint8_t>(rem % 60LL);
}

static uint8_t toBcd(uint8_t val) {
  return static_cast<uint8_t>(((val / 10U) << 4U) | (val % 10U));
}

static bool fromBcd(uint8_t raw, uint8_t& outVal) {
  uint8_t hi = static_cast<uint8_t>(raw >> 4U);
  uint8_t lo = static_cast<uint8_t>(raw & 0x0FU);
  if (hi > 9U || lo > 9U) return false;
  outVal = static_cast<uint8_t>(hi * 10U + lo);
  return true;
}

bool ds1307EncodeRegs(const RtcDateTime& utc, uint8_t outRegs[7]) {
  if (outRegs == nullptr || !isValidDateTime(utc)) return false;
  outRegs[0] = static_cast<uint8_t>(toBcd(utc.second) & 0x7FU);  // CH = 0 (oscillator enabled)
  outRegs[1] = toBcd(utc.minute);
  outRegs[2] = static_cast<uint8_t>(toBcd(utc.hour) & 0x3FU);    // bit 6 = 0 (24-hour mode)
  outRegs[3] = toBcd(dayOfWeekIso(utc.year, utc.month, utc.day));
  outRegs[4] = toBcd(utc.day);
  outRegs[5] = toBcd(utc.month);
  outRegs[6] = toBcd(static_cast<uint8_t>(utc.year - 2000U));
  return true;
}

bool ds1307DecodeRegs(const uint8_t regs[7], RtcDateTime& outUtc) {
  if (regs == nullptr) return false;
  if ((regs[0] & 0x80U) != 0U) return false;  // CH=1: clock halted / uninitialized
  if ((regs[2] & 0xC0U) != 0U) return false;  // Reject bit 7 reserved!=0 or bit 6 12h mode
  if ((regs[3] & 0xF8U) != 0U) return false;  // Reject reserved bits in day-of-week reg
  if ((regs[4] & 0xC0U) != 0U) return false;  // Reject reserved bits in day reg
  if ((regs[5] & 0xE0U) != 0U) return false;  // Reject reserved bits in month reg

  uint8_t sec = 0, min = 0, hr = 0, dow = 0, day = 0, mon = 0, yr = 0;
  if (!fromBcd(regs[0], sec)) return false;
  if (!fromBcd(regs[1], min)) return false;
  if (!fromBcd(regs[2], hr)) return false;
  if (!fromBcd(regs[3], dow)) return false;
  if (!fromBcd(regs[4], day)) return false;
  if (!fromBcd(regs[5], mon)) return false;
  if (!fromBcd(regs[6], yr)) return false;
  if (dow < 1U || dow > 7U) return false;

  RtcDateTime dt{};
  dt.year   = static_cast<uint16_t>(2000U + yr);
  dt.month  = mon;
  dt.day    = day;
  dt.hour   = hr;
  dt.minute = min;
  dt.second = sec;

  if (!isValidDateTime(dt)) return false;
  outUtc = dt;
  return true;
}

bool shouldSyncRtcFromNtp(bool hasSyncedOnce,
                          uint64_t nowUptimeSec,
                          uint64_t lastSyncUptimeSec,
                          bool rtcReadOk,
                          int64_t ntpEpoch,
                          int64_t rtcEpoch) {
  if (!hasSyncedOnce) return true;
  if (!rtcReadOk) return true;
  if (nowUptimeSec >= lastSyncUptimeSec &&
      (nowUptimeSec - lastSyncUptimeSec) >= RTC_RESYNC_PERIOD_SEC) {
    return true;
  }
  int64_t diff = ntpEpoch - rtcEpoch;
  if (diff < 0) diff = -diff;
  return diff >= RTC_DRIFT_SYNC_THRESHOLD_SEC;
}

#ifdef ARDUINO

static constexpr uint8_t RTC_MAX_RETRIES = 3;
static bool sRtcInitialized = false;
static bool sRtcPresent     = false;

static bool probeDs1307Once() {
  Wire1.beginTransmission(RTC_I2C_ADDR);
  return (Wire1.endTransmission() == 0);
}

bool rtcHwInit(uint8_t sdaPin, uint8_t sclPin, uint32_t freqHz) {
  Wire1.begin(sdaPin, sclPin, freqHz);
  Wire1.setTimeOut(RTC_I2C_TIMEOUT_MS);
  sRtcInitialized = true;
  sRtcPresent     = false;

  for (uint8_t attempt = 0; attempt < RTC_MAX_RETRIES; ++attempt) {
    if (probeDs1307Once()) {
      sRtcPresent = true;
      return true;
    }
    delay(2);
  }
  return false;
}

bool rtcHwIsPresent() {
  return sRtcPresent;
}

bool rtcHwReadEpoch(int64_t& outUtcEpoch) {
  if (!sRtcInitialized) return false;

  bool anyAck = false;
  for (uint8_t attempt = 0; attempt < RTC_MAX_RETRIES; ++attempt) {
    Wire1.beginTransmission(RTC_I2C_ADDR);
    Wire1.write(static_cast<uint8_t>(0x00));
    if (Wire1.endTransmission(false) == 0) {
      uint8_t got = Wire1.requestFrom(static_cast<uint8_t>(RTC_I2C_ADDR),
                                      static_cast<uint8_t>(7),
                                      static_cast<uint8_t>(true));
      if (got == 7) {
        anyAck = true;
        uint8_t regs[7];
        for (uint8_t i = 0; i < 7; ++i) {
          regs[i] = static_cast<uint8_t>(Wire1.read());
        }
        sRtcPresent = true;
        RtcDateTime utc{};
        if (ds1307DecodeRegs(regs, utc)) {
          outUtcEpoch = civilToUnixEpoch(utc);
          return true;
        }
        // Retry in case weak-pull-up EMI flipped a bit
      }
    }
    delay(2);
  }
  sRtcPresent = anyAck;
  return false;
}

bool rtcHwWriteEpoch(int64_t utcEpoch) {
  if (!sRtcInitialized) return false;

  RtcDateTime utc{};
  unixEpochToCivil(utcEpoch, utc);
  uint8_t regs[7];
  if (!ds1307EncodeRegs(utc, regs)) return false;

  for (uint8_t attempt = 0; attempt < RTC_MAX_RETRIES; ++attempt) {
    Wire1.beginTransmission(RTC_I2C_ADDR);
    Wire1.write(static_cast<uint8_t>(0x00));
    Wire1.write(regs, sizeof(regs));
    if (Wire1.endTransmission(true) == 0) {
      sRtcPresent = true;
      return true;
    }
    delay(2);
  }
  sRtcPresent = false;
  return false;
}

#endif  // ARDUINO
