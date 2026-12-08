#pragma once

#include <cstddef>
#include <cstdint>

void buildPosixTzFromOffsetSec(int32_t offsetSec, char* outBuf, size_t outSize);
void formatTzShortLabel(int32_t offsetSec, char* outBuf, size_t outSize);
bool parseIpApiLineResponse(const char* body, int32_t* outOffsetSec, char* outTzName, size_t tzNameSize);
