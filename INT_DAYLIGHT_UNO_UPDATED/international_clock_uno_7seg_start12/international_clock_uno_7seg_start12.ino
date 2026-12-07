// =====================================================================
// INTERNATIONAL CLOCK  (ESP time -> RTC -> 7-segment boards)
//
// START AT 12:00 (INDIA): with a new/empty RTC and no GPS or ESP time yet, India starts from
// 12:00 and runs on. Every other board shows its own local time for that same moment
// (e.g. EST 01:30, CST 00:30, MST 23:30, PST 22:30, Tokyo 15:30 in 24-hour mode).
// As soon as the GPS (status A) or the ESP gives the correct time, all boards show the
// real time and the RTC saves it (START_AT_12 setting).
//
// HOUR MODE SWITCH:
//   ATmega328 chip pin 11 (= Uno pin 5) connected to GROUND  ->  12-hour mode (AM/PM)
//   ATmega328 chip pin 11 not connected (otherwise)           ->  24-hour mode
//
//   Internet (NTP)  ->  ESP8266 (WiFi app)
//        |  sends  STIM,<utc epoch>   every 1 s    (9600 baud)
//        v
//   ATmega328 / Arduino UNO  -> corrects the DS3231 RTC (stores UTC)
//        |  reads the RTC, works out each country's local time
//        |  (daylight saving is calculated here)
//        v  sends one frame per board:   <X0HHMMY
//   RS485 / communication IC  ->  7-segment boards
//
// FRAME FORMAT (all ASCII)
//   '<' start | X board no. | '0' fixed | HH hour 00-23 (24-hour) | MM minute
//   Y = 0 when the time is before 12:00, 1 from 12:00 onward
//   Sent at every minute change and repeated every SEND_EVERY_SECS seconds.
//   Country codes (X0): India 10, EST 20, CST 30, MST 40, PST 50, Tokyo 60
//   Hour tens digit 0 is sent as '?' (blank), as the original master does:
//   Example: India 17:30  ->  <1017301     India 05:30 -> <10?5300
//            Singapore 20:00 -> <2020001
//   (If your ICs are numbered 00, 10, 20, 30 instead, change the first
//    character of each line in boards[] to '0', '1', '2', '3', '4', '5'.)
//
// ---------------------------------------------------------------------
// PINS  (ATmega328 chip pin number  ->  Arduino name)
//   chip pin 2  = D0 (RX)  <- ESP8266 D1 (GPIO5), the "STIM" line,
//                             OR a GPS module TX (NMEA $GPRMC, 9600 baud).
//                             Connect only ONE of them to this pin.
//   chip pin 3  = D1 (TX)  -> communication IC (RS485 DI)
//   chip pin 11 = D5       -> HOUR MODE: pin 11 connected to GROUND = 12-hour mode (AM/PM),
//                             otherwise (not connected) = 24-hour mode
//   chip pin 19 = D13      -> GPS LED (blinks while a GPS is connected)
//   chip pin 27 = A4 (SDA) -> DS3231 SDA
//   chip pin 28 = A5 (SCL) -> DS3231 SCL
//   chip pin 9, 10         -> 16 MHz crystal (+ two 22 pF caps to GND)
//   chip pin 7  = VCC,  chip pin 8 = GND
//   chip pin 1  = RESET (10k pull-up to VCC)
//   Also needed on a bare chip: pin 20 (AVCC) to VCC and pin 22 (GND) to GND,
//   and a 100 nF capacitor across VCC/GND close to the chip.
//   ESP GND must be joined to this board's GND.
//
// SERIAL MONITOR (testing on an UNO)
//   Set the monitor to 9600 baud, line ending = Newline.
//   With MONITOR_TEXT 0 it shows only the frames, one after another:
//       <1015381<2018081<3006080<4011080<5014081<6019081
//   The Uno's TX pin feeds BOTH the USB monitor AND the boards, so any readable
//   text (MONITOR_TEXT 1) is also sent to the boards and can disturb them.
//   You can type  STIM,1791892800  in the monitor to test without the ESP.
//   Unplug the ESP wire from D0 while uploading the sketch.
//   Keep MONITOR_TEXT at 0 whenever the boards are connected.
//   ESP link and boards share this one serial port, so BOTH must use BOARD_BAUD.
//   NOTE: the Arduino Serial Monitor has no 6944 baud entry. For a monitor-only test
//   on a bare Uno set BOARD_BAUD 9600 (and the same in the ESP file), then set it back.
//
// LIBRARIES: RTClib (Adafruit), Time (Michael Margolis)
// =====================================================================

