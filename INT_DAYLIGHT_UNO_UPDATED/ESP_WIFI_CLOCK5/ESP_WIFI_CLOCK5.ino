// ============================================================================
//  ESP8266 CLOCK - WiFi setup app only
//
//  The app has ONE job: pick a WiFi network and connect to it.
//    * Press "Scan networks" -> the list of nearby WiFi appears in the app
//    * Tap the one you want   -> a password box opens for it
//    * Press Connect          -> it saves and joins, and stays joined on every
//                                boot from then on
//
//  THE APP IS ALWAYS AT   http://192.168.4.1
//  The board keeps its own hotspot "ESP8266-Clock" running at that fixed
//  address at all times, on every network, so the address never changes.
//  At the same time it joins your WiFi to reach the internet.
//
//  TIME comes from the internet (NTP) once your WiFi is connected - no GPS
//  module needed. If a real GPS IS wired to D5 it is used instead, and takes
//  priority. Either way the SERIAL MONITOR at 9600 baud shows:
//
//    $GPRMC,235316.000,A,4003.9040,N,10512.5792,W,0.09,144.75,141112,,*19
//
//  and the time is pushed to the clock board so the display keeps running.
//
//  No display settings, no alarm settings - WiFi only.
//
//  ------------------------------------------------------------------ WIRING
//    GPS TX      ->  D5  (GPIO14)      NMEA in  (3.3 V module)
//    GPS VCC/GND ->  3V3 / GND
//
//    D1 (GPIO5)  ->  clock board RX    STIM,<epoch> time push
//    GND         <-> clock board GND   required
//
//    The USB cable is used only by the Serial Monitor, so nothing needs
//    unplugging to upload.
//
//  --------------------------------------------------------------- FIRST RUN
//    1. Upload. Open Tools > Serial Monitor, baud box = 9600.
//       Within 2 seconds a status line appears - no need to press RST.
//    2. Join WiFi "ESP8266-Clock", password "12345678" on your phone.
//    3. Open  http://192.168.4.1        <- always this address, always works
//    4. Scan networks -> tap yours -> type the password -> Connect.
//       The hotspot STAYS ON, so 192.168.4.1 keeps working afterwards.
//
//    You can also set it from the monitor instead (line ending = Newline):
//       WIFI,MyNetwork,MyPassword      STATUS      FORGET      RESET
//
//  -------------------------------------------------------------- LIBRARIES
//    Boards : esp8266 by ESP8266 Community
//    Library: "EspSoftwareSerial" by Dirk Kaar / Peter Lerup
//    Library: "Time" by Michael Margolis / Paul Stoffregen
//
//    ONE FILE ONLY. Put ESP_WIFI_CLOCK.ino in a folder named ESP_WIFI_CLOCK.
// ============================================================================

#include <Arduino.h>
#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>
#include <ESP8266mDNS.h>
#include <SoftwareSerial.h>
#include <EEPROM.h>
#include <TimeLib.h>
#include <time.h>
#include <stdlib.h>

// ------------------------------------------------------------------ pins ---
#define GPS_RX_PIN    14      // D5  <- GPS TX
#define GPS_TX_PIN    12      // D6  -> GPS RX (unused, but the lib needs a pin)
#define GPS_BAUD      9600    // try 4800 or 38400 if the monitor shows junk

#define CLK_TX_PIN     5      // D1  -> clock board RX
#define CLK_RX_PIN     4      // D2  <- clock board TX
// Must match LAPTOP_TEST in the Uno sketch:
//   1 = laptop test with the Arduino Serial Monitor, 0 = real boards (both use 9600 now)
#define LAPTOP_TEST   0
#if LAPTOP_TEST
  #define CLK_BAUD    9600
#else
  #define CLK_BAUD    9600   // must equal BOARD_BAUD in the Uno sketch (boards run 9600)
#endif

#define MONITOR_BAUD  9600    // set the Serial Monitor dropdown to this

#define AP_SSID       "INT_DAYLIGHT"
#define AP_PASS       "12345678"
#define MDNS_NAME     "gpsclock"

// The hotspot address. This is THE address of the app - it never changes.
#define AP_IP_A       192
#define AP_IP_B       168
#define AP_IP_C       4
#define AP_IP_D       1

// Internet time (used when no real GPS is wired)
#define NTP_SERVER_1  "pool.ntp.org"
#define NTP_SERVER_2  "time.google.com"
#define NTP_RESYNC_MS 3600000UL      // re-check the internet clock hourly

#define ECHO_NMEA      1      // 1 = print GPS sentences to the monitor
#define ECHO_ONLY_RMC  0      // 1 = print only $..RMC, hide GGA/GSV/GSA
#define PUSH_TIME      1      // 1 = send STIM,<utc epoch> to the clock board

#define CFG_MAGIC     0xC10CDD01UL
#define SSID_MAX      33
#define PASS_MAX      65

