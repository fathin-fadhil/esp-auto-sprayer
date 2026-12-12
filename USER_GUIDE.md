# ESP32 Auto-Sprayer — Operation & Navigation Guide

Complete operator manual for using, configuring, and navigating the ESP32 Automatic Pesticide Sprayer.

> **Language note:** All on-device LCD text and phone Setup Mode screens are in **Bahasa Indonesia** for field readability.

---

## 1. Physical Button Layout

The 3 push buttons are arranged vertically from top to bottom:

```text
  [ BTN1 ]  Top    (GPIO 32)  — UP / + / Previous Info Page
  [ BTN2 ]  Center (GPIO 33)  — OK / SELECT / Open Menu / Cancel Edit (hold 1s)
  [ BTN3 ]  Bottom (GPIO 25)  — DOWN / - / Next Info Page / Back (hold 1s) / Emergency Stop (hold 2s)
```

### Button Actions by Context

| Where You Are | `BTN1` (Top) | `BTN2` (Center) | `BTN3` (Bottom) |
|---|---|---|---|
| **Screen Asleep (Backlight OFF)** | Wakes backlight only | Wakes backlight only | Wakes backlight only |
| **Home Screen** | Previous info page (1 ↔ 3) | Open Main Menu | Next info page (1 ↔ 3)<br>**Hold 2s (while pump ON):** Emergency Stop |
| **Main Menu / Submenu** | Move cursor UP | Select item | Move cursor DOWN<br>**Hold 1s:** Back / Exit |
| **Numeric Editor** (`Atur Jeda` / `Atur Jadwal`) | Increment (`+1`)<br>Hold ≥0.5s: repeat<br>Hold ≥2s: fast `+10` | **Short press:** Next field / Save<br>**Hold 1s:** Cancel without saving | Decrement (`-1`)<br>Hold ≥0.5s: repeat<br>Hold ≥2s: fast `-10` |
| **Wi-Fi Setup Mode** | — | — | **Short press:** Exit / Skip Setup Mode |

### LCD Backlight Auto-Sleep
- After **60 seconds** of inactivity, the LCD backlight turns OFF automatically.
- The **first press** of any button while asleep only wakes the backlight — it will **not** open a menu, change a page, or trigger a pump action.
- The backlight also wakes automatically whenever the pump starts spraying or a low-water (`AIR HABIS`) alert triggers.

---

## 2. Reading the 16×2 LCD Home Screen

Short-press **`BTN1`** or **`BTN3`** on the Home screen to cycle through 3 info pages. Pages 2 and 3 automatically return to Page 1 after **10 seconds**.

### Page 1 — Live Dashboard (Default)
```text
Row 0:  28.5C [drop]OK [wifi]14:32
Row 1:  JEDA  012:34:56
```

**Row 0 elements:**
- **`28.5C`** — Water/tank temperature from DS18B20 (`--.-C` on boot, `T:ERR` if probe is disconnected).
- **`[drop]OK` / `[drop]!!`** — Water-level float switch (`OK` = sufficient water, `!!` = water low / `AIR HABIS`).
- **`[wifi]` / `[x]`** — Wi-Fi connected icon vs offline `x` icon.
- **`14:32` / `--:--`** — Current local 24-hour clock (seeded from the DS1307 RTC on boot, auto-synced via Wi-Fi NTP when online, or set offline via **Menu → `Atur Waktu`**).

**Row 1 live status:**

| LCD Display | Meaning |
|---|---|
| `MODE: MATI` | Automatic spraying is OFF (idle). |
| `JEDA  012:34:56` | **Interval Mode:** countdown remaining (`HHH:MM:SS`) until next spray. |
| `J1>07:00  05:00` | **Daily Schedule Mode:** next upcoming slot (`J1`–`J4`), start time (`HH:MM`), and its spray duration (`MM:SS`). |
| `ATUR WAKTU / NTP` | **Daily Schedule Mode** is selected, waiting for clock time (set via **Menu → `Atur Waktu`** or connect Wi-Fi for NTP). |
| `[spray]SEMPROT  04:23` | **Auto-spraying now:** remaining spray time (`MM:SS`). |
| `[spray]MANUAL   01:12` | **Manual spray active:** elapsed spray time (`MM:SS`, auto-stops at `60:00`). |
| `!  AIR HABIS  !` | **Low-water lockout:** alternates every 2 seconds with Row 1 status while tank is low. |

### Page 2 — Date, Timezone & Wi-Fi
```text
09/12/26 WIB+07
WiFi:NamaWiFi
```
- Shows current date (`DD/MM/YY`), active timezone label (`WIB+07`, `WITA+8`, `WIT+09`, or `UTC±XX`), and Wi-Fi status (`WiFi:<SSID>`, `WiFi:SAMBUNG...`, `WiFi:TERPUTUS`, or `WiFi:BELUM ATUR`).