#include <Wire.h>
#include <RTClib.h>
#include <TimeLib.h>

// ---------------------------------------------------------------------
// USER SETTINGS
// ---------------------------------------------------------------------
// ONE SWITCH for the two ways of using this sketch:
//   LAPTOP_TEST 1 : test with the Arduino IDE Serial Monitor (9600 baud, readable text).
//                   Boards must NOT be connected. Set the monitor to 9600 + Newline.
//                   The ESP file needs LAPTOP_TEST 1 too.
//   LAPTOP_TEST 0 : real use, directly on the boards (BOARD_BAUD below, frames only).
#define LAPTOP_TEST     0

#if LAPTOP_TEST
  #define BOARD_BAUD    9600
  #define MONITOR_TEXT  1
#else
  #define BOARD_BAUD    9600   // The boards reacted at 9600 but showed 1234 only at 6944, so they run 9600
                               // (the "8 MHz -> 6944" note in the master source was wrong for these boards).
                               // The ESP file (CLK_BAUD) MUST use the same number.
  #define MONITOR_TEXT  0      // MUST be 0 when the boards are connected!
#endif
#define SERIAL_BAUD     BOARD_BAUD   // ESP side and board side share this one serial port
#define BYTE_GAP_MS     8      // The original master starts a new byte about every 8.5 ms
                               // (11.0592 MHz crystal, 9600 baud). 8051 boards may lose bytes
                               // if they come back to back.
#define BLANK_HOUR_ZERO 1      // 1 = hour tens digit 0 is sent as '?' (blank), like the master
#define RS485_DE_PIN    -1     // -1 = DE/RE tied to 5V (send only). Or a pin no.
#define SEND_CRLF       false  // true if the boards expect CR+LF after a frame
#define GPS_LED_PIN     13     // GPS LED on this Uno pin (chip pin 19). -1 = not used.
                               //   GPS sends status A (valid data)  -> LED BLINKS
                               //   GPS sends status V (no fix), or no GPS connected -> LED stays OFF
                               // The pin starts LOW (LED off). While status A keeps arriving it goes
                               // HIGH for 0.5 s (LED on) and LOW for 0.5 s (LED off), again and again.
                               // Pin 13 is also the Uno's own built-in "L" LED. External LED:
                               // pin 13 -> 330 ohm resistor -> LED -> GND.
#define GPS_LED_ACTIVE_HIGH 1  // 1 = pin HIGH lights the LED (LED to GND). 0 = pin LOW lights it
                               //     (LED wired to +5 V); the pin then starts HIGH = off.

#define MODE_PIN        5      // Uno pin 5 = ATmega328 chip pin 11 (INPUT_PULLUP).
                               //   328 pin 11 connected to GROUND -> 12-hour mode: HH 01-12 + AM/PM flag
                               //   otherwise (not connected)      -> 24-hour mode: HH 00-23
                               //   Read again at every round, so you can change it any time.
                               //   -1 = no mode pin: HOUR_24 below decides.
#define HOUR_24         1      // Used only when MODE_PIN is -1: 1 = 24-hour, 0 = 12-hour
#define SEND_EVERY_SECS 1      // 1 = one frame per board every second (colon blinks on boards that
                               //     toggle it per frame). Use 10 for a calmer line: frames go out
                               //     at every minute change and then every 10 s.
#define COLON_BLINK_BYTE 0     // 0 = third character is always '0' (your format)
                               // 1 = EXPERIMENT: third character alternates '0' / '1' every second,
                               //     for boards that use it as a colon on/off flag
#define ID_TEST_MODE     0     // 1 = send every second a test frame to board numbers 0-9; a board
                               //     shows 0X:0X where X is the number it answers to. Use this to
                               //     find out which number each IC listens to. Set back to 0 after.
