# Digitech Countdown / Count Up Timer (6-digit 7-segment)

A countdown and count-up timer controlled from a phone over Wi-Fi. It shows
hours, minutes and seconds (`HH MM SS`) on a 6-digit 7-segment display. It has
three parts:

| Part | Chip | Firmware | Job |
|------|------|----------|-----|
| Web controller | ESP8266 | `Timer_ESP2/Timer_ESP2.ino` | Wi-Fi hotspot and phone control page; sends commands over UART |
| Main controller | Arduino UNO / ATmega328 | `Timer_UNO/Timer_UNO.ino` | Runs the timer, saves its state in the RTC, sends the time to the display every second |
| Display board | ATmega8 @ 8 MHz | `ATmega8_7Segment_Display_8MHz.c` / `_noDP_v2.hex` | Receives the time frame and multiplexes the 6 digits |

The timer runs on the UNO, so it keeps running if the phone disconnects. The
UNO saves the timer state to a DS3231 or DS1307 RTC module. After a power cut
the timer comes back, and the time the power was off is counted.

The end-user guide is
[`Countdown_CountUp_Timer_User_Manual.pdf`](Countdown_CountUp_Timer_User_Manual.pdf).

---

## Contents

1. [Folder layout](#1-folder-layout)
2. [System overview](#2-system-overview)
3. [Hardware and wiring](#3-hardware-and-wiring)
4. [ESP8266 web controller](#4-esp8266-web-controller-timer_esp2ino)
5. [UNO main controller](#5-uno-main-controller-timer_unoino)
6. [ATmega8 display firmware](#6-atmega8-display-firmware)
7. [Communication protocols](#7-communication-protocols)
8. [Power-cut memory (RTC)](#8-power-cut-memory-rtc)
9. [Building and flashing](#9-building-and-flashing)
10. [Operating the timer](#10-operating-the-timer)
11. [Configuration reference](#11-configuration-reference)
12. [Troubleshooting](#12-troubleshooting)

---

## 1. Folder layout

```
countdown_countup_timer_7segment/
├── README.md                                  ← this document
├── Countdown_CountUp_Timer_User_Manual.pdf    ← end-user manual (3 pages)
└── coundown_countup_timer_7segment/
    ├── Timer_ESP2/
    │   └── Timer_ESP2.ino                     ← ESP8266: Wi-Fi AP + web page
    ├── Timer_UNO/
    │   └── Timer_UNO.ino                      ← UNO: timer logic + RTC memory
    ├── ATmega8_7Segment_Display_8MHz.c          ← ATmega8 display source (C, avr-gcc)
    └── ATmega8_7Segment_Display_8MHz_noDP_v2.hex ← ATmega8 display, ready-to-flash image
```

> The inner folder name is spelled `coundown_…` in the source archive. It is
> kept that way so existing paths do not break.

---

## 2. System overview

```mermaid
flowchart LR
    P["📱 Phone browser<br/>http://192.168.4.1"] -- "Wi-Fi (AP DTTIMER04)<br/>HTTP GET" --> E["ESP8266<br/>Timer_ESP2"]
    E -- "UART 9600 8N1<br/>#C / #U / #G / #P / #R" --> U["Arduino UNO<br/>Timer_UNO"]
    U <-- "I²C" --> R["RTC module<br/>DS3231 + 24C32<br/>or DS1307"]
    U -- "UART 9600 8N1 (direct or RS-485)<br/>{1HHMMSS??} every second" --> D["ATmega8<br/>6-digit 7-segment display"]
```

Data flows one way: phone → ESP8266 → UNO → display.

- The ESP8266 does no timing. It turns button presses into one-line text
  commands.
- The UNO keeps the timer state. It counts whole seconds from `millis()`
  without drift, and sends one frame per display board every second. It also
  sends a frame straight away after any command, and every 500 ms while the
  display blinks.
- The display board has no notion of time. It shows the last valid frame it
  received.

---

## 3. Hardware and wiring

### Components

- ESP8266 module (NodeMCU, Wemos D1 mini, ESP-01 or similar)
- Arduino UNO, or a bare ATmega328 with a 16 MHz crystal
- RTC module:
  - **DS3231 (ZS-042 type)** with its on-board 24C32 EEPROM (default, `RTC_TYPE 1`)
  - **DS1307**, which stores the state in its battery-backed RAM (`RTC_TYPE 2`)
- CR2032 coin cell in the RTC module. Without it, the timer forgets its state
  when the power goes off.
- 6-digit 7-segment display board with an ATmega8 running at 8 MHz on its
  internal RC oscillator. The board has an RS-485 transceiver.
- Optional test LED with a ~330 Ω resistor on UNO pin A1
- 5 V power supply. Use a 3.3 V regulator for the ESP8266 if your module has
  none.

### Wiring

| From | To | Notes |
|------|----|-------|
| ESP8266 **TX0 / GPIO1** | UNO **D0 / RX** (chip pin 2) | One-way link. The UNO's TX goes to the display, not back to the ESP. |
| UNO **D1 / TX** (chip pin 3) | Display board **RX (PD0)** | Connect directly, or through an RS-485 driver for long cable runs |
| UNO **A4 / SDA** (pin 27) | RTC **SDA** | |
| UNO **A5 / SCL** (pin 28) | RTC **SCL** | |
| UNO **5V / GND** | RTC **VCC / GND** | |
| UNO **A1** (pin 24) | Test LED → 330 Ω → GND | Optional |
| **GND** | ESP8266, RTC, UNO and every display board | **A common ground is required** |

> ⚠️ The UNO's **D0/RX** is shared with its USB programming port. **Disconnect
> the ESP8266 TX wire before uploading to the UNO.**
>
> ⚠️ The ESP8266's **TX0** is also its USB programming port. While you upload to
> the ESP, the UNO receives some of that traffic. The UNO ignores any line that
> does not start with `#`, so this is harmless. You can still disconnect the
> wire to be safe.

### Display board pin map (ATmega8)

| Function | Pins |
|----------|------|
| Segments a, b, c, d, e, f | PB0, PB1, PB2, PB3, PB4, PB5 |
| Segment g | PC4 |
| Decimal point (dp) | PD3 |
| Digits 1–4 | PC0, PC1, PC2, PC3 |
| Digit 5 | PD5 |
| Digit 6 | PC5 |
| UART RX | PD0 (9600 8N1) |
| RS-485 DE / RE | PD2, PD4 (held LOW = receive) |

Digit lines and segment lines are both **active HIGH**.

---

## 4. ESP8266 web controller (`Timer_ESP2.ino`)

### Wi-Fi

| Setting | Value |
|---------|-------|
| Mode | Access point only (`WIFI_AP`); no internet needed |
| SSID | `DTTIMER04` |
| Password | `IDPL@101$` |
| IP / gateway | `192.168.4.1` / `255.255.255.0` |

You can change the SSID and password at the top of the sketch (`AP_SSID`,
`AP_PASSWORD`). If you change them, also update the footer text in `PAGE_HTML`
and the user manual.

### Web page

The page at `/` is a single page. It never reloads, and the buttons call the
HTTP endpoints with `fetch()`.

- **COUNTDOWN / COUNT UP** tabs. The countdown tab is blue and the count-up tab
  is purple.
- **HRS / MIN / SEC** boxes. Values are limited to 99 / 59 / 59 and padded to
  two digits.
- **SET COUNTDOWN** or **SET COUNT UP TARGET**, depending on the tab
- **START**, **PAUSE**, **RESET**
- A status line that shows the reply to the last button press. Errors are in
  red.

When the page loads, the server adds the last values that were set, which tab
was used last and the last status message (`var S={…}`). This means that a
phone that reconnects sees the current setup. These values are held in ESP RAM
only and reset when the ESP restarts. The UNO keeps the timer itself.

### HTTP API

All endpoints use `GET` and return `text/plain`. A reply that starts with `!` is
an error.

| Endpoint | Parameters | UART command sent | Reply |
|----------|-----------|-------------------|-------|
| `/` | — | — | Control page (HTML) |
| `/cd` | `h` (0–99), `m` (0–59), `s` (0–59) | `#C,HHMMSS` | `Countdown set HH:MM:SS - press START`, or `!Countdown must be more than 00:00:00` |
| `/up` | `h`, `m`, `s` (all 0 = no target) | `#U,HHMMSS` | `Count up to HH:MM:SS - press START` or `Count up, no target - press START` |
| `/start` | — | `#G` | `Started` |
| `/pause` | — | `#P` | `Paused` |
| `/reset` | — | `#R` | `Reset to the set value` |
| anything else | — | — | `302` redirect to `/` |

Values that are too large are capped (for example, `m=75` becomes 59). Values
that are not numbers count as 0.

Example from a laptop joined to `DTTIMER04`:

```bash
curl "http://192.168.4.1/cd?h=0&m=10&s=0"   # set a 10-minute countdown
curl  http://192.168.4.1/start
```

### UART notes

- Uses **hardware UART0 only** (TX0 = GPIO1) at 9600 baud. The sketch writes
  no debug output to `Serial`, because any output would reach the UNO as data.
- Every command is sent as `"\n" + command + "\r\n"`. The newline in front
  clears any half-received line on the UNO.

---

## 5. UNO main controller (`Timer_UNO.ino`)

### State

| Variable | Meaning |
|----------|---------|
| `countUp` | `false` = countdown, `true` = count up |
| `running` | Timer is counting |
| `setValue` | Value restored by RESET (countdown: the set time; count up: 0) |
| `value` | Value shown now, in seconds (0–359 999) |
| `target` | Count-up stop value (`MAX_VALUE` = 99:59:59 when there is no target) |
| `reached` | Time is up. The display blinks. |

### Command handling

| Command | Effect |
|---------|--------|
| `#C,HHMMSS` | Countdown mode. `setValue = value = HHMMSS`. Stops the timer and clears `reached`. |
| `#U,HHMMSS` | Count-up mode. `target = HHMMSS` (`000000` → 99:59:59), `value = 0`. Stops the timer. |
| `#G` | START. Only takes effect if there is time left (countdown `value > 0`, count up `value < target`). |
| `#P` | PAUSE |
| `#R` | RESET: stop, clear `reached`, `value = setValue` |

Invalid lines are ignored. These include minutes or seconds above 59, digits
that are not numbers, a missing `#`, and lines longer than 23 characters.

### Timing and end of time

- `loop()` adds 1000 ms to `tickMs` for each whole second. Late loops do not add
  up to drift.
- A countdown stops at `00:00:00`. A count up stops at its target.
- When the time is up, `reached` is set and the display **blinks** the final
  value (`TARGET_BLINK 1`, `BLINK_MS 500`). During the "off" half of each
  blink, the UNO sends `?` for all six digits, which shows them blank.

### Test LED (A1)

| Pattern | Meaning |
|---------|---------|
| Short flicker | Bytes are arriving on RX from the ESP |
| 1.5 s solid | Command accepted |
| 3 quick flashes at power-up | RTC **not found**. The timer works, but it forgets on power-off. |

### More than one display board

Add the board IDs to `BOARD_IDS`, for example `{ '1', '2', '3' }`. Every board
gets the same time, one frame after another with a 10 ms gap. Each display's
firmware must be built with the matching `DISPLAY_ADDR`.

---

## 6. ATmega8 display firmware

- **`ATmega8_7Segment_Display_8MHz.c`**: C source, rebuilt from the original hex.
  Its header comment describes the behaviour.
- **`ATmega8_7Segment_Display_8MHz_noDP_v2.hex`**: image ready to flash. The
  "noDP" build has the decimal points switched off.

Behaviour, as set in the source:

- 1 ms Timer2 compare interrupt (CTC, /64, OCR2 = 124). Each interrupt
  multiplexes one digit, so the full display refreshes about every 6 ms. A
  40 µs blanking gap before each digit prevents ghosting.
- Receives with UART RX polling, at 9600 8N1.
- Shows the first 6 payload characters. `0`–`9` show as digits, `?` shows as
  blank and `-` shows as a dash.
- `DP_MASK 0x00` turns the decimal points off. Set it to `0x0A` to light the
  points after digits 2 and 4 (`HH.MM.SS`).
- If no valid frame arrives for `TIMEOUT_MS` (**60 s** in this source), the
  display shows `------`. It also shows `------` at power-up until the first
  frame arrives. Note that the header comment still says 10 s, which was the
  older value.
- Fuses for the 8 MHz internal RC oscillator: **lfuse `0xE4`, hfuse `0xD9`**.

---

## 7. Communication protocols

### ESP8266 → UNO (commands)

ASCII, 9600 8N1, one command per line ending in `\n` (a `\r` is ignored).

```
#C,001000     countdown 00:10:00
#U,000200     count up to 00:02:00
#U,000000     count up with no target (stops at 99:59:59)
#G            start / continue
#P            pause
#R            reset
```

### UNO → display (time frame)

11 bytes, ASCII, 9600 8N1:

```
{  X  H H  M M  S S  ?  ?  }
│  │  └───── time ───┘  │  └ end
│  └ board ID ('1')     └ 2 unused characters (blank)
└ start
```

Example: board 1 showing 00:09:45 → `{1000945??}`. During the "off" half of a
blink the UNO sends `{1????????}`.

The display rejects a frame if the ID does not match, the end byte is not `}`,
or any payload character is not `0`–`9` or `?`.

---

## 8. Power-cut memory (RTC)

The UNO saves a 19-byte `Saved` record with a magic byte `0xA7` and a checksum.
It saves on every **SET, START, PAUSE, RESET** and when the timer **finishes**.
It never saves once per second, so the EEPROM does not wear out.

| Field | Content |
|-------|---------|
| `flags` | bit0 count up, bit1 running, bit2 reached |
| `setValue`, `target`, `value` | Timer values in seconds |
| `rtcAt` | RTC time at the moment of saving (seconds since 2000-01-01) |

Where the record is stored:

- `RTC_TYPE 1` (DS3231): 24C32 EEPROM at I²C address **0x57**, address 0. Some
  modules use **0x50**. Change `EEPROM_ADDR` if the timer does not remember.
- `RTC_TYPE 2` (DS1307): the chip's own RAM from register 0x08. The sketch also
  clears the DS1307's clock-halt bit on start-up.

What happens at power-up:

| State saved | Result |
|-------------|--------|
| Nothing valid saved | Shows `00:00:00` |
| Stopped or paused | Shows the same value and mode, waiting for START |
| Running | The power-off time is measured as `now − rtcAt`. The timer moves ahead by that much and keeps running. |
| Running, and time ran out while off | Comes back blinking (countdown `00:00:00`, count up at its target) |
| RTC time unreadable | Comes back paused at the saved value |

The RTC does not need to be set to the correct date or time. The UNO only uses
it to measure how long the power was off.

---

## 9. Building and flashing

### ESP8266 (`Timer_ESP2.ino`)

1. In the Arduino IDE, install the **ESP8266 boards** package
   (`http://arduino.esp8266.com/stable/package_esp8266com_index.json`).
2. Select your board, for example *NodeMCU 1.0* or *Generic ESP8266 Module*.
3. Open `Timer_ESP2/Timer_ESP2.ino` and upload it. It uses only the core
   libraries `ESP8266WiFi` and `ESP8266WebServer`.

### Arduino UNO (`Timer_UNO.ino`)

1. **Disconnect the ESP8266 TX wire from D0.**
2. Board: *Arduino Uno*. The sketch needs only the core `Wire` library.
3. Check `RTC_TYPE` and `EEPROM_ADDR` for your RTC module, then upload.
4. Reconnect the ESP TX wire.

### ATmega8 display

Flash the prebuilt hex and set the fuses with an ISP programmer (USBasp shown):

```bash
avrdude -c usbasp -p m8 -U lfuse:w:0xE4:m -U hfuse:w:0xD9:m
avrdude -c usbasp -p m8 -U flash:w:ATmega8_7Segment_Display_8MHz_noDP_v2.hex:i
```

Or build from source after editing `DISPLAY_ADDR`, `DP_MASK` or `TIMEOUT_MS`:

```bash
avr-gcc -mmcu=atmega8 -Os -DF_CPU=8000000UL -o display.elf ATmega8_7Segment_Display_8MHz.c
avr-objcopy -O ihex -R .eeprom display.elf display.hex
avrdude -c usbasp -p m8 -U flash:w:display.hex:i
```

---

## 10. Operating the timer

The [user manual](Countdown_CountUp_Timer_User_Manual.pdf) has the full steps.
In short:

1. Power on. The display shows `00 00 00` on the first start, and the last timer
   after that.
2. Join Wi-Fi **DTTIMER04** with password **IDPL@101$**. Stay connected even if
   the phone says "No internet".
3. Open **192.168.4.1**.
4. **Countdown:** choose COUNTDOWN, enter the time, then press **SET COUNTDOWN**
   and **START**. At `00 00 00` the display blinks.
5. **Count up:** choose COUNT UP, enter the target (or leave `00:00:00` for no
   target), then press **SET COUNT UP TARGET** and **START**. At the target the
   display blinks the target.
6. **PAUSE** holds the time and **START** continues. **RESET** stops the
   blinking and returns to the set value (countdown) or `00 00 00` (count up).

Worked example:

| Action | Display |
|--------|---------|
| Set COUNTDOWN 00:10:00 | `00 10 00` (waits) |
| START, after 3 s | `00 09 57` |
| PAUSE | `00 09 57` (held) |
| Countdown ends | `00 00 00` blinking |
| RESET | `00 10 00` |
| Set COUNT UP TARGET 00:02:00 | `00 00 00` (waits) |
| START, at target | `00 02 00` blinking |
| RESET | `00 00 00` |

---

## 11. Configuration reference

### `Timer_ESP2.ino`

| Constant | Default | Purpose |
|----------|---------|---------|
| `AP_SSID` | `DTTIMER04` | Wi-Fi network name |
| `AP_PASSWORD` | `IDPL@101$` | Wi-Fi password (at least 8 characters) |
| `LINK_BAUD` | `9600` | UART speed to the UNO |
| `cdH/cdM/cdS` | `0/10/0` | Countdown value the page shows first |
| `upH/upM/upS` | `0/2/0` | Count-up target the page shows first |

### `Timer_UNO.ino`

| Constant | Default | Purpose |
|----------|---------|---------|
| `BAUD` | `9600` | Speed of both UART links |
| `BOARD_IDS` | `{ '1' }` | Display board IDs that receive the time |
| `BYTE_GAP_MS` / `FRAME_GAP_MS` | `1` / `10` | Gap between bytes and between boards |
| `BLANK_CHAR` | `'?'` | Character that the display shows blank |
| `CMD_LED_PIN` | `A1` | Test LED pin (`-1` = none) |
| `MAX_VALUE` | `359999` | 99:59:59 in seconds |
| `TARGET_BLINK` / `BLINK_MS` | `1` / `500` | Blink when time is up / blink speed |
| `RTC_TYPE` | `1` | 1 = DS3231 + 24C32, 2 = DS1307 |
| `RTC_ADDR` / `EEPROM_ADDR` | `0x68` / `0x57` | I²C addresses |

### `ATmega8_7Segment_Display_8MHz.c`

| Constant | Default | Purpose |
|----------|---------|---------|
| `BAUD` | `9600` | UART speed |
| `DISPLAY_ADDR` | `'1'` | Board ID this display accepts |
| `TIMEOUT_MS` | `60000` | Show `------` after this long without data |
| `DP_MASK` | `0x00` | Decimal points (bit n = after digit n+1; `0x0A` = HH.MM.SS) |

---

## 12. Troubleshooting

| Symptom | Likely cause / fix |
|---------|--------------------|
| Display shows `------` | No valid frame from the UNO. Check the UNO TX → display RX wire, the common GND, matching baud rates and that `DISPLAY_ADDR` matches `BOARD_IDS`. |
| Phone can't open 192.168.4.1 | Make sure the phone is on **DTTIMER04**. Turn off mobile data and type the address in full. |
| Page shows "No connection to the timer" | The phone has left the timer's Wi-Fi. Join again. |
| Buttons reply but the display doesn't change | Check the ESP TX0 → UNO RX wire and the common GND. Watch the test LED: it should flicker when you press a button. |
| UNO won't take an upload | Disconnect the ESP TX wire from D0 during the upload. |
| 3 LED flashes at power-up; timer forgets after a power cut | RTC not found. Check SDA/SCL and power, and that `RTC_TYPE` is right. |
| RTC found but the timer still forgets | Fit or replace the coin cell. On DS3231 boards, try `EEPROM_ADDR 0x50`. |
| "Countdown must be more than 00:00:00" | A countdown of zero is refused. Enter a time. |
| START does nothing | The countdown is already at 0, or the count up is at its target. Press RESET or SET first. |
| Digits flicker or ghost | Check the display power supply. The 40 µs blanking in the ISR can be raised slightly. |

---

*Infra DigiTech Private Limited · [infra-digitech.com](https://infra-digitech.com)*
