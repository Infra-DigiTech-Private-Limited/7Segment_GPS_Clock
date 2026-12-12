#include <Arduino.h>
#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>

// ================================================================
// ESP8266 timer app - COUNTDOWN + COUNT UP on ONE page
// HARDWARE UART0 ONLY
// ================================================================
// UART wiring:
//   ESP8266 TX0 / GPIO1  --->  Main controller (UNO) RX  (chip pin 2)
//   GND                  --->  GND
//
// One-way ESP8266 -> controller, so only TX0 + GND are required.
// Do NOT use SoftwareSerial or any other GPIO for UART.
//
// IMPORTANT:
// UART0 is also the ESP8266 programming/USB serial port. This sketch
// intentionally prints NO debug messages to Serial because they would be
// delivered to the controller as data.
//
// COMMANDS SENT (9600 baud, one per line):
//   #C,HHMMSS     set COUNTDOWN value   (hours up to 99)
//   #U,HHMMSS     set COUNT UP TARGET: board counts 00:00:00 -> target, then stops
//                 (000000 = no target, counts to 99:59:59)
//   #G            START (continues after a pause)
//   #P            PAUSE
//   #R            RESET back to the value that was set
//
// The timer runs inside the controller, so it keeps going even if the
// phone leaves this WiFi.
//
// USE:
//   1. Join WiFi  DTTIMER04  password IDPL@101$
//   2. Open 192.168.4.1
//   3. Pick COUNTDOWN or COUNT UP, type Hours / Mins / Secs, press SET.
//      Then START / PAUSE / RESET. The page never reloads.
// ================================================================

static const char AP_SSID[] = "DTTIMER04";
static const char AP_PASSWORD[] = "IDPL@101$";
static const uint32_t LINK_BAUD = 9600UL;

ESP8266WebServer server(80);

bool    modeUp = false;                // page opens on the timer used last
uint8_t cdH = 0, cdM = 10, cdS = 0;    // last countdown value that was set
uint8_t upH = 0, upM = 2,  upS = 0;    // last count up TARGET that was set
char    lastAction[56] = "";           // shown under the buttons

void sendCommand(const String &command) {
  Serial.print('\n');          // clears any half-received line on the controller
  Serial.println(command);     // Hardware UART0 TX pin (GPIO1)
  Serial.flush();
}

// answer a button press: plain text, the page shows it. A leading '!' = error.
void reply(const char *msg) {
  const char *shown = (msg[0] == '!') ? msg + 1 : msg;
  snprintf(lastAction, sizeof(lastAction), "%s", shown);
  server.sendHeader(F("Cache-Control"), F("no-store"));
  server.send(200, F("text/plain; charset=utf-8"), msg);
}

uint32_t readNumber(const char *name, uint32_t maxValue) {
  if (!server.hasArg(name)) return 0;
  String value = server.arg(name);
  value.trim();
  if (!value.length()) return 0;

  char *endPtr = nullptr;
  unsigned long parsed = strtoul(value.c_str(), &endPtr, 10);
  if (endPtr == value.c_str() || *endPtr != '\0') return 0;
  if (parsed > maxValue) parsed = maxValue;
  return (uint32_t)parsed;
}