#define WAIT_FOR_INTERNET 1    // 1 = after power-up wait up to 5 s for the first time from the
                               //     ESP or the GPS. If none arrives, the RTC time is used (the
                               //     RTC keeps the last good time, so the boards are never blank).
#define START_AT_12      1     // 1 = if there is NO valid time at power-up (new/empty RTC and no GPS or
                               //     ESP time yet), INDIA starts from 12:00 and runs on from there
                               //     (12:00, 12:01 ...). Every other board shows its own local time
                               //     for that moment (EST 01:30, CST 00:30 ...). When the GPS
                               //     (status A) or the ESP gives the correct time, the boards switch
                               //     to it and the RTC saves it.
                               //     0 = send nothing until a time is known.
#define PLACEHOLDER_BASE_UTC 1767249000UL  // 2026-01-01 06:30:00 UTC = 12:00 in India (IST, UTC+5:30)
                               // Before real time arrives, India starts at 12:00 and the other boards
                               // show their own local time for that moment. Add 3600 to move every
                               // board forward by one hour.
#define ONLY_BOARD       -1    // -1 = all boards. 0 to 5 = send ONLY that line of boards[]
                               //     (test: does one IC stay steady when it gets only its own frame?)
const unsigned long WAIT_INTERNET_MS = 5000UL;
const unsigned long FRAME_GAP_MS = 30UL;     // gap between boards (frames go out every second)

// ---------------------------------------------------------------------
// DAYLIGHT-SAVING RULES
// ---------------------------------------------------------------------
enum DstRule : uint8_t {
  DST_NONE = 0,  // no daylight saving (India, Japan, UAE, Singapore ...)
  DST_US,        // 2nd Sun Mar 02:00 -> 1st Sun Nov 02:00 (USA, Canada)
  DST_EU,        // last Sun Mar 01:00 UTC -> last Sun Oct 01:00 UTC (UK, EU)
  DST_AU,        // 1st Sun Oct 02:00 -> 1st Sun Apr 03:00 (Sydney, Melbourne)
  DST_NZ         // last Sun Sep 02:00 -> 1st Sun Apr 03:00 (New Zealand)
};

struct Board {
  char        id;         // ASCII board number sent as X
  int16_t     stdOffset;  // standard-time offset from UTC in MINUTES
  uint8_t     rule;       // DstRule
  const char *name;       // shown in the Serial Monitor only
};

// ---------------------------------------------------------------------
// BOARD LIST - edit this: one line per 7-segment board
//   { 'board number', offset from UTC in minutes, DST rule, "name" }
//   The first character MUST be the board number that IC is set to listen for.
//   If an IC shows another country's time, its number here does not match.
// ---------------------------------------------------------------------
Board boards[] = {
  { '1',   330, DST_NONE, "India (IST)" },   // UTC+5:30                      code 10  ->  <10hhmmY
  { '2',  -300, DST_US,   "EST"         },   // UTC-5   (EDT UTC-4 in summer) code 20  ->  <20hhmmY
  { '3',  -360, DST_US,   "CST"         },   // UTC-6   (CDT UTC-5 in summer) code 30  ->  <30hhmmY
  { '4',  -420, DST_US,   "MST"         },   // UTC-7   (MDT UTC-6 in summer) code 40  ->  <40hhmmY
  { '5',  -480, DST_US,   "PST"         },   // UTC-8   (PDT UTC-7 in summer) code 50  ->  <50hhmmY
  { '6',   540, DST_NONE, "Tokyo"       },   // UTC+9                         code 60  ->  <60hhmmY
};
const uint8_t BOARD_COUNT = sizeof(boards) / sizeof(boards[0]);

/* QUICK REFERENCE (standard offset in minutes, rule)
   USA Pacific -480 US | Mountain -420 US | Central -360 US | Eastern -300 US
   Canada Toronto -300 US | Mexico City -360 NONE | Brazil -180 NONE
   UK 0 EU | Germany/France/Italy/Spain 60 EU | Greece/Finland 120 EU
   South Africa 120 NONE | Saudi/Qatar/Kuwait 180 NONE | Russia Moscow 180 NONE
   UAE/Oman 240 NONE | Pakistan 300 NONE | India 330 NONE | Bangladesh 360 NONE
   Thailand/Vietnam 420 NONE | China/Singapore/Malaysia/HongKong 480 NONE
   Japan/South Korea 540 NONE | Australia Sydney/Melbourne 600 AU
   New Zealand 720 NZ
*/