### Page 3 — Active Mode Configuration Summary
- **In `Jeda Waktu` mode:** shows configured delay (`JEDA: 012:00:00`) and active time (`AKTIF: 05:00`).
- **In `Jadwal Harian` mode:** shows slot count (`JADWAL (2 SLOT)`) and scheduled times (`07:00  17:00`; automatically cycles pairs if 3–4 slots are active).
- **In `Mati` mode:** shows `MODE: MATI` / `OK=BUKA MENU`.

---

## 3. First-Time Wi-Fi & Timezone Setup (Setup Mode)

### Entering Setup Mode
1. **First boot (no Wi-Fi saved):** The ESP32 automatically enters Setup Mode on power-up.
   - Want to use **Interval Mode** completely offline? Press **`BTN3` (Bottom)** to skip Setup Mode. Your choice is saved so future reboots go straight to the Home screen.
2. **Anytime later:** Open Main Menu (`BTN2`) → scroll to **`Atur Wi-Fi`** → press `BTN2`.

While in Setup Mode, the pump is forced **OFF** and the LCD shows:
```text
AP: AutoSprayer
192.168.4.1 B3:X
```

### Configuring From Your Phone
1. On your phone, open Wi-Fi settings and connect to the open network **`AutoSprayer`** (no password).
2. A Bahasa Indonesia configuration webpage (**Pengaturan Wi-Fi AutoSprayer**) opens automatically.
   - If it does not pop up, open a browser and visit **`http://192.168.4.1/`**.
3. Tap your Wi-Fi network from the scanned list (or type the **Nama Wi-Fi (SSID)** manually; tap **`Scan Ulang Wi-Fi`** to refresh the list).
4. Enter **Kata Sandi Wi-Fi** (leave blank for open networks).
5. Choose **Zona Waktu**:
   - **`Otomatis (Default WIB UTC+7)`** *(recommended)* — auto-detects timezone over the internet and falls back to Indonesian WIB (`UTC+7`) if detection fails.
   - Or select a manual offset (`WIB UTC+7`, `WITA UTC+8`, `WIT UTC+9`, or `UTC-12` to `UTC+14`).
6. Tap **`Simpan & Hubungkan`**.
7. The ESP32 saves your settings, switches to normal Wi-Fi mode, and displays **`TERHUBUNG!`** (or **`GAGAL WI-FI!`** if credentials failed) on the LCD before returning to the Home screen.

> **Notes:**
> - Setup Mode exits automatically after **5 minutes** of inactivity.
> - If your Wi-Fi router goes offline later, the ESP32 does **not** interrupt spraying or re-enter Setup Mode — it quietly retries Wi-Fi every 30 seconds in the background.

---

## 4. Main Menu Navigation

Press **`BTN2` (Center)** on the Home screen to open the Main Menu.
- While inside any menu, new automatic sprays are paused so the pump does not start unexpectedly while your hands are on the box.
- Menus automatically exit back to Home after **60 seconds** of inactivity.

```text
Main Menu
├── Mode Operasi    -> Mati / Jeda Waktu / Jadwal Harian / < Kembali
├── Atur Jeda       -> Delay (JJJ:MM:DD) -> Active (MM:DD) -> TERSIMPAN!
├── Atur Jadwal     -> Slot Count (1-4) -> [Slot i Time (JJ:MM) -> Active (MM:DD)] -> TERSIMPAN!
├── Pompa Manual    -> Nyalakan Pompa? / Matikan Pompa? (Ya / Tidak)
├── Atur Waktu      -> Sinkron NTP / Atur Manual (HH/BB/TT -> JJ:MM) / < Kembali
├── Atur Wi-Fi      -> Enter Setup Mode (AP: AutoSprayer)
└── < Keluar        -> Return to Home
```

### 4.1 Switching Operating Mode (`Mode Operasi`)
1. Open Menu (`BTN2`) → select **`Mode Operasi`**.
2. Choose one mode with `BTN1`/`BTN3` and confirm with `BTN2`:
   - **`Mati`** (`OFF`) — No automatic spraying.
   - **`Jeda Waktu`** (`INTERVAL`) — Repeats: wait Delay → spray Active Duration → restart Delay. Works **100% offline** (no Wi-Fi/NTP needed).
   - **`Jadwal Harian`** (`SCHEDULE`) — Sprays at 1–4 fixed daily times. Uses the battery-backed DS1307 RTC offline (set via `Atur Waktu` or previously synced by Wi-Fi NTP).
3. LCD flashes **`TERSIMPAN!`**. Settings survive power loss.

### 4.2 Configuring Interval Mode (`Atur Jeda`)
1. Open Menu → **`Atur Jeda`** (`BTN2`).
2. **Step 1 — `Jeda: JJJ:MM:DD` (Delay between sprays):**
   - The active blinking field starts at Hours (`000`–`999`).
   - Use **`BTN1`** (`+`) and **`BTN3`** (`-`) to adjust. **Hold ≥2s** to jump by `±10` for fast hour entry.
   - Press **`BTN2`** to advance: `Hours (000–999)` → `Minutes (00–59)` → `Seconds (00–59)` → next step.
   - *(Entering `000:00:00` automatically clamps to minimum `000:00:01`.)*
