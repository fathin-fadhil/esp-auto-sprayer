/*
 * ESP32 Auto-Sprayer — Peripheral Test Sketch
 *
 * Board: ESP32 DevKit V1 (Arduino IDE)
 * Required Libraries:
 *   - OneWire (Paul Stoffregen)
 *   - DallasTemperature (Miles Burton)
 *   - LiquidCrystal_I2C (Frank de Brabander)
 *
 * Pinout (see WIRING.md for full wiring details):
 *   GPIO 21 : I2C LCD SDA
 *   GPIO 22 : I2C LCD SCL
 *   GPIO  4 : DS18B20 Data (with external 4.7k ohm pull-up to 3.3V)
 *   GPIO 16 : Water Level Float Switch to GND (INPUT_PULLUP, LOW = water low)
 *   GPIO 27 : Pump Relay IN (Active-HIGH, HIGH = pump ON, LOW = pump OFF)
 *   GPIO 32 : Push Button 1 to GND (INPUT_PULLUP, toggles Pump Relay)
 *   GPIO 33 : Push Button 2 to GND (INPUT_PULLUP)
 *   GPIO 25 : Push Button 3 to GND (INPUT_PULLUP)
 */

#include <Wire.h>
#include <OneWire.h>
#include <DallasTemperature.h>
#include <LiquidCrystal_I2C.h>
#include <driver/gpio.h>

// ============================================================================
// Pin & Hardware Configuration
// ============================================================================
constexpr uint8_t LCD_SDA_PIN      = 21;
constexpr uint8_t LCD_SCL_PIN      = 22;
constexpr uint8_t ONE_WIRE_BUS_PIN = 4;
constexpr uint8_t FLOAT_SWITCH_PIN = 16;
constexpr uint8_t RELAY_PIN        = 27;
constexpr uint8_t BTN1_PIN         = 32;
constexpr uint8_t BTN2_PIN         = 33;
constexpr uint8_t BTN3_PIN         = 25;

constexpr bool    RELAY_ACTIVE_HIGH = true;
constexpr uint8_t RELAY_ON_LEVEL    = RELAY_ACTIVE_HIGH ? HIGH : LOW;
constexpr uint8_t RELAY_OFF_LEVEL   = RELAY_ACTIVE_HIGH ? LOW  : HIGH;

constexpr uint32_t SERIAL_BAUD           = 115200;
constexpr uint32_t DEBOUNCE_MS           = 50;
constexpr uint32_t TEMP_READ_INTERVAL_MS = 1000;
constexpr uint32_t STATUS_LOG_INTERVAL_MS = 1000;

// ============================================================================
// Types & Peripheral Instances
// ============================================================================
struct DebouncedInput {
  uint8_t pin;
  bool stableState;   // true = HIGH (open), false = LOW (active / closed to GND)
  bool lastReading;
  unsigned long lastChangeMs;
};

OneWire oneWire(ONE_WIRE_BUS_PIN);
DallasTemperature sensors(&oneWire);
LiquidCrystal_I2C* lcd = nullptr;

// ============================================================================
// Runtime State
// ============================================================================
DebouncedInput floatSwitch;
DebouncedInput btn1;
DebouncedInput btn2;
DebouncedInput btn3;

bool relayOn = false;

bool ds18Present        = false;
bool tempInitDone       = false;
bool tempValid          = false;
float tempC             = 0.0f;
bool tempRequestPending = false;
unsigned long tempRequestMs   = 0;
unsigned long lastTempCycleMs = 0;
uint16_t tempConversionWaitMs = 750;

unsigned long lastStatusLogMs = 0;

char lastLcdRow0[17] = "";
char lastLcdRow1[17] = "";

// ============================================================================
// Helpers
// ============================================================================
void initRelaySafe() {
  gpio_set_level(static_cast<gpio_num_t>(RELAY_PIN), RELAY_OFF_LEVEL);
  pinMode(RELAY_PIN, OUTPUT);
  digitalWrite(RELAY_PIN, RELAY_OFF_LEVEL);
  relayOn = false;
}

void setRelay(bool on) {
  relayOn = on;
  digitalWrite(RELAY_PIN, relayOn ? RELAY_ON_LEVEL : RELAY_OFF_LEVEL);
}

void initInput(DebouncedInput& input, uint8_t pin) {
  input.pin = pin;
  pinMode(pin, INPUT_PULLUP);
  bool initial = (digitalRead(pin) == HIGH);
  input.stableState  = initial;
  input.lastReading  = initial;
  input.lastChangeMs = millis();
}