// ---------------------------------------------------------------------
// STATE
// ---------------------------------------------------------------------
#define RTC_CHIP        3231   // 3231 = DS3231 module, 1307 = DS1307 module (check the chip name)
#if RTC_CHIP == 1307
  RTC_DS1307 rtc;
  #define RTC_LOST_POWER() (!rtc.isrunning())
#else
  RTC_DS3231 rtc;
  #define RTC_LOST_POWER() (rtc.lostPower())
#endif

bool mode12 = false;                 // true = 12-hour mode (pin 5 to GND)
bool rtcAvailable = false;
bool rtcValid     = false;

bool          softValid  = false;   // time held in RAM if the RTC is missing
uint32_t      baseEpoch  = 0;
unsigned long baseMillis = 0;

bool espSeen = false;
bool gpsFixed = false;               // the last GPS $..RMC sentence had status A (valid data)
unsigned long lastFixMs = 0;         // when the last status-A sentence arrived
unsigned long lastEspMs = 0;
unsigned long lastRtcCheck = 0;
unsigned long lastSend = 0;
unsigned long lastWaitMsg = 0;
time_t lastSecondSent = 0;
int    lastMinuteSent = -1;

unsigned long rxBytes = 0;   // characters received on D0 (shows if the ESP wire carries anything)
uint8_t       rtcFail   = 0;       // consecutive failed RTC probes
bool          goodValid = false;   // time-steadiness guard
uint32_t      goodUtc   = 0;
unsigned long goodMs    = 0;
unsigned long jumpSince = 0;

bool          placeholderMode    = false;   // true while the boards run the India-12:00 start clock
unsigned long placeholderStartMs = 0;
uint32_t      placeholderSecs    = 0;       // seconds elapsed since the start clock began

char    lineBuf[96];
uint8_t lineLen = 0;
bool    skipLine = false;   // true while the rest of an over-long line is thrown away

// ---------------------------------------------------------------------
// DST HELPERS
// ---------------------------------------------------------------------
static uint8_t daysInMonth(int y, int m) {
  static const uint8_t d[] = {31,28,31,30,31,30,31,31,30,31,30,31};
  if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) return 29;
  return d[m - 1];
}

// n = 1..4 -> nth Sunday, n = 0 -> last Sunday; returns hh:00 on that day
static time_t sundayAt(int year, int month, uint8_t n, uint8_t hh) {
  tmElements_t tm;
  tm.Year = year - 1970; tm.Month = month; tm.Day = 1;
  tm.Hour = 0; tm.Minute = 0; tm.Second = 0;
  int wd = weekday(makeTime(tm));            // 1 = Sunday
  int day = 1 + ((8 - wd) % 7);              // first Sunday
  if (n == 0) {
    day += 28;
    if (day > daysInMonth(year, month)) day -= 7;
  } else {
    day += 7 * (n - 1);
  }
  tm.Day = day; tm.Hour = hh;
  return makeTime(tm);
}

static time_t shift(time_t t, long minutes) {
  return (time_t)((long)t + minutes * 60L);
}

bool isDST(const Board &b, time_t utc) {
  int y = year(utc);
  time_t start, end;
  switch (b.rule) {
    case DST_US:
      start = shift(sundayAt(y, 3, 2, 2),  -(long)b.stdOffset);
      end   = shift(sundayAt(y, 11, 1, 2), -((long)b.stdOffset + 60));
      return (utc >= start && utc < end);
    case DST_EU:
      start = sundayAt(y, 3, 0, 1);
      end   = sundayAt(y, 10, 0, 1);
      return (utc >= start && utc < end);
    case DST_AU:
      start = shift(sundayAt(y, 10, 1, 2), -(long)b.stdOffset);
      end   = shift(sundayAt(y, 4, 1, 3),  -((long)b.stdOffset + 60));
      return (utc >= start || utc < end);
    case DST_NZ:
      start = shift(sundayAt(y, 9, 0, 2),  -(long)b.stdOffset);
      end   = shift(sundayAt(y, 4, 1, 3),  -((long)b.stdOffset + 60));
      return (utc >= start || utc < end);
    default:
      return false;
  }
}