// ---------------------------------------------------------------- page ----
const char PAGE_HTML[] PROGMEM = R"HTML(<!doctype html>
<html><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,maximum-scale=1">
<title>Digitech Timer</title>
<style>
:root{--acc:#2f8cff}
*{box-sizing:border-box;-webkit-tap-highlight-color:transparent}
body{margin:0;background:#0a111d;color:#e9eef7;font-family:system-ui,-apple-system,Segoe UI,Roboto,Arial,sans-serif}
main{max-width:420px;margin:0 auto;padding:14px}
.card{background:linear-gradient(180deg,#172338,#121c2d);border:1px solid #27405f;border-radius:20px;padding:16px;box-shadow:0 10px 30px rgba(0,0,0,.35)}
.top{display:flex;justify-content:space-between;align-items:center;margin-bottom:14px}
.ttl{font-size:19px;font-weight:700;letter-spacing:.3px}
.sub{font-size:11px;color:#8fa3bd;margin-top:2px}
.chip{font-size:11px;font-weight:700;color:var(--acc);border:1px solid var(--acc);border-radius:99px;padding:4px 10px}
.seg{display:grid;grid-template-columns:1fr 1fr;background:#0b1523;border-radius:12px;padding:4px;margin-bottom:12px}
.seg button{border:0;background:transparent;color:#8fa3bd;font-weight:700;font-size:13px;padding:11px 0;border-radius:9px;letter-spacing:.4px}
.seg button.on{background:var(--acc);color:#fff}
.panel{display:flex;align-items:flex-start;gap:2px;background:#0b1523;border:1px solid #243a57;border-radius:14px;padding:14px 8px 10px;margin-bottom:12px}
.cell{flex:1;min-width:0;text-align:center}
.cell input{width:100%;background:transparent;border:0;outline:0;color:#fff;font:700 40px/1.1 ui-monospace,Menlo,Consolas,monospace;text-align:center;padding:0}
.cell input:focus{color:var(--acc)}
.cell label{display:block;font-size:10px;letter-spacing:1.5px;color:#6f86a3;margin-top:2px}
.sep{font:700 34px/1.2 ui-monospace,Menlo,Consolas,monospace;color:#3a5373}
button{font-family:inherit;cursor:pointer}
.set{width:100%;border:0;border-radius:12px;background:var(--acc);color:#fff;font-weight:700;font-size:15px;padding:14px;letter-spacing:.5px;margin-bottom:10px}
.ctl{display:grid;grid-template-columns:repeat(3,1fr);gap:8px}
.ctl button{border:0;border-radius:12px;color:#fff;font-weight:700;font-size:13px;padding:14px 4px}
.go{background:#1b7f4f}.ps{background:#a8741f}.rs{background:#3b4d66}
.set:active,.ctl button:active{transform:scale(.97);filter:brightness(1.15)}
.msg{margin-top:12px;min-height:18px;text-align:center;font-size:13px;color:#8fa3bd}
.msg.ok{color:#3fd08a}.msg.bad{color:#ff6b6b}
.foot{text-align:center;font-size:11px;color:#6f86a3;margin-top:12px;line-height:1.6}
.foot b{color:#9db2cc}
</style></head>
<body><main>
<div class="card">
 <div class="top"><div><div class="ttl">Digitech Timer</div><div class="sub">Mfd by: Infra Digitech Pvt Ltd</div></div><div class="chip">DTTIMER04</div></div>
 <div class="seg"><button id="t0" onclick="tab(0)">COUNTDOWN</button><button id="t1" onclick="tab(1)">COUNT UP</button></div>
 <div class="panel">
  <div class="cell"><input id="f0" inputmode="numeric" maxlength="2" onfocus="this.select()" onblur="fix()"><label>HRS</label></div>
  <span class="sep">:</span>
  <div class="cell"><input id="f1" inputmode="numeric" maxlength="2" onfocus="this.select()" onblur="fix()"><label>MIN</label></div>
  <span class="sep">:</span>
  <div class="cell"><input id="f2" inputmode="numeric" maxlength="2" onfocus="this.select()" onblur="fix()"><label>SEC</label></div>
 </div>
 <button class="set" id="setb" onclick="setIt()">SET COUNTDOWN</button>
 <div class="ctl">
  <button class="go" onclick="call('/start')">&#9654; START</button>
  <button class="ps" onclick="call('/pause')">&#10074;&#10074; PAUSE</button>
  <button class="rs" onclick="call('/reset')">&#8634; RESET</button>
 </div>
 <div class="msg" id="msg">Ready</div>
</div>
<div class="foot">Wi-Fi <b>DTTIMER04</b> &middot; Password <b>IDPL@101$</b> &middot; <b>192.168.4.1</b></div>
</main>
)HTML";

const char PAGE_JS[] PROGMEM = R"HTML(<script>
var $=function(i){return document.getElementById(i)},mx=[99,59,59],mode=S.m,v=[S.cd,S.up];
function p2(n){return(n<10?'0':'')+n}
function rd(){var r=[],i,n;for(i=0;i<3;i++){n=parseInt($('f'+i).value,10);if(isNaN(n)||n<0)n=0;if(n>mx[i])n=mx[i];r.push(n)}return r}
function fix(){var r=rd();for(var i=0;i<3;i++)$('f'+i).value=p2(r[i]);v[mode]=r}
function draw(){
 for(var i=0;i<3;i++)$('f'+i).value=p2(v[mode][i]);
 document.documentElement.style.setProperty('--acc',mode?'#9b72f2':'#2f8cff');
 $('t0').className=mode?'':'on';$('t1').className=mode?'on':'';
 $('setb').textContent=mode?'SET COUNT UP TARGET':'SET COUNTDOWN'}
function tab(m){fix();mode=m;draw()}
function say(t,c){var e=$('msg');e.textContent=t;e.className='msg '+c}
function call(u){
 fetch(u).then(function(r){return r.text()}).then(function(t){
  if(t.charAt(0)=='!')say(t.slice(1),'bad');else say(t,'ok')
 }).catch(function(){say('No connection to the timer','bad')})}
function setIt(){fix();var r=v[mode];call((mode?'/up':'/cd')+'?h='+r[0]+'&m='+r[1]+'&s='+r[2])}
draw();if(S.t)say(S.t,'ok');
</script></body></html>
)HTML";

void handleRoot() {
  server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server.sendHeader(F("Cache-Control"), F("no-store"));
  server.send(200, F("text/html; charset=utf-8"), "");
  server.sendContent_P(PAGE_HTML);

  char d[200];                                   // values the page starts with
  snprintf(d, sizeof(d),
           "<script>var S={m:%u,cd:[%u,%u,%u],up:[%u,%u,%u],t:\"%s\"};</script>\n",
           modeUp ? 1u : 0u, cdH, cdM, cdS, upH, upM, upS, lastAction);
  server.sendContent(d);

  server.sendContent_P(PAGE_JS);
  server.sendContent("");
}

// ---- countdown ----
void handleCountdownSet() {
  uint32_t hours = readNumber("h", 99UL);
  uint32_t mins  = readNumber("m", 59UL);
  uint32_t secs  = readNumber("s", 59UL);

  if (hours == 0 && mins == 0 && secs == 0) {
    reply("!Countdown must be more than 00:00:00");
    return;
  }

  char cmd[16];
  snprintf(cmd, sizeof(cmd), "#C,%02u%02u%02u", (unsigned)hours, (unsigned)mins, (unsigned)secs);
  sendCommand(String(cmd));

  cdH = (uint8_t)hours; cdM = (uint8_t)mins; cdS = (uint8_t)secs;
  modeUp = false;
  char m[56];
  snprintf(m, sizeof(m), "Countdown set %02u:%02u:%02u - press START", cdH, cdM, cdS);
  reply(m);
}

// ---- count up ----
void handleCountUpSet() {
  uint32_t hours = readNumber("h", 99UL);
  uint32_t mins  = readNumber("m", 59UL);
  uint32_t secs  = readNumber("s", 59UL);

  char cmd[16];
  snprintf(cmd, sizeof(cmd), "#U,%02u%02u%02u", (unsigned)hours, (unsigned)mins, (unsigned)secs);
  sendCommand(String(cmd));

  upH = (uint8_t)hours; upM = (uint8_t)mins; upS = (uint8_t)secs;
  modeUp = true;
  char m[56];
  if (hours == 0 && mins == 0 && secs == 0)
    snprintf(m, sizeof(m), "Count up, no target - press START");
  else
    snprintf(m, sizeof(m), "Count up to %02u:%02u:%02u - press START", upH, upM, upS);
  reply(m);
}

// ---- controls ----
void handleStart() { sendCommand(String("#G")); reply("Started"); }
void handlePause() { sendCommand(String("#P")); reply("Paused"); }
void handleReset() { sendCommand(String("#R")); reply("Reset to the set value"); }

void setup() {
  // UART0 hardware serial: TX0=GPIO1, RX0=GPIO3
  Serial.begin(LINK_BAUD);
  Serial.setDebugOutput(false);

  WiFi.persistent(false);
  WiFi.mode(WIFI_AP);
  WiFi.softAPConfig(IPAddress(192,168,4,1), IPAddress(192,168,4,1), IPAddress(255,255,255,0));
  WiFi.softAP(AP_SSID, AP_PASSWORD);

  server.on("/",      HTTP_GET, handleRoot);
  server.on("/cd",    HTTP_GET, handleCountdownSet);
  server.on("/up",    HTTP_GET, handleCountUpSet);
  server.on("/start", HTTP_GET, handleStart);
  server.on("/pause", HTTP_GET, handlePause);
  server.on("/reset", HTTP_GET, handleReset);
  server.onNotFound([]() {
    server.sendHeader(F("Location"), F("/"), true);
    server.send(302, F("text/plain"), "");
  });
  server.begin();
}

void loop() {
  server.handleClient();
  yield();
}