3. **Step 2 — `Aktif: MM:DD` (Pump ON duration):**
   - Adjust `Minutes (00–60)` → `BTN2` → `Seconds (00–59)` → `BTN2` to **Save** (`TERSIMPAN!`).
   - *(Minimum active duration is `00:01`.)*
4. **Cancel anytime while editing:** Hold **`BTN2` (Center)** for **1 second** to return to the Main Menu without saving.

### 4.3 Configuring Daily Schedules (`Atur Jadwal`)
1. Open Menu → **`Atur Jadwal`** (`BTN2`).
2. **Step 1 — `Jml Jadwal (1-4)`:**
   - Choose how many daily spray times you want (`1` to `4`) with `BTN1`/`BTN3`, then press **`BTN2`**.
3. **Step 2 — For each slot (`1` .. `N`):**
   - **`Jadwal i: JJ:MM`** — Set start `Hour (00–23)` → `BTN2` → `Minute (00–59)` → `BTN2`.
   - **`Aktif i: MM:DD`** — Set that slot's own spray duration `Minutes (00–60)` → `BTN2` → `Seconds (00–59)` → `BTN2`.
4. After the last slot's seconds are confirmed, LCD shows **`TERSIMPAN!`** and saves all slots to NVS.
5. **Cancel anytime while editing:** Hold **`BTN2` (Center)** for **1 second**.

### 4.4 Manual Pump Control (`Pompa Manual`)
Manual spraying is intentionally menu-only so accidental bumps cannot spray pesticide.
1. Open Menu → **`Pompa Manual`** (`BTN2`).
2. LCD asks **`Nyalakan Pompa?`** (or **`Matikan Pompa?`** if already running), defaulting safely to **`Tidak`**.
3. Move cursor to **`Ya`** (`BTN1`/`BTN3`) and press **`BTN2`**.
4. Manual spray runs until you stop it (via `Pompa Manual`, Emergency Stop, `AIR HABIS`, or the built-in **60-minute safety cap**). When stopped, `Jeda Waktu` resets cleanly to its full delay.

### 4.5 Setting Date & Time (`Atur Waktu`)
On every boot, the ESP32 reads the saved clock from the DS1307 RTC immediately, then automatically syncs with NTP once Wi-Fi connects and re-syncs automatically every **24 hours** while Wi-Fi/internet is available. You can also trigger NTP sync or set the date/time manually anytime:
1. Open Menu (`BTN2`) → select **`Atur Waktu`**.
2. Choose an option:
   - **`Sinkron NTP`** — Requests an immediate NTP sync and updates the DS1307 (`NTP TERSINKRON!`). If Wi-Fi is not connected, displays **`WI-FI TERPUTUS!`** / **`SINKRON BATAL`** and returns to the menu immediately.
   - **`Atur Manual`** — Set date and time offline with buttons:
     - **Step 1 — `Tgl: HH/BB/TT`:** Adjust Day (`01`–`31`) → `BTN2` → Month (`01`–`12`, auto-clamps Day) → `BTN2` → Year (`24`–`37`, auto-clamps Feb 29) → `BTN2`.
     - **Step 2 — `Jam: JJ:MM`:** Adjust Hour (`00`–`23`) → `BTN2` → Minute (`00`–`59`) → `BTN2` to **Save** (`TERSIMPAN!`, seconds set to `00`; shows **`JAM OK, RTC ERR`** if DS1307 is unreachable).
     - Hold **`BTN2` (Center)** for **1 second** to cancel without changing the clock.
   - **`< Kembali`** — Return to the Main Menu.

---

## 5. Safety Features & Emergency Stop

- **Emergency Stop (Instant Shutoff):**
  - On the Home screen **while the pump is running** (auto or manual), **hold `BTN3` (Bottom) for 2 seconds**.
  - The pump cuts OFF immediately, operating mode switches to **`Mati` (`OFF`)** (saved to memory so short timers cannot restart during a leak or hose repair), and the LCD displays **`POMPA DIMATIKAN`** / **`MODE: MATI`**.
- **Dry-Run Protection (`AIR HABIS`):**
  - When the float switch reads low water (`LOW` for ≥250ms to ignore sloshing):
    - Active auto or manual sprays stop immediately (`AIR HABIS!` / `POMPA DIMATIKAN`).
    - Manual start attempts are blocked.
    - In **`Jeda Waktu`**, both a mid-spray abort and a countdown hitting `000:00:00` while empty **skip that spray and restart the full delay** — refilling the tank will never trigger a surprise spray.
    - In **`Jadwal Harian`**, that slot is skipped for the rest of the day.
- **Power-Loss Behavior:**
  - All schedules, mode, Wi-Fi, and timezone settings persist in NVS flash.
  - On reboot, the pump relay is held `OFF` at startup; `Jeda Waktu` begins a fresh full delay countdown rather than spraying immediately.