bool updateInput(DebouncedInput& input, unsigned long now) {
  bool reading = (digitalRead(input.pin) == HIGH);
  if (reading != input.lastReading) {
    input.lastReading  = reading;
    input.lastChangeMs = now;
  }
  if ((now - input.lastChangeMs >= DEBOUNCE_MS) && (reading != input.stableState)) {
    input.stableState = reading;
    return true;
  }
  return false;
}

bool isActiveLow(const DebouncedInput& input) {
  return !input.stableState;
}

bool probeI2CAddress(uint8_t addr) {
  Wire.beginTransmission(addr);
  return (Wire.endTransmission() == 0);
}

uint8_t scanI2CLcdAddress() {
  if (probeI2CAddress(0x27)) return 0x27;
  if (probeI2CAddress(0x3F)) return 0x3F;

  for (uint8_t addr = 0x08; addr <= 0x77; ++addr) {
    if (addr == 0x27 || addr == 0x3F) continue;
    if (probeI2CAddress(addr)) return addr;
  }
  return 0;
}

void initDs18b20Bus() {
  sensors.begin();
  sensors.setResolution(12);
  sensors.setWaitForConversion(false);
  uint16_t waitMs = sensors.millisToWaitForConversion();
  tempConversionWaitMs = (waitMs < 750) ? 750 : waitMs;
  ds18Present = (sensors.getDeviceCount() > 0);
}

void updateTemperature(unsigned long now) {
  if (tempRequestPending) {
    if (now - tempRequestMs >= tempConversionWaitMs) {
      float reading = sensors.getTempCByIndex(0);
      tempRequestPending = false;
      tempInitDone       = true;

      if (reading <= DEVICE_DISCONNECTED_C || isnan(reading)) {
        tempValid   = false;
        ds18Present = false;
      } else {
        tempValid   = true;
        ds18Present = true;
        tempC       = reading;
      }
    }
  } else if (now - lastTempCycleMs >= TEMP_READ_INTERVAL_MS) {
    lastTempCycleMs = now;
    if (!ds18Present) {
      // Fast (<1ms) 1-Wire presence check so an unplugged probe never blocks loop()
      if (oneWire.reset() == 0) {
        tempInitDone = true;
        tempValid    = false;
        return;
      }
      initDs18b20Bus();
      if (!ds18Present) {
        tempInitDone = true;
        tempValid    = false;
        return;
      }
      Serial.println("[EVENT] DS18B20 reconnected");
    }
    sensors.requestTemperatures();
    tempRequestPending = true;
    tempRequestMs      = now;
  }
}

void renderLcd(bool force) {
  if (lcd == nullptr) return;

  char tempBuf[9];
  if (!tempInitDone) {
    snprintf(tempBuf, sizeof(tempBuf), "T:--.-C");
  } else if (!tempValid) {
    snprintf(tempBuf, sizeof(tempBuf), "T:ERR");
  } else {
    snprintf(tempBuf, sizeof(tempBuf), "T:%.1fC", tempC);
  }

  char row0[17];
  char row1[17];
  snprintf(row0, sizeof(row0), "%-8.8s WTR:%-3s",
           tempBuf,
           isActiveLow(floatSwitch) ? "LOW" : "OK");
  snprintf(row1, sizeof(row1), "PMP:%-3s  B:%c%c%c  ",
           relayOn ? "ON" : "OFF",
           isActiveLow(btn1) ? '1' : '-',
           isActiveLow(btn2) ? '2' : '-',
           isActiveLow(btn3) ? '3' : '-');

  if (force || strcmp(row0, lastLcdRow0) != 0) {
    lcd->setCursor(0, 0);
    lcd->print(row0);
    memcpy(lastLcdRow0, row0, sizeof(lastLcdRow0));
  }
  if (force || strcmp(row1, lastLcdRow1) != 0) {
    lcd->setCursor(0, 1);
    lcd->print(row1);
    memcpy(lastLcdRow1, row1, sizeof(lastLcdRow1));
  }
}

void logStatusLine() {
  Serial.print("[STATUS] Temp: ");
  if (!tempInitDone) {
    Serial.print("READING...");
  } else if (!tempValid) {
    Serial.print("DISCONNECTED");
  } else {
    Serial.print(tempC, 2);
    Serial.print(" C");
  }

  Serial.print(" | Water: ");
  Serial.print(isActiveLow(floatSwitch) ? "LOW" : "OK");

  Serial.print(" | Relay: ");
  Serial.print(relayOn ? "ON" : "OFF");

  Serial.print(" | Buttons: ");
  Serial.print(isActiveLow(btn1) ? '1' : '-');
  Serial.print(isActiveLow(btn2) ? '2' : '-');
  Serial.println(isActiveLow(btn3) ? '3' : '-');
}

