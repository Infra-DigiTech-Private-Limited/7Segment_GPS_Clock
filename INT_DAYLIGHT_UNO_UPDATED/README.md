# INT_DAYLIGHT — International Clock with Daylight Saving (UNO + ESP8266)

**Infra DigiTech Pvt Ltd.** A multi-country wall clock. One controller drives a row of 7-segment boards, one per city. Each board shows its city's local time, and the controller changes the time automatically for **daylight saving (DST)**.

The correct time comes from the **internet (NTP)** through an ESP8266 Wi-Fi module, or from a **GPS module**. A **DS3231 RTC** keeps the time when both are unavailable, so the boards never go blank.

```
 ┌──────────┐ ┌──────────┐ ┌──────────┐ ┌──────────┐ ┌──────────┐ ┌──────────┐
 │  INDIA   │ │   EST    │ │   CST    │ │   MST    │ │   PST    │ │  TOKYO   │
 │  17:30   │ │  08:00   │ │  07:00   │ │  06:00   │ │  05:00   │ │  21:00   │
 └──────────┘ └──────────┘ └──────────┘ └──────────┘ └──────────┘ └──────────┘
   board 1      board 2      board 3      board 4      board 5      board 6
                   ↑ US boards move 1 hour forward/back on the DST dates
```

---

## Folder contents

```
INT_DAYLIGHT_UNO_UPDATED/
├── ESP_WIFI_CLOCK5/
│   └── ESP_WIFI_CLOCK5.ino                          ← ESP8266: Wi-Fi app + NTP/GPS time → UNO
├── international_clock_uno_7seg_start12/
│   └── international_clock_uno_7seg_start12.ino     ← ATmega328P / UNO: RTC + DST + board frames
├── circuit/
│   ├── INT_DAYLIGHT_Circuit_Diagram.pdf             ← circuit diagram (page 1) + system overview (page 2)
│   └── tools/gen_int_daylight.py                    ← draws the PDF
└── README.md
```

| Sketch | Runs on | Job |
|---|---|---|
| `ESP_WIFI_CLOCK5` | ESP8266 (NodeMCU / Wemos D1 mini) | Joins Wi-Fi, gets UTC from NTP (or a GPS on D5), sends `STIM,<epoch>` to the UNO every second. Hosts the Wi-Fi setup web app at `http://192.168.4.1`. |
| `international_clock_uno_7seg_start12` | ATmega328P / Arduino UNO (16 MHz) | Receives the time, keeps the DS3231 correct, calculates each city's local time with DST, and sends one frame per board over RS485. |

---

## System overview

```
   Internet (NTP)                 GPS module (optional)
   pool.ntp.org                   $GPRMC @ 9600
   time.google.com                     │
        │ Wi-Fi                        │ D5 (GPIO14)
        ▼                              ▼
 ┌─────────────────────────────────────────────┐
 │  ESP8266  — ESP_WIFI_CLOCK5                  │
 │  • Hotspot "INT_DAYLIGHT" @ 192.168.4.1      │
 │  • Wi-Fi setup app, NTP / GPS → UTC          │
 └──────────────────────┬──────────────────────┘
                        │ D1 (GPIO5)  "STIM,<utc epoch>\n"  every 1 s, 9600 baud
                        ▼
 ┌─────────────────────────────────────────────┐        ┌───────────┐
 │  ATmega328P / UNO — international_clock_... │◄──I²C──►│  DS3231   │
 │  • Corrects RTC (stores UTC)                 │        │  RTC      │
 │  • UTC + offset + DST → local time per board │        └───────────┘
 │  • 12/24 h switch on D5, GPS LED on D13      │
 └──────────────────────┬──────────────────────┘
                        │ D1 / TX   "<X0HHMMY"  per board, 9600 baud
                        ▼
                 RS485 driver (DI)
                        │  A/B bus
        ┌───────┬───────┼───────┬───────┬───────┐
        ▼       ▼       ▼       ▼       ▼       ▼
     board 1 board 2 board 3 board 4 board 5 board 6   (7-segment boards)
```

