// =====================================================================
// TIMER  -  MAIN CONTROLLER  (Arduino UNO / ATmega328)  + RTC MEMORY
//
//   COUNTDOWN timer and COUNT UP timer, set from the ESP8266 web app.
//   The RTC module keeps the timer setting through a power cut.
//
//   ESP8266 TX  ->  RX (chip pin 2)             9600 baud
//   TX (chip pin 3) -> display board(s)          9600 baud
//   RTC module  SDA -> A4 (chip pin 27),  SCL -> A5 (chip pin 28),
//               VCC -> 5V, GND -> GND, coin cell fitted on the module
//
//   Display frame, sent every second (and at once on every command):
//
//        {XHHMMSS??}     X = board ID, HH hours (00-99), MM minutes, SS seconds
//        example: board 1, 00:09:45  ->  {1000945??}
//
//   COMMANDS FROM THE ESP (one per line, ending with a newline):
//        #C,HHMMSS     set COUNTDOWN value   (stopped, display shows it)
//        #U,HHMMSS     set COUNT UP TARGET   (stopped, display shows 00:00:00)
//                      START counts 00:00:00 -> target, then stops there.
//                      #U,000000 = no target (counts to 99:59:59).
//        #G            START (continues after a pause)
//        #P            PAUSE
//        #R            RESET: stop, go back to the value that was set
//
//   Countdown stops at 00:00:00.  Count up stops at its target
//   (or 99:59:59 if no target).  When the time is up the display BLINKS
//   (count up: the target time, countdown: 00:00:00) until RESET or a new
//   value is set.
//
//   RTC MEMORY (power cut):
//     Every SET / START / PAUSE / RESET / finish is saved in the RTC module
//     together with the RTC time.  On power-up the board loads it back:
//       - stopped or paused  -> shows the same value, ready for START
//       - was RUNNING        -> the RTC tells how long the power was off,
//                               the timer jumps ahead by that time and keeps
//                               running (or shows finished / target reached
//                               if the time ran out while power was off).
//     Saves happen only on button presses, never every second, so the
//     memory chip does not wear out.
//     With no RTC fitted the timer still works, it just forgets on power off.
//
//   TEST LED on A1 (chip pin 24, through ~330 ohm to GND):
//        short blink = bytes arrive on RX,  1.5 s solid = command accepted.
//        3 quick flashes at power-up = RTC NOT found.
//
// PINS (ATmega328 chip pin -> Arduino name)
//   pin 2  = D0 RX  <- ESP TX            (unplug while uploading)
//   pin 3  = D1 TX  -> display boards    (directly, or through RS485)
//   pin 24 = A1     -> test LED
//   pin 27 = A4 SDA <-> RTC SDA
//   pin 28 = A5 SCL  -> RTC SCL
//   GND of the ESP, the RTC and every display board must be joined to this GND.
// =====================================================================

#include <Wire.h>

// Defined here at the very top so the Arduino IDE's automatic
// function prototypes can see it.
// What is kept in the RTC memory
struct Saved {
  uint8_t  magic;        // 0xA7 = valid
  uint8_t  flags;        // bit0 countUp, bit1 running, bit2 reached
  uint32_t setValue;
  uint32_t target;
  uint32_t value;        // value at the moment of saving
  uint32_t rtcAt;        // RTC seconds at the moment of saving
  uint8_t  sum;          // checksum
};
#define SAVE_MAGIC 0xA7

// ---------------------------------------------------------------------
// USER SETTINGS
// ---------------------------------------------------------------------
#define BAUD          9600       // must match the display boards and the ESP
#define BYTE_GAP_MS   1          // pause between characters
#define FRAME_GAP_MS  10         // pause between boards
#define BLANK_CHAR    '?'        // the last 2 characters of the frame (not shown)
#define CMD_LED_PIN   A1         // -1 = no test LED

// Boards that show the timer. Every ID listed gets the same time.
// ('1' = India board; add '2', '3' ... if more display boards are used)
const char BOARD_IDS[] = { '1' };
const uint8_t BOARD_COUNT = sizeof(BOARD_IDS) / sizeof(BOARD_IDS[0]);

#define MAX_VALUE     359999UL   // 99:59:59 in seconds
#define TARGET_BLINK  1          // 1 = blink display when time is up (count up AND countdown), 0 = steady
#define BLINK_MS      500        // blink speed (on time = off time)

// ---- RTC module type: pick ONE ----
//   1 = DS3231 module (ZS-042 type, has a 24C32 EEPROM chip on the board)
//   2 = DS1307 module (uses the DS1307's own battery-backed RAM)
#define RTC_TYPE      1