// ==========================================================================
//  GPRMC / GNRMC NMEA parser  (built in - single file, nothing else to add)
// ==========================================================================
struct RmcData {
  uint8_t  hh, mm, ss;      // UTC time
  uint16_t ms;              // fractional seconds (milliseconds)
  uint8_t  day, month;      // UTC date
  uint16_t year;            // 4 digit
  bool     valid;           // status field == 'A' (data valid / 2D-3D fix)
  bool     hasPosition;     // lat & lon fields were present
  double   lat, lon;        // signed decimal degrees
  double   speedKnots;
  double   courseDeg;

  void clear() {
    hh = mm = ss = 0; ms = 0;
    day = month = 0; year = 0;
    valid = false; hasPosition = false;
    lat = lon = speedKnots = courseDeg = 0.0;
  }
};

class GpsRmc {
public:
  static const uint8_t LINE_MAX = 96;

  GpsRmc() : lineLen_(0), strict_(true), sentences_(0), fixes_(0), rawSeq_(0) {
    line_[0]    = '\0';
    lastRaw_[0] = '\0';
    lastRmc_[0] = '\0';
    data_.clear();
  }

  // Require a valid NMEA checksum. On by default; turn off only for testing
  // against hand-typed sentences.
  void setStrictChecksum(bool on) { strict_ = on; }

  // Feed one character from the GPS stream.
  // Returns true exactly once, on the character that completes a *parsable*
  // RMC sentence. Check data().valid to know whether the fix was good.
  bool feed(char c) {
    if (c == '\r') return false;

    if (c == '\n') {
      line_[lineLen_ < LINE_MAX ? lineLen_ : LINE_MAX - 1] = '\0';
      bool got = false;
      if (lineLen_ > 0) {
        // Every completed line is kept, whatever the sentence type.
        strncpy(lastRaw_, line_, LINE_MAX);
        lastRaw_[LINE_MAX - 1] = '\0';
        rawSeq_++;
        got = parseLine(line_);
        if (got) {                       // ...and RMC lines are kept separately
          strncpy(lastRmc_, line_, LINE_MAX);
          lastRmc_[LINE_MAX - 1] = '\0';
        }
      }
      lineLen_ = 0;
      line_[0] = '\0';
      return got;
    }

    if (lineLen_ < (LINE_MAX - 1)) {
      line_[lineLen_++] = c;
      line_[lineLen_] = '\0';
    } else {
      lineLen_ = 0;          // overflow: drop the garbage line
      line_[0] = '\0';
    }
    return false;
  }

  // Parse a complete sentence (no trailing newline needed).
  bool parseLine(const char* line) {
    if (!line || line[0] != '$') return false;
    if (strlen(line) < 7) return false;

    // Accept any talker id: $GPRMC, $GNRMC, $GLRMC, $GARMC ...
    if (!(line[3] == 'R' && line[4] == 'M' && line[5] == 'C')) return false;
    if (strict_ && !verifyChecksum(line)) return false;

    sentences_++;

    RmcData d;
    d.clear();

    char buf[LINE_MAX];
    strncpy(buf, line, LINE_MAX);
    buf[LINE_MAX - 1] = '\0';

    // Cut the checksum off so the last field parses cleanly.
    char* star = strchr(buf, '*');
    if (star) *star = '\0';

    // Split on commas into up to 13 field pointers (empty fields allowed).
    const uint8_t MAXF = 13;
    char* f[MAXF];
    for (uint8_t i = 0; i < MAXF; i++) f[i] = 0;

    uint8_t nf = 0;
    char* p = buf;
    f[nf++] = p;
    while (*p && nf < MAXF) {
      if (*p == ',') { *p = '\0'; f[nf++] = p + 1; }
      p++;
    }

    if (nf < 10) return false;                  // need at least through date

    if (!parseTime(f[1], d.hh, d.mm, d.ss, d.ms)) return false;
    d.valid = (f[2] && f[2][0] == 'A');
    if (!parseDate(f[9], d.day, d.month, d.year)) return false;

    if (f[3] && f[3][0] && f[5] && f[5][0]) {
      d.lat = parseDegrees(f[3], 2);
      d.lon = parseDegrees(f[5], 3);
      if (f[4] && (f[4][0] == 'S' || f[4][0] == 's')) d.lat = -d.lat;
      if (f[6] && (f[6][0] == 'W' || f[6][0] == 'w')) d.lon = -d.lon;
      d.hasPosition = true;
    }
    if (f[7] && f[7][0]) d.speedKnots = atof(f[7]);
    if (f[8] && f[8][0]) d.courseDeg  = atof(f[8]);

    data_ = d;
    if (d.valid) fixes_++;
    return true;
  }

