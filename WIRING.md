# ESP32 Auto-Sprayer — Wiring, Build & Usage Guide

Target board: **ESP32 DevKit V1** (safe on both 30-pin and 38-pin variants; all chosen GPIOs avoid boot strapping pins, flash pins, and Wi-Fi/ADC2 conflicts).

---

## 1. Pinout Table

| Peripheral | Peripheral Pin / Wire | ESP32 DevKit V1 Pin | Mode / Notes |
|---|---|---|---|
| **16x2 I2C LCD** | `VCC` | `VIN` (5V) | 5V gives crisp contrast & backlight |
| | `GND` | `GND` | Common ground |
| | `SDA` | `GPIO 21` | Default ESP32 I2C SDA (`Wire`) |
| | `SCL` | `GPIO 22` | Default ESP32 I2C SCL (`Wire`) |
| **DS1307 I2C RTC (Tiny RTC)** | `VCC` | `VIN` (5V) | Must be 5V (DS1307 disables I2C below ~3.75V) |
| | `GND` | `GND` | Common ground |
| | `SDA` | `GPIO 18` (`D18`) | Dedicated `Wire1` SDA (25 kHz, internal 3.3V pull-up) |
| | `SCL` | `GPIO 19` (`D19`) | Dedicated `Wire1` SCL (25 kHz, internal 3.3V pull-up) |
| **DS18B20 Probe** | Red (`VCC`) | `3V3` (3.3V) | Never power/pull-up DS18B20 to 5V on ESP32 |
| | Black (`GND`) | `GND` | Common ground |
| | Yellow (`DATA`) | `GPIO 4` | **Requires external `4.7kΩ` resistor between `GPIO 4` and `3V3`** |
| **Float Switch** | Wire 1 | `GPIO 16` | `INPUT_PULLUP` (`LOW` = water low / `AIR HABIS`) |
| | Wire 2 | `GND` | Closes to `GND` when water level drops |
| **Pump Relay** | `IN` / `SIG` | `GPIO 27` (`D27`) | **Active-HIGH** (`HIGH` = pump ON, `LOW` = OFF) |
| | `VCC` | `VIN` (5V) or `3V3`* | Match your relay board's coil rating (usually 5V) |
| | `GND` | `GND` | Common ground with ESP32 |
| **Button 1 (Top)** | Leg 1 / Leg 2 | `GPIO 32` & `GND` | `INPUT_PULLUP` — `UP` / `+` / Prev Info Page |
| **Button 2 (Center)** | Leg 1 / Leg 2 | `GPIO 33` & `GND` | `INPUT_PULLUP` — `OK` / `SELECT` / Menu / Cancel Edit (hold 1s) |
| **Button 3 (Bottom)** | Leg 1 / Leg 2 | `GPIO 25` & `GND` | `INPUT_PULLUP` — `DOWN` / `-` / Back (hold 1s) / Emergency Stop (hold 2s) |

*\*If your relay module has a separate `JD-VCC` jumper for an external 5V supply, keep ESP32 `GND` tied to the relay control `GND`.*

---

## 2. Important Wiring Notes

- **DS18B20 `4.7kΩ` Pull-Up Resistor (Mandatory):**
  Connect one leg of the `4.7kΩ` resistor to the DS18B20 **Yellow (Data)** wire (`GPIO 4`) and the other leg to **3.3V (`3V3`)**.
- **I2C 16x2 LCD at 5V (`VIN`) without a Level Shifter:**
  Direct wiring (`GPIO 21` -> `SDA`, `GPIO 22` -> `SCL`) works for bench testing, but adding a 3.3V–5V bi-directional I2C logic level shifter is recommended for permanent deployment.
