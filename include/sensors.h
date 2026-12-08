#pragma once

#include <cstdint>

#include "config.h"

enum class ButtonId : uint8_t {
  TOP    = 0,  // BTN1 (GPIO 32)
  CENTER = 1,  // BTN2 (GPIO 33)
  BOTTOM = 2   // BTN3 (GPIO 25)
};

enum class ButtonEventType : uint8_t {
  NONE = 0,
  PRESS,
  SHORT_RELEASE,
  HOLD_REPEAT,
  LONG_1S,
  LONG_2S
};

struct ButtonEvent {
  ButtonId        id;
  ButtonEventType type;
  uint8_t         stepMultiplier;
};

struct SensorReadings {
  float tempC;
  bool  tempValid;
  bool  tempInitDone;
  bool  waterLow;
};

class DebouncedLevel {
 public:
  void init(bool rawHigh, uint32_t nowMs);
  bool update(bool rawHigh, uint32_t nowMs, uint32_t debounceMs);
  bool isActive() const { return !stableHigh_; }

 private:
  bool     stableHigh_   = true;
  bool     lastRawHigh_  = true;
  uint32_t lastChangeMs_ = 0;
};

class ButtonTracker {
 public:
  void init(ButtonId id, bool rawHigh, uint32_t nowMs);
  ButtonEvent update(bool rawHigh, uint32_t nowMs, bool repeatMode);

 private:
  ButtonId       id_              = ButtonId::TOP;
  DebouncedLevel debouncer_;
  bool           isPressed_       = false;
  bool           repeatSession_   = false;
  bool           long1Fired_      = false;
  bool           long2Fired_      = false;
  uint32_t       pressStartMs_    = 0;
  uint32_t       lastRepeatMs_    = 0;
};

#ifdef ARDUINO
void sensorsInit();
void sensorsPoll(uint32_t nowMs,
                 bool btn1Repeat,
                 bool btn3Repeat,
                 ButtonEvent* outEvents,
                 uint8_t* outCount,
                 SensorReadings* outReadings);
#endif