// ---------------------------------------------------------------------
// MONITOR HELPERS
// ---------------------------------------------------------------------
#if MONITOR_TEXT
static void print2(int v) {
  if (v < 10) Serial.print('0');
  Serial.print(v);
}
static void printDateTime(time_t t) {
  Serial.print(year(t)); Serial.print('-');
  print2(month(t));      Serial.print('-');
  print2(day(t));        Serial.print(' ');
  print2(hour(t));       Serial.print(':');
  print2(minute(t));     Serial.print(':');
  print2(second(t));
}
#endif

// Hour mode: MODE_PIN to GND = 12-hour, open = 24-hour
static bool readMode12() {
#if MODE_PIN >= 0
  return digitalRead(MODE_PIN) == LOW;
#else
  return HOUR_24 == 0;
#endif
}

// ---------------------------------------------------------------------
// Send 8 characters one by one with the same spacing as the original master
// ---------------------------------------------------------------------
void readESP();   // forward declaration (used while waiting between bytes)

void txFrame(const char *f) {
  for (uint8_t i = 0; i < 8; i++) {
    Serial.write(f[i]);
    Serial.flush();
    unsigned long t = millis();
    while (millis() - t < BYTE_GAP_MS) readESP();     // keep listening to the ESP
  }
}

// ---------------------------------------------------------------------
// SEND ONE FRAME:  <X0HHMMY
// ---------------------------------------------------------------------
void sendFrame(const Board &b, time_t utc) {
  bool dst = isDST(b, utc);
  int  tot = b.stdOffset + (dst ? 60 : 0);          // minutes from UTC
  time_t local = shift(utc, tot);

  int  h24 = hour(local);
  int  m   = minute(local);
  // In placeholder mode 'utc' is a fake UTC (India = 12:00 + elapsed time), so every
  // board simply shows its own local time for that moment.
  bool pm  = (h24 >= 12);
  int  h12 = h24 % 12;
  if (h12 == 0) h12 = 12;
  int  hh  = mode12 ? h12 : h24;

  char frame[9];
  frame[0] = '<';
  frame[1] = b.id;                                            // country number
  frame[2] = (COLON_BLINK_BYTE && (utc & 1)) ? '1' : '0';     // fixed '0'
  frame[3] = (BLANK_HOUR_ZERO && hh < 10) ? '?' : ('0' + (hh / 10));   // '?' = blank digit
  frame[4] = '0' + (hh % 10);
  frame[5] = '0' + (m / 10);
  frame[6] = '0' + (m % 10);
  frame[7] = pm ? '1' : '0';
  frame[8] = 0;

  if (RS485_DE_PIN >= 0) digitalWrite(RS485_DE_PIN, HIGH);
  delayMicroseconds(100);
  txFrame(frame);

#if MONITOR_TEXT
  // readable text after the frame (never contains the start character)
  Serial.print(F("   = Board ")); Serial.print(b.id);
  Serial.print(' ');             Serial.print(b.name);
  Serial.print(F("  "));          print2(hh); Serial.print(':'); print2(m);
  Serial.print(pm ? F("  Y=1 PM") : F("  Y=0 AM"));
  Serial.print(F("  (UTC"));
  int a = tot < 0 ? -tot : tot;
  Serial.print(tot < 0 ? '-' : '+');
  Serial.print(a / 60); Serial.print(':'); print2(a % 60);
  Serial.print(dst ? F(" DST)") : F(")"));
  Serial.println();
#else
  if (SEND_CRLF) Serial.print(F("\r\n"));
#endif

  Serial.flush();
  if (RS485_DE_PIN >= 0) digitalWrite(RS485_DE_PIN, LOW);
}

#if ID_TEST_MODE
// Each board number 0-9 gets "0X:0X" (X = its own number), AM flag 0.
void sendIdTest() {
  for (char c = '0'; c <= '9'; c++) {
    char f[9] = { '<', c, '0', '0', c, '0', c, '0', 0 };
    if (RS485_DE_PIN >= 0) digitalWrite(RS485_DE_PIN, HIGH);
    delayMicroseconds(100);
    txFrame(f);
    Serial.flush();
    if (RS485_DE_PIN >= 0) digitalWrite(RS485_DE_PIN, LOW);
    unsigned long t = millis();
    while (millis() - t < FRAME_GAP_MS) readESP();
  }
}
#endif