- **DS1307 "Tiny RTC" Blue PCB Hardware Mod (Mandatory for CR2032 + 3.3V ESP32 `Wire1`):**
  1. **CR2032 battery safety:** Remove `D1`, `R5`, `R4`, and `R6`, then **solder-bridge the `R6` pads** so the 5V trickle charger cannot charge a non-rechargeable CR2032 cell and full 3.0V reaches `VBAT`.
  2. **3.3V-safe `Wire1`:** Remove `R2` and `R3` (onboard `3.3kΩ` pull-ups to 5V) so `GPIO 18`/`19` stay strictly at 3.3V via ESP32's internal pull-ups (firmware runs `Wire1` at `25 kHz`). Keep `GPIO 18`/`19` wires short (<15 cm) and away from pump relay/motor wiring.
  3. **Multimeter check before connecting:** Power the modded Tiny RTC with 5V alone (empty battery holder) and verify `BAT+`, `SDA`, and `SCL` all read `~0V` before inserting the CR2032 or connecting `GPIO 18`/`19`.
- **Push Buttons & Float Switch:**
  No external resistors needed. Wire one leg to the assigned GPIO and the other leg to `GND`.
- **Relay Boot Safety (Optional `10kΩ` Pull-Down):**
  `GPIO 27` (`D27`) is forced `LOW` immediately at startup before `pinMode(..., OUTPUT)`. If your Active-HIGH relay clicks briefly during ROM boot (~50–200ms), add a `10kΩ` pull-down resistor between `GPIO 27` and `GND`.

---

## 3. PlatformIO Setup (VSCode & CLI)

This project uses **PlatformIO** targeting `esp32doit-devkit-v1` (`espressif32`, Arduino framework, `min_spiffs.csv` partition). All library dependencies (`paulstoffregen/OneWire@^2.3.8`, `milesburton/DallasTemperature@^4.0.6`, `marcoschwartz/LiquidCrystal_I2C@^1.1.4`, `bblanchon/ArduinoJson@^7.2.0`) are managed automatically in `platformio.ini`.

1. **Secrets Configuration:** Copy `include/secrets.h.example` to `include/secrets.h` (gitignored) and set `DEFAULT_SERVER_URL` and `DEFAULT_DEVICE_KEY` (can also be overridden anytime from the `AutoSprayer` Captive Portal).
2. **VSCode (PlatformIO IDE extension):** Open this folder in VSCode, then use the bottom status bar icons (**Build**, **Upload**, **Serial Monitor**).
3. **CLI (PowerShell):**
   ```powershell
   $pio = "$env:USERPROFILE\.platformio\penv\Scripts\pio.exe"
   & $pio run                  # Build firmware
   & $pio run -t upload        # Build and flash connected ESP32
   & $pio device monitor       # Open 115200 baud Serial Monitor with exception decoder
   & $pio check --skip-packages # Run cppcheck static analysis
   ```
4. **Project Layout:**
   - `platformio.ini` — Board, `min_spiffs.csv` partition, upload/monitor speed (`921600` / `115200`), compiler warnings, and `lib_deps`.
   - `src/` — `main.cpp` and firmware implementation modules (`storage`, `tz_utils`, `sensors`, `sprayer`, `ui_lcd`, `net_time`, `cloud_sync`).
   - `include/` — Shared headers (`config.h`, `secrets.h.example`, and module interfaces).
   - `tests/` — Host C++17 unit tests (compile with `g++ -std=c++17 -Wall -Wextra -Werror -Iinclude ...`).

---

## 4. Operating Guide (Bahasa Indonesia LCD & 3-Button Vertical UX)

### First Boot & Wi-Fi Setup Mode (Captive Portal)
- On first boot with no saved Wi-Fi, ESP32 automatically enters **Setup Mode** (pump forced OFF) and broadcasts an open hotspot **`AutoSprayer`** (`192.168.4.1`).
- Connect with your phone: the captive portal opens automatically to scan/select Wi-Fi, enter the password, and choose Timezone (**Otomatis (Default WIB UTC+7)** or manual UTC offset).
- Press **Tombol 3 (Bottom)** anytime to skip Setup Mode and run completely offline in Interval mode (persisted so future reboots go straight to Home).
- Re-enter Setup Mode anytime via **Menu → `Atur Wi-Fi`**.