  const RmcData& data() const           { return data_; }
  // Last complete line of ANY type ($GPRMC, $GPGGA, $GPGSV ...) — this is what
  // gets echoed to the serial monitor.
  const char*    lastRaw() const        { return lastRaw_; }
  // Last line that actually parsed as RMC.
  const char*    lastRmc() const        { return lastRmc_; }
  const char*    lastSentence() const   { return lastRmc_; }   // back-compat
  uint32_t       rawCount() const       { return rawSeq_; }
  uint32_t       sentenceCount() const  { return sentences_; }
  uint32_t       fixCount() const       { return fixes_; }

  // Days since 1970-01-01 -> seconds. Valid 1970..2099.
  static uint32_t toEpochUtc(const RmcData& d) {
    if (d.year < 1970 || d.month < 1 || d.month > 12 || d.day < 1) return 0;
    static const uint16_t cum[12] = {0,31,59,90,120,151,181,212,243,273,304,334};
    uint32_t y = d.year;
    uint32_t days = (y - 1970) * 365 + ((y - 1969) / 4);        // leap days
    days += cum[d.month - 1];
    if (d.month > 2 && isLeap(y)) days += 1;
    days += (uint32_t)(d.day - 1);
    return days * 86400UL + d.hh * 3600UL + d.mm * 60UL + d.ss;
  }

  static bool isLeap(uint32_t y) {
    return (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0);
  }

  static bool verifyChecksum(const char* line) {
    const char* dollar = strchr(line, '$');
    const char* star   = strchr(line, '*');
    if (!dollar || !star || star < dollar) return false;
    uint8_t cs = 0;
    for (const char* q = dollar + 1; q < star; q++) cs ^= (uint8_t)(*q);
    uint8_t hi = hexNibble(star[1]);
    uint8_t lo = star[1] ? hexNibble(star[2]) : 0xFF;
    if (hi > 0x0F || lo > 0x0F) return false;
    return cs == (uint8_t)((hi << 4) | lo);
  }

private:
  static uint8_t hexNibble(char c) {
    if (c >= '0' && c <= '9') return (uint8_t)(c - '0');
    if (c >= 'A' && c <= 'F') return (uint8_t)(10 + c - 'A');
    if (c >= 'a' && c <= 'f') return (uint8_t)(10 + c - 'a');
    return 0xFF;
  }

  static bool two(const char* p, uint8_t& out) {
    if (!p || !p[0] || !p[1]) return false;
    if (p[0] < '0' || p[0] > '9' || p[1] < '0' || p[1] > '9') return false;
    out = (uint8_t)((p[0] - '0') * 10 + (p[1] - '0'));
    return true;
  }

  static bool parseTime(const char* p, uint8_t& hh, uint8_t& mm,
                        uint8_t& ss, uint16_t& ms) {
    if (!p || strlen(p) < 6) return false;
    if (!two(p, hh) || !two(p + 2, mm) || !two(p + 4, ss)) return false;
    if (hh > 23 || mm > 59 || ss > 60) return false;
    ms = 0;
    if (p[6] == '.') ms = (uint16_t)(atof(p + 6) * 1000.0);
    return true;
  }

  static bool parseDate(const char* p, uint8_t& day, uint8_t& mon, uint16_t& yr) {
    if (!p || strlen(p) < 6) return false;
    uint8_t yy = 0;
    if (!two(p, day) || !two(p + 2, mon) || !two(p + 4, yy)) return false;
    if (day < 1 || day > 31 || mon < 1 || mon > 12) return false;
    yr = (uint16_t)(yy >= 80 ? 1900 + yy : 2000 + yy);
    return true;
  }

  // "4003.9040" with degDigits=2 -> 40.06506667
  static double parseDegrees(const char* p, uint8_t degDigits) {
    if (!p || strlen(p) < (size_t)(degDigits + 2)) return 0.0;
    char dbuf[5] = {0,0,0,0,0};
    for (uint8_t i = 0; i < degDigits; i++) dbuf[i] = p[i];
    double deg = atof(dbuf);
    double min = atof(p + degDigits);
    return deg + (min / 60.0);
  }

  char     line_[LINE_MAX];
  char     lastRaw_[LINE_MAX];   // last completed line, any sentence type
  char     lastRmc_[LINE_MAX];   // last successfully parsed RMC line
  uint8_t  lineLen_;
  bool     strict_;
  uint32_t sentences_;
  uint32_t fixes_;
  uint32_t rawSeq_;              // total completed lines seen
  RmcData  data_;
};

// --------------------------------------------------------------- storage ---
struct ClockCfg {
  uint32_t magic;
  char     ssid[SSID_MAX];
  char     pass[PASS_MAX];
  uint8_t  useSTA;
};

static ClockCfg cfg;

static void configDefaults(ClockCfg& c) {
  memset(&c, 0, sizeof(ClockCfg));
  c.magic = CFG_MAGIC;
  c.ssid[0] = '\0'; c.pass[0] = '\0'; c.useSTA = 0;
}