void sendAllBoards(time_t utc) {
  mode12 = readMode12();                       // 12-hour or 24-hour, checked every round
#if ID_TEST_MODE
  sendIdTest();
  return;
#endif
#if MONITOR_TEXT
  Serial.print(F("--- UTC "));
  printDateTime(utc);
  Serial.print(F(" : sending frames, "));
  Serial.print(mode12 ? F("12-hour") : F("24-hour"));
  Serial.println(F(" mode ---"));
#endif
  for (uint8_t i = 0; i < BOARD_COUNT; i++) {
    if (ONLY_BOARD >= 0 && i != ONLY_BOARD) continue;
    sendFrame(boards[i], utc);
    unsigned long t = millis();
    while (millis() - t < FRAME_GAP_MS) readESP();   // keep listening
  }
}

// ---------------------------------------------------------------------
// TIME SOURCE
// ---------------------------------------------------------------------
bool checkRTCValid() {
  if (RTC_LOST_POWER()) return false;
  DateTime n = rtc.now();
  return (n.year() >= 2024 && n.year() <= 2099);
}

bool getUTC(time_t &utc) {
  uint32_t cand;
  if (rtcAvailable && rtcValid)  cand = rtc.now().unixtime();
  else if (softValid)            cand = baseEpoch + (millis() - baseMillis) / 1000UL;
  else return false;

  // Steadiness guard: one bad RTC read (I2C glitch) must never make the time
  // jump. A jump is only accepted if it stays for 3 seconds.
  if (goodValid) {
    uint32_t expect = goodUtc + (millis() - goodMs) / 1000UL;
    long d = (long)cand - (long)expect;
    if (d < 0) d = -d;
    if (d > 3) {
      if (jumpSince == 0) jumpSince = millis();
      if (millis() - jumpSince < 3000UL) { utc = expect; return true; }
    }
  }
  jumpSince = 0;
  goodUtc = cand; goodMs = millis(); goodValid = true;
  utc = cand;
  return true;
}

// A STIM,<epoch> line arrived from the ESP
void applyEpoch(uint32_t e, const char *src) {
  bool firstTime = !espSeen;
  espSeen = true;
  lastEspMs = millis();
  baseEpoch = e; baseMillis = millis(); softValid = true;

  bool setRtc = false;
  if (rtcAvailable) {
    if (!rtcValid) {
      setRtc = true;
    } else {
      long diff = (long)rtc.now().unixtime() - (long)e;
      if (diff < 0) diff = -diff;
      if (diff >= 2) setRtc = true;     // only touch the RTC if it is off
    }
    if (setRtc) {
      rtc.adjust(DateTime(e));
      rtcValid = true;
      lastSecondSent = 0;               // time was corrected: send fresh frames now
      goodValid = false;                // accept the corrected time at once
    }
  }
  if (firstTime) goodValid = false;

#if MONITOR_TEXT
  Serial.print('['); Serial.print(src); Serial.print(F("] time received, UTC "));
  printDateTime((time_t)e);
  if (!rtcAvailable)    Serial.println(F("  (RTC not found - running from RAM)"));
  else if (setRtc)      Serial.println(F("  -> RTC updated"));
  else                  Serial.println(F("  -> RTC already correct"));
#endif
}

// ---------------------------------------------------------------------
// GPS (NMEA) support: reads $GPRMC / $GNRMC lines and gives UTC time
// ---------------------------------------------------------------------
static const char *nmeaField(const char *s, uint8_t n) {   // start of field number n
  while (n > 0) {
    s = strchr(s, ',');
    if (!s) return NULL;
    s++;
    n--;
  }
  return s;
}