**Time priority**

1. **GPS with a valid fix** (status `A`) — on the ESP's D5, or directly on the UNO's D0.
2. **Internet (NTP)** — used when there is no GPS fix and the ESP is on Wi-Fi.
3. **DS3231 RTC** — keeps running when neither is available.
4. **Start-at-12 placeholder** — only with a new/empty RTC and no time source at all (see below).

All time is carried and stored as **UTC**. Only the UNO adds the time-zone offsets and DST.

---

## Wiring

**Circuit diagram:** [`circuit/INT_DAYLIGHT_Circuit_Diagram.pdf`](circuit/INT_DAYLIGHT_Circuit_Diagram.pdf) — page 1 is the full wiring (GPS, ESP8266, ATmega328P with crystal/reset, 12/24 h switch, GPS LED, DS3231, RS485 driver and the 6 boards), page 2 the system overview. To redraw it: `pip install cairosvg pypdf`, then `python3 circuit/tools/gen_int_daylight.py circuit`.

### ESP8266 (`ESP_WIFI_CLOCK5`)

| ESP8266 pin | GPIO | Connects to | Notes |
|---|---|---|---|
| **D1** | GPIO5 | UNO **D0 / RX** (chip pin 2) | `STIM,<epoch>` time line, 9600 baud (SoftwareSerial) |
| D2 | GPIO4 | (UNO TX — not used) | Reserved by SoftwareSerial |
| **D5** | GPIO14 | GPS **TX** (optional) | NMEA input, 3.3 V GPS module |
| D6 | GPIO12 | (GPS RX — not used) | Reserved by SoftwareSerial |
| 3V3 / GND | — | GPS VCC / GND | |
| **GND** | — | UNO **GND** | **Required** — common ground |
| USB | — | PC | Serial Monitor only (9600 baud) |

> The ESP's 3.3 V TX into the UNO's 5 V RX is normally read correctly. Never feed the UNO's 5 V TX back into the ESP.

### ATmega328P / UNO (`international_clock_uno_7seg_start12`)

| ATmega chip pin | Arduino pin | Connects to |
|---|---|---|
| 2 | D0 / RX | ESP8266 **D1** — **or** a GPS module TX (NMEA, 9600). Connect **only one**. |
| 3 | D1 / TX | RS485 driver **DI** → 7-segment boards |
| 11 | D5 | **Hour-mode switch**: to GND = 12-hour, open = 24-hour |
| 19 | D13 | GPS LED (330 Ω → LED → GND). Also the UNO's built-in "L" LED. |
| 27 | A4 / SDA | DS3231 SDA |
| 28 | A5 / SCL | DS3231 SCL |
| 9, 10 | XTAL | 16 MHz crystal + 2 × 22 pF to GND |
| 7, 20 | VCC, AVCC | +5 V (100 nF capacitor close to the chip) |
| 8, 22 | GND | GND (common with ESP and RS485) |
| 1 | RESET | 10 kΩ pull-up to VCC |

**RS485 driver:** DE/RE tied to +5 V (transmit only, `RS485_DE_PIN -1`). To control it from a pin, set `RS485_DE_PIN` to that pin number.

> ⚠️ **D0/D1 are shared** by the USB upload, the ESP link and the boards.
> - **Unplug the ESP wire from D0 while uploading.**
> - Keep `MONITOR_TEXT 0` whenever the boards are connected — any text printed goes to the boards too.

---

## Board frame protocol (UNO → 7-segment boards)

Each board gets one 8-character ASCII frame:

```
 <  X  0  H  H  M  M  Y
 │  │  │  └──┘  └──┘  └── 0 = before 12:00 (AM), 1 = from 12:00 (PM)
 │  │  │   │     └─────── minutes 00–59
 │  │  │   └───────────── hour: 00–23 (24 h) or 01–12 (12 h); tens digit 0 is sent as '?' (blank)
 │  │  └───────────────── fixed '0'
 │  └──────────────────── board number ('1'…'6')
 └─────────────────────── start character
```