// --------------------------------------------------------------- globals ---
ESP8266WebServer server(80);
SoftwareSerial   gpsSerial(GPS_RX_PIN, GPS_TX_PIN);
SoftwareSerial   clkSerial(CLK_RX_PIN, CLK_TX_PIN);
GpsRmc           gps;

static bool     gpsSeen       = false;
static bool     gpsFix        = false;
static bool     timeIsSet     = false;
static uint32_t lastFixMs     = 0;
static uint32_t lastEchoed    = 0;
static uint32_t lastPushMs    = 0;
static uint32_t lastGoodTimeMs = 0;  // when the time was last confirmed by GPS or the internet
static uint32_t lastBeatMs    = 0;
static uint32_t lastRmcMs     = 0;   // 1 Hz synthetic sentence timer
static uint32_t lastStaTryMs  = 0;
static bool     staConnected  = false;

// ---------------------------------------------------------------- EEPROM ---
static void cfgLoad() {
  EEPROM.begin(sizeof(ClockCfg) + 8);
  EEPROM.get(0, cfg);
  if (cfg.magic != CFG_MAGIC) { configDefaults(cfg); EEPROM.put(0, cfg); EEPROM.commit(); }
  cfg.ssid[SSID_MAX - 1] = '\0';
  cfg.pass[PASS_MAX - 1] = '\0';
}
static void cfgSave() { cfg.magic = CFG_MAGIC; EEPROM.put(0, cfg); EEPROM.commit(); }

// ------------------------------------------------------ time -> clock board --
static void pushTime() {
#if PUSH_TIME
  if (!timeIsSet) return;
  // If the internet/GPS has not confirmed the time for 2 hours, stay silent so the
  // Uno keeps using its accurate RTC instead of this board's drifting free-running clock.
  if (millis() - lastGoodTimeMs > 7200000UL) return;
  char buf[32];
  // Panel firmware expects STIM,<utc epoch>; it applies the timezone itself.
  snprintf(buf, sizeof(buf), "STIM,%lu", (unsigned long)now());
  clkSerial.println(buf);
  Serial.print(F("sent to Uno on D1: "));   // proof the ESP is sending
  Serial.println(buf);
#endif
}

// ------------------------------------------------------------------- GPS ---
static void gpsService() {
  while (gpsSerial.available()) {
    char c = (char)gpsSerial.read();
    gpsSeen = true;
    bool gotRmc = gps.feed(c);

#if ECHO_NMEA
    if (c == '\n' && gps.rawCount() != lastEchoed) {
      lastEchoed = gps.rawCount();
  #if ECHO_ONLY_RMC
      if (gotRmc) Serial.println(gps.lastRmc());
  #else
      Serial.println(gps.lastRaw());
  #endif
    }
#endif

    if (gotRmc) {
      const RmcData& d = gps.data();
      gpsFix = d.valid;
      if (d.valid) {
        uint32_t epoch = GpsRmc::toEpochUtc(d);
        if (epoch > 1600000000UL) {           // sanity: after 2020
          setTime((time_t)epoch);             // keep UTC; the panel adds its own tz
          timeIsSet = true;
          lastFixMs = millis();
          lastGoodTimeMs = millis();
        }
      }
    }
  }
  if (gpsFix && millis() - lastFixMs > 15000UL) gpsFix = false;
}

// ------------------------------------------------- internet clock (NTP) ----
// Used when no real GPS is wired. Gives UTC, exactly like a GPS fix would.
static bool     ntpStarted  = false;
static bool     ntpOk       = false;
static uint32_t lastNtpMs   = 0;

static void ntpService() {
  if (WiFi.status() != WL_CONNECTED) return;
  if (gpsSeen && gpsFix) return;             // a GPS WITH a fix wins; no fix -> use the internet

  if (!ntpStarted) {
    configTime(0, 0, NTP_SERVER_1, NTP_SERVER_2);   // 0,0 = keep it in UTC
    ntpStarted = true;
    lastNtpMs  = millis();
    Serial.println(F("TIME: asking the internet clock (NTP)..."));
    return;
  }

  bool due = !ntpOk || (millis() - lastNtpMs > NTP_RESYNC_MS);
  if (!due) return;

  time_t t = time(nullptr);
  if ((uint32_t)t > 1600000000UL) {           // sane: after 2020
    setTime(t);                              // TimeLib now holds UTC
    lastNtpMs = millis();
    lastGoodTimeMs = millis();
    if (!ntpOk) {
      ntpOk     = true;
      timeIsSet = true;
      Serial.println(F("TIME: internet clock locked - printing sentences below"));
    }
  }
}

