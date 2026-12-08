#include "sensors.h"

#ifdef ARDUINO
#include <Arduino.h>
#include <OneWire.h>
#include <DallasTemperature.h>
#endif

void DebouncedLevel::init(bool rawHigh, uint32_t nowMs) {
  stableHigh_   = rawHigh;
  lastRawHigh_  = rawHigh;
  lastChangeMs_ = nowMs;
}

bool DebouncedLevel::update(bool rawHigh, uint32_t nowMs, uint32_t debounceMs) {
  if (rawHigh != lastRawHigh_) {
    lastRawHigh_  = rawHigh;
    lastChangeMs_ = nowMs;
  }
  if ((nowMs - lastChangeMs_ >= debounceMs) && (rawHigh != stableHigh_)) {
    stableHigh_ = rawHigh;
    return true;
  }
  return false;
}

void ButtonTracker::init(ButtonId id, bool rawHigh, uint32_t nowMs) {
  id_            = id;
  debouncer_.init(rawHigh, nowMs);
  isPressed_     = debouncer_.isActive();
  repeatSession_ = false;
  long1Fired_    = false;
  long2Fired_    = false;
  pressStartMs_  = nowMs;
  lastRepeatMs_  = nowMs;
}

ButtonEvent ButtonTracker::update(bool rawHigh, uint32_t nowMs, bool repeatMode) {
  ButtonEvent ev{id_, ButtonEventType::NONE, 1};

  bool changed = debouncer_.update(rawHigh, nowMs, BTN_DEBOUNCE_MS);
  bool active  = debouncer_.isActive();

  if (changed) {
    if (active) {
      isPressed_     = true;
      repeatSession_ = repeatMode;
      long1Fired_    = false;
      long2Fired_    = false;
      pressStartMs_  = nowMs;
      lastRepeatMs_  = nowMs;
      if (repeatSession_) {
        ev.type           = ButtonEventType::PRESS;
        ev.stepMultiplier = 1;
      }
      return ev;
    } else {
      bool wasShort  = isPressed_ && !repeatSession_ && !long1Fired_ && !long2Fired_;
      isPressed_     = false;
      repeatSession_ = false;
      if (wasShort) {
        ev.type           = ButtonEventType::SHORT_RELEASE;
        ev.stepMultiplier = 1;
      }
      return ev;
    }
  }

  if (!isPressed_) {
    return ev;
  }

  uint32_t heldMs = nowMs - pressStartMs_;

  if (repeatSession_) {
    if (heldMs >= BTN_REPEAT_DELAY_MS) {
      uint32_t sinceLast = nowMs - lastRepeatMs_;
      bool firstRepeat   = (lastRepeatMs_ == pressStartMs_);
      if (firstRepeat || sinceLast >= BTN_REPEAT_PERIOD_MS) {
        lastRepeatMs_     = nowMs;
        ev.type           = ButtonEventType::HOLD_REPEAT;
        ev.stepMultiplier = (heldMs >= BTN_ACCEL_DELAY_MS) ? 10 : 1;
      }
    }
    return ev;
  }

  if (!long1Fired_ && heldMs >= BTN_LONG_1S_MS) {
    long1Fired_ = true;
    ev.type     = ButtonEventType::LONG_1S;
    return ev;
  }

  if (!long2Fired_ && heldMs >= BTN_LONG_2S_MS) {
    long2Fired_ = true;
    ev.type     = ButtonEventType::LONG_2S;
    return ev;
  }

  return ev;
}

#ifdef ARDUINO

static OneWire sOneWire(ONE_WIRE_BUS_PIN);
static DallasTemperature sDallas(&sOneWire);

static DebouncedLevel sFloatTracker;
static ButtonTracker  sBtnTop;
static ButtonTracker  sBtnCenter;
static ButtonTracker  sBtnBottom;

static bool     sDs18Present         = false;
static bool     sTempInitDone        = false;
static bool     sTempValid           = false;
static float    sTempC               = 0.0f;
static bool     sTempRequestPending  = false;
static uint32_t sTempRequestMs       = 0;
static uint32_t sLastTempCycleMs     = 0;
static uint16_t sTempConversionWaitMs = 750;

static void initDs18b20Bus() {
  sDallas.begin();
  sDallas.setResolution(12);
  sDallas.setWaitForConversion(false);
  uint16_t waitMs       = sDallas.millisToWaitForConversion();
  sTempConversionWaitMs = (waitMs < 750) ? 750 : waitMs;
  sDs18Present          = (sDallas.getDeviceCount() > 0);
}