| Example | Meaning |
|---|---|
| `<1017301` | Board 1 (India) 17:30, PM |
| `<10?5300` | Board 1 (India) 05:30, AM (blank tens digit) |
| `<2010001` | Board 2 (EST) 10:00 PM in 12-hour mode |

**Timing (matches the original 8051 master):**

| Item | Value | Setting |
|---|---|---|
| Baud | 9600, 8N1 | `BOARD_BAUD` |
| Gap between bytes | 8 ms | `BYTE_GAP_MS` |
| Gap between boards | 30 ms | `FRAME_GAP_MS` |
| Repeat | every second, and at once on each minute change | `SEND_EVERY_SECS` |
| Line ending | none | `SEND_CRLF false` |

While it waits between bytes, the UNO keeps reading the ESP/GPS input, so no time lines are lost.

A full round on the Serial Monitor looks like:

```
<1015381<2018081<3006080<4011080<5014081<6019081
```

---

## ESP → UNO time protocol

```
STIM,1791892800\n
```

- `<epoch>` = seconds since 1970-01-01 **UTC**. The UNO accepts values between 1 600 000 000 and 4 102 444 800.
- `STIM,` may have other text in front of it on the same line.
- Sent every **1 s**. If the ESP has had no good GPS/NTP time for **2 hours**, it **stops sending**, so the UNO trusts its own RTC instead of the ESP's drifting clock.
- The UNO writes the RTC only when it is invalid or off by **2 s or more**.

The UNO also accepts **`$GPRMC` / `$GNRMC`** sentences on D0 (valid checksum, status `A`), so a GPS can be wired straight to the UNO instead of the ESP.

---

## Daylight saving (DST)

DST is calculated on the UNO from the UTC time, so no internet DST service is needed.

| Rule | Starts | Ends | Used for |
|---|---|---|---|
| `DST_NONE` | — | — | India, Japan, UAE, Singapore, China … |
| `DST_US` | 2nd Sunday of March, 02:00 local | 1st Sunday of November, 02:00 local | USA, Canada |
| `DST_EU` | Last Sunday of March, 01:00 UTC | Last Sunday of October, 01:00 UTC | UK, EU |
| `DST_AU` | 1st Sunday of October, 02:00 local | 1st Sunday of April, 03:00 local | Sydney, Melbourne |
| `DST_NZ` | Last Sunday of September, 02:00 local | 1st Sunday of April, 03:00 local | New Zealand |

During DST the board's offset is the standard offset **+ 60 minutes**.

### Default board list

| Board no. | City / zone | Standard offset | DST rule | Summer offset |
|---|---|---|---|---|
| 1 | India (IST) | UTC +5:30 | none | — |
| 2 | EST | UTC −5:00 | US | UTC −4:00 (EDT) |
| 3 | CST | UTC −6:00 | US | UTC −5:00 (CDT) |
| 4 | MST | UTC −7:00 | US | UTC −6:00 (MDT) |
| 5 | PST | UTC −8:00 | US | UTC −7:00 (PDT) |
| 6 | Tokyo | UTC +9:00 | none | — |

### Changing the cities

Edit `boards[]` in the UNO sketch — one line per board:

```cpp
Board boards[] = {
  { '1',   330, DST_NONE, "India (IST)" },   // { board no., offset in MINUTES, rule, name }
  { '2',  -300, DST_US,   "EST"         },
  ...
};
```

- The first character **must** be the number the board's IC listens for. If a board shows another city's time, this number does not match.
- Quick reference offsets (minutes): UK `0 EU`, Germany/France `60 EU`, UAE `240`, Singapore/China `480`, Japan `540`, Sydney `600 AU`, New Zealand `720 NZ`. The full list is in the sketch.
- Up to 10 boards (`'0'`–`'9'`) can be added.

---

## 12 / 24-hour mode

| UNO D5 (chip pin 11) | Mode | Hour sent | Y flag |
|---|---|---|---|
| Open (internal pull-up) | **24-hour** | `00`–`23` | AM/PM |
| Connected to **GND** | **12-hour** | `01`–`12` (midnight/noon = 12) | AM/PM |