#define RTC_ADDR      0x68       // DS3231 / DS1307 clock
#define EEPROM_ADDR   0x57       // 24C32 on the DS3231 module (A0-A2 open = 0x57;
                                 // some modules use 0x50 - change if not saving)
#define DS1307_RAM    0x08       // first RAM register of the DS1307

// ---------------------------------------------------------------------
// STATE
// ---------------------------------------------------------------------
bool          countUp   = false;   // false = countdown, true = count up
bool          running   = false;
bool          dirty     = true;    // send a frame right away
uint32_t      setValue  = 0;       // value that was set (seconds)
uint32_t      value     = 0;       // value shown now (seconds)
uint32_t      target    = MAX_VALUE; // count up stops here (seconds)
bool          reached   = false;   // time is up (count up target / countdown 00:00:00)
unsigned long tickMs    = 0;       // millis() of the last whole second
unsigned long lastSendMs = 0;

char          lineBuf[24];
uint8_t       lineLen = 0;
bool          skipLine = false;
unsigned long ledUntil = 0;

static void ledHold(unsigned long ms) {            // keep the test LED on for ms
  unsigned long t = millis() + ms;
  if ((long)(t - ledUntil) > 0 || (long)(ledUntil - millis()) <= 0) ledUntil = t;
}

// ---------------------------------------------------------------------
// RTC: time + memory
// ---------------------------------------------------------------------
bool rtcOk = false;

static uint8_t bcd2bin(uint8_t b) { return (b >> 4) * 10 + (b & 0x0F); }

// RTC time as seconds since 2000-01-01 (only used to measure power-off time)
static bool rtcSeconds(uint32_t &out) {
  Wire.beginTransmission(RTC_ADDR);
  Wire.write((uint8_t)0x00);
  if (Wire.endTransmission() != 0) return false;
  if (Wire.requestFrom((uint8_t)RTC_ADDR, (uint8_t)7) != 7) return false;
  uint8_t r[7];
  for (uint8_t i = 0; i < 7; i++) r[i] = Wire.read();

  uint8_t s  = bcd2bin(r[0] & 0x7F);
  uint8_t mi = bcd2bin(r[1] & 0x7F);
  uint8_t h;
  if (r[2] & 0x40) {                                   // 12-hour mode
    h = bcd2bin(r[2] & 0x1F) % 12;
    if (r[2] & 0x20) h += 12;
  } else {
    h = bcd2bin(r[2] & 0x3F);
  }
  uint8_t d  = bcd2bin(r[4] & 0x3F);
  uint8_t mo = bcd2bin(r[5] & 0x1F);
  uint8_t y  = bcd2bin(r[6]);
  if (mo < 1 || mo > 12 || d < 1 || d > 31 || h > 23 || mi > 59 || s > 59) return false;

  static const uint16_t before[12] = {0,31,59,90,120,151,181,212,243,273,304,334};
  uint32_t days = (uint32_t)y * 365UL + (y + 3) / 4;   // leap days in 2000..y-1
  days += before[mo - 1] + (d - 1);
  if (mo > 2 && (y % 4) == 0) days++;                  // this year is leap
  out = days * 86400UL + (uint32_t)h * 3600UL + (uint32_t)mi * 60UL + s;
  return true;
}

// DS1307: clock stops if the CH bit is set (new module) - start it.
static void rtcStartOscillator() {
  Wire.beginTransmission(RTC_ADDR);
  Wire.write((uint8_t)0x00);
  if (Wire.endTransmission() != 0) return;
  if (Wire.requestFrom((uint8_t)RTC_ADDR, (uint8_t)1) != 1) return;
  uint8_t r0 = Wire.read();
  if (r0 & 0x80) {
    Wire.beginTransmission(RTC_ADDR);
    Wire.write((uint8_t)0x00);
    Wire.write((uint8_t)(r0 & 0x7F));
    Wire.endTransmission();
  }
}


static uint8_t checksum(const Saved &s) {
  const uint8_t *p = (const uint8_t *)&s;
  uint8_t c = 0x5A;
  for (uint8_t i = 0; i < sizeof(Saved) - 1; i++) c = (uint8_t)((c << 1) | (c >> 7)) ^ p[i];
  return c;
}

static bool memWrite(const Saved &s) {
  const uint8_t *p = (const uint8_t *)&s;
#if RTC_TYPE == 1
  Wire.beginTransmission(EEPROM_ADDR);
  Wire.write((uint8_t)0x00);                 // address high
  Wire.write((uint8_t)0x00);                 // address low (page 0, 32 bytes)
  for (uint8_t i = 0; i < sizeof(Saved); i++) Wire.write(p[i]);
  bool ok = (Wire.endTransmission() == 0);
  delay(6);                                  // EEPROM write time
  return ok;
#else
  Wire.beginTransmission(RTC_ADDR);
  Wire.write((uint8_t)DS1307_RAM);
  for (uint8_t i = 0; i < sizeof(Saved); i++) Wire.write(p[i]);
  return Wire.endTransmission() == 0;
#endif
}

