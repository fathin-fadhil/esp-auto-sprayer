#include <cassert>
#include <cstdio>
#include <cstring>

#include "tz_utils.h"

static void testPosixTzBuilder() {
  char buf[24];

  buildPosixTzFromOffsetSec(25200, buf, sizeof(buf));
  assert(strcmp(buf, "WIB-7") == 0);

  buildPosixTzFromOffsetSec(28800, buf, sizeof(buf));
  assert(strcmp(buf, "WITA-8") == 0);

  buildPosixTzFromOffsetSec(32400, buf, sizeof(buf));
  assert(strcmp(buf, "WIT-9") == 0);

  buildPosixTzFromOffsetSec(0, buf, sizeof(buf));
  assert(strcmp(buf, "UTC0") == 0);

  buildPosixTzFromOffsetSec(-18000, buf, sizeof(buf));
  assert(strcmp(buf, "UTC+5:00:00") == 0);

  buildPosixTzFromOffsetSec(19800, buf, sizeof(buf));
  assert(strcmp(buf, "UTC-5:30:00") == 0);

  // Clamping out-of-range offsets
  buildPosixTzFromOffsetSec(99999, buf, sizeof(buf));
  assert(strcmp(buf, "UTC-14:00:00") == 0);

  buildPosixTzFromOffsetSec(-99999, buf, sizeof(buf));
  assert(strcmp(buf, "UTC+12:00:00") == 0);
}

static void testShortTzLabel() {
  char buf[10];

  formatTzShortLabel(25200, buf, sizeof(buf));
  assert(strcmp(buf, "WIB+07") == 0 && strlen(buf) <= 7);

  formatTzShortLabel(28800, buf, sizeof(buf));
  assert(strcmp(buf, "WITA+8") == 0 && strlen(buf) <= 7);

  formatTzShortLabel(32400, buf, sizeof(buf));
  assert(strcmp(buf, "WIT+09") == 0 && strlen(buf) <= 7);

  formatTzShortLabel(0, buf, sizeof(buf));
  assert(strcmp(buf, "UTC+00") == 0 && strlen(buf) <= 7);

  formatTzShortLabel(-18000, buf, sizeof(buf));
  assert(strcmp(buf, "UTC-05") == 0 && strlen(buf) <= 7);

  formatTzShortLabel(19800, buf, sizeof(buf));
  assert(strcmp(buf, "UTC+5.5") == 0 && strlen(buf) <= 7);
}

static void testIpApiParser() {
  int32_t offset = 0;
  char tzName[40] = "";

  assert(parseIpApiLineResponse("success\n25200\nAsia/Jakarta\n", &offset, tzName, sizeof(tzName)));
  assert(offset == 25200);
  assert(strcmp(tzName, "Asia/Jakarta") == 0);

  assert(parseIpApiLineResponse("success\r\n-18000\r\nAmerica/New_York\r\n", &offset, tzName, sizeof(tzName)));
  assert(offset == -18000);
  assert(strcmp(tzName, "America/New_York") == 0);

  // Malformed inputs must fail and leave output untouched
  offset = 25200;
  strcpy(tzName, "KEEP");
  assert(!parseIpApiLineResponse(nullptr, &offset, tzName, sizeof(tzName)));
  assert(!parseIpApiLineResponse("", &offset, tzName, sizeof(tzName)));
  assert(!parseIpApiLineResponse("fail\nprivate range\n", &offset, tzName, sizeof(tzName)));
  assert(!parseIpApiLineResponse("success\nabc\nAsia/Jakarta", &offset, tzName, sizeof(tzName)));
  assert(!parseIpApiLineResponse("success\n999999\nMars", &offset, tzName, sizeof(tzName)));
  assert(!parseIpApiLineResponse("success\n25200xyz\nAsia/Jakarta", &offset, tzName, sizeof(tzName)));
  assert(!parseIpApiLineResponse("success\n", &offset, tzName, sizeof(tzName)));
  assert(offset == 25200);
  assert(strcmp(tzName, "KEEP") == 0);
}

int main() {
  testPosixTzBuilder();
  testShortTzLabel();
  testIpApiParser();
  printf("test_tz_utils: ALL PASSED\n");
  return 0;
}