The pin is read every round, so it can be changed while the clock runs. With `MODE_PIN -1`, `HOUR_24` decides instead.

---

## Start at 12:00 (new / empty RTC)

With `START_AT_12 1`, if there is **no valid time at all** 5 s after power-up (new or flat RTC, no ESP, no GPS):

- **India starts at 12:00** and runs on (12:00, 12:01 …).
- Every other board shows its own local time **for that same moment**: EST 01:30, CST 00:30, MST 23:30, PST 22:30, Tokyo 15:30 (24-hour mode).
- As soon as the ESP or the GPS gives the real time, all boards jump to it and the RTC saves it.

The placeholder moment is `PLACEHOLDER_BASE_UTC = 1767249000` (2026-01-01 06:30 UTC = 12:00 IST). Add 3600 to move all boards forward one hour. With `START_AT_12 0`, nothing is sent until a real time is known.

---

## GPS LED (UNO D13)

| GPS input on UNO D0 | LED |
|---|---|
| `$..RMC` with status **A** (valid fix) arriving | **Blinks** 0.5 s on / 0.5 s off |
| Status **V** (no fix), or no GPS, or no status A for 3 s | **Off** |

`GPS_LED_ACTIVE_HIGH 0` inverts it for an LED wired to +5 V.

> The LED reacts only to GPS sentences received **on the UNO**. A GPS wired to the ESP is reported in the ESP's web app instead.

---

## Wi-Fi setup app (ESP8266)

The ESP always runs its own hotspot, so the app address never changes.

| Item | Value |
|---|---|
| Hotspot name | **`INT_DAYLIGHT`** |
| Hotspot password | **`12345678`** |
| App address | **`http://192.168.4.1`** (always) |
| mDNS name | `http://gpsclock.local` (on the joined network, where supported) |

### First-time setup

1. On a phone, join Wi-Fi **`INT_DAYLIGHT`**, password **`12345678`**.
2. Open **`http://192.168.4.1`**.
3. Tap **Scan networks**, tap your network, type its password, tap **Connect**.
4. The ESP saves the network in EEPROM and rejoins it on every boot. The hotspot stays on.

The status card shows the Wi-Fi state (green = connected) and the GPS state (fix / searching).

> The ESP8266 supports **2.4 GHz only**. A 5 GHz-only router will show "WIFI FAILED".

### Web API

| Method | Path | Purpose |
|---|---|---|
| GET | `/` | The setup app |
| GET | `/api/status` | JSON: `staOk`, `ssid`, `stored`, `ip`, `apIp`, `gpsSeen`, `gpsFix`, `rmc`, `ntpOk`, `timeSet` |
| GET | `/api/scan` | JSON list of nearby networks (`ssid`, `rssi`, `enc`), up to 25 |
| POST | `/api/wifi` | Form fields `ssid`, `pass` — save and join |
| GET | `/api/forget` | Erase the saved network |

### Serial Monitor commands (ESP, 9600 baud, line ending = Newline)

| Command | Action |
|---|---|
| `WIFI,MyNetwork,MyPassword` | Save and join a network |
| `STATUS` | Show saved SSID, connection, hotspot IP, GPS fix, sentence count |
| `FORGET` | Erase the saved network |
| `RESET` | Factory reset and reboot |

The ESP monitor also prints a status line every 2 s for the first 20 s, a `$GPRMC` sentence each second (real GPS lines, or one built from NTP time when no GPS is wired), and each `sent to Uno on D1: STIM,…` line.

---

## Settings

### UNO — `international_clock_uno_7seg_start12.ino`