static bool memRead(Saved &s) {
  uint8_t *p = (uint8_t *)&s;
#if RTC_TYPE == 1
  Wire.beginTransmission(EEPROM_ADDR);
  Wire.write((uint8_t)0x00);
  Wire.write((uint8_t)0x00);
  if (Wire.endTransmission() != 0) return false;
  if (Wire.requestFrom((uint8_t)EEPROM_ADDR, (uint8_t)sizeof(Saved)) != sizeof(Saved)) return false;
#else
  Wire.beginTransmission(RTC_ADDR);
  Wire.write((uint8_t)DS1307_RAM);
  if (Wire.endTransmission() != 0) return false;
  if (Wire.requestFrom((uint8_t)RTC_ADDR, (uint8_t)sizeof(Saved)) != sizeof(Saved)) return false;
#endif
  for (uint8_t i = 0; i < sizeof(Saved); i++) p[i] = Wire.read();
  return s.magic == SAVE_MAGIC && s.sum == checksum(s);
}

// Save the current timer state (called on commands and when the timer finishes)
static void saveState() {
  if (!rtcOk) return;
  Saved s;
  s.magic    = SAVE_MAGIC;
  s.flags    = (countUp ? 1 : 0) | (running ? 2 : 0) | (reached ? 4 : 0);
  s.setValue = setValue;
  s.target   = target;
  s.value    = value;
  s.rtcAt    = 0;
  if (!rtcSeconds(s.rtcAt)) s.flags &= ~2;   // no RTC time -> restore as paused
  s.sum      = checksum(s);
  memWrite(s);
}

// Load the saved state at power-up
static void loadState() {
  Saved s;
  if (!memRead(s)) return;                   // nothing saved yet -> 00:00:00
  if (s.setValue > MAX_VALUE || s.value > MAX_VALUE) return;
  if (s.target == 0 || s.target > MAX_VALUE) return;
  if ((s.flags & 1) && s.value > s.target) s.value = s.target;

  countUp  = s.flags & 1;
  running  = s.flags & 2;
  reached  = s.flags & 4;
  setValue = s.setValue;
  target   = s.target;
  value    = s.value;

  if (running) {                             // was running when the power went off
    uint32_t now;
    uint32_t off = 0;
    if (rtcSeconds(now) && now >= s.rtcAt) off = now - s.rtcAt;
    else running = false;                    // RTC time unusable -> stay paused

    if (running) {
      if (countUp) {
        value = (off >= target - value) ? target : value + off;
        if (value >= target) { running = false; reached = true; }
      } else {
        value = (off >= value) ? 0 : value - off;
        if (value == 0) { running = false; reached = true; }
      }
      if (!running) saveState();             // finished while off -> save as stopped
      else tickMs = millis();
    }
  }
  dirty = true;
}

// ---------------------------------------------------------------------
// COMMANDS
// ---------------------------------------------------------------------
static bool digitsN(const char *p, uint8_t n) {
  for (uint8_t i = 0; i < n; i++) if (p[i] < '0' || p[i] > '9') return false;
  return true;
}
static int numN(const char *p, uint8_t n) {
  int v = 0;
  for (uint8_t i = 0; i < n; i++) v = v * 10 + (p[i] - '0');
  return v;
}

// "#C,HHMMSS" / "#U,HHMMSS"
static void setTimer(const char *q, bool up) {
  if (strlen(q) < 6 || !digitsN(q, 6)) return;
  int h = numN(q, 2), m = numN(q + 2, 2), s = numN(q + 4, 2);
  if (m > 59 || s > 59) return;
  uint32_t v = (uint32_t)h * 3600UL + (uint32_t)m * 60UL + (uint32_t)s;
  countUp  = up;
  if (up) {                                  // count up: v is the TARGET
    target   = (v == 0) ? MAX_VALUE : v;     // 0 = no target
    setValue = 0;                            // always start from 00:00:00
  } else {                                   // countdown: v is the start value
    target   = MAX_VALUE;
    setValue = v;
  }
  value    = setValue;
  reached  = false;
  running  = false;
  dirty    = true;
  ledHold(1500);
  saveState();
}