### 3-Button Vertical Controls (Top → Center → Bottom)
- **LCD Backlight Auto-Sleep:** Sleeps after 60s of inactivity. The first button press wakes the backlight safely without triggering an action. Backlight also wakes automatically on pump start or `AIR HABIS`.
- **Home Screen:**
  - `BTN1` (Top) / `BTN3` (Bottom) short-press: cycle Info Pages (Page 1: Dashboard, Page 2: Date/TZ/Wi-Fi, Page 3: Active Config Summary; auto-returns after 10s).
  - `BTN2` (Center) short-press: open Main Menu (`Mode Operasi`, `Atur Jeda`, `Atur Jadwal`, `Pompa Manual`, `Atur Waktu`, `Atur Wi-Fi`, `< Keluar`).
  - `BTN3` (Bottom) hold **2 seconds** *(only while pump is ON)*: **Emergency Stop** — immediately cuts pump OFF and switches mode to `Mati` (`OFF`).
- **Numeric Editors (`Atur Jeda` / `Atur Jadwal`):**
  - `BTN1` (Top) = `+` / `BTN3` (Bottom) = `-` (hold ≥0.5s repeats, hold ≥2s accelerates ×10 for fast `000..999` hours entry).
  - `BTN2` (Center) short-press = next field / Save (`TERSIMPAN!`).
  - `BTN2` (Center) hold **1 second** = Cancel without saving.

### Safety Interlocks
- **Dry-Run Protection (`AIR HABIS`):** When the float switch is `LOW` (250ms debounce), both automatic and manual spraying are blocked, any active spray stops immediately, `Jeda Waktu` skips and resets its countdown (so refilling never triggers a surprise spray), and `Jadwal Harian` skips that slot for the day.
- **Manual Spray Cap:** Menu-only manual spray auto-stops after 60 minutes.

---

## 5. Measured Resource Usage (PlatformIO `espressif32 @ 7.0.0`, `min_spiffs.csv`)

- **Flash (Program Storage):** `1,040,097 bytes` (`52.9%` of `1,966,080 bytes`)
- **Static RAM (Global Variables):** `55,932 bytes` (`17.1%` of `327,680 bytes`, leaving `271,748 bytes` free for heap and RTOS stacks)
- **RTOS Task Stacks:** `ControlTask` (Core 1, Prio 3) = `6144 B`; `NetworkTask` (Core 0, Prio 1) = `12288 B`
- **Watchdog:** Hardware Task Watchdog (`esp_task_wdt`, 8s timeout) enrolled on `ControlTask`

---

## 6. Quick Troubleshooting

| Symptom | Likely Cause & Fix |
|---|---|
| LCD lights up but shows blank screen or solid blocks | Turn the blue contrast potentiometer on the back of the I2C backpack. |
| Temperature reads `T:ERR` | Check `4.7kΩ` pull-up resistor between `GPIO 4` and `3V3`, and DS18B20 wiring. |
| Phone does not auto-open captive portal | Open a browser manually and go to `http://192.168.4.1/`. |
| `Jadwal Harian` shows `ATUR WAKTU / NTP` | Clock is not set yet (DS1307 uninitialized or missing and no Wi-Fi NTP). Set date/time offline via **Menu → `Atur Waktu`**, or connect Wi-Fi once for NTP auto-sync. |
| Saving `Atur Waktu` shows `JAM OK, RTC ERR` | Live ESP32 clock was updated, but DS1307 did not ACK on `GPIO 18` (`SDA`) / `GPIO 19` (`SCL`). Check `VIN` (5V), `GND`, `SDA`/`SCL` wiring, and that `R2`/`R3` mod did not lift a pad. |
| Pump refuses to start (`AIR HABIS!`) | Tank float switch on `GPIO 16` is reading `LOW`; refill tank or check float switch wiring. |