// Build a proper $GPRMC line from whatever time we hold, checksum and all,
// so the monitor reads the same with or without a GPS module attached.
static void printRmcFromClock() {
  char body[80];
  snprintf(body, sizeof(body),
           "GPRMC,%02d%02d%02d.00,A,,,,,0.00,0.00,%02d%02d%02d,,,A",
           hour(), minute(), second(),
           day(), month(), year() % 100);

  uint8_t cs = 0;
  for (const char* p = body; *p; p++) cs ^= (uint8_t)(*p);

  Serial.print('$');
  Serial.print(body);
  Serial.print('*');
  if (cs < 0x10) Serial.print('0');
  Serial.println(cs, HEX);
}

// ------------------------------------------------------------------ WiFi ---
// The hotspot is ALWAYS up, pinned to 192.168.4.1, whatever network we join.
// That is what makes the app address permanent.
static void startFixedAp() {
  IPAddress ip(AP_IP_A, AP_IP_B, AP_IP_C, AP_IP_D);
  IPAddress mask(255, 255, 255, 0);
  WiFi.softAPConfig(ip, ip, mask);        // address, gateway, netmask
  WiFi.softAP(AP_SSID, AP_PASS);
}

static void wifiApply() {
  // AP + STA together: hotspot for the fixed address, station for the internet.
  WiFi.mode(WIFI_AP_STA);
  startFixedAp();

  Serial.print(F("APP ADDRESS  http://"));
  Serial.print(WiFi.softAPIP());
  Serial.println(F("   (join WiFi \"" AP_SSID "\" pass \"" AP_PASS "\")"));

  if (!(cfg.useSTA && cfg.ssid[0])) {
    Serial.println(F("NO WIFI SET YET - open the app and pick a network"));
    lastStaTryMs = millis();
    return;
  }

  Serial.print(F("WIFI connecting to \""));
  Serial.print(cfg.ssid);
  Serial.println(F("\" ..."));

  WiFi.begin(cfg.ssid, cfg.pass);
  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 20000UL) delay(250);
  staConnected = (WiFi.status() == WL_CONNECTED);

  if (staConnected) {
    Serial.print(F("WIFI CONNECTED - internet time will be fetched. Also at http://"));
    Serial.println(WiFi.localIP());
    Serial.println(F("The app stays at http://192.168.4.1 as always."));
  } else {
    Serial.println(F("WIFI FAILED - wrong password, or the router is 5 GHz only"));
  }
  lastStaTryMs = millis();
}

static void wifiService() {
  bool ok = (WiFi.status() == WL_CONNECTED);
  if (ok != staConnected) {
    staConnected = ok;
    if (ok) { Serial.print(F("WIFI CONNECTED  http://")); Serial.println(WiFi.localIP()); }
    else      Serial.println(F("WIFI LOST - retrying"));
  }
  if (cfg.useSTA && cfg.ssid[0] && !ok && millis() - lastStaTryMs > 30000UL) {
    lastStaTryMs = millis();
    WiFi.begin(cfg.ssid, cfg.pass);
  }
}

// ------------------------------------------- typed commands on the monitor --
static char    monLine[128];
static uint8_t monLen = 0;

static void monStatus() {
  Serial.println(F("--- status ---"));
  Serial.print(F("stored ssid : ")); Serial.println(cfg.ssid[0] ? cfg.ssid : "(none)");
  Serial.print(F("connected   : "));
  if (WiFi.status() == WL_CONNECTED) { Serial.print(F("yes  http://")); Serial.println(WiFi.localIP()); }
  else Serial.println(F("no"));
  Serial.print(F("hotspot     : http://")); Serial.println(WiFi.softAPIP());
  Serial.print(F("gps fix     : ")); Serial.println(gpsFix ? F("yes") : F("no"));
  Serial.print(F("sentences   : ")); Serial.println(gps.rawCount());
  Serial.println(F("--------------"));
}

static void monHandle(char* line) {
  if (strncasecmp(line, "WIFI,", 5) == 0) {
    char* ssid = line + 5;
    char* pass = strchr(ssid, ',');
    if (pass) { *pass = '\0'; pass++; } else pass = (char*)"";
    if (!ssid[0]) { Serial.println(F("usage: WIFI,ssid,password")); return; }
    strncpy(cfg.ssid, ssid, SSID_MAX - 1); cfg.ssid[SSID_MAX - 1] = '\0';
    strncpy(cfg.pass, pass, PASS_MAX - 1); cfg.pass[PASS_MAX - 1] = '\0';
    cfg.useSTA = 1; cfgSave();
    Serial.print(F("saved \"")); Serial.print(cfg.ssid); Serial.println(F("\""));
    wifiApply();
  }
  else if (strncasecmp(line, "STATUS", 6) == 0) monStatus();
  else if (strncasecmp(line, "FORGET", 6) == 0) {
    cfg.ssid[0] = '\0'; cfg.pass[0] = '\0'; cfg.useSTA = 0; cfgSave();
    Serial.println(F("network erased"));
    wifiApply();
  }
  else if (strncasecmp(line, "RESET", 5) == 0) {
    configDefaults(cfg); cfgSave();
    Serial.println(F("factory reset - rebooting"));
    delay(300); ESP.restart();
  }
}