void handleLine(const char *line) {
  if (line[0] != '#') return;

  if (line[1] == 'C' && line[2] == ',') { setTimer(line + 3, false); return; }
  if (line[1] == 'U' && line[2] == ',') { setTimer(line + 3, true);  return; }

  if (line[2] != '\0') return;
  switch (line[1]) {
    case 'G':                                            // START
      if (!running) {
        bool canRun = countUp ? (value < target) : (value > 0);
        if (canRun) { running = true; tickMs = millis(); saveState(); }
      }
      dirty = true;  ledHold(1500);
      break;
    case 'P':                                            // PAUSE
      if (running) { running = false; saveState(); }
      dirty = true;  ledHold(1500);
      break;
    case 'R':                                            // RESET
      running = false;  reached = false;  value = setValue;  dirty = true;  ledHold(1500);
      saveState();
      break;
  }
}

static void readInput() {
  while (Serial.available() > 0) {
    char c = Serial.read();
    ledHold(60);                                         // any received byte -> short blink
    if (c == '\r') continue;
    if (c == '\n') {
      if (!skipLine && lineLen > 0) { lineBuf[lineLen] = 0; handleLine(lineBuf); }
      lineLen = 0; skipLine = false;
      continue;
    }
    if (skipLine) continue;
    if (lineLen < sizeof(lineBuf) - 1) lineBuf[lineLen++] = c;
    else { lineLen = 0; skipLine = true; }
  }
#if CMD_LED_PIN >= 0
  digitalWrite(CMD_LED_PIN, ((long)(ledUntil - millis()) > 0) ? HIGH : LOW);
#endif
}

static void waitMs(unsigned long ms) {
  unsigned long t = millis();
  while (millis() - t < ms) readInput();                 // keep listening to the ESP
}

// ---------------------------------------------------------------------
// SEND {XHHMMSS??} to one board
// ---------------------------------------------------------------------
static void sendFrame(char id, uint32_t secs, bool blank) {
  uint32_t h  = secs / 3600UL;
  uint8_t  mi = (uint8_t)((secs % 3600UL) / 60UL);
  uint8_t  s  = (uint8_t)(secs % 60UL);
  if (h > 99) h = 99;

  char f[11];
  f[0] = '{';  f[1] = id;
  f[2] = '0' + (char)(h / 10);  f[3] = '0' + (char)(h % 10);
  f[4] = '0' + mi / 10;         f[5] = '0' + mi % 10;
  f[6] = '0' + s / 10;          f[7] = '0' + s % 10;
  f[8] = BLANK_CHAR;            f[9] = BLANK_CHAR;       // last 2 digits unused
  f[10] = '}';
  if (blank) for (uint8_t i = 2; i < 8; i++) f[i] = BLANK_CHAR;   // blink "off" phase

  for (uint8_t i = 0; i < 11; i++) {
    Serial.write(f[i]);
    Serial.flush();
    if (BYTE_GAP_MS) waitMs(BYTE_GAP_MS);
  }
}

// ---------------------------------------------------------------------
void setup() {
  Serial.begin(BAUD);
#if CMD_LED_PIN >= 0
  pinMode(CMD_LED_PIN, OUTPUT);
  digitalWrite(CMD_LED_PIN, LOW);
#endif

  Wire.begin();
#if defined(WIRE_HAS_TIMEOUT)
  Wire.setWireTimeout(3000, true);                       // never hang if the RTC is missing
#endif
  rtcStartOscillator();
  uint32_t t;
  rtcOk = rtcSeconds(t);

  if (rtcOk) {
    loadState();
  } else {
#if CMD_LED_PIN >= 0
    for (uint8_t i = 0; i < 3; i++) {                    // 3 flashes = RTC not found
      digitalWrite(CMD_LED_PIN, HIGH); delay(150);
      digitalWrite(CMD_LED_PIN, LOW);  delay(150);
    }
#endif
  }
}

void loop() {
  readInput();

  if (running) {
    while (millis() - tickMs >= 1000UL) {                // count whole seconds, no drift
      tickMs += 1000UL;
      if (countUp) {
        if (value < target) value++;
        if (value >= target) {                           // TARGET REACHED -> stop
          running = false;
          reached = true;
        }
      } else {
        if (value > 0) value--;
        if (value == 0) {                                // stop at 00:00:00
          running = false;
          reached = true;                                // -> blink
        }
      }
      dirty = true;
      if (!running) { saveState(); break; }              // finished -> remember it
    }
  }

  bool blinking = TARGET_BLINK && reached;
  unsigned long every = blinking ? BLINK_MS : 1000UL;
  if (dirty || millis() - lastSendMs >= every) {
    dirty = false;
    lastSendMs = millis();
    bool blank = blinking && ((millis() / BLINK_MS) & 1);
    for (uint8_t i = 0; i < BOARD_COUNT; i++) {
      sendFrame(BOARD_IDS[i], value, blank);
      waitMs(FRAME_GAP_MS);
    }
  }
}