static int hexVal(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

static bool nmeaChecksumOk(const char *line) {
  const char *star = strchr(line, '*');
  if (line[0] != '$' || !star) return false;
  uint8_t cs = 0;
  for (const char *q = line + 1; q < star; q++) cs ^= (uint8_t)*q;
  int hi = hexVal(star[1]);
  if (hi < 0) return false;
  int lo = hexVal(star[2]);
  if (lo < 0) return false;
  return cs == (uint8_t)((hi << 4) | lo);
}

static int twoDigits(const char *p) {          // two ASCII digits -> number, or -1
  if (p[0] < '0' || p[0] > '9') return -1;
  if (p[1] < '0' || p[1] > '9') return -1;
  return (p[0] - '0') * 10 + (p[1] - '0');
}

// "$GPRMC,hhmmss.ss,A,...,ddmmyy,..." -> UTC epoch, or 0 if not a valid fix
static uint32_t rmcToEpoch(const char *line) {
  if (line[0] != '$' || line[1] == 0 || line[2] == 0) return 0;
  if (!(line[3] == 'R' && line[4] == 'M' && line[5] == 'C')) return 0;
  if (!nmeaChecksumOk(line)) return 0;

  const char *t  = nmeaField(line, 1);          // time hhmmss.ss
  const char *st = nmeaField(line, 2);          // status A = valid
  const char *d  = nmeaField(line, 9);          // date ddmmyy
  if (!t || !st || !d || st[0] != 'A') return 0;

  int hh = twoDigits(t);      if (hh < 0 || hh > 23) return 0;
  int mi = twoDigits(t + 2);  if (mi < 0 || mi > 59) return 0;
  int ss = twoDigits(t + 4);  if (ss < 0 || ss > 59) return 0;
  int dd = twoDigits(d);      if (dd < 1 || dd > 31) return 0;
  int mo = twoDigits(d + 2);  if (mo < 1 || mo > 12) return 0;
  int yy = twoDigits(d + 4);  if (yy < 24 || yy > 99) return 0;

  tmElements_t tm;
  tm.Year = (uint8_t)(2000 + yy - 1970);
  tm.Month = mo; tm.Day = dd;
  tm.Hour = hh;  tm.Minute = mi; tm.Second = ss;
  return (uint32_t)makeTime(tm);
}

void handleLine(const char *line) {
  // 1) ESP time line  "STIM,<epoch>"  (accepted even with text in front of it)
  const char *p = strstr(line, "STIM,");
  if (p) {
    unsigned long e = strtoul(p + 5, NULL, 10);
    if (e > 1600000000UL && e < 4102444800UL) {
      applyEpoch((uint32_t)e, "ESP");
    } else {
#if MONITOR_TEXT
      Serial.println(F("[ESP] bad time value ignored"));
#endif
    }
    return;
  }
  // 2) GPS time line  "$GPRMC..." / "$GNRMC..."  (other GPS sentences are ignored)
  if (line[0] == '$') {
    if (nmeaChecksumOk(line) && line[3] == 'R' && line[4] == 'M' && line[5] == 'C') {
      const char *st = nmeaField(line, 2);               // status field: A = valid, V = no fix
      if (st && st[0] == 'A') { gpsFixed = true; lastFixMs = millis(); }
      else                    gpsFixed = false;          // V (or anything else): LED off at once
    }
    uint32_t e = rmcToEpoch(line);
    if (e > 1600000000UL) applyEpoch(e, "GPS");
  }
}

// GPS LED: blinks (0.5 s on, 0.5 s off) only while the GPS sends status A (valid data)
const unsigned long GPS_LED_TIMEOUT_MS = 3000UL;   // no status-A sentence for 3 s = LED off
#if GPS_LED_PIN >= 0
static void gpsLedWrite(bool on) {
  digitalWrite(GPS_LED_PIN, (on == (GPS_LED_ACTIVE_HIGH != 0)) ? HIGH : LOW);
}
#endif
static void gpsLedUpdate() {
#if GPS_LED_PIN >= 0
  bool dataOk = gpsFixed && (millis() - lastFixMs < GPS_LED_TIMEOUT_MS);   // status A, fresh
  gpsLedWrite(dataOk && ((millis() / 500UL) & 1));
#endif
}

void readESP() {
  while (Serial.available() > 0) {
    char c = Serial.read();
    rxBytes++;
    if (c == '\r') continue;
    if (c == '\n') {
      if (!skipLine && lineLen > 0) {
        lineBuf[lineLen] = 0;
        handleLine(lineBuf);
      }
      lineLen = 0;
      skipLine = false;
      continue;
    }
    if (skipLine) continue;
    if (lineLen < sizeof(lineBuf) - 1) lineBuf[lineLen++] = c;
    else { lineLen = 0; skipLine = true; }   // too long: ignore until the line ends
  }
  gpsLedUpdate();                             // keep the LED blinking even while sending frames
}

// ---------------------------------------------------------------------
// SETUP / LOOP
// ---------------------------------------------------------------------
void setup() {
  Serial.begin(SERIAL_BAUD);

  if (RS485_DE_PIN >= 0) {
    pinMode(RS485_DE_PIN, OUTPUT);
    digitalWrite(RS485_DE_PIN, LOW);
  }

#if GPS_LED_PIN >= 0
  pinMode(GPS_LED_PIN, OUTPUT);
  gpsLedWrite(false);                         // starts LOW = LED off
#endif
#if MODE_PIN >= 0
  pinMode(MODE_PIN, INPUT_PULLUP);            // idle = HIGH = 24-hour, to GND = 12-hour
#endif
  mode12 = readMode12();

  Wire.begin();
  rtcAvailable = rtc.begin();
  rtcValid = rtcAvailable && checkRTCValid();

#if MONITOR_TEXT
  Serial.println();
  Serial.println(F("=== INTERNATIONAL CLOCK  (ESP time -> RTC -> boards) ==="));
  Serial.println(F("Frame = start char, board no, 0, HH, MM, Y (0=AM 1=PM)"));
  Serial.println(F("Pin 5 to GND = 12-hour mode, pin 5 open = 24-hour mode"));
  Serial.print(F("RTC: "));
  if (!rtcAvailable)   Serial.println(F("NOT FOUND (check SDA/SCL)"));
  else if (rtcValid)   Serial.println(F("found, time valid"));
  else                 Serial.println(F("found, waiting for time from ESP"));
  Serial.println(F("Waiting for STIM,epoch from the ESP (or type it here)..."));
#endif
}

void loop() {
  readESP();

  // RTC health check once per second
  if (millis() - lastRtcCheck >= 1000UL) {
    lastRtcCheck = millis();
    Wire.beginTransmission(0x68);
    bool present = (Wire.endTransmission() == 0);
    if (present) {
      rtcFail = 0;
      if (!rtcAvailable) rtcAvailable = rtc.begin();
      if (rtcAvailable) rtcValid = checkRTCValid();
    } else if (++rtcFail >= 3) {        // only give up after 3 failed probes in a row
      rtcAvailable = false;
      rtcValid = false;
    }
  }

  time_t utc;
  if (getUTC(utc)) {
#if START_AT_12
    if (placeholderMode) {                     // correct time has arrived: leave the start clock
      placeholderMode = false;
      lastSecondSent = 0;                      // send the correct time at once
    }
#endif
  } else {
#if START_AT_12
    if (millis() < WAIT_INTERNET_MS) return;   // give the GPS / ESP a few seconds first
    if (!placeholderMode) {                    // no valid time at all: start with India = 12:00
      placeholderMode = true;
      placeholderStartMs = millis();
      lastSecondSent = 0;
      lastMinuteSent = -1;
    }
    placeholderSecs = (millis() - placeholderStartMs) / 1000UL;
    utc = (time_t)(PLACEHOLDER_BASE_UTC + placeholderSecs);   // fake UTC: India = 12:00 + elapsed
#else
#if MONITOR_TEXT
    if (millis() - lastWaitMsg >= 5000UL) {
      lastWaitMsg = millis();
      Serial.print(F("[waiting] no time yet. Characters received on D0 from ESP: "));
      Serial.println(rxBytes);
    }
#endif
    return;
#endif
  }

#if WAIT_FOR_INTERNET
  if (!espSeen && millis() < WAIT_INTERNET_MS) return;   // first internet time not here yet
#endif

  int curMinute = minute(utc);
  if (utc != lastSecondSent &&
      (curMinute != lastMinuteSent || (utc - lastSecondSent) >= SEND_EVERY_SECS)) {
    sendAllBoards(utc);
    lastSecondSent = utc;
    lastMinuteSent = curMinute;
  }
}
