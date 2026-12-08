#include "tz_utils.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "config.h"

static int32_t clampOffsetSec(int32_t offsetSec) {
  if (offsetSec < MIN_TZ_OFFSET_SEC) return MIN_TZ_OFFSET_SEC;
  if (offsetSec > MAX_TZ_OFFSET_SEC) return MAX_TZ_OFFSET_SEC;
  return offsetSec;
}

void buildPosixTzFromOffsetSec(int32_t offsetSec, char* outBuf, size_t outSize) {
  if (outBuf == nullptr || outSize == 0) return;

  offsetSec = clampOffsetSec(offsetSec);

  if (offsetSec == 25200) {
    snprintf(outBuf, outSize, "WIB-7");
    return;
  }
  if (offsetSec == 28800) {
    snprintf(outBuf, outSize, "WITA-8");
    return;
  }
  if (offsetSec == 32400) {
    snprintf(outBuf, outSize, "WIT-9");
    return;
  }
  if (offsetSec == 0) {
    snprintf(outBuf, outSize, "UTC0");
    return;
  }

  // POSIX TZ sign is inverted relative to UTC offset (+east => '-', -west => '+')
  char posixSign = (offsetSec > 0) ? '-' : '+';
  int32_t absSec = (offsetSec > 0) ? offsetSec : -offsetSec;
  int32_t hours  = absSec / 3600;
  int32_t mins   = (absSec % 3600) / 60;
  int32_t secs   = absSec % 60;
  snprintf(outBuf, outSize, "UTC%c%ld:%02ld:%02ld",
           posixSign,
           static_cast<long>(hours),
           static_cast<long>(mins),
           static_cast<long>(secs));
}

void formatTzShortLabel(int32_t offsetSec, char* outBuf, size_t outSize) {
  if (outBuf == nullptr || outSize == 0) return;

  offsetSec = clampOffsetSec(offsetSec);

  if (offsetSec == 25200) {
    snprintf(outBuf, outSize, "WIB+07");
    return;
  }
  if (offsetSec == 28800) {
    snprintf(outBuf, outSize, "WITA+8");
    return;
  }
  if (offsetSec == 32400) {
    snprintf(outBuf, outSize, "WIT+09");
    return;
  }

  char sign      = (offsetSec >= 0) ? '+' : '-';
  int32_t absSec = (offsetSec >= 0) ? offsetSec : -offsetSec;
  int32_t hours  = absSec / 3600;
  int32_t mins   = (absSec % 3600) / 60;
  if (mins == 0) {
    snprintf(outBuf, outSize, "UTC%c%02ld", sign, static_cast<long>(hours));
  } else {
    int32_t tenths = (mins * 10) / 60;
    snprintf(outBuf, outSize, "UTC%c%ld.%ld",
             sign, static_cast<long>(hours), static_cast<long>(tenths));
  }
}

static const char* readNextLine(const char* cursor, char* lineBuf, size_t lineBufSize) {
  if (cursor == nullptr || *cursor == '\0' || lineBufSize == 0) {
    if (lineBufSize > 0) lineBuf[0] = '\0';
    return nullptr;
  }
  size_t len = 0;
  while (*cursor != '\0' && *cursor != '\n' && *cursor != '\r') {
    if (len + 1 < lineBufSize) {
      lineBuf[len++] = *cursor;
    }
    ++cursor;
  }
  lineBuf[len] = '\0';
  if (*cursor == '\r') ++cursor;
  if (*cursor == '\n') ++cursor;
  return cursor;
}

bool parseIpApiLineResponse(const char* body, int32_t* outOffsetSec, char* outTzName, size_t tzNameSize) {
  if (body == nullptr || outOffsetSec == nullptr) return false;

  char line1[24];
  char line2[24];
  char line3[48];

  const char* p = readNextLine(body, line1, sizeof(line1));
  if (p == nullptr || strcmp(line1, "success") != 0) {
    return false;
  }

  p = readNextLine(p, line2, sizeof(line2));
  if (p == nullptr || line2[0] == '\0') {
    return false;
  }

  char* endPtr = nullptr;
  long parsed  = strtol(line2, &endPtr, 10);
  if (endPtr == line2 || *endPtr != '\0') {
    return false;
  }
  if (parsed < MIN_TZ_OFFSET_SEC || parsed > MAX_TZ_OFFSET_SEC) {
    return false;
  }

  readNextLine(p, line3, sizeof(line3));

  *outOffsetSec = static_cast<int32_t>(parsed);
  if (outTzName != nullptr && tzNameSize > 0) {
    snprintf(outTzName, tzNameSize, "%s", line3);
  }
  return true;
}