| Setting | Default | Meaning |
|---|---|---|
| `LAPTOP_TEST` | `0` | `1` = readable test text on the Serial Monitor (boards **disconnected**). Set the same in the ESP sketch. |
| `BOARD_BAUD` | `9600` | Board **and** ESP baud (shared port). Must equal `CLK_BAUD` in the ESP sketch. |
| `MONITOR_TEXT` | `0` | Must be `0` with boards connected |
| `BYTE_GAP_MS` | `8` | Delay between bytes of a frame |
| `FRAME_GAP_MS` | `30` | Delay between boards |
| `BLANK_HOUR_ZERO` | `1` | Send hour tens `0` as `?` (blank) |
| `RS485_DE_PIN` | `-1` | DE/RE tied high; or a pin number |
| `SEND_CRLF` | `false` | Add CR+LF after each frame |
| `GPS_LED_PIN` | `13` | GPS LED pin; `-1` = none |
| `GPS_LED_ACTIVE_HIGH` | `1` | LED polarity |
| `MODE_PIN` | `5` | 12/24-hour switch pin; `-1` = use `HOUR_24` |
| `HOUR_24` | `1` | Fixed mode when `MODE_PIN -1` |
| `SEND_EVERY_SECS` | `1` | Repeat interval (use `10` for a quieter line) |
| `COLON_BLINK_BYTE` | `0` | `1` = 3rd character toggles `0`/`1` each second (experiment) |
| `ID_TEST_MODE` | `0` | `1` = send `0X:0X` to boards 0–9 to find each IC's number |
| `WAIT_FOR_INTERNET` | `1` | Wait up to 5 s after power-up for ESP/GPS time |
| `START_AT_12` | `1` | Placeholder clock when no time is known |
| `PLACEHOLDER_BASE_UTC` | `1767249000` | Placeholder start moment (India 12:00) |
| `ONLY_BOARD` | `-1` | `0`–`5` = send only that line of `boards[]` (test) |
| `RTC_CHIP` | `3231` | `3231` = DS3231, `1307` = DS1307 |

### ESP8266 — `ESP_WIFI_CLOCK5.ino`

| Setting | Default | Meaning |
|---|---|---|
| `AP_SSID` / `AP_PASS` | `INT_DAYLIGHT` / `12345678` | Hotspot name and password |
| `MDNS_NAME` | `gpsclock` | mDNS host name |
| `GPS_BAUD` | `9600` | GPS baud (try `4800` / `38400` if the monitor shows junk) |
| `CLK_BAUD` | `9600` | Link to the UNO — must equal `BOARD_BAUD` |
| `LAPTOP_TEST` | `0` | Must match the UNO sketch |
| `NTP_SERVER_1` / `_2` | `pool.ntp.org` / `time.google.com` | Internet time servers |
| `NTP_RESYNC_MS` | `3600000` | NTP re-check interval (1 h) |
| `ECHO_NMEA` | `1` | Print GPS sentences on the monitor |
| `ECHO_ONLY_RMC` | `0` | Print only `$..RMC` sentences |
| `PUSH_TIME` | `1` | Send `STIM,<epoch>` to the UNO |

---

## How the code works

### UNO

```
setup():  Serial 9600, D13 LED off, D5 pull-up, start DS3231
loop():
  readESP()              ← collect lines from D0: "STIM,<epoch>" or "$..RMC"
                           → applyEpoch(): RAM clock + correct RTC if off ≥ 2 s
  every 1 s → probe RTC at I²C 0x68 (gives up only after 3 failed probes)
  getUTC()               ← RTC time, or RAM clock if no RTC;
                           steadiness guard: a jump > 3 s must last 3 s to be accepted
  no time? → START_AT_12 placeholder (after 5 s)
  new second / minute → sendAllBoards(utc)
                           for each board: isDST() → local time → "<X0HHMMY"
                           bytes 8 ms apart, boards 30 ms apart
```

### ESP8266

```
setup():  load Wi-Fi from EEPROM, start hotspot 192.168.4.1 + join saved Wi-Fi,
          mDNS, web server
loop():
  gpsService()    ← parse NMEA on D5; valid RMC → setTime(UTC)
  ntpService()    ← when no GPS fix: NTP → setTime(UTC), hourly re-sync
  wifiService()   ← reconnect every 30 s if the network drops
  every 1 s → pushTime(): "STIM,<epoch>" on D1 (silent after 2 h without good time)
```

---

## Building and uploading

### UNO sketch