static void updateTemperature(uint32_t nowMs) {
  if (sTempRequestPending) {
    if (nowMs - sTempRequestMs >= sTempConversionWaitMs) {
      float reading       = sDallas.getTempCByIndex(0);
      sTempRequestPending = false;
      sTempInitDone       = true;

      if (reading <= DEVICE_DISCONNECTED_C || isnan(reading)) {
        sTempValid   = false;
        sDs18Present = false;
      } else {
        sTempValid   = true;
        sDs18Present = true;
        sTempC       = reading;
      }
    }
  } else if (nowMs - sLastTempCycleMs >= TEMP_READ_INTERVAL_MS) {
    sLastTempCycleMs = nowMs;
    if (!sDs18Present) {
      if (sOneWire.reset() == 0) {
        sTempInitDone = true;
        sTempValid    = false;
        return;
      }
      initDs18b20Bus();
      if (!sDs18Present) {
        sTempInitDone = true;
        sTempValid    = false;
        return;
      }
      Serial.println("[SENS] DS18B20 reconnected");
    }
    sDallas.requestTemperatures();
    sTempRequestPending = true;
    sTempRequestMs      = nowMs;
  }
}

void sensorsInit() {
  pinMode(FLOAT_SWITCH_PIN, INPUT_PULLUP);
  pinMode(BTN1_PIN, INPUT_PULLUP);
  pinMode(BTN2_PIN, INPUT_PULLUP);
  pinMode(BTN3_PIN, INPUT_PULLUP);

  uint32_t nowMs = millis();
  sFloatTracker.init(digitalRead(FLOAT_SWITCH_PIN) == HIGH, nowMs);
  sBtnTop.init(ButtonId::TOP, digitalRead(BTN1_PIN) == HIGH, nowMs);
  sBtnCenter.init(ButtonId::CENTER, digitalRead(BTN2_PIN) == HIGH, nowMs);
  sBtnBottom.init(ButtonId::BOTTOM, digitalRead(BTN3_PIN) == HIGH, nowMs);

  initDs18b20Bus();
  Serial.print("[BOOT] DS18B20 devices found: ");
  Serial.println(sDallas.getDeviceCount());
  if (!sDs18Present) {
    Serial.println("[WARN] DS18B20 missing; check 4.7k pull-up on GPIO 4");
    sTempInitDone = true;
    sTempValid    = false;
  } else {
    sDallas.requestTemperatures();
    sTempRequestPending = true;
  }
  sTempRequestMs   = nowMs;
  sLastTempCycleMs = nowMs;
}

void sensorsPoll(uint32_t nowMs,
                 bool btn1Repeat,
                 bool btn3Repeat,
                 ButtonEvent* outEvents,
                 uint8_t* outCount,
                 SensorReadings* outReadings) {
  uint8_t count = 0;

  ButtonEvent e1 = sBtnTop.update(digitalRead(BTN1_PIN) == HIGH, nowMs, btn1Repeat);
  if (e1.type != ButtonEventType::NONE && outEvents != nullptr) {
    outEvents[count++] = e1;
  }

  ButtonEvent e2 = sBtnCenter.update(digitalRead(BTN2_PIN) == HIGH, nowMs, false);
  if (e2.type != ButtonEventType::NONE && outEvents != nullptr) {
    outEvents[count++] = e2;
  }

  ButtonEvent e3 = sBtnBottom.update(digitalRead(BTN3_PIN) == HIGH, nowMs, btn3Repeat);
  if (e3.type != ButtonEventType::NONE && outEvents != nullptr) {
    outEvents[count++] = e3;
  }

  if (outCount != nullptr) {
    *outCount = count;
  }

  if (sFloatTracker.update(digitalRead(FLOAT_SWITCH_PIN) == HIGH, nowMs, FLOAT_DEBOUNCE_MS)) {
    Serial.print("[SENS] Float switch -> WATER ");
    Serial.println(sFloatTracker.isActive() ? "LOW" : "OK");
  }

  updateTemperature(nowMs);

  if (outReadings != nullptr) {
    outReadings->tempC        = sTempC;
    outReadings->tempValid    = sTempValid;
    outReadings->tempInitDone = sTempInitDone;
    outReadings->waterLow     = sFloatTracker.isActive();
  }
}

#endif  // ARDUINO