// ============================================================================
// Setup & Main Loop
// ============================================================================
void setup() {
  // 1. Force relay OFF before anything else to prevent boot glitches
  initRelaySafe();

  // 2. Start Serial Monitor
  Serial.begin(SERIAL_BAUD);
  delay(200);  // Brief settle for USB-Serial monitor on boot only
  Serial.println();
  Serial.println("=== ESP32 Auto-Sprayer Peripheral Test ===");

  // 3. Initialize debounced active-LOW inputs
  initInput(floatSwitch, FLOAT_SWITCH_PIN);
  initInput(btn1, BTN1_PIN);
  initInput(btn2, BTN2_PIN);
  initInput(btn3, BTN3_PIN);

  // 4. Initialize I2C & auto-detect 16x2 LCD
  Wire.begin(LCD_SDA_PIN, LCD_SCL_PIN);
  uint8_t lcdAddr = scanI2CLcdAddress();
  if (lcdAddr != 0) {
    lcd = new LiquidCrystal_I2C(lcdAddr, 16, 2);
    lcd->init();
    lcd->backlight();
    Serial.print("[BOOT] I2C LCD detected at 0x");
    if (lcdAddr < 0x10) Serial.print('0');
    Serial.println(lcdAddr, HEX);
  } else {
    Serial.println("[WARN] No I2C LCD found on GPIO 21/22. Running in Serial-only mode.");
  }

  // 5. Initialize DS18B20 in non-blocking async mode
  initDs18b20Bus();
  uint8_t sensorCount = sensors.getDeviceCount();
  Serial.print("[BOOT] DS18B20 devices found: ");
  Serial.println(sensorCount);
  if (sensorCount == 0) {
    Serial.println("[WARN] Check DS18B20 wiring and 4.7k ohm pull-up resistor to 3.3V.");
    tempInitDone = true;
    tempValid    = false;
  } else {
    sensors.requestTemperatures();
    tempRequestPending = true;
  }
  tempRequestMs   = millis();
  lastTempCycleMs = tempRequestMs;
  lastStatusLogMs = tempRequestMs;

  // 6. Initial display and Serial snapshot
  renderLcd(true);
  logStatusLine();
}

void loop() {
  unsigned long now = millis();
  bool lcdNeedsUpdate = false;

  // Button 1: toggles pump relay on press (falling edge)
  if (updateInput(btn1, now)) {
    bool pressed = isActiveLow(btn1);
    if (pressed) {
      setRelay(!relayOn);
      Serial.print("[EVENT] BTN1 pressed -> RELAY ");
      Serial.println(relayOn ? "ON" : "OFF");
    } else {
      Serial.println("[EVENT] BTN1 released");
    }
    lcdNeedsUpdate = true;
  }

  // Button 2
  if (updateInput(btn2, now)) {
    Serial.print("[EVENT] BTN2 ");
    Serial.println(isActiveLow(btn2) ? "pressed" : "released");
    lcdNeedsUpdate = true;
  }

  // Button 3
  if (updateInput(btn3, now)) {
    Serial.print("[EVENT] BTN3 ");
    Serial.println(isActiveLow(btn3) ? "pressed" : "released");
    lcdNeedsUpdate = true;
  }

  // Float switch
  if (updateInput(floatSwitch, now)) {
    Serial.print("[EVENT] FLOAT SWITCH -> WATER ");
    Serial.println(isActiveLow(floatSwitch) ? "LOW" : "OK");
    lcdNeedsUpdate = true;
  }

  // Non-blocking DS18B20 temperature update
  bool prevInit  = tempInitDone;
  bool prevValid = tempValid;
  float prevTemp = tempC;
  updateTemperature(now);
  if (tempInitDone != prevInit || tempValid != prevValid || tempC != prevTemp) {
    lcdNeedsUpdate = true;
  }

  // Refresh LCD only when displayed text changes
  if (lcdNeedsUpdate) {
    renderLcd(false);
  }

  // Periodic 1-second Serial status heartbeat
  if (now - lastStatusLogMs >= STATUS_LOG_INTERVAL_MS) {
    lastStatusLogMs = now;
    logStatusLine();
  }
}
