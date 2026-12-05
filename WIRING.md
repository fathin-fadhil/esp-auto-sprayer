# ESP32 Auto-Sprayer — Wiring & Bench Test Guide

Target board: **ESP32 DevKit V1** (safe on both 30-pin and 38-pin variants; all chosen GPIOs avoid boot strapping pins, flash pins, and Wi-Fi/ADC2 conflicts).

---

## 1. Pinout Table

| Peripheral | Peripheral Pin / Wire | ESP32 DevKit V1 Pin | Mode / Notes |
|---|---|---|---|
| **16x2 I2C LCD** | `VCC` | `VIN` (5V) | 5V gives crisp contrast & backlight |
| | `GND` | `GND` | Common ground |
| | `SDA` | `GPIO 21` | Default ESP32 I2C SDA |
| | `SCL` | `GPIO 22` | Default ESP32 I2C SCL |
| **DS18B20 Probe** | Red (`VCC`) | `3V3` (3.3V) | Never power/pull-up DS18B20 to 5V on ESP32 |
| | Black (`GND`) | `GND` | Common ground |
| | Yellow (`DATA`) | `GPIO 4` | **Requires external `4.7kΩ` resistor between `GPIO 4` and `3V3`** |
| **Float Switch** | Wire 1 | `GPIO 16` | `INPUT_PULLUP` (`LOW` = water low) |
| | Wire 2 | `GND` | Closes to `GND` when water level drops |
| **Pump Relay** | `IN` / `SIG` | `GPIO 27` (`D27`) | **Active-HIGH** (`HIGH` = pump ON, `LOW` = OFF) |
| | `VCC` | `VIN` (5V) or `3V3`* | Match your relay board's coil rating (usually 5V) |
| | `GND` | `GND` | Common ground with ESP32 |
| **Button 1** (Relay) | Leg 1 / Leg 2 | `GPIO 32` & `GND` | `INPUT_PULLUP` (`LOW` = pressed, toggles relay) |
| **Button 2** | Leg 1 / Leg 2 | `GPIO 33` & `GND` | `INPUT_PULLUP` (`LOW` = pressed) |
| **Button 3** | Leg 1 / Leg 2 | `GPIO 25` & `GND` | `INPUT_PULLUP` (`LOW` = pressed) |

*\*If your relay module has a separate `JD-VCC` jumper for an external 5V supply, keep ESP32 `GND` tied to the relay control `GND`.*

---

## 2. Important Wiring Notes

- **DS18B20 `4.7kΩ` Pull-Up Resistor (Mandatory):**
  Connect one leg of the `4.7kΩ` resistor to the DS18B20 **Yellow (Data)** wire (`GPIO 4`) and the other leg to **3.3V (`3V3`)**. The ESP32's internal pull-up is too weak for 1-Wire.
- **I2C 16x2 LCD at 5V (`VIN`) without a Level Shifter:**
  Direct wiring (`GPIO 21` -> `SDA`, `GPIO 22` -> `SCL`) works for bench testing, but the PCF8574 backpack's built-in pull-ups pull SDA/SCL toward 5V while ESP32 GPIOs are rated for 3.3V. **Recommendation:** add a cheap 3.3V–5V bi-directional I2C logic level shifter before deploying permanently.
- **Push Buttons & Float Switch:**
  No external resistors needed. Wire one terminal to the assigned GPIO and the other terminal to `GND`. The sketch enables `INPUT_PULLUP` internally.
- **Relay Boot Safety (Optional `10kΩ` Pull-Down):**
  `GPIO 27` (`D27`) is forced `LOW` immediately at startup and has no boot PWM pulse, but floats briefly during the ROM bootloader (~50–200ms). If your Active-HIGH relay clicks briefly on power-up, add a `10kΩ` resistor between `GPIO 27` and `GND`.
- **Free Safe GPIOs Left for Later:**
  `GPIO 13, 14, 17, 18, 19, 23, 26` (plus input-only ADC1 `34, 35, 36, 39`) remain unused.

---

## 3. Arduino IDE Setup

1. **Board:** Select **DOIT ESP32 DEVKIT V1** (or **ESP32 Dev Module**) in `Tools > Board`.
2. **Libraries:** Install these via `Sketch > Include Library > Manage Libraries...`:
   - `OneWire` by Paul Stoffregen
   - `DallasTemperature` by Miles Burton
   - `LiquidCrystal_I2C` by Frank de Brabander
3. **Upload:** Open `esp-auto-sprayer.ino` and upload to the ESP32.
4. **Serial Monitor:** Open Serial Monitor at **`115200` baud**.

---

## 4. Expected Output

**16x2 LCD:**
```text
T:28.5C  WTR:OK 
PMP:OFF  B:---  
```
- `T:ERR  ` if the DS18B20 is disconnected.
- `WTR:LOW` when the float switch closes to `GND`.
- `PMP:ON ` / `PMP:OFF` toggles every time **Button 1** is pressed.
- `B:123` shows which buttons are currently held down (e.g., `B:1--`).

**Serial Monitor (`115200` baud):**
- Boot report showing detected I2C LCD hex address (`0x27` or `0x3F`) and DS18B20 count.
- Instant `[EVENT]` lines whenever any button is pressed/released, the relay toggles, or the float switch changes state.
- 1-second `[STATUS]` heartbeat with temperature, water level, relay state, and button states.

---

## 5. Quick Troubleshooting

| Symptom | Likely Cause & Fix |
|---|---|
| LCD lights up but shows blank screen or solid blocks on top row | Turn the blue contrast potentiometer on the back of the I2C backpack with a small screwdriver. |
| Serial logs `I2C LCD not found` | Check `SDA` (`GPIO 21`), `SCL` (`GPIO 22`), `VIN`, and `GND` wires. |
| Temperature reads `ERR` / `DISCONNECTED` (`-127°C`) | Check `4.7kΩ` pull-up resistor between `GPIO 4` and `3V3`, and verify Red=`3V3`, Black=`GND`, Yellow=`GPIO 4`. |
| Relay LED lights up or relay never clicks | Verify relay `VCC` matches its coil voltage (5V `VIN` for a 5V relay) and confirm the module is Active-HIGH (check trigger jumper if present). |
| ESP32 fails to upload code | Ensure nothing is connected to strapping pins `GPIO 0, 2, 12, 15`. Hold the `BOOT` button briefly if needed. |