static void monService() {
  while (Serial.available()) {
    char c = (char)Serial.read();
    if (c == '\r') continue;
    if (c == '\n') { monLine[monLen] = '\0'; if (monLen) monHandle(monLine); monLen = 0; continue; }
    if (monLen < sizeof(monLine) - 1) monLine[monLen++] = c; else monLen = 0;
  }
}

// ============================================================== THE APP =====
static const char INDEX_HTML[] PROGMEM = R"HTMLDOC(<!doctype html>
<html><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<title>Clock WiFi</title>
<style>
:root{--bg:#0f1115;--card:#181b22;--line:#272b34;--fg:#e8eaf0;--dim:#8b93a5;
      --acc:#4c8dff;--ok:#2fbf71;--bad:#e5484d;--warn:#f5a524}
*{box-sizing:border-box}
body{margin:0;padding:16px;background:var(--bg);color:var(--fg);
     font:15px/1.45 system-ui,-apple-system,Segoe UI,Roboto,Arial,sans-serif;
     max-width:520px;margin-inline:auto}
h1{font-size:19px;margin:4px 0 14px;font-weight:500}
h2{font-size:15px;margin:0 0 12px;font-weight:500}
.card{background:var(--card);border:1px solid var(--line);border-radius:14px;
      padding:16px;margin-bottom:12px}
.f{display:flex;flex-direction:column;gap:6px;margin-bottom:12px}
.f>span{font-size:12px;color:var(--dim)}
input{background:#0d0f14;color:var(--fg);border:1px solid var(--line);
      border-radius:9px;padding:11px 12px;font-size:16px;width:100%}
button{background:var(--acc);color:#fff;border:0;border-radius:10px;
       padding:12px 16px;font-size:15px;font-weight:500;cursor:pointer;width:100%}
button.ghost{background:#242833;color:var(--fg)}
button:disabled{opacity:.5}
.pill{display:inline-block;font-size:12px;font-weight:500;padding:4px 10px;
      border-radius:99px;background:#242833;color:var(--dim)}
.pill.ok{background:rgba(47,191,113,.16);color:var(--ok)}
.pill.bad{background:rgba(229,72,77,.16);color:var(--bad)}
.pill.warn{background:rgba(245,165,36,.16);color:var(--warn)}
.net{display:flex;align-items:center;gap:10px;padding:13px 12px;cursor:pointer;
     border:1px solid var(--line);border-radius:10px;margin-top:8px;background:#0d0f14}
.net:active{background:#151922}
.net.sel{border-color:var(--acc);background:#141c2b}
.nm{flex:1;font-size:15px;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.bars{display:flex;align-items:flex-end;gap:2px;height:15px}
.bars i{width:3px;background:#3a3f4c;border-radius:1px}
.bars i.on{background:var(--ok)}
.lk{font-size:12px;color:var(--dim)}
.msg{font-size:14px;color:var(--dim);margin-top:12px;min-height:20px}
.msg.ok{color:var(--ok)} .msg.bad{color:var(--bad)}
.hide{display:none}
.big{font-size:15px;font-weight:500;margin-bottom:2px}
</style></head><body>

<h1>Clock WiFi setup</h1>

<div class="card">
  <div class="big" id="stTitle">Checking...</div>
  <div style="margin-top:8px"><span class="pill" id="pWifi">WiFi</span>
    <span class="pill" id="pGps" style="margin-left:6px">GPS</span></div>
</div>

<div class="card">
  <h2>Choose a network</h2>
  <button class="ghost" onclick="scan()" id="btnScan">Scan networks</button>
  <div id="list"></div>
  <div class="msg" id="mScan"></div>
</div>

<div class="card hide" id="pwCard">
  <h2>Connect to <span id="pickName"></span></h2>
  <div class="f"><span>Password</span>
    <input id="pass" type="password" placeholder="leave blank if the network is open"></div>
  <button onclick="connect()" id="btnGo">Connect</button>
  <div class="msg" id="mGo"></div>
</div>

<div class="card">
  <button class="ghost" onclick="forget()">Forget saved network</button>
  <div class="msg" id="mForget"></div>
</div>

<script>
let picked = null;
const $ = id => document.getElementById(id);
function note(id,t,c){const e=$(id);e.textContent=t;e.className='msg '+(c||'');}

function bars(rssi){
  const n = rssi >= -55 ? 4 : rssi >= -65 ? 3 : rssi >= -75 ? 2 : 1;
  let h = '<span class="bars">';
  for (let i=1;i<=4;i++) h += '<i class="'+(i<=n?'on':'')+'" style="height:'+(i*3+3)+'px"></i>';
  return h + '</span>';
}
function esc(s){return s.replace(/&/g,'&amp;').replace(/</g,'&lt;').replace(/"/g,'&quot;');}

function scan(){
  $('btnScan').disabled = true;
  note('mScan','scanning, please wait...');
  $('list').innerHTML = '';
  fetch('/api/scan').then(r=>r.json()).then(l=>{
    $('btnScan').disabled = false;
    if (!l.length){ note('mScan','no networks found - try again','bad'); return; }
    note('mScan','tap the network you want','');
    $('list').innerHTML = l.map((n,i) =>
      '<div class="net" id="n'+i+'" onclick="pick('+i+',this)">' +
        bars(n.rssi) +
        '<div class="nm">'+esc(n.ssid)+'</div>' +
        '<div class="lk">'+(n.enc?'locked':'open')+'</div>' +
      '</div>').join('');
    window.NETS = l;
  }).catch(()=>{ $('btnScan').disabled = false; note('mScan','scan failed','bad'); });
}

function pick(i, el){
  picked = window.NETS[i];
  document.querySelectorAll('.net').forEach(n=>n.classList.remove('sel'));
  el.classList.add('sel');
  $('pickName').textContent = picked.ssid;
  $('pwCard').classList.remove('hide');
  $('pass').value = '';
  note('mGo','');
  if (!picked.enc) note('mGo','open network - leave the password blank','');
  $('pwCard').scrollIntoView({behavior:'smooth'});
  $('pass').focus();
}

function connect(){
  if (!picked){ note('mGo','pick a network first','bad'); return; }
  $('btnGo').disabled = true;
  note('mGo','connecting...');
  fetch('/api/wifi', {method:'POST',
    headers:{'Content-Type':'application/x-www-form-urlencoded'},
    body:new URLSearchParams({ssid:picked.ssid, pass:$('pass').value})})
    .then(r=>r.text())
    .then(t=>{ note('mGo', t + ' - watch the WiFi badge above', 'ok'); $('btnGo').disabled=false; })
    .catch(()=>{ note('mGo','the board switched networks - reconnect your phone to your WiFi and open the new address','ok'); $('btnGo').disabled=false; });
}

function forget(){
  fetch('/api/forget').then(r=>r.text()).then(t=>note('mForget',t,'ok'));
}

function tick(){
  fetch('/api/status').then(r=>r.json()).then(s=>{
    const w = $('pWifi');
    if (s.staOk){ w.textContent = s.ssid + '  ' + s.ip; w.className='pill ok';
                  $('stTitle').textContent = 'Connected - open ' + s.ip; }
    else if (s.stored){ w.textContent = 'connecting to ' + s.stored; w.className='pill warn';
                  $('stTitle').textContent = 'Connecting...'; }
    else { w.textContent = 'hotspot ' + s.apIp; w.className='pill warn';
                  $('stTitle').textContent = 'No network chosen yet'; }

    const g = $('pGps');
    g.textContent = s.gpsFix ? 'GPS fix' : (s.gpsSeen ? 'GPS searching' : '');
    g.className = 'pill ' + (s.gpsFix ? 'ok' : (s.gpsSeen ? 'warn' : 'bad'));
  }).catch(()=>{});
}
tick(); setInterval(tick, 2000);
</script>
</body></html>)HTMLDOC";

// -------------------------------------------------------------- handlers ---
static void handleRoot() {
  server.sendHeader(F("Cache-Control"), F("no-store"));
  server.send_P(200, PSTR("text/html; charset=utf-8"), INDEX_HTML);
}

static void handleStatusJson() {
  String j; j.reserve(300);
  j += F("{\"staOk\":");   j += (WiFi.status() == WL_CONNECTED ? 1 : 0);
  j += F(",\"ssid\":\"");  j += WiFi.SSID();                 j += F("\"");
  j += F(",\"stored\":\"");j += cfg.ssid;                    j += F("\"");
  j += F(",\"ip\":\"");    j += WiFi.localIP().toString();   j += F("\"");
  j += F(",\"apIp\":\"");  j += WiFi.softAPIP().toString();  j += F("\"");
  j += F(",\"gpsSeen\":"); j += (gpsSeen ? 1 : 0);
  j += F(",\"gpsFix\":");  j += (gpsFix ? 1 : 0);
  j += F(",\"rmc\":");     j += gps.rawCount();
  j += F(",\"ntpOk\":");   j += (ntpOk ? 1 : 0);
  j += F(",\"timeSet\":"); j += (timeIsSet ? 1 : 0);
  j += F("}");
  server.send(200, F("application/json"), j);
}

static void handleScan() {
  int n = WiFi.scanNetworks();
  String j = "[";
  int shown = 0;
  for (int i = 0; i < n && shown < 25; i++) {
    String s = WiFi.SSID(i);
    if (s.length() == 0) continue;                 // skip hidden networks
    if (shown) j += ',';
    s.replace("\\", "\\\\");
    s.replace("\"", "\\\"");
    j += F("{\"ssid\":\""); j += s;
    j += F("\",\"rssi\":"); j += WiFi.RSSI(i);
    j += F(",\"enc\":");    j += (WiFi.encryptionType(i) == ENC_TYPE_NONE ? 0 : 1);
    j += '}';
    shown++;
  }
  j += ']';
  WiFi.scanDelete();
  server.send(200, F("application/json"), j);
}

static void handleSaveWifi() {
  if (!server.hasArg("ssid") || server.arg("ssid").length() == 0) {
    server.send(200, F("text/plain"), F("no network chosen"));
    return;
  }
  String s = server.arg("ssid");
  String p = server.hasArg("pass") ? server.arg("pass") : String("");
  strncpy(cfg.ssid, s.c_str(), SSID_MAX - 1); cfg.ssid[SSID_MAX - 1] = '\0';
  strncpy(cfg.pass, p.c_str(), PASS_MAX - 1); cfg.pass[PASS_MAX - 1] = '\0';
  cfg.useSTA = 1;
  cfgSave();

  server.send(200, F("text/plain"), String(F("Saved ")) + cfg.ssid);
  delay(200);
  wifiApply();
}

static void handleForget() {
  cfg.ssid[0] = '\0'; cfg.pass[0] = '\0'; cfg.useSTA = 0;
  cfgSave();
  server.send(200, F("text/plain"), F("Saved network erased"));
  delay(200);
  wifiApply();
}

static void handleNotFound() {
  server.sendHeader(F("Location"), F("/"), true);
  server.send(302, F("text/plain"), "");
}

// ------------------------------------------------------------------ setup --
void setup() {
  Serial.begin(MONITOR_BAUD);
  delay(400);
  gpsSerial.begin(GPS_BAUD);
  clkSerial.begin(CLK_BAUD);

  cfgLoad();

  Serial.println();
  Serial.println(F("=== ESP8266 clock - WiFi setup app ==="));
  Serial.println(F("monitor commands: WIFI,ssid,password   STATUS   FORGET   RESET"));

  wifiApply();

  if (MDNS.begin(MDNS_NAME)) MDNS.addService("http", "tcp", 80);

  server.on("/",           HTTP_GET,  handleRoot);
  server.on("/api/status", HTTP_GET,  handleStatusJson);
  server.on("/api/scan",   HTTP_GET,  handleScan);
  server.on("/api/forget", HTTP_GET,  handleForget);
  server.on("/api/wifi",   HTTP_POST, handleSaveWifi);
  server.onNotFound(handleNotFound);
  server.begin();
}

// ------------------------------------------------------------------- loop --
void loop() {
  gpsService();
  server.handleClient();
  MDNS.update();
  monService();
  wifiService();
  ntpService();

  if (millis() - lastPushMs > 1000UL) {      // keep the clock board in step
    lastPushMs = millis();
    pushTime();
  }

  // Once we have internet time and no real GPS, print a sentence every second
  // so the monitor looks exactly as it would with a GPS module attached.
  if (!gpsSeen && timeIsSet && millis() - lastRmcMs >= 1000UL) {
    lastRmcMs = millis();
    printRmcFromClock();
  }

  // Status line. Repeats every 2 s for the first 20 s so you never need RST,
  // then only while something still needs your attention.
  const uint32_t ANNOUNCE_MS = 20000UL;
  bool announcing = (millis() < ANNOUNCE_MS);
  uint32_t every  = announcing ? 2000UL : 5000UL;
  bool waiting    = !timeIsSet;               // no time from GPS or internet yet

  if (millis() - lastBeatMs > every && (announcing || waiting)) {
    lastBeatMs = millis();
    Serial.print(F("[clock  up "));
    Serial.print(millis() / 1000);
    Serial.print(F("s]  app: http://192.168.4.1  |  wifi: "));
    if (WiFi.status() == WL_CONNECTED)  Serial.print(cfg.ssid);
    else if (cfg.ssid[0])               Serial.print(F("connecting"));
    else                                Serial.print(F("not chosen - open the app"));

    Serial.print(F("  |  time: "));
    if (gpsSeen && gps.rawCount() == 0) Serial.println(F("GPS garbled - try GPS_BAUD 4800 / 38400"));
    else if (gpsFix)                    Serial.println(F("from GPS module"));
    else if (gpsSeen)                   Serial.println(F("GPS searching for satellites"));
    else if (ntpOk)                     Serial.println(F("from internet"));
    else if (WiFi.status() == WL_CONNECTED) Serial.println(F("fetching from internet..."));
    else                                Serial.println(F("waiting for wifi"));
  }

  yield();
}