- **Board:** Arduino Uno (ATmega328P, 16 MHz)
- **Libraries:** **RTClib** (Adafruit) + Adafruit BusIO, **Time** (Michael Margolis / Paul Stoffregen). Wire is built in.
- Open `international_clock_uno_7seg_start12/international_clock_uno_7seg_start12.ino`.
- **Disconnect the ESP from D0**, upload, then reconnect.

### ESP sketch

- **Board package:** *esp8266 by ESP8266 Community* — board NodeMCU 1.0 / LOLIN (Wemos) D1 mini
- **Libraries:** **EspSoftwareSerial** (Dirk Kaar / Peter Lerup), **Time** (Michael Margolis / Paul Stoffregen)
- Open `ESP_WIFI_CLOCK5/ESP_WIFI_CLOCK5.ino` and upload. The USB port is used only for upload and the Serial Monitor, so nothing needs unplugging.

---

## Testing on a laptop (no boards)

1. Set `LAPTOP_TEST 1` in **both** sketches and upload.
2. Disconnect the boards from the UNO's TX.
3. Open the UNO Serial Monitor at **9600**, line ending **Newline**.
4. Type `STIM,1791892800` and press Enter. The UNO prints the received time, whether the RTC was updated, and one readable line per board, e.g.

   ```
   [ESP] time received, UTC 2026-10-13 12:00:00  -> RTC updated
   --- UTC 2026-10-13 12:00:00 : sending frames, 24-hour mode ---
   <1017301   = Board 1 India (IST)  17:30  Y=1 PM  (UTC+5:30)
   <20?8000   = Board 2 EST  08:00  Y=0 AM  (UTC-4:00 DST)
   ```

5. Set `LAPTOP_TEST 0` in both sketches before connecting the boards.

### Finding each board's number

Set `ID_TEST_MODE 1` and upload. Every board shows `0X:0X`, where `X` is the number its IC listens to. Put those numbers in `boards[]`, then set `ID_TEST_MODE 0`.

---

## Troubleshooting

| Symptom | Check |
|---|---|
| Boards blank | `MONITOR_TEXT 0`? Common GND? RS485 DE/RE high? Baud 9600 on both sketches? |
| A board shows another city's time | Its number in `boards[]` does not match the IC — use `ID_TEST_MODE 1` |
| Boards flicker / lose digits | Increase `BYTE_GAP_MS` or `FRAME_GAP_MS`; try `ONLY_BOARD` to test one board |
| Boards show 12:00 India (and matching times) | No time source yet: check ESP Wi-Fi in the app, ESP D1 → UNO D0, and common GND |
| Time correct but 1 h off on US boards | DST is automatic — check the board's rule (`DST_US`) and standard offset |
| Upload to UNO fails | Unplug the ESP wire from D0 during upload |
| App not reachable | Join hotspot `INT_DAYLIGHT`, then open `http://192.168.4.1` (not https) |
| "WIFI FAILED" on the ESP monitor | Wrong password, or the router is 5 GHz only |
| ESP monitor shows "GPS garbled" | Change `GPS_BAUD` to 4800 or 38400 |
| GPS LED never blinks | The LED follows GPS on the **UNO's** D0 only; needs status `A` (clear sky view) |
| Time drifts after a long Wi-Fi outage | Normal — after 2 h the ESP stops sending and the DS3231 keeps time |

---

## Notes on comments inside the sketches

Some comments in the code are left over from earlier versions. The code itself is correct; this README describes the actual behaviour:

- ESP sketch header says the hotspot is `ESP8266-Clock` — the actual name is **`INT_DAYLIGHT`** (`AP_SSID`).
- ESP sketch header says `ESP_WIFI_CLOCK.ino` — the file is **`ESP_WIFI_CLOCK5.ino`** in folder `ESP_WIFI_CLOCK5`.
- UNO sketch mentions **6944 baud** — the boards run at **9600** (`BOARD_BAUD`).
- UNO sketch example `Singapore 20:00 -> <2020001` — board 2 is now **EST**.

---

**Manufactured by:** Infra DigiTech Pvt Ltd — [infra-digitech.com](https://infra-digitech.com)
