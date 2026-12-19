#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <Fonts/FreeSans9pt7b.h>
#include <math.h>
#include <time.h>
#include <vector>
#include <FS.h>
#include <LittleFS.h>

// Wi-Fi Credentials
const char* ssid     = "yourrssid";
const char* password = "passwordddd";

// OLED Setup (128x64)
#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, -1);

ESP8266WebServer server(80);

// App States (0: Clock, 1: Stopwatch, 2: Pomodoro, 3: Marquee, 4: Image/GIF, 5: Todo, 6: Animation)
int activeMode = 0;

// Stopwatch Variables
bool swRunning = false;
unsigned long swStartMillis = 0;
unsigned long swElapsedSeconds = 0;

// ---------------- SETTINGS (saved to /settings.txt as key=value lines) ----------------
#define NUM_FACES 5            // 0 Classic, 1 Big Time, 2 Analog, 3 Binary, 4 Calendar
#define MAX_MSGS 10
#define DEFAULT_MSG "Welcome to deskbot!"

int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

String cleanText(String t, int maxLen) {
  t.replace("\r", " ");
  t.replace("\n", " ");
  t.trim();
  if ((int)t.length() > maxLen) t = t.substring(0, maxLen);
  return t;
}

struct Settings {
  String deviceName = "Deskbot";
  String bootText   = "Hello!";
  // look & behaviour
  int lastMode = 0, rememberMode = 1;
  int face = 0, faceRotateSec = 0;            // faceRotateSec 0 = no auto-rotate
  int brightness = 255, flip = 0, invert = 0;
  // time
  int tzMin = 330, dst = 0, use24h = 1, dateFmt = 0;   // tzMin = minutes from UTC (330 = IST)
  // pomodoro
  int pomoWork = 25, pomoShort = 5, pomoLong = 15, pomoRounds = 4, pomoAuto = 1;
  // marquee
  int mqSpeed = 3, mqSize = 1;
  // night mode
  int nightSched = 0, nightStart = 1320, nightEnd = 420;   // minutes after midnight (22:00 -> 07:00)
  int nightAction = 0, nightBright = 5, idleMin = 0;       // action 0 = dim, 1 = screen off
};
Settings cfg;

String currentAnimation = "Stars";
std::vector<String> marqueeMsgs;
int mqIdx = 0;
float mqX = 128;
unsigned long mqLast = 0;

bool settingsDirty = false;
unsigned long dirtyAt = 0;
unsigned long lastActivity = 0;
bool displayIsOff = false;
int curContrast = -1;
bool curInv = false;
unsigned long alertUntil = 0;

// Every numeric setting lives in this table: name, where it is stored, allowed range.
// Add a row here and it is automatically saved, exported/imported and sent to the dashboard.
struct IntKey { const char* key; int* ptr; int lo; int hi; };
const IntKey INT_KEYS[] = {
  {"lastMode", &cfg.lastMode, 0, 6},
  {"rememberMode", &cfg.rememberMode, 0, 1},
  {"face", &cfg.face, 0, NUM_FACES - 1},
  {"faceRotateSec", &cfg.faceRotateSec, 0, 3600},
  {"brightness", &cfg.brightness, 0, 255},
  {"flip", &cfg.flip, 0, 1},
  {"invert", &cfg.invert, 0, 1},
  {"tzMin", &cfg.tzMin, -720, 840},
  {"dst", &cfg.dst, 0, 1},
  {"use24h", &cfg.use24h, 0, 1},
  {"dateFmt", &cfg.dateFmt, 0, 2},
  {"pomoWork", &cfg.pomoWork, 1, 99},
  {"pomoShort", &cfg.pomoShort, 1, 60},
  {"pomoLong", &cfg.pomoLong, 1, 99},
  {"pomoRounds", &cfg.pomoRounds, 1, 8},
  {"pomoAuto", &cfg.pomoAuto, 0, 1},
  {"mqSpeed", &cfg.mqSpeed, 1, 10},
  {"mqSize", &cfg.mqSize, 1, 3},
  {"nightSched", &cfg.nightSched, 0, 1},
  {"nightStart", &cfg.nightStart, 0, 1439},
  {"nightEnd", &cfg.nightEnd, 0, 1439},
  {"nightAction", &cfg.nightAction, 0, 1},
  {"nightBright", &cfg.nightBright, 0, 255},
  {"idleMin", &cfg.idleMin, 0, 1440}
};
const int N_INT_KEYS = sizeof(INT_KEYS) / sizeof(INT_KEYS[0]);

bool applySetting(const String &k, const String &v) {
  for (int i = 0; i < N_INT_KEYS; i++) {
    if (k == INT_KEYS[i].key) {
      *INT_KEYS[i].ptr = clampi((int)v.toInt(), INT_KEYS[i].lo, INT_KEYS[i].hi);
      return true;
    }
  }
  if (k == "deviceName") {
    cfg.deviceName = cleanText(v, 24);
    if (!cfg.deviceName.length()) cfg.deviceName = "ESP8266 IoT Hub";
    return true;
  }
  if (k == "bootText") { cfg.bootText = cleanText(v, 21); return true; }
  if (k == "anim") {
    if (v == "Stars" || v == "Moon" || v == "DaySky" || v == "LofiGarden") currentAnimation = v;
    return true;
  }
  return false;
}

String settingsText() {
  String s;
  s += "deviceName=" + cfg.deviceName + "\n";
  s += "bootText=" + cfg.bootText + "\n";
  s += "anim=" + currentAnimation + "\n";
  for (int i = 0; i < N_INT_KEYS; i++) s += String(INT_KEYS[i].key) + "=" + String(*INT_KEYS[i].ptr) + "\n";
  for (size_t i = 0; i < marqueeMsgs.size(); i++) s += "msg=" + marqueeMsgs[i] + "\n";
  return s;
}

void parseSettings(const String &text) {
  bool gotMsg = false;
  int pos = 0;
  while (pos < (int)text.length()) {
    int nl = text.indexOf('\n', pos);
    if (nl < 0) nl = text.length();
    String line = text.substring(pos, nl);
    pos = nl + 1;
    line.trim();
    int eq = line.indexOf('=');
    if (eq <= 0) continue;
    String k = line.substring(0, eq), v = line.substring(eq + 1);
    if (k == "msg") {
      if (!gotMsg) { marqueeMsgs.clear(); gotMsg = true; }
      String m = cleanText(v, 100);
      if (m.length() && marqueeMsgs.size() < MAX_MSGS) marqueeMsgs.push_back(m);
    } else {
      applySetting(k, v);
    }
  }
  if (marqueeMsgs.empty()) marqueeMsgs.push_back(DEFAULT_MSG);
}

void saveSettings() {
  settingsDirty = false;
  File f = LittleFS.open("/settings.txt", "w");
  if (f) { f.print(settingsText()); f.close(); }
}

void markDirty() { settingsDirty = true; dirtyAt = millis(); }   // saved ~3 s later (saves flash wear)

void loadSettings() {
  File f = LittleFS.open("/settings.txt", "r");
  if (f) {
    String t = f.readString();
    f.close();
    parseSettings(t);
  } else {
    File g = LittleFS.open("/face.txt", "r");   // migrate the face saved by the previous version
    if (g) { cfg.face = clampi((int)g.parseInt(), 0, NUM_FACES - 1); g.close(); }
  }
  if (marqueeMsgs.empty()) marqueeMsgs.push_back(DEFAULT_MSG);
}

// ---------------- POMODORO ----------------
enum { PH_WORK = 0, PH_SHORT = 1, PH_LONG = 2 };
int pomoPhase = PH_WORK;
bool pomoActive = false;            // a session has been started (running or paused)
bool pomoRunning = false;
unsigned long pomoEndMs = 0, pomoRemainMs = 0;
int pomoDone = 0;                   // focus sessions completed
int pomoRound = 0;                  // focus sessions finished in the current cycle

unsigned long pomoPhaseMs(int ph) {
  int mins = (ph == PH_WORK) ? cfg.pomoWork : (ph == PH_SHORT ? cfg.pomoShort : cfg.pomoLong);
  return (unsigned long)mins * 60000UL;
}

unsigned long pomoRemaining() {
  if (!pomoActive) return pomoPhaseMs(PH_WORK);
  if (!pomoRunning) return pomoRemainMs;
  long d = (long)(pomoEndMs - millis());
  return d > 0 ? (unsigned long)d : 0;
}

void pomoStart() {   // start, or resume when paused
  if (!pomoActive) {
    pomoPhase = PH_WORK;
    pomoRemainMs = pomoPhaseMs(PH_WORK);
    pomoActive = true;
  }
  if (!pomoRunning) {
    pomoRunning = true;
    pomoEndMs = millis() + pomoRemainMs;
  }
}

void pomoPause() {
  if (pomoRunning) { pomoRemainMs = pomoRemaining(); pomoRunning = false; }
}

void pomoReset() {
  pomoActive = false; pomoRunning = false;
  pomoPhase = PH_WORK; pomoRound = 0; pomoDone = 0;
}

// counted = a finished focus session (not a skip); byTimer = the countdown reached zero
void pomoAdvance(bool counted, bool byTimer) {
  if (pomoPhase == PH_WORK) {
    if (counted) { pomoDone++; pomoRound++; }
    if (pomoRound >= cfg.pomoRounds) { pomoPhase = PH_LONG; pomoRound = 0; }
    else pomoPhase = PH_SHORT;
  } else {
    pomoPhase = PH_WORK;
  }
  pomoRemainMs = pomoPhaseMs(pomoPhase);
  if (byTimer) alertUntil = millis() + 4000;   // blink the screen
  if (byTimer && !cfg.pomoAuto) pomoRunning = false;
  else if (pomoRunning || byTimer) { pomoRunning = true; pomoEndMs = millis() + pomoRemainMs; }
}

void pomoTick() {
  if (pomoRunning && (long)(millis() - pomoEndMs) >= 0) pomoAdvance(true, true);
}

// ---------------- DISPLAY SETTINGS + NIGHT MODE ----------------
void wake() { lastActivity = millis(); }

void applyDisplaySettings() {
  display.setRotation(cfg.flip ? 2 : 0);
  display.invertDisplay(cfg.invert != 0);
  curInv = (cfg.invert != 0);
  curContrast = -1;   // forces the brightness to be re-sent
}

// Local time = UTC + timezone offset (+1 h if DST is ticked)
time_t localNow() { return time(nullptr) + (long)(cfg.tzMin + (cfg.dst ? 60 : 0)) * 60L; }

bool inNightWindow() {
  if (!cfg.nightSched) return false;
  if (time(nullptr) < 100000) return false;   // clock not synced yet
  time_t ln = localNow();
  int mins = (int)((ln % 86400) / 60);
  int s = cfg.nightStart, e = cfg.nightEnd;
  if (s == e) return false;
  return (s < e) ? (mins >= s && mins < e) : (mins >= s || mins < e);
}

void updateNight() {
  unsigned long idleFor = millis() - lastActivity;
  bool idle   = cfg.idleMin > 0 && idleFor > (unsigned long)cfg.idleMin * 60000UL;
  bool sched  = inNightWindow() && idleFor > 60000UL;   // dashboard use wakes the screen for 1 minute
  bool alert  = millis() < alertUntil;
  bool night  = (idle || sched) && !alert;
  bool wantOff = night && cfg.nightAction == 1;
  int target = night ? cfg.nightBright : cfg.brightness;

  if (wantOff != displayIsOff) {
    display.ssd1306_command(wantOff ? SSD1306_DISPLAYOFF : SSD1306_DISPLAYON);
    displayIsOff = wantOff;
  }
  if (!wantOff && target != curContrast) {
    display.ssd1306_command(SSD1306_SETCONTRAST);
    display.ssd1306_command(target);
    curContrast = target;
  }
}

// ---------------- TO-DO LIST (saved to flash) ----------------
struct Todo { String text; bool done; };
std::vector<Todo> todoList;
#define MAX_TODOS 30

void saveTodos() {
  File f = LittleFS.open("/todos.txt", "w");
  if (!f) return;
  for (size_t i = 0; i < todoList.size(); i++) {
    f.print(todoList[i].done ? '1' : '0');
    f.print('|');
    f.println(todoList[i].text);
  }
  f.close();
}

void loadTodos() {
  File f = LittleFS.open("/todos.txt", "r");
  if (!f) {   // first boot: seed two example tasks
    todoList.push_back({"Check build", false});
    todoList.push_back({"Fix wiring", false});
    return;
  }
  while (f.available() && todoList.size() < MAX_TODOS) {
    String line = f.readStringUntil('\n');
    line.trim();
    if (line.length() < 2 || line[1] != '|') continue;
    todoList.push_back({line.substring(2), line[0] == '1'});
  }
  f.close();
}

// ---------------- WATCH FACES ----------------
const char* DAY_FULL[] = {"SUNDAY", "MONDAY", "TUESDAY", "WEDNESDAY", "THURSDAY", "FRIDAY", "SATURDAY"};
const char* DAY_ABBR[] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
const char* MON_ABBR[] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};

// Centre text inside [areaX, areaX+areaW]. y = top for the default font, baseline for custom fonts.
void printCenteredIn(const String &s, int y, int areaX, int areaW) {
  int16_t x1, y1;
  uint16_t w, h;
  display.getTextBounds(s, 0, y, &x1, &y1, &w, &h);
  display.setCursor(areaX + (areaW - (int)w) / 2 - x1, y);
  display.print(s);
}

void printCentered(const String &s, int y) { printCenteredIn(s, y, 0, 128); }

void fmtDate(char *out, const struct tm &t) {
  if (cfg.dateFmt == 1)      sprintf(out, "%02d/%02d/%04d", t.tm_mon + 1, t.tm_mday, t.tm_year + 1900);
  else if (cfg.dateFmt == 2) sprintf(out, "%04d-%02d-%02d", t.tm_year + 1900, t.tm_mon + 1, t.tm_mday);
  else                       sprintf(out, "%02d/%02d/%04d", t.tm_mday, t.tm_mon + 1, t.tm_year + 1900);
}

int shownFace() {
  if (cfg.faceRotateSec <= 0) return cfg.face;
  return (int)((millis() / ((unsigned long)cfg.faceRotateSec * 1000UL)) % NUM_FACES);
}

void drawWatchFace() {
  display.setFont(NULL);
  if (time(nullptr) < 100000) {   // NTP not synced yet
    display.setTextSize(1);
    printCentered("Syncing time...", 28);
    return;
  }
  time_t ln = localNow();
  struct tm t = *gmtime(&ln);
  int H = t.tm_hour, M = t.tm_min, S = t.tm_sec;
  int Hd = cfg.use24h ? H : ((H % 12 == 0) ? 12 : H % 12);   // hour as shown
  const char* ampm = (H >= 12) ? "PM" : "AM";
  char timeStr[9], dateStr[12], buf[8];
  sprintf(timeStr, "%02d:%02d:%02d", Hd, M, S);
  fmtDate(dateStr, t);

  switch (shownFace()) {
    default:
    case 0: {   // Classic: day name, seconds clock, larger date
      display.setTextSize(1);
      printCentered(DAY_FULL[t.tm_wday], 2);
      if (!cfg.use24h) { display.setCursor(114, 2); display.print(ampm); }
      display.setTextSize(2);
      printCentered(timeStr, 16);
      display.setFont(&FreeSans9pt7b);   // date is a bit bigger than the small font
      display.setTextSize(1);
      printCentered(dateStr, 55);
      display.setFont(NULL);
      break;
    }
    case 1: {   // Big Time: huge HH:MM, blinking colon, seconds bar
      sprintf(buf, "%02d%c%02d", Hd, (S % 2 == 0) ? ':' : ' ', M);
      display.setTextSize(4);
      printCentered(buf, 4);
      display.drawRect(4, 42, 120, 5, SSD1306_WHITE);
      display.fillRect(4, 42, (S * 120) / 59, 5, SSD1306_WHITE);
      display.setTextSize(1);
      printCentered(String(DAY_ABBR[t.tm_wday]) + "  " + dateStr, 53);
      if (!cfg.use24h) { display.setCursor(114, 53); display.print(ampm); }
      break;
    }
    case 2: {   // Analog dial with day + date panel
      const int cx = 32, cy = 32;
      const float RAD = 0.0174533f;
      auto hand = [&](float a, int len, int ox, int oy) {
        display.drawLine(cx + ox, cy + oy,
                         cx + ox + (int)lround(sin(a) * len),
                         cy + oy - (int)lround(cos(a) * len), SSD1306_WHITE);
      };
      display.drawCircle(cx, cy, 31, SSD1306_WHITE);
      for (int i = 0; i < 12; i++) {
        float a = i * 30 * RAD;
        int r1 = (i % 3 == 0) ? 24 : 27;
        display.drawLine(cx + (int)lround(sin(a) * r1), cy - (int)lround(cos(a) * r1),
                         cx + (int)lround(sin(a) * 30), cy - (int)lround(cos(a) * 30), SSD1306_WHITE);
      }
      float aS = S * 6 * RAD;
      float aM = (M * 6 + S * 0.1f) * RAD;
      float aH = ((H % 12) * 30 + M * 0.5f) * RAD;
      hand(aH, 15, 0, 0); hand(aH, 15, 1, 0); hand(aH, 15, 0, 1);   // hour: short + thick
      hand(aM, 23, 0, 0); hand(aM, 23, 1, 0);                        // minute: long + medium
      hand(aS, 27, 0, 0);                                            // second: long + thin
      display.fillCircle(cx, cy, 2, SSD1306_WHITE);

      display.setTextSize(2);
      printCenteredIn(DAY_ABBR[t.tm_wday], 6, 66, 62);
      sprintf(buf, "%02d", t.tm_mday);
      display.setTextSize(3);
      printCenteredIn(buf, 26, 66, 62);
      sprintf(buf, "%04d", t.tm_year + 1900);
      display.setTextSize(1);
      printCenteredIn(String(MON_ABBR[t.tm_mon]) + " " + buf, 54, 66, 62);
      break;
    }
    case 3: {   // Binary (BCD) clock
      int digits[6] = {Hd / 10, Hd % 10, M / 10, M % 10, S / 10, S % 10};
      int maxBits[6] = {2, 4, 3, 4, 3, 4};
      int colX[6] = {10, 26, 52, 68, 94, 110};
      for (int c = 0; c < 6; c++) {
        for (int r = 0; r < 4; r++) {
          int bit = 3 - r;
          if (bit >= maxBits[c]) continue;
          int y = 7 + r * 13;
          if ((digits[c] >> bit) & 1) display.fillCircle(colX[c], y, 5, SSD1306_WHITE);
          else display.drawCircle(colX[c], y, 5, SSD1306_WHITE);
        }
      }
      display.setTextSize(1);
      String ts = timeStr;
      if (!cfg.use24h) { ts += ' '; ts += ampm; }
      printCentered(ts, 56);
      break;
    }
    case 4: {   // Calendar: giant date number + day / month / time
      sprintf(buf, "%02d", t.tm_mday);
      display.setTextSize(5);
      display.setCursor(4, 6);
      display.print(buf);
      display.setTextSize(1);
      display.setCursor(6, 54);
      display.print(t.tm_year + 1900);
      display.setTextSize(2);
      display.setCursor(66, 6);
      display.print(DAY_ABBR[t.tm_wday]);
      display.setCursor(66, 26);
      display.print(MON_ABBR[t.tm_mon]);
      sprintf(buf, "%02d:%02d", Hd, M);
      display.setCursor(66, 46);
      display.print(buf);
      if (!cfg.use24h) {
        display.setTextSize(1);
        display.setCursor(108, 28);
        display.print(ampm);
      }
      break;
    }
  }
}

// ---------------- IMAGE / GIF PLAYER ----------------
// File "/logo.anim": [u16 frameCount][u16 reserved] then frameCount x ([u16 delayMs][1024 bytes bitmap])
// A static image is simply a 1-frame animation.
#define FRAME_REC 1026
struct {
  File f;
  bool ok = false;
  uint16_t count = 0, idx = 0;
  unsigned long nextAt = 0;
  unsigned long lastTry = 0;
  uint8_t buf[1024];
} anim;

void animClose() {
  if (anim.f) anim.f.close();
  anim.ok = false;
}

bool animOpen() {
  animClose();
  anim.f = LittleFS.open("/logo.anim", "r");
  if (!anim.f || anim.f.size() < 4) { animClose(); return false; }
  uint8_t h[4];
  anim.f.read(h, 4);
  anim.count = h[0] | (h[1] << 8);
  if (!anim.count || anim.f.size() < 4 + (size_t)anim.count * FRAME_REC) { animClose(); return false; }
  anim.idx = 0;
  anim.nextAt = 0;
  anim.ok = true;
  return true;
}

void animStep() {
  if (millis() < anim.nextAt) return;
  anim.f.seek(4 + (size_t)anim.idx * FRAME_REC, SeekSet);
  uint8_t d[2];
  anim.f.read(d, 2);
  anim.f.read(anim.buf, 1024);
  unsigned int ms = d[0] | (d[1] << 8);
  anim.nextAt = millis() + (ms < 20 ? 20 : ms);
  anim.idx = (anim.idx + 1) % anim.count;
}

// Function Prototypes
void handleRoot();
void handleStatusJSON();
void handleSetMode();
void handleSettingsGet();
void handleSettingsSet();
void handleExport();
void handleImport();
void handleResetSettings();
void handleMqAdd();
void handleMqDel();
void handleMqEdit();
void handleMqClear();
void handleAnimUploadData();
void handleAnimUploadDone();
void handleFsInfo();
void handleTodosJSON();
void handleAddTodo();
void handleDeleteTodo();
void handleToggleTodo();
void handleEditTodo();
void handleMoveTodo();
void handleClearTodo();
void handleClearDone();
void handleAnim();
String jsonEsc(const String &s);

// Normal routes count as dashboard activity (they wake a dimmed screen);
// "quiet" routes are used for background polling and do not.
void route(const char* uri, ESP8266WebServer::THandlerFunction fn) {
  server.on(uri, [fn]() { wake(); fn(); });
}
void routeQuiet(const char* uri, ESP8266WebServer::THandlerFunction fn) {
  server.on(uri, fn);
}

void setup() {
  Serial.begin(115200);

  if (!LittleFS.begin()) {
    Serial.println("LittleFS Mount Failed!");
  }
  loadSettings();
  loadTodos();

  if (!display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) {
    Serial.println(F("OLED init failed"));
    for (;;);
  }
  Wire.setClock(800000);   // faster I2C = smoother GIFs (use 400000 if your OLED glitches)
  applyDisplaySettings();
  if (cfg.rememberMode) activeMode = cfg.lastMode;
  wake();

  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);
  display.setCursor(0, 0);
  display.println(cfg.deviceName);
  display.println(cfg.bootText);
  display.println();
  display.println("Connecting WiFi...");
  display.display();

  WiFi.begin(ssid, password);
  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 25) {
    delay(500);
    display.print(".");
    display.display();
    attempts++;
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("\nConnected! IP Address: ");
    Serial.println(WiFi.localIP());
    display.clearDisplay();
    display.setCursor(0, 0);
    display.println("Connected!");
    display.println();
    display.println("Open in browser:");
    display.println(WiFi.localIP().toString());
    display.display();
    delay(2500);
  }

  configTime(0, 0, "pool.ntp.org", "time.nist.gov");   // UTC; the timezone is applied in code (see localNow)

  // Web Server Routes
  route("/", handleRoot);
  routeQuiet("/status", handleStatusJSON);
  route("/set_mode", handleSetMode);

  route("/sw_start", []() { swRunning = true; swStartMillis = millis() - (swElapsedSeconds * 1000); server.send(204); });
  route("/sw_stop", []() { swRunning = false; server.send(204); });
  route("/sw_reset", []() { swRunning = false; swElapsedSeconds = 0; server.send(204); });

  route("/pomo_start", []() { pomoStart(); server.send(204); });
  route("/pomo_pause", []() { pomoPause(); server.send(204); });
  route("/pomo_reset", []() { pomoReset(); server.send(204); });
  route("/pomo_skip",  []() { if (pomoActive) pomoAdvance(false, false); server.send(204); });

  route("/set_face", []() {
    if (server.hasArg("f")) cfg.face = clampi((int)server.arg("f").toInt(), 0, NUM_FACES - 1);
    cfg.faceRotateSec = 0;   // picking a face manually turns auto-rotate off
    activeMode = 0;
    cfg.lastMode = 0;
    saveSettings();
    server.send(204);
  });

  // Settings: read, change, backup / share
  routeQuiet("/settings", handleSettingsGet);
  route("/set", handleSettingsSet);
  routeQuiet("/export", handleExport);
  route("/import", handleImport);
  route("/reset_settings", handleResetSettings);

  // Marquee messages
  route("/mq_add", handleMqAdd);
  route("/mq_del", handleMqDel);
  route("/mq_edit", handleMqEdit);
  route("/mq_clear", handleMqClear);

  // Image + GIF: streaming binary upload straight to flash
  server.on("/upload_anim", HTTP_POST, handleAnimUploadDone, handleAnimUploadData);
  routeQuiet("/fs_info", handleFsInfo);
  route("/del_anim", []() { animClose(); LittleFS.remove("/logo.anim"); server.send(204); });

  routeQuiet("/todos", handleTodosJSON);
  route("/add_todo", handleAddTodo);
  route("/del_todo", handleDeleteTodo);
  route("/toggle_todo", handleToggleTodo);
  route("/edit_todo", handleEditTodo);
  route("/move_todo", handleMoveTodo);
  route("/clear_todo", handleClearTodo);
  route("/clear_done", handleClearDone);
  route("/anim", handleAnim);

  server.begin();
}

void loop() {
  server.handleClient();
  pomoTick();
  updateNight();
  if (settingsDirty && millis() - dirtyAt > 3000) saveSettings();

  // Pomodoro alert: blink the screen for a few seconds when a phase ends
  bool blinkNow = (millis() < alertUntil) && ((millis() / 300) % 2 == 0);
  bool wantInv = (cfg.invert != 0) != blinkNow;
  if (wantInv != curInv) { display.invertDisplay(wantInv); curInv = wantInv; }

  if (displayIsOff) { delay(100); return; }   // night mode: screen off

  display.clearDisplay();

  if (activeMode == 0) {
    drawWatchFace();

  } else if (activeMode == 1) {
    if (swRunning) {
      swElapsedSeconds = (millis() - swStartMillis) / 1000;
    }
    display.setTextSize(1);
    display.setCursor(26, 6);
    display.print("- STOPWATCH -");

    int mins = swElapsedSeconds / 60;
    int secs = swElapsedSeconds % 60;
    char swStr[6];
    sprintf(swStr, "%02d:%02d", mins, secs);

    display.setTextSize(3);
    display.setCursor(24, 26);
    display.print(swStr);

  } else if (activeMode == 2) {
    // Mode 2: Pomodoro (phase, countdown, progress bar, session counter, round dots)
    unsigned long rem = pomoRemaining();
    unsigned long total = pomoPhaseMs(pomoActive ? pomoPhase : (int)PH_WORK);
    String title = !pomoActive ? "READY" : (pomoPhase == PH_WORK ? "FOCUS" : (pomoPhase == PH_SHORT ? "SHORT BREAK" : "LONG BREAK"));
    if (pomoActive && !pomoRunning) title += " (paused)";
    display.setTextSize(1);
    printCentered(title, 2);

    int secsLeft = (int)((rem + 999) / 1000);
    char pb[8];
    sprintf(pb, "%02d:%02d", secsLeft / 60, secsLeft % 60);
    display.setTextSize(3);
    printCentered(pb, 14);

    display.drawRect(4, 42, 120, 6, SSD1306_WHITE);
    if (pomoActive && total > 0) {
      unsigned long el = total > rem ? total - rem : 0;
      display.fillRect(4, 42, (int)(120.0f * el / total), 6, SSD1306_WHITE);
    }

    display.setTextSize(1);
    display.setCursor(2, 54);
    display.print("Done ");
    display.print(pomoDone);
    int rounds = clampi(cfg.pomoRounds, 1, 8);
    int filled = (pomoActive && pomoPhase == PH_LONG) ? rounds : pomoRound;
    int x0 = 126 - rounds * 8;
    for (int i = 0; i < rounds; i++) {
      if (i < filled) display.fillRect(x0 + i * 8, 55, 6, 6, SSD1306_WHITE);
      else display.drawRect(x0 + i * 8, 55, 6, 6, SSD1306_WHITE);
    }

  } else if (activeMode == 3) {
    // Mode 3: Scrolling marquee (several messages, adjustable speed and text size)
    if (marqueeMsgs.empty()) marqueeMsgs.push_back(DEFAULT_MSG);
    if (mqIdx >= (int)marqueeMsgs.size()) mqIdx = 0;
    String m = marqueeMsgs[mqIdx];
    for (size_t k = 0; k < m.length(); k++) if ((uint8_t)m[k] > 126) m.setCharAt(k, '?');
    int sz = cfg.mqSize;
    int w = m.length() * 6 * sz;

    unsigned long nowMs = millis();
    float dt = (nowMs - mqLast) / 1000.0f;
    if (dt > 0.2f || dt < 0) dt = 0.04f;
    mqLast = nowMs;
    mqX -= cfg.mqSpeed * 20.0f * dt;   // pixels per second, independent of frame rate
    if (mqX < -w) {
      mqX = 128;
      mqIdx = (mqIdx + 1) % marqueeMsgs.size();
    }

    display.setTextWrap(false);
    display.setTextSize(sz);
    display.setCursor((int)mqX, (64 - 8 * sz) / 2);
    display.print(m);
    display.setTextWrap(true);

  } else if (activeMode == 4) {
    // Mode 4: Image / GIF (frame read from flash only when it is time to change)
    if (!anim.ok && millis() - anim.lastTry > 1000) {
      anim.lastTry = millis();
      animOpen();
    }
    if (anim.ok) {
      animStep();
      display.drawBitmap(0, 0, anim.buf, 128, 64, SSD1306_WHITE);
    } else {
      display.setTextSize(1);
      display.setCursor(15, 25);
      display.print("No Image Found!");
    }

  } else if (activeMode == 5) {
    display.setTextSize(1);
    display.setCursor(30, 2);
    display.print("- TO-DO LIST -");

    int yPos = 16;
    int startIndex = 0;
    if (todoList.size() > 4) {
      startIndex = (millis() / 2000) % (todoList.size() - 3);
    }

    for (size_t i = startIndex; i < todoList.size() && i < startIndex + 4; i++) {
      display.setCursor(2, yPos);
      String item = todoList[i].text;
      for (size_t k = 0; k < item.length(); k++) if ((uint8_t)item[k] > 126) item.setCharAt(k, '?');
      if (item.length() > 16) item = item.substring(0, 13) + "...";
      String line = String(i + 1) + ". " + item;
      display.print(line);
      if (todoList[i].done) display.drawFastHLine(2, yPos + 3, line.length() * 6, SSD1306_WHITE);
      yPos += 12;
    }
    if (todoList.empty()) {
      display.setCursor(15, 30);
      display.print("No tasks pending!");
    }

  } else if (activeMode == 6) {
    // Mode 6: Clean Full-Screen Animations (No text header)

    if (currentAnimation == "Stars") {
      unsigned long t = millis() / 800;

      auto draw5PointStar = [&](int ox, int oy, int phase) {
        bool bright = ((t + phase) % 2 == 0);
        if (!bright) return;
        display.drawPixel(ox+2, oy, SSD1306_WHITE);
        display.drawPixel(ox+1, oy+1, SSD1306_WHITE); display.drawPixel(ox+2, oy+1, SSD1306_WHITE); display.drawPixel(ox+3, oy+1, SSD1306_WHITE);
        display.drawPixel(ox, oy+2, SSD1306_WHITE); display.drawPixel(ox+4, oy+2, SSD1306_WHITE);
        display.drawPixel(ox+1, oy+3, SSD1306_WHITE); display.drawPixel(ox+3, oy+3, SSD1306_WHITE);
      };

      draw5PointStar(15, 12, 0);
      draw5PointStar(85, 10, 1);
      draw5PointStar(105, 40, 2);
      draw5PointStar(35, 45, 1);

      if (t % 2 == 0) {
        display.drawPixel(55, 20, SSD1306_WHITE);
        display.drawPixel(20, 32, SSD1306_WHITE);
        display.drawPixel(95, 52, SSD1306_WHITE);
      }

    } else if (currentAnimation == "Moon") {
      display.fillCircle(88, 28, 16, SSD1306_WHITE);
      display.fillCircle(96, 23, 14, SSD1306_BLACK);
      display.drawPixel(82, 22, SSD1306_BLACK);
      display.drawPixel(85, 33, SSD1306_BLACK);

      unsigned long mt = millis() / 900;
      if (mt % 2 == 0) {
        display.drawPixel(20, 15, SSD1306_WHITE);
        display.drawPixel(45, 45, SSD1306_WHITE);
      }
      display.drawPixel(15, 50, SSD1306_WHITE);

      int mcx = (millis() / 100) % 150 - 20;
      display.fillCircle(mcx + 10, 48, 6, SSD1306_WHITE);
      display.fillCircle(mcx + 17, 45, 8, SSD1306_WHITE);
      display.fillRect(mcx + 10, 48, 14, 5, SSD1306_WHITE);

    } else if (currentAnimation == "DaySky") {
      int cx = 30, cy = 22;
      display.fillCircle(cx, cy, 9, SSD1306_WHITE);
      int pulse = (millis() / 400) % 2;
      display.drawLine(cx, cy - 11 - pulse, cx, cy - 15 - pulse, SSD1306_WHITE);
      display.drawLine(cx, cy + 11 + pulse, cx, cy + 14 + pulse, SSD1306_WHITE);
      display.drawLine(cx - 11 - pulse, cy, cx - 15 - pulse, cy, SSD1306_WHITE);
      display.drawLine(cx + 11 + pulse, cy, cx + 14 + pulse, cy, SSD1306_WHITE);

      int dcx1 = (millis() / 50) % 160 - 30;
      display.fillCircle(dcx1 + 70, 32, 8, SSD1306_WHITE);
      display.fillCircle(dcx1 + 79, 28, 11, SSD1306_WHITE);
      display.fillCircle(dcx1 + 90, 32, 8, SSD1306_WHITE);
      display.fillRect(dcx1 + 70, 32, 20, 8, SSD1306_WHITE);

      int dcx2 = (millis() / 80) % 180 - 40;
      display.fillCircle(dcx2 + 25, 50, 6, SSD1306_WHITE);
      display.fillCircle(dcx2 + 32, 46, 8, SSD1306_WHITE);
      display.fillRect(dcx2 + 25, 50, 14, 6, SSD1306_WHITE);

    } else if (currentAnimation == "LofiGarden") {
      display.drawLine(0, 55, 128, 55, SSD1306_WHITE);
      display.fillCircle(30, 60, 16, SSD1306_BLACK);
      display.drawCircle(30, 60, 16, SSD1306_WHITE);

      display.fillRect(14, 42, 3, 13, SSD1306_WHITE);
      display.fillCircle(15, 37, 7, SSD1306_WHITE);

      display.fillRect(105, 45, 2, 10, SSD1306_WHITE);
      display.fillCircle(106, 41, 5, SSD1306_WHITE);

      display.drawPixel(48, 54, SSD1306_WHITE); display.drawPixel(48, 53, SSD1306_WHITE);
      display.drawPixel(72, 54, SSD1306_WHITE); display.drawPixel(72, 53, SSD1306_WHITE);
      display.drawPixel(90, 54, SSD1306_WHITE); display.drawPixel(90, 53, SSD1306_WHITE);

      int fx = (millis() / 40) % 140 - 10;
      int fy = 25 + (sin(millis() / 250.0) * 6);
      display.fillCircle(fx, fy, 2, SSD1306_WHITE);
    }
  }

  display.display();
  delay(activeMode == 4 ? 2 : (activeMode == 3 ? 10 : 40));
}

String localStamp() {
  if (time(nullptr) < 100000) return "";
  time_t ln = localNow();
  struct tm t = *gmtime(&ln);
  char b[24];
  sprintf(b, "%04d-%02d-%02d %02d:%02d:%02d", t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec);
  return String(b);
}

void handleStatusJSON() {
  String j = "{";
  j += "\"mode\":" + String(activeMode) + ",";
  j += "\"sw_sec\":" + String(swElapsedSeconds) + ",";
  j += "\"sw_run\":" + String(swRunning ? 1 : 0) + ",";
  j += "\"face\":" + String(cfg.face) + ",";
  j += "\"local\":\"" + localStamp() + "\",";
  j += "\"pomo\":{\"active\":" + String(pomoActive ? 1 : 0);
  j += ",\"run\":" + String(pomoRunning ? 1 : 0);
  j += ",\"phase\":" + String(pomoPhase);
  j += ",\"rem\":" + String(pomoRemaining() / 1000);
  j += ",\"done\":" + String(pomoDone);
  j += ",\"round\":" + String(pomoRound) + "}";
  j += "}";
  server.send(200, "application/json", j);
}


const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html>
<head>
<meta name='viewport' content='width=device-width, initial-scale=1'>
<style>
  :root { --bg: #f4f4f9; --card-bg: white; --text: #333; --btn-bg: #007BFF; }
  body.dark { --bg: #121212; --card-bg: #1e1e1e; --text: #e0e0e0; --btn-bg: #0d6efd; }
  body { font-family: sans-serif; text-align: center; padding: 15px; background: var(--bg); color: var(--text); transition: background 0.3s, color 0.3s; }
  h2 { color: var(--text); }
  .card { background: var(--card-bg); padding: 12px; margin: 10px auto; border-radius: 8px; max-width: 350px; box-shadow: 0 2px 4px rgba(0,0,0,0.1); }
  button, input[type=submit] { padding: 8px 12px; margin: 4px; background: var(--btn-bg); color: white; border: none; border-radius: 4px; cursor: pointer; }
  input[type=text], input[type=number] { padding: 6px; margin-right: 5px; border: 1px solid #ccc; border-radius: 4px; background: var(--card-bg); color: var(--text); }
  canvas { border: 2px solid #333; background: black; margin: 10px auto; display: block; }
  #cropper { touch-action: none; display: none; max-width: 100%; }
  #preview { width: 256px; height: 128px; image-rendering: pixelated; }
  .hint { font-size: 12px; opacity: 0.75; margin: 6px 0; }
  .opt { display: inline-block; margin: 2px 6px; font-size: 14px; }
  .theme-toggle { position: absolute; top: 10px; right: 15px; cursor: pointer; padding: 6px 10px; border-radius: 20px; background: var(--card-bg); border: 1px solid #ccc; }
  .todo-row { display: flex; justify-content: space-between; align-items: center; margin: 6px 0; padding: 4px; border-bottom: 1px solid #ddd; }
  .del-btn { background: #dc3545 !important; padding: 4px 8px !important; font-size: 12px; }
  .row { display: flex; align-items: center; gap: 6px; font-size: 13px; margin: 4px 0; text-align: left; }
  .row span { width: 78px; flex-shrink: 0; }
  .row input[type=range] { flex: 1; }
  .row output { width: 36px; text-align: right; }
  .row select { flex: 1; padding: 5px; border-radius: 4px; background: var(--card-bg); color: var(--text); border: 1px solid #ccc; }
  .num { width: 62px !important; flex-shrink: 0; }
  .num2 { width: 52px !important; }
  #upProg { display: none; margin-top: 8px; }
  #upBar { width: 100%; height: 14px; }
  #gifControls { display: none; margin: 6px 0; }
  #todoIn, #msgIn { width: 100%; box-sizing: border-box; padding: 6px; border: 1px solid #ccc; border-radius: 4px; background: var(--card-bg); color: var(--text); font-family: inherit; resize: vertical; }
  .mini { padding: 2px 7px !important; margin: 1px !important; font-size: 13px; }
  .f { display: flex; align-items: center; justify-content: space-between; gap: 8px; margin: 6px 0; font-size: 13px; text-align: left; }
  .f input[type=text], .f input[type=number], .f input[type=time], .f select { width: 150px; box-sizing: border-box; padding: 5px; border: 1px solid #ccc; border-radius: 4px; background: var(--card-bg); color: var(--text); }
</style>
</head>
<body>

<div class="theme-toggle" onclick="toggleTheme()">🌓 Theme</div>
<h2 id='devTitle'>ESP8266 IoT Hub</h2>

<div class='card'><h3>Select Screen Mode</h3>
  <button onclick="setMode(0)">Clock</button>
  <button onclick="setMode(1)">Stopwatch</button>
  <button onclick="setMode(2)">Pomodoro</button>
  <button onclick="setMode(3)">Marquee</button>
  <button onclick="setMode(4)">Image</button>
  <button onclick="setMode(5)">To-Do</button>
  <button onclick="setMode(6)">Anim</button>
</div>

<div class='card'><h3>Watch Faces</h3>
  <div id='faceBtns'></div>
  <div class='hint'>Pick a face for Clock mode. Your choice is saved on the device.</div>
</div>

<div class='card'><h3>Stopwatch Controls</h3>
  <div id="sw-display" style="font-size:24px; font-weight:bold; margin-bottom:8px;">00:00</div>
  <button onclick="fetch('/sw_start')" style='background:green;'>Start</button>
  <button onclick="fetch('/sw_stop')" style='background:orange;'>Stop</button>
  <button onclick="fetch('/sw_reset')" style='background:red;'>Reset</button>
</div>

<div class='card'><h3>Pomodoro Timer</h3>
  <div id='pomo-display' style='font-size:20px; font-weight:bold; margin-bottom:8px;'>Ready</div>
  <button onclick="fetch('/pomo_start')" style='background:green;'>Start / Resume</button>
  <button onclick="fetch('/pomo_pause')" style='background:orange;'>Pause</button>
  <button onclick="fetch('/pomo_skip')">Skip</button>
  <button onclick="fetch('/pomo_reset')" style='background:red;'>Reset</button>
  <div class='f'>Focus (minutes) <input type='number' data-k='pomoWork' min='1' max='99'></div>
  <div class='f'>Short break (minutes) <input type='number' data-k='pomoShort' min='1' max='60'></div>
  <div class='f'>Long break (minutes) <input type='number' data-k='pomoLong' min='1' max='99'></div>
  <div class='f'>Long break after (sessions) <input type='number' data-k='pomoRounds' min='1' max='8'></div>
  <div class='f'>Auto-start next phase <input type='checkbox' data-k='pomoAuto'></div>
  <button onclick='saveCard(this)'>Save</button>
  <div class='hint'>The screen blinks when a phase ends. New durations apply from the next phase.</div>
</div>

<div class='card'><h3>Scrolling Marquee</h3>
  <div id='msgList' style='text-align:left'></div>
  <textarea id='msgIn' rows='2' maxlength='400' placeholder='New message(s)... one per line (max 10)'></textarea>
  <button onclick='addMsgs()'>Add</button>
  <button onclick='setMode(3)'>Show on OLED</button>
  <button class='del-btn' onclick='mqCall("/mq_clear")'>Clear all</button>
  <div class='f'>Speed (1 slow - 10 fast) <input type='number' data-k='mqSpeed' min='1' max='10'></div>
  <div class='f'>Text size
    <select data-k='mqSize'><option value='1'>Small</option><option value='2'>Medium</option><option value='3'>Large</option></select>
  </div>
  <button onclick='saveCard(this)'>Save</button>
</div>

<div class='card'><h3>OLED Image / GIF Uploader</h3>
  <input type='file' id='upload' accept='image/*,.gif' onchange='loadImage(event)'>
  <div class='hint'>Static images & animated GIFs. GIFs are decoded in-browser, converted to black/white with frame-to-frame stabilisation, and uploaded as compact binary.</div>

  <div id='gifControls'>
    <button onclick='stepFrame(-1)'>&#8249; Prev</button>
    <input type='number' id='fIdx' class='num2' value='1' min='1' oninput='jumpFrame(this.value)'>
    / <span id='fTotal'>1</span>
    <button onclick='stepFrame(1)'>Next &#8250;</button><br>
    <label class='opt'><input type='checkbox' id='playPrev' onchange='updatePlay()'> Play preview</label>
    <label class='opt'><input type='checkbox' id='fixDelay'> Override GIF timing</label>
    <label class='opt'>Frame delay (ms) <input type='number' id='fDelay' class='num2' value='100' min='20' max='5000' style='width:64px'></label>
    <div class='hint' id='gifNote'></div>
  </div>

  <div class='hint'>Drag inside the box to move it. Drag edges/corners to resize. Drag on the dark area to draw a new box.</div>
  <canvas id='cropper' width='320' height='160'></canvas>
  <div class='row' id='cropNums' style='display:none'>
    <span>Crop</span>
    X <input type='number' id='cx' class='num2' min='0'>
    Y <input type='number' id='cy' class='num2' min='0'>
    W <input type='number' id='cw' class='num2' min='16'>
    H <input type='number' id='ch' class='num2' min='16'>
  </div>
  <label class='opt'><input type='checkbox' id='lockRatio' onchange='toggleLock()'> Lock 2:1 (no stretching)</label>
  <button onclick='resetCrop()'>Reset Crop</button>

  <div class='hint'>OLED preview (what you'll see on screen)</div>
  <canvas id='preview' width='128' height='64'></canvas>

  <label class='row'><span>Dither</span>
    <select id='algo' onchange='scheduleRender()'>
      <option value='fs'>Floyd-Steinberg (photos)</option>
      <option value='atk'>Atkinson (crisp, small screens)</option>
      <option value='stucki'>Stucki (smooth)</option>
      <option value='jjn'>Jarvis-JJN (silky gradients)</option>
      <option value='bayer'>Ordered Bayer 8x8 (retro)</option>
      <option value='thr'>Threshold (logos / text)</option>
    </select>
  </label>
  <label class='row'><span>Brightness</span><input type='range' id='bri' min='-100' max='100' value='0' oninput='rowInput(this)'><output>0</output></label>
  <label class='row'><span>Contrast</span><input type='range' id='con' min='-100' max='100' value='0' oninput='rowInput(this)'><output>0</output></label>
  <label class='row'><span>Gamma</span><input type='range' id='gam' min='0.5' max='2' step='0.05' value='1' oninput='rowInput(this)'><output>1</output></label>
  <label class='row'><span>Saturation</span><input type='range' id='sat' min='0' max='200' step='5' value='0' oninput='rowInput(this)'><output>0</output></label>
  <label class='row'><span>Sharpen</span><input type='range' id='shp' min='0' max='3' step='0.1' value='1.2' oninput='rowInput(this)'><output>1.2</output></label>
  <label class='row'><span>Black point</span><input type='range' id='bp' min='0' max='254' value='0' oninput='rowInput(this)'><output>0</output></label>
  <label class='row'><span>White point</span><input type='range' id='wp' min='1' max='255' value='255' oninput='rowInput(this)'><output>255</output></label>
  <label class='row'><span>Threshold</span><input type='range' id='thr' min='1' max='254' value='128' oninput='rowInput(this)'><output>128</output></label>
  <div class='hint'>Threshold only affects "Threshold" mode. Black/White point re-map the tonal range for stronger blacks &amp; cleaner whites.</div>

  <label class='opt'><input type='checkbox' id='autoLv' checked onchange='scheduleRender()'> Auto levels</label>
  <label class='opt'><input type='checkbox' id='invertOn' onchange='scheduleRender()'> Invert</label><br>
  <button onclick='resetAdjust()'>Reset Adjustments</button>
  <button onclick='uploadBitmap()' style='background:green;'>Push to OLED</button>
  <button onclick="fetch('/del_anim').then(()=>alert('Image/GIF deleted'))" style='background:red;'>Delete Image/GIF</button>
  <div id='upProg'><progress id='upBar' value='0' max='1'></progress><div class='hint' id='upTxt'></div></div>
</div>

<div class='card'><h3>To-Do List</h3>
  <textarea id='todoIn' rows='2' maxlength='600' placeholder='New task(s)... one per line'></textarea>
  <button onclick='addTodos()'>Add</button>
  <div id='todoList' style='margin-top:10px;text-align:left'></div>
  <div class='hint' id='todoCount'></div>
  <button onclick='clearDone()'>Clear done</button>
  <button class='del-btn' onclick='clearAll()'>Clear all</button>
</div>

<div class='card'><h3>OLED Animations</h3>
  <button onclick="fetch('/anim?style=Stars')">Stars</button>
  <button onclick="fetch('/anim?style=Moon')">Moon</button>
  <button onclick="fetch('/anim?style=DaySky')">Day Sky</button>
  <button onclick="fetch('/anim?style=LofiGarden')">Lofi Garden</button>
</div>

<div class='card'><h3>Display &amp; Device</h3>
  <div class='f'>Device name <input type='text' data-k='deviceName' maxlength='24'></div>
  <div class='f'>Boot message <input type='text' data-k='bootText' maxlength='21'></div>
  <div class='f'>Brightness (0-255) <input type='number' data-k='brightness' min='0' max='255'></div>
  <div class='f'>Flip screen 180&deg; <input type='checkbox' data-k='flip'></div>
  <div class='f'>Invert colours <input type='checkbox' data-k='invert'></div>
  <div class='f'>Start in last used mode <input type='checkbox' data-k='rememberMode'></div>
  <div class='f'>Auto-rotate watch faces (sec, 0 = off) <input type='number' data-k='faceRotateSec' min='0' max='3600'></div>
  <div class='f'>Dashboard accent colour <input type='color' id='accent' onchange='setAccent(this.value)'></div>
  <button onclick='saveCard(this)'>Save</button>
  <div class='hint'>The accent colour is remembered by this browser only.</div>
</div>

<div class='card'><h3>Time &amp; Date</h3>
  <div class='f'>Timezone <select id='tzSel' data-k='tzMin'></select></div>
  <button onclick='detectTz()'>Use this device's timezone</button>
  <div class='f'>Daylight saving (+1 h) <input type='checkbox' data-k='dst'></div>
  <div class='f'>24-hour clock <input type='checkbox' data-k='use24h'></div>
  <div class='f'>Date format
    <select data-k='dateFmt'><option value='0'>DD/MM/YYYY</option><option value='1'>MM/DD/YYYY</option><option value='2'>YYYY-MM-DD</option></select>
  </div>
  <button onclick='saveCard(this)'>Save</button>
  <div class='hint' id='devTime'>Device time: ...</div>
</div>

<div class='card'><h3>Night Mode</h3>
  <div class='f'>Use a schedule <input type='checkbox' data-k='nightSched'></div>
  <div class='f'>From <input type='time' data-k='nightStart' data-t='time'></div>
  <div class='f'>Until <input type='time' data-k='nightEnd' data-t='time'></div>
  <div class='f'>Idle timeout (minutes, 0 = off) <input type='number' data-k='idleMin' min='0' max='1440'></div>
  <div class='f'>When it is night
    <select data-k='nightAction'><option value='0'>Dim the screen</option><option value='1'>Turn the screen off</option></select>
  </div>
  <div class='f'>Dim brightness (0-255) <input type='number' data-k='nightBright' min='0' max='255'></div>
  <button onclick='saveCard(this)'>Save</button>
  <div class='hint'>Idle = no use of this dashboard for that long. Opening or using the dashboard wakes the screen for a minute, and a Pomodoro alert always wakes it.</div>
</div>

<div class='card'><h3>Backup &amp; Share</h3>
  <button onclick="location.href='/export'">Export settings</button>
  <label class='opt'>Import <input type='file' accept='.txt' onchange='importSettings(event)'></label>
  <button class='del-btn' onclick='resetSettings()'>Reset to defaults</button>
  <div class='hint'>Export saves your settings and marquee messages to a text file you can share or restore later.</div>
</div>


<script>
function toggleTheme() {
  document.body.classList.toggle('dark');
  localStorage.setItem('theme', document.body.classList.contains('dark') ? 'dark' : 'light');
}
if(localStorage.getItem('theme') === 'dark') { document.body.classList.add('dark'); }

function setMode(m) {
  fetch('/set_mode?m=' + m);
}

// ---------------- WATCH FACES ----------------
var FACES = ['Classic', 'Big Time', 'Analog', 'Binary', 'Calendar'];
function buildFaces() {
  var box = $('faceBtns');
  FACES.forEach(function(n, i) {
    var b = document.createElement('button');
    b.textContent = n; b.id = 'face' + i;
    b.onclick = function() { setFace(i); };
    box.appendChild(b);
  });
}
function highlightFace(i) {
  FACES.forEach(function(n, k) {
    var b = $('face' + k);
    if (b) b.style.outline = (k === i) ? '3px solid #28a745' : 'none';
  });
}
function setFace(i) { fetch('/set_face?f=' + i).then(function() { highlightFace(i); loadSettings(); }); }

// ---------------- TO-DO MANAGER ----------------
function todoCall(url) { return fetch(url).then(loadTodos); }
function loadTodos() {
  fetch('/todos').then(function(r) { return r.json(); }).then(function(list) {
    var box = $('todoList');
    box.innerHTML = '';
    if (!list.length) box.innerHTML = '<div class="hint">No tasks yet.</div>';
    list.forEach(function(t, i) {
      var row = document.createElement('div');
      row.className = 'todo-row';
      var cb = document.createElement('input');
      cb.type = 'checkbox'; cb.checked = !!t.d;
      cb.onchange = function() { todoCall('/toggle_todo?id=' + i); };
      var sp = document.createElement('span');
      sp.textContent = (i + 1) + '. ' + t.t;
      sp.style.cssText = 'flex:1;margin:0 6px;word-break:break-word;' + (t.d ? 'text-decoration:line-through;opacity:.55;' : '');
      row.appendChild(cb); row.appendChild(sp);
      function mk(label, fn, extra) {
        var b = document.createElement('button');
        b.textContent = label; b.className = 'mini' + (extra ? ' ' + extra : '');
        b.onclick = fn; row.appendChild(b);
      }
      mk('\u2191', function() { todoCall('/move_todo?id=' + i + '&dir=-1'); });
      mk('\u2193', function() { todoCall('/move_todo?id=' + i + '&dir=1'); });
      mk('\u270E', function() {
        var n = prompt('Edit task:', t.t);
        if (n !== null && n.trim()) todoCall('/edit_todo?id=' + i + '&task=' + encodeURIComponent(n.trim()));
      });
      mk('\u2715', function() { todoCall('/del_todo?id=' + i); }, 'del-btn');
      box.appendChild(row);
    });
    var done = list.filter(function(t) { return t.d; }).length;
    $('todoCount').textContent = list.length + ' task(s), ' + done + ' done (max 30)';
  }).catch(function() {});
}
async function addTodos() {
  var lines = $('todoIn').value.split('\n').map(function(s) { return s.trim(); }).filter(Boolean);
  if (!lines.length) return;
  for (var k = 0; k < lines.length; k++) await fetch('/add_todo?task=' + encodeURIComponent(lines[k]));
  $('todoIn').value = '';
  loadTodos();
}
function clearDone() { todoCall('/clear_done'); }
function clearAll() { if (confirm('Delete ALL tasks?')) todoCall('/clear_todo'); }

setInterval(() => {
  fetch('/status').then(res => res.json()).then(data => {
    let mins = Math.floor(data.sw_sec / 60).toString().padStart(2, '0');
    let secs = (data.sw_sec % 60).toString().padStart(2, '0');
    document.getElementById('sw-display').innerText = mins + ":" + secs;
    if (data.face !== undefined) highlightFace(data.face);
    var p = data.pomo;
    if (p) {
      var txt = 'Ready';
      if (p.active) {
        txt = ['FOCUS', 'SHORT BREAK', 'LONG BREAK'][p.phase] + ' ' + pad2(Math.floor(p.rem / 60)) + ':' + pad2(p.rem % 60) + (p.run ? '' : ' (paused)');
      }
      $('pomo-display').textContent = txt + '  \u2022  Done ' + p.done;
    }
    if (data.local !== undefined) $('devTime').textContent = 'Device time: ' + (data.local || 'not synced yet');
  }).catch(err => {});
}, 1000);

// Pair each slider with an accurate numeric input
function rowInput(el) {
  var row = el.parentElement;
  var out = row.querySelector('output');
  if (out) out.value = el.value;
  var r = row.querySelector('input[type=range]');
  var n = row.querySelector('input[type=number]');
  if (r && n && el !== r) r.value = el.value;
  if (r && n && el !== n) n.value = el.value;
  scheduleRender();
}
function bindPairs() {
  [['bri',1],['con',1],['gam',0.05],['sat',5],['shp',0.1],['bp',1],['wp',1],['thr',1]].forEach(function(p) {
    var r = $(p[0]);
    if (!r) return;
    var n = document.createElement('input');
    n.type = 'number'; n.className = 'num'; n.min = r.min; n.max = r.max;
    n.step = p[1]; n.value = r.value;
    n.oninput = function() { rowInput(n); };
    r.after(n);
  });
}

// ---------------- SETTINGS (generic: any input with data-k is loaded and saved automatically) ----------------
var TZ = [[-720,'UTC-12:00 Baker Island'],[-660,'UTC-11:00 Pago Pago'],[-600,'UTC-10:00 Hawaii'],[-540,'UTC-09:00 Alaska'],
  [-480,'UTC-08:00 Los Angeles'],[-420,'UTC-07:00 Denver'],[-360,'UTC-06:00 Chicago / Mexico City'],[-300,'UTC-05:00 New York / Bogota'],
  [-240,'UTC-04:00 Halifax / Caracas'],[-210,'UTC-03:30 Newfoundland'],[-180,'UTC-03:00 Sao Paulo / Buenos Aires'],[-120,'UTC-02:00 Mid-Atlantic'],
  [-60,'UTC-01:00 Azores'],[0,'UTC+00:00 London / Lisbon'],[60,'UTC+01:00 Paris / Berlin / Lagos'],[120,'UTC+02:00 Cairo / Athens / Johannesburg'],
  [180,'UTC+03:00 Moscow / Riyadh / Nairobi'],[210,'UTC+03:30 Tehran'],[240,'UTC+04:00 Dubai / Baku'],[270,'UTC+04:30 Kabul'],
  [300,'UTC+05:00 Karachi / Tashkent'],[330,'UTC+05:30 India (IST) / Sri Lanka'],[345,'UTC+05:45 Kathmandu'],[360,'UTC+06:00 Dhaka / Almaty'],
  [390,'UTC+06:30 Yangon'],[420,'UTC+07:00 Bangkok / Jakarta'],[480,'UTC+08:00 Singapore / Beijing / Perth'],[525,'UTC+08:45 Eucla'],
  [540,'UTC+09:00 Tokyo / Seoul'],[570,'UTC+09:30 Adelaide / Darwin'],[600,'UTC+10:00 Sydney / Brisbane'],[660,'UTC+11:00 Solomon Islands'],
  [720,'UTC+12:00 Auckland / Fiji'],[765,'UTC+12:45 Chatham Islands'],[780,'UTC+13:00 Tonga'],[840,'UTC+14:00 Kiritimati']];

function buildTz() {
  var sel = $('tzSel');
  TZ.forEach(function(z) {
    var o = document.createElement('option');
    o.value = z[0]; o.textContent = z[1];
    sel.appendChild(o);
  });
}

function detectTz() {
  var off = -new Date().getTimezoneOffset(), best = TZ[0][0];
  TZ.forEach(function(z) { if (Math.abs(z[0] - off) < Math.abs(best - off)) best = z[0]; });
  $('tzSel').value = best;
  alert('Timezone set to ' + $('tzSel').selectedOptions[0].textContent + '. Tick DST if daylight saving is active, then press Save.');
}

function pad2(n) { return String(n).padStart(2, '0'); }

function loadSettings() {
  return fetch('/settings').then(function(r) { return r.json(); }).then(function(c) {
    document.querySelectorAll('[data-k]').forEach(function(el) {
      var v = c[el.dataset.k];
      if (v === undefined) return;
      if (el.type === 'checkbox') el.checked = !!v;
      else if (el.dataset.t === 'time') el.value = pad2(Math.floor(v / 60)) + ':' + pad2(v % 60);
      else el.value = v;
    });
    renderMsgs(c.msgs || []);
    $('devTitle').textContent = c.deviceName;
    document.title = c.deviceName;
  }).catch(function() {});
}

function saveCard(btn) {
  var q = [];
  btn.closest('.card').querySelectorAll('[data-k]').forEach(function(el) {
    var v;
    if (el.type === 'checkbox') v = el.checked ? 1 : 0;
    else if (el.dataset.t === 'time') { var p = (el.value || '00:00').split(':'); v = (+p[0]) * 60 + (+p[1]); }
    else v = el.value;
    q.push(encodeURIComponent(el.dataset.k) + '=' + encodeURIComponent(v));
  });
  fetch('/set?' + q.join('&')).then(function() {
    var old = btn.textContent;
    btn.textContent = 'Saved \u2713';
    setTimeout(function() { btn.textContent = old; }, 1500);
    loadSettings();
  });
}

function setAccent(c) {
  document.body.style.setProperty('--btn-bg', c);
  localStorage.setItem('accent', c);
}
function applyAccent() {
  var c = localStorage.getItem('accent');
  if (c) { document.body.style.setProperty('--btn-bg', c); $('accent').value = c; }
}

function importSettings(ev) {
  var f = ev.target.files[0];
  if (!f) return;
  var r = new FileReader();
  r.onload = function() {
    fetch('/import', { method: 'POST', headers: { 'Content-Type': 'text/plain' }, body: r.result })
      .then(function(res) { alert(res.ok ? 'Settings imported!' : 'Import failed'); loadSettings(); loadTodos(); });
  };
  r.readAsText(f);
  ev.target.value = '';
}
function resetSettings() {
  if (confirm('Reset ALL settings (not the to-do list) to defaults?')) fetch('/reset_settings').then(function() { loadSettings(); });
}

// ---------------- MARQUEE MESSAGES ----------------
function mqCall(url) { return fetch(url).then(loadSettings); }
function renderMsgs(list) {
  var box = $('msgList');
  box.innerHTML = '';
  if (!list.length) box.innerHTML = '<div class="hint">No messages.</div>';
  list.forEach(function(m, i) {
    var row = document.createElement('div');
    row.className = 'todo-row';
    var sp = document.createElement('span');
    sp.textContent = (i + 1) + '. ' + m;
    sp.style.cssText = 'flex:1;margin-right:6px;word-break:break-word;';
    row.appendChild(sp);
    function mk(label, fn, extra) {
      var b = document.createElement('button');
      b.textContent = label; b.className = 'mini' + (extra ? ' ' + extra : '');
      b.onclick = fn; row.appendChild(b);
    }
    mk('\u270E', function() {
      var n = prompt('Edit message:', m);
      if (n !== null && n.trim()) mqCall('/mq_edit?id=' + i + '&text=' + encodeURIComponent(n.trim()));
    });
    mk('\u2715', function() { mqCall('/mq_del?id=' + i); }, 'del-btn');
    box.appendChild(row);
  });
}
async function addMsgs() {
  var lines = $('msgIn').value.split('\n').map(function(s) { return s.trim(); }).filter(Boolean);
  if (!lines.length) return;
  for (var k = 0; k < lines.length; k++) await fetch('/mq_add?text=' + encodeURIComponent(lines[k]));
  $('msgIn').value = '';
  loadSettings();
}

// ---------------- CROP + IMAGE UPLOAD ----------------
var srcImg = null;                       // white-backed work canvas (max 1600px)
var cropC = document.getElementById('cropper');
var cropCtx = cropC.getContext('2d');
var crop = {x:0, y:0, w:0, h:0};         // crop box in cropper-canvas px
var dragMode = null, dragStart = null, dsx = 0, dsy = 0;
var MIN = 16, HIT = 12;
var baseLin = null, baseChroma = null, baseSrc = null, baseDirty = true, rafPending = false;
var gifFrames = [], curFrame = 0, playTimer = null, updatingCropNums = false;
var forcedLv = null, lvLog = null;       // GIF-wide locked auto-levels
var MAX_FRAMES = 100;
// Limit frame count to what the board's flash can hold
fetch('/fs_info').then(function(r) { return r.json(); }).then(function(j) {
  MAX_FRAMES = Math.max(1, Math.min(400, Math.floor((j.free - 8192) / 1026)));
}).catch(function() {});

function $(id) { return document.getElementById(id); }
function clamp(v, lo, hi) { return Math.max(lo, Math.min(hi, v)); }
function isLocked() { return $('lockRatio').checked; }

// sRGB <-> linear light
var TO_LIN = new Float32Array(256);
for (let i = 0; i < 256; i++) {
  let c = i / 255;
  TO_LIN[i] = c <= 0.04045 ? c / 12.92 : Math.pow((c + 0.055) / 1.055, 2.4);
}
function linToSrgb255(l) {
  l = l < 0 ? 0 : (l > 1 ? 1 : l);
  return 255 * (l <= 0.0031308 ? 12.92 * l : 1.055 * Math.pow(l, 1 / 2.4) - 0.055);
}

function drawTo(src, sx, sy, sw, sh, dw, dh) {
  var c = document.createElement('canvas');
  c.width = dw; c.height = dh;
  var g = c.getContext('2d');
  g.imageSmoothingEnabled = true;
  g.imageSmoothingQuality = 'high';
  g.drawImage(src, sx, sy, sw, sh, 0, 0, dw, dh);
  return c;
}

// Shrinks big images in halving steps onto a white background (fixes transparent PNGs/GIFs too)
function toWork(img, maxW, maxH) {
  maxW = maxW || 1600; maxH = maxH || 1600;
  var w = img.naturalWidth || img.width, h = img.naturalHeight || img.height;
  var k = Math.min(1, maxW / w, maxH / h);
  var tw = Math.max(1, Math.round(w * k)), th = Math.max(1, Math.round(h * k));
  var cur = img, cw = w, ch = h;
  do {
    var nw = Math.max(tw, Math.ceil(cw / 2)), nh = Math.max(th, Math.ceil(ch / 2));
    var c = document.createElement('canvas');
    c.width = nw; c.height = nh;
    var g = c.getContext('2d');
    g.fillStyle = '#fff'; g.fillRect(0, 0, nw, nh);
    g.imageSmoothingEnabled = true; g.imageSmoothingQuality = 'high';
    g.drawImage(cur, 0, 0, cw, ch, 0, 0, nw, nh);
    cur = c; cw = nw; ch = nh;
  } while (cw > tw || ch > th);
  return cur;
}

function loadImage(event) {
  var f = event.target.files[0];
  if (!f) return;
  stopGifState();
  if (/\.gif$/i.test(f.name) || f.type === 'image/gif') {
    var r = new FileReader();
    r.onload = function() {
      try { loadGif(new Uint8Array(r.result)); }
      catch (e) { alert('GIF decode failed: ' + e.message); }
    };
    r.readAsArrayBuffer(f);
    return;
  }
  var url = URL.createObjectURL(f);
  var img = new Image();
  img.onload = function() {
    srcImg = toWork(img);
    URL.revokeObjectURL(url);
    setupCropperUI();
  };
  img.onerror = function() { alert('Could not read that image'); };
  img.src = url;
}

function setupCropperUI() {
  var s = Math.min(320 / srcImg.width, 260 / srcImg.height);
  cropC.width = Math.round(srcImg.width * s);
  cropC.height = Math.round(srcImg.height * s);
  cropC.style.display = 'block';
  $('cropNums').style.display = 'flex';
  $('gifControls').style.display = gifFrames.length ? 'block' : 'none';
  resetCrop();
}

// ---------------- GIF DECODER (pure JS, no dependencies) ----------------
// Fast table-based LZW (typed arrays, no per-code allocation). Returns a Uint8Array.
function lzwDecode(minCodeSize, data, expectedLen) {
  var clear = 1 << minCodeSize, eoi = clear + 1, size = minCodeSize + 1, next = eoi + 1;
  var prefix = new Int16Array(4096), suffix = new Uint8Array(4096), stack = new Uint8Array(4097);
  var out = new Uint8Array(expectedLen), n = 0, prev = -1, first = 0, bits = 0, acc = 0, pos = 0;
  for (var i = 0; i < clear; i++) { prefix[i] = -1; suffix[i] = i; }
  while (n < expectedLen) {
    while (bits < size && pos < data.length) { acc |= data[pos++] << bits; bits += 8; }
    if (bits < size) break;
    var code = acc & ((1 << size) - 1); acc >>= size; bits -= size;
    if (code === clear) { size = minCodeSize + 1; next = eoi + 1; prev = -1; continue; }
    if (code === eoi) break;
    if (prev === -1) { out[n++] = suffix[code]; prev = code; first = suffix[code]; continue; }
    var cur = code, sp = 0;
    if (code >= next) { stack[sp++] = first; cur = prev; }
    while (cur >= clear) { stack[sp++] = suffix[cur]; cur = prefix[cur]; }
    first = suffix[cur]; stack[sp++] = first;
    while (sp > 0 && n < expectedLen) out[n++] = stack[--sp];
    if (next < 4096) { prefix[next] = prev; suffix[next] = first; next++; if (next === (1 << size) && size < 12) size++; }
    prev = code;
  }
  return out;
}

function deinterlace(px, w, h) {
  var out = new Uint8Array(w * h);
  var passDef = [[0,8],[4,8],[2,4],[1,2]];
  var s = 0;
  for (var pi = 0; pi < 4; pi++) {
    var y = passDef[pi][0], st = passDef[pi][1];
    for (; y < h; y += st) {
      out.set(px.subarray(s, s + w), y * w);
      s += w;
    }
  }
  return out;
}

function decodeGif(u8) {
  if (u8[0] !== 0x47 || u8[1] !== 0x49 || u8[2] !== 0x46) throw new Error('not a GIF file');
  var p = 6;
  var w = u8[p] | (u8[p+1] << 8); var h = u8[p+2] | (u8[p+3] << 8); p += 4;
  var packed = u8[p++];
  p += 2; // bg color + aspect
  var gct = null;
  if (packed & 0x80) {
    var gn = 1 << ((packed & 7) + 1);
    gct = [];
    for (var i = 0; i < gn; i++) { gct.push([u8[p], u8[p+1], u8[p+2]]); p += 3; }
  }
  var frames = [];
  var gce = { delay: 100, disposal: 0, trans: -1 };

  while (p < u8.length) {
    var sep = u8[p++];
    if (sep === 0x21) {                       // extension
      var label = u8[p++];
      if (label === 0xF9) {                   // Graphic Control Extension
        p++;                                  // block size (4)
        var pk = u8[p++];
        gce.disposal = (pk >> 2) & 7;
        gce.delay = (u8[p] | (u8[p+1] << 8)) * 10; p += 2;
        gce.trans = (pk & 1) ? u8[p] : -1; p++;
        p++;                                  // terminator
      } else {
        while (p < u8.length) { var bs = u8[p++]; if (!bs) break; p += bs; }
      }
    } else if (sep === 0x2C) {                // image descriptor
      var ix = u8[p] | (u8[p+1] << 8), iy = u8[p+2] | (u8[p+3] << 8);
      var iw = u8[p+4] | (u8[p+5] << 8), ih = u8[p+6] | (u8[p+7] << 8);
      var ipk = u8[p+8]; p += 9;
      var lct = null;
      if (ipk & 0x80) {
        var ln = 1 << ((ipk & 7) + 1);
        lct = [];
        for (var i = 0; i < ln; i++) { lct.push([u8[p], u8[p+1], u8[p+2]]); p += 3; }
      }
      var interlaced = (ipk & 0x40) !== 0;
      var minCode = u8[p++];
      var chunks = [], total = 0;
      while (p < u8.length) { var bs = u8[p++]; if (!bs) break; chunks.push([p, bs]); total += bs; p += bs; }
      var lzw = new Uint8Array(total);
      var off = 0;
      for (var c = 0; c < chunks.length; c++) {
        lzw.set(u8.subarray(chunks[c][0], chunks[c][0] + chunks[c][1]), off);
        off += chunks[c][1];
      }
      var idx = lzwDecode(minCode, lzw, iw * ih);
      if (interlaced) idx = deinterlace(idx, iw, ih);
      var pal = lct || gct || [[0,0,0]];

      var patch = document.createElement('canvas');
      patch.width = iw; patch.height = ih;
      var pctx = patch.getContext('2d');
      var id = pctx.createImageData(iw, ih);
      for (var pi = 0; pi < iw * ih; pi++) {
        var ci = idx[pi] || 0;
        if (ci === gce.trans) { id.data[pi*4+3] = 0; continue; }
        var col = pal[ci] || [0,0,0];
        id.data[pi*4] = col[0]; id.data[pi*4+1] = col[1]; id.data[pi*4+2] = col[2];
        id.data[pi*4+3] = 255;
      }
      pctx.putImageData(id, 0, 0);
      frames.push({ x: ix, y: iy, w: iw, h: ih, canvas: patch,
                    delay: Math.max(20, gce.delay || 100), disposal: gce.disposal });
      gce = { delay: 100, disposal: 0, trans: -1 };
    } else if (sep === 0x3B) {
      break;                                  // trailer
    } else {
      break;
    }
  }
  return { w: w, h: h, frames: frames };
}

function loadGif(u8) {
  var gif = decodeGif(u8);
  if (!gif.frames.length) throw new Error('no frames found');

  var full = document.createElement('canvas');
  full.width = gif.w; full.height = gif.h;
  var fx = full.getContext('2d');
  fx.fillStyle = '#fff'; fx.fillRect(0, 0, gif.w, gif.h);

  // Keep the whole animation: if it has more frames than fit, sample evenly and merge delays
  var total = gif.frames.length, keep = Math.min(total, MAX_FRAMES), accDelay = 0;
  gifFrames = [];
  var prevDisposal = 0, prev = null;
  for (var fi = 0; fi < total; fi++) {
    var f = gif.frames[fi];
    if (prevDisposal === 2 && prev) { fx.fillStyle = '#fff'; fx.fillRect(prev.x, prev.y, prev.w, prev.h); }
    fx.drawImage(f.canvas, f.x, f.y);
    accDelay += f.delay;
    if (Math.floor((fi + 1) * keep / total) > Math.floor(fi * keep / total)) {
      gifFrames.push({ work: toWork(full, 512, 256), delay: accDelay });
      accDelay = 0;
    }
    prevDisposal = f.disposal; prev = f;
  }
  $('gifNote').innerText = total > keep
    ? ('Sampled ' + keep + ' of ' + total + ' frames (timing preserved).')
    : (total + ' frames decoded.');

  curFrame = 0;
  srcImg = gifFrames[0].work;
  $('fDelay').value = clamp(gifFrames[0].delay, 20, 5000);
  setupCropperUI();
  syncFrameUI();
  updatePlay();
}

function stopGifState() {
  gifFrames = []; curFrame = 0;
  clearTimeout(playTimer); playTimer = null;
  $('playPrev').checked = false;
  $('gifControls').style.display = 'none';
  $('gifNote').innerText = '';
}

function syncFrameUI() {
  if (!gifFrames.length) return;
  updatingCropNums = false;
  $('fIdx').value = curFrame + 1;
  $('fTotal').innerText = gifFrames.length;
}
function jumpFrame(v) {
  if (!gifFrames.length) return;
  curFrame = clamp((parseInt(v) || 1) - 1, 0, gifFrames.length - 1);
  baseDirty = true;
  scheduleRender();
}
function stepFrame(d) {
  if (!gifFrames.length) return;
  curFrame = (curFrame + d + gifFrames.length) % gifFrames.length;
  baseDirty = true;
  syncFrameUI();
  scheduleRender();
}
function updatePlay() {
  clearTimeout(playTimer); playTimer = null;
  if ($('playPrev').checked && gifFrames.length > 1) {
    playTimer = setTimeout(function() {
      curFrame = (curFrame + 1) % gifFrames.length;
      baseDirty = true;
      syncFrameUI();
      scheduleRender();
      updatePlay();
    }, Math.max(20, parseInt($('fDelay').value) || 100));
  }
}

function cropChanged() { baseDirty = true; scheduleRender(); }
function scheduleRender() {
  if (rafPending) return;
  rafPending = true;
  requestAnimationFrame(function() { rafPending = false; renderPreview(); });
}

function resetCrop() {
  if (!srcImg) return;
  crop = {x:0, y:0, w:cropC.width, h:cropC.height};
  enforceLock();
  drawCrop();
  cropChanged();
}

function enforceLock() {
  if (!isLocked()) return;
  var w = crop.w, h = crop.h;
  if (w / h > 2) w = h * 2; else h = w / 2;
  crop.w = w; crop.h = h;
  crop.x = clamp(crop.x, 0, cropC.width - w);
  crop.y = clamp(crop.y, 0, cropC.height - h);
}

function toggleLock() {
  if (!srcImg) return;
  enforceLock();
  drawCrop();
  cropChanged();
}

function handlePoints() {
  var c = crop, mx = c.x + c.w / 2, my = c.y + c.h / 2, r = c.x + c.w, b = c.y + c.h;
  return [[c.x,c.y],[mx,c.y],[r,c.y],[c.x,my],[r,my],[c.x,b],[mx,b],[r,b]];
}

function drawCrop() {
  var W = cropC.width, H = cropC.height, c = crop, g = cropCtx;
  g.clearRect(0, 0, W, H);
  g.drawImage(srcImg, 0, 0, W, H);

  g.fillStyle = 'rgba(0,0,0,0.6)';
  g.fillRect(0, 0, W, c.y);
  g.fillRect(0, c.y + c.h, W, H - c.y - c.h);
  g.fillRect(0, c.y, c.x, c.h);
  g.fillRect(c.x + c.w, c.y, W - c.x - c.w, c.h);

  g.strokeStyle = '#fff';
  g.lineWidth = 1.5;
  g.strokeRect(c.x + 0.5, c.y + 0.5, c.w - 1, c.h - 1);

  g.strokeStyle = 'rgba(255,255,255,0.35)';
  g.lineWidth = 1;
  g.beginPath();
  for (var i = 1; i <= 2; i++) {
    g.moveTo(c.x + c.w * i / 3, c.y); g.lineTo(c.x + c.w * i / 3, c.y + c.h);
    g.moveTo(c.x, c.y + c.h * i / 3); g.lineTo(c.x + c.w, c.y + c.h * i / 3);
  }
  g.stroke();

  g.fillStyle = '#0d6efd';
  g.strokeStyle = '#fff';
  handlePoints().forEach(function(p) {
    g.fillRect(p[0] - 4, p[1] - 4, 8, 8);
    g.strokeRect(p[0] - 4, p[1] - 4, 8, 8);
  });

  updatingCropNums = true;
  $('cx').value = Math.round(c.x); $('cy').value = Math.round(c.y);
  $('cw').value = Math.round(c.w); $('ch').value = Math.round(c.h);
  $('cx').max = W; $('cy').max = H;
  updatingCropNums = false;
}

['cx','cy','cw','ch'].forEach(function(id) {
  document.addEventListener('DOMContentLoaded', function() {
    $(id).oninput = cropNumInput;
  });
});
function cropNumInput() {
  if (updatingCropNums || !srcImg) return;
  var x = clamp(parseInt($('cx').value) || 0, 0, cropC.width - MIN);
  var y = clamp(parseInt($('cy').value) || 0, 0, cropC.height - MIN);
  var w = clamp(parseInt($('cw').value) || MIN, MIN, cropC.width - x);
  var h = clamp(parseInt($('ch').value) || MIN, MIN, cropC.height - y);
  crop = {x:x, y:y, w:w, h:h};
  enforceLock();
  drawCrop();
  cropChanged();
}

function pos(e) {
  var r = cropC.getBoundingClientRect();
  return [
    (e.clientX - r.left - cropC.clientLeft) * cropC.width / cropC.clientWidth,
    (e.clientY - r.top - cropC.clientTop) * cropC.height / cropC.clientHeight
  ];
}

function hitTest(px, py) {
  var c = crop, r = c.x + c.w, b = c.y + c.h;
  var nearL = Math.abs(px - c.x) <= HIT, nearR = Math.abs(px - r) <= HIT;
  var nearT = Math.abs(py - c.y) <= HIT, nearB = Math.abs(py - b) <= HIT;
  var inX = px >= c.x - HIT && px <= r + HIT;
  var inY = py >= c.y - HIT && py <= b + HIT;
  var m = '';
  if (inX && nearT) m += 'n'; else if (inX && nearB) m += 's';
  if (inY && nearL) m += 'w'; else if (inY && nearR) m += 'e';
  if (m) return m;
  if (px > c.x && px < r && py > c.y && py < b) return 'move';
  return 'draw';
}

function cursorFor(m) {
  if (m === 'move') return 'move';
  if (m === 'draw') return 'crosshair';
  if (m === 'n' || m === 's') return 'ns-resize';
  if (m === 'e' || m === 'w') return 'ew-resize';
  if (m === 'nw' || m === 'se') return 'nwse-resize';
  return 'nesw-resize';
}

cropC.addEventListener('pointerdown', function(e) {
  if (!srcImg) return;
  e.preventDefault();
  cropC.setPointerCapture(e.pointerId);
  var p = pos(e);
  dsx = p[0]; dsy = p[1];
  dragMode = hitTest(p[0], p[1]);
  dragStart = {x:crop.x, y:crop.y, w:crop.w, h:crop.h};
});

cropC.addEventListener('pointermove', function(e) {
  if (!srcImg) return;
  var p = pos(e), px = p[0], py = p[1];
  var W = cropC.width, H = cropC.height;

  if (!dragMode) {
    cropC.style.cursor = cursorFor(hitTest(px, py));
    return;
  }
  e.preventDefault();
  var s = dragStart, lock = isLocked();

  if (dragMode === 'move') {
    crop = {
      x: clamp(s.x + (px - dsx), 0, W - s.w),
      y: clamp(s.y + (py - dsy), 0, H - s.h),
      w: s.w, h: s.h
    };
  } else if (dragMode === 'draw') {
    var x0 = dsx, y0 = dsy;
    var x1 = clamp(px, 0, W), y1 = clamp(py, 0, H);
    if (lock) {
      var ww = Math.abs(x1 - x0), hh = ww / 2;
      y1 = y0 + (y1 >= y0 ? hh : -hh);
      if (y1 < 0 || y1 > H) return;
    }
    crop = {x:Math.min(x0, x1), y:Math.min(y0, y1), w:Math.abs(x1 - x0), h:Math.abs(y1 - y0)};
  } else {
    var L = s.x, T = s.y, R = s.x + s.w, B = s.y + s.h;
    var hasW = dragMode.indexOf('w') >= 0, hasE = dragMode.indexOf('e') >= 0;
    var hasN = dragMode.indexOf('n') >= 0, hasS = dragMode.indexOf('s') >= 0;
    if (hasW) L = clamp(px, 0, R - MIN);
    if (hasE) R = clamp(px, L + MIN, W);
    if (hasN) T = clamp(py, 0, B - MIN);
    if (hasS) B = clamp(py, T + MIN, H);
    if (lock) {
      if (hasW || hasE) {
        var nh = (R - L) / 2;
        if (hasN) T = B - nh; else B = T + nh;
      } else {
        R = L + (B - T) * 2;
      }
      if (T < 0 || B > H || L < 0 || R > W) return;
    }
    crop = {x:L, y:T, w:R - L, h:B - T};
  }
  drawCrop();
  cropChanged();
});

function endDrag(e) {
  if (!dragMode) return;
  if (dragMode === 'draw' && (crop.w < MIN || crop.h < MIN)) crop = dragStart;
  dragMode = null;
  drawCrop();
  cropChanged();
}
cropC.addEventListener('pointerup', endDrag);
cropC.addEventListener('pointercancel', endDrag);

// ---------------- HIGH-QUALITY RESAMPLING ----------------
// Exact area-average (box) resize of a single-channel float image
function areaResize(src, sw, sh, dw, dh) {
  var tmp = new Float32Array(dw * sh), out = new Float32Array(dw * dh);
  var xr = sw / dw, yr = sh / dh;
  for (let dx = 0; dx < dw; dx++) {
    let s0 = dx * xr, s1 = s0 + xr, i0 = Math.floor(s0), i1 = Math.min(sw, Math.ceil(s1));
    for (let y = 0; y < sh; y++) {
      let sum = 0, ws = 0;
      for (let i = i0; i < i1; i++) {
        let w = Math.min(i + 1, s1) - Math.max(i, s0);
        if (w <= 0) continue;
        sum += src[y * sw + i] * w; ws += w;
      }
      tmp[y * dw + dx] = ws ? sum / ws : 0;
    }
  }
  for (let dy = 0; dy < dh; dy++) {
    let s0 = dy * yr, s1 = s0 + yr, j0 = Math.floor(s0), j1 = Math.min(sh, Math.ceil(s1));
    for (let x = 0; x < dw; x++) {
      let sum = 0, ws = 0;
      for (let j = j0; j < j1; j++) {
        let w = Math.min(j + 1, s1) - Math.max(j, s0);
        if (w <= 0) continue;
        sum += tmp[j * dw + x] * w; ws += w;
      }
      out[dy * dw + x] = ws ? sum / ws : 0;
    }
  }
  return out;
}

// Crop -> staged shrink -> linear-light luminance + chroma -> exact 128x64 average
function computeBase(srcCanvas) {
  var kx = srcCanvas.width / cropC.width, ky = srcCanvas.height / cropC.height;
  var cx = crop.x * kx, cy = crop.y * ky, cW = crop.w * kx, cH = crop.h * ky;
  cW = Math.min(cW, srcCanvas.width - cx);
  cH = Math.min(cH, srcCanvas.height - cy);
  var cur = srcCanvas;
  while (cW > 512 || cH > 256) {
    var nw = cW > 512 ? Math.max(512, Math.ceil(cW / 2)) : Math.max(128, Math.ceil(cW));
    var nh = cH > 256 ? Math.max(256, Math.ceil(cH / 2)) : Math.max(64, Math.ceil(cH));
    cur = drawTo(cur, cx, cy, cW, cH, nw, nh);
    cx = 0; cy = 0; cW = nw; cH = nh;
  }
  var fw = Math.max(128, Math.round(cW)), fh = Math.max(64, Math.round(cH));
  var fin = drawTo(cur, cx, cy, cW, cH, fw, fh);
  var px = fin.getContext('2d').getImageData(0, 0, fw, fh).data;
  var lum = new Float32Array(fw * fh);
  baseChroma = new Float32Array(fw * fh);
  for (let i = 0; i < fw * fh; i++) {
    var r = TO_LIN[px[i*4]], g = TO_LIN[px[i*4+1]], b = TO_LIN[px[i*4+2]];
    lum[i] = 0.2126 * r + 0.7152 * g + 0.0722 * b;
    baseChroma[i] = Math.max(r, g, b) - Math.min(r, g, b);
  }
  baseLin = areaResize(lum, fw, fh, 128, 64);
  // chroma must be resized with the same filter so it stays aligned with baseLin
  baseChroma = areaResize(baseChroma, fw, fh, 128, 64);
}

// ---------------- DITHERING ----------------
// [dx, dy, weight] + divisor
var KERNELS = {
  fs:     {d: 16, k: [[1,0,7],[-1,1,3],[0,1,5],[1,1,1]]},
  atk:    {d: 8,  k: [[1,0,1],[2,0,1],[-1,1,1],[0,1,1],[1,1,1],[0,2,1]]},
  jjn:    {d: 48, k: [[1,0,7],[2,0,5],[-2,1,3],[-1,1,5],[0,1,7],[1,1,5],[2,1,3],[-2,2,1],[-1,2,3],[0,2,5],[1,2,3],[2,2,1]]},
  stucki: {d: 42, k: [[1,0,8],[2,0,4],[-2,1,2],[-1,1,4],[0,1,8],[1,1,4],[2,1,2],[-2,2,1],[-1,2,2],[0,2,4],[1,2,2],[2,2,1]]}
};

function makeBayer(n) {
  var m = [[0]];
  while (m.length < n) {
    var s = m.length, r = [];
    for (let i = 0; i < s * 2; i++) {
      r[i] = [];
      for (let j = 0; j < s * 2; j++) {
        r[i][j] = 4 * m[i % s][j % s] + [[0, 2], [3, 1]][i >= s ? 1 : 0][j >= s ? 1 : 0];
      }
    }
    m = r;
  }
  return m;
}
var BAYER = makeBayer(8);

// Full black/white conversion pipeline. Returns 1024 bytes (1 bit per pixel, set = lit).
// `prev` (optional) is the previous frame's result, used to suppress flicker in GIFs.
function computeBits(srcCanvas, prev) {
  if (baseSrc !== srcCanvas || baseDirty) { computeBase(srcCanvas); baseSrc = srcCanvas; baseDirty = false; }

  var W = 128, H = 64, N = W * H;
  var g = new Float32Array(N);

  // Saturation boost in linear light: colorful regions get pushed toward black/white
  // extremes so colored subjects stay recognizable on a 1-bit display
  var sat = +$('sat').value;
  for (let i = 0; i < N; i++) {
    var boost = 1 + (sat / 100) * 3 * baseChroma[i];
    g[i] = linToSrgb255(0.5 + (baseLin[i] - 0.5) * boost);
  }

  // Auto levels: stretch 0.5%..99.5% percentiles to full range.
  // For GIFs a single averaged range is locked across all frames (no brightness pumping).
  if ($('autoLv').checked) {
    var L = forcedLv;
    if (!L) {
      var hist = new Uint32Array(256);
      for (let i = 0; i < N; i++) hist[Math.min(255, Math.round(g[i]))]++;
      var lo = 0, hi = 255, acc = 0, cut = Math.max(1, Math.floor(N * 0.005));
      for (lo = 0; lo < 255; lo++) { acc += hist[lo]; if (acc >= cut) break; }
      acc = 0;
      for (hi = 255; hi > 0; hi--) { acc += hist[hi]; if (acc >= cut) break; }
      L = [lo, hi];
    }
    if (lvLog) lvLog.push(L);
    if (L[1] - L[0] > 8) {
      for (let i = 0; i < N; i++) g[i] = clamp((g[i] - L[0]) * 255 / (L[1] - L[0]), 0, 255);
    }
  }

  // Brightness / contrast / gamma
  var bri = +$('bri').value * 2, con = +$('con').value * 2, gam = +$('gam').value;
  var cf = (259 * (con + 255)) / (255 * (259 - con));
  for (let i = 0; i < N; i++) {
    let v = clamp(cf * (g[i] - 128) + 128 + bri, 0, 255);
    if (gam !== 1) v = 255 * Math.pow(v / 255, 1 / gam);
    g[i] = v;
  }

  // Black/white point re-map: deeper blacks, cleaner whites
  var bp = +$('bp').value, wp = +$('wp').value;
  if (wp <= bp) wp = bp + 1;
  if (bp > 0 || wp < 255) {
    for (let i = 0; i < N; i++) g[i] = clamp((g[i] - bp) * 255 / (wp - bp), 0, 255);
  }

  // Detail-preserving unsharp mask: full strength on edges, gentle on flat areas
  var shp = +$('shp').value;
  if (shp > 0) {
    var bl = new Float32Array(N);
    for (let y = 0; y < H; y++) {
      for (let x = 0; x < W; x++) {
        let s = 0;
        for (let dy = -1; dy <= 1; dy++) {
          for (let dx = -1; dx <= 1; dx++) {
            let xx = clamp(x + dx, 0, W - 1), yy = clamp(y + dy, 0, H - 1);
            s += g[yy * W + xx] * (2 - Math.abs(dx)) * (2 - Math.abs(dy));
          }
        }
        bl[y * W + x] = s / 16;
      }
    }
    for (let i = 0; i < N; i++) {
      let d = g[i] - bl[i];
      // flat regions get 0.35x sharpening (no gritty noise), edges get up to 1x
      let boost2 = 0.35 + 0.65 * Math.min(1, Math.abs(d) / 20);
      g[i] = clamp(g[i] + shp * boost2 * d, 0, 255);
    }
  }

  if ($('invertOn').checked) for (let i = 0; i < N; i++) g[i] = 255 - g[i];

  var pre = Float32Array.from(g);   // tone-mapped image before dithering (for temporal stabilisation)

  // Quantize to 1-bit (1 = lit pixel)
  var algo = $('algo').value, out = new Uint8Array(1024);
  if (algo === 'thr') {
    var t = +$('thr').value;
    for (let y = 0; y < H; y++) {
      for (let x = 0; x < W; x++) {
        if (g[y * W + x] >= t) out[y * 16 + (x >> 3)] |= (0x80 >> (x & 7));
      }
    }
  } else if (algo === 'bayer') {
    for (let y = 0; y < H; y++) {
      for (let x = 0; x < W; x++) {
        let t = (BAYER[y & 7][x & 7] + 0.5) / 64 * 255;
        if (g[y * W + x] > t) out[y * 16 + (x >> 3)] |= (0x80 >> (x & 7));
      }
    }
  } else {
    var K = KERNELS[algo];
    for (let y = 0; y < H; y++) {
      let ltr = (y % 2 === 0);                 // serpentine scan
      for (let xi = 0; xi < W; xi++) {
        let x = ltr ? xi : W - 1 - xi;
        let i = y * W + x, old = g[i], nw = old >= 128 ? 255 : 0;
        if (nw) out[y * 16 + (x >> 3)] |= (0x80 >> (x & 7));
        let err = old - nw;
        for (let k = 0; k < K.k.length; k++) {
          let e = K.k[k];
          let nx = x + (ltr ? e[0] : -e[0]), ny = y + e[1];
          if (nx < 0 || nx >= W || ny >= H) continue;
          g[ny * W + nx] += err * e[2] / K.d;
        }
      }
    }
  }

  // Temporal stabilisation: pixels whose brightness barely changed keep their previous dot
  if (prev && prev.pre) {
    for (let i = 0; i < N; i++) {
      if (Math.abs(pre[i] - prev.pre[i]) < 14) {
        let bi = (i >> 7) * 16 + ((i & 127) >> 3), m = 0x80 >> (i & 7);
        if (prev[bi] & m) out[bi] |= m; else out[bi] &= ~m;
      }
    }
  }
  out.pre = pre;
  return out;
}

function renderPreview() {
  if (!srcImg || crop.w < 1 || crop.h < 1) return;
  var src = gifFrames.length ? gifFrames[curFrame].work : srcImg;
  var bits = computeBits(src);

  var ctx = $('preview').getContext('2d');
  var id = ctx.createImageData(128, 64);
  for (let y = 0; y < 64; y++) {
    for (let x = 0; x < 128; x++) {
      var lit = (bits[y * 16 + (x >> 3)] >> (7 - (x & 7))) & 1;
      var v = lit ? 255 : 0;
      var o = (y * 128 + x) * 4;
      id.data[o] = id.data[o+1] = id.data[o+2] = v;
      id.data[o+3] = 255;
    }
  }
  ctx.putImageData(id, 0, 0);
  syncFrameUI();
}

function resetAdjust() {
  [['bri', 0], ['con', 0], ['gam', 1], ['sat', 0], ['shp', 1.2], ['bp', 0], ['wp', 255], ['thr', 128]].forEach(function(p) {
    var e = $(p[0]);
    e.value = p[1];
    var row = e.parentElement;
    var out = row.querySelector('output');
    if (out) out.value = p[1];
    var n = row.querySelector('input[type=number]');
    if (n) n.value = p[1];
  });
  $('autoLv').checked = true;
  $('invertOn').checked = false;
  $('algo').value = 'fs';
  scheduleRender();
}

function showProgress(f, msg) {
  $('upProg').style.display = 'block';
  $('upBar').value = f;
  $('upTxt').innerText = msg || '';
}
function hideProgress() {
  $('upProg').style.display = 'none';
  $('upBar').value = 0;
}

// Binary multipart upload with real progress
function sendBin(buf, okMsg) {
  var fd = new FormData();
  fd.append('f', new Blob([buf]), 'anim.bin');
  var x = new XMLHttpRequest();
  x.open('POST', '/upload_anim');
  x.upload.onprogress = function(e) {
    if (e.lengthComputable) showProgress(e.loaded / e.total, 'Uploading ' + Math.round(100 * e.loaded / e.total) + '%');
  };
  x.onload  = function() { hideProgress(); alert(x.status == 200 ? okMsg : 'Upload failed: ' + x.responseText); };
  x.onerror = function() { hideProgress(); alert('Network error!'); };
  showProgress(0, 'Uploading...');
  x.send(fd);
}

function uploadBitmap() {
  if (!srcImg) { alert('Choose an image first!'); return; }
  if (gifFrames.length) { uploadGif(); return; }
  var buf = new Uint8Array(4 + 1026);
  buf[0] = 1;                                   // 1 frame
  buf[4] = 1000 & 255; buf[5] = 1000 >> 8;      // delay (ignored for 1 frame)
  buf.set(computeBits(srcImg), 6);
  sendBin(buf, 'Image synced to OLED!');
}

async function uploadGif() {
  var n = gifFrames.length;
  var fixed = $('fixDelay').checked, fdl = clamp(parseInt($('fDelay').value) || 100, 20, 5000);

  // Pass 1: measure auto-levels per frame, then lock one average for ALL frames
  forcedLv = null; lvLog = [];
  for (var i = 0; i < n; i++) {
    computeBits(gifFrames[i].work);
    showProgress(0.4 * (i + 1) / n, 'Analysing ' + (i + 1) + '/' + n);
    await new Promise(function(r) { setTimeout(r, 0); });
  }
  if (lvLog.length) {
    var lo = 0, hi = 0;
    lvLog.forEach(function(l) { lo += l[0]; hi += l[1]; });
    forcedLv = [lo / lvLog.length, hi / lvLog.length];
  }
  lvLog = null;

  // Pass 2: render with temporal stabilisation
  var buf = new Uint8Array(4 + n * 1026);
  buf[0] = n & 255; buf[1] = n >> 8;
  var prev = null;
  for (var i = 0; i < n; i++) {
    var bits = computeBits(gifFrames[i].work, prev);
    prev = bits;
    var d = fixed ? fdl : clamp(gifFrames[i].delay, 20, 65535);
    var o = 4 + i * 1026;
    buf[o] = d & 255; buf[o + 1] = d >> 8;
    buf.set(bits, o + 2);
    showProgress(0.4 + 0.3 * (i + 1) / n, 'Rendering ' + (i + 1) + '/' + n);
    await new Promise(function(r) { setTimeout(r, 0); });
  }
  forcedLv = null;
  baseDirty = true;
  scheduleRender();
  sendBin(buf, 'GIF synced! (' + n + ' frames)');
}

bindPairs();
buildFaces();
buildTz();
applyAccent();
loadSettings();
loadTodos();
</script>
</body>
</html>
)rawliteral";

void handleRoot() {
  server.send_P(200, "text/html", INDEX_HTML);
}

void handleSetMode() {
  if (server.hasArg("m")) {
    int m = server.arg("m").toInt();
    if (m >= 0 && m <= 6) {
      activeMode = m;
      if (m == 3) { mqX = 128; mqLast = millis(); }
      cfg.lastMode = m;
      markDirty();
    }
  }
  server.send(204);
}

// ---------------- SETTINGS HANDLERS ----------------
void handleSettingsGet() {
  String j = "{\"deviceName\":\"" + jsonEsc(cfg.deviceName) + "\",\"bootText\":\"" + jsonEsc(cfg.bootText) + "\",";
  for (int i = 0; i < N_INT_KEYS; i++) {
    j += "\"" + String(INT_KEYS[i].key) + "\":" + String(*INT_KEYS[i].ptr) + ",";
  }
  j += "\"msgs\":[";
  for (size_t i = 0; i < marqueeMsgs.size(); i++) {
    if (i) j += ",";
    j += "\"" + jsonEsc(marqueeMsgs[i]) + "\"";
  }
  j += "]}";
  server.send(200, "application/json", j);
}

// /set?key=value&key2=value2 ... (any key from INT_KEYS, deviceName, bootText, anim)
void handleSettingsSet() {
  for (int i = 0; i < server.args(); i++) applySetting(server.argName(i), server.arg(i));
  applyDisplaySettings();
  saveSettings();
  server.send(204);
}

void handleExport() {
  server.sendHeader("Content-Disposition", "attachment; filename=iot-hub-settings.txt");
  server.send(200, "text/plain", settingsText());
}

void handleImport() {
  String body = server.arg("plain");
  if (body.length() < 3 || body.length() > 4096) {
    server.send(400, "text/plain", "Bad settings file");
    return;
  }
  parseSettings(body);
  mqIdx = 0;
  applyDisplaySettings();
  saveSettings();
  server.send(200, "text/plain", "OK");
}

void handleResetSettings() {
  cfg = Settings();
  currentAnimation = "Stars";
  marqueeMsgs.clear();
  marqueeMsgs.push_back(DEFAULT_MSG);
  mqIdx = 0;
  applyDisplaySettings();
  saveSettings();
  server.send(204);
}

// ---------------- MARQUEE MESSAGE HANDLERS ----------------
void handleMqAdd() {
  String m = cleanText(server.arg("text"), 100);
  if (m.length() && marqueeMsgs.size() < MAX_MSGS) {
    marqueeMsgs.push_back(m);
    saveSettings();
  }
  server.send(204);
}

void handleMqDel() {
  if (server.hasArg("id")) {
    int id = server.arg("id").toInt();
    if (id >= 0 && id < (int)marqueeMsgs.size()) {
      marqueeMsgs.erase(marqueeMsgs.begin() + id);
      if (marqueeMsgs.empty()) marqueeMsgs.push_back(DEFAULT_MSG);
      mqIdx = 0;
      saveSettings();
    }
  }
  server.send(204);
}

void handleMqEdit() {
  if (server.hasArg("id")) {
    int id = server.arg("id").toInt();
    String m = cleanText(server.arg("text"), 100);
    if (id >= 0 && id < (int)marqueeMsgs.size() && m.length()) {
      marqueeMsgs[id] = m;
      saveSettings();
    }
  }
  server.send(204);
}

void handleMqClear() {
  marqueeMsgs.clear();
  marqueeMsgs.push_back(DEFAULT_MSG);
  mqIdx = 0;
  saveSettings();
  server.send(204);
}

// ---------------- STREAMING IMAGE / GIF UPLOAD ----------------
File upFile;

void handleAnimUploadData() {
  HTTPUpload& up = server.upload();
  if (up.status == UPLOAD_FILE_START) {
    animClose();
    LittleFS.remove("/logo.anim");   // free the space first so bigger GIFs fit
    LittleFS.remove("/up.tmp");
    upFile = LittleFS.open("/up.tmp", "w");
  } else if (up.status == UPLOAD_FILE_WRITE) {
    if (upFile) upFile.write(up.buf, up.currentSize);
  } else if (up.status == UPLOAD_FILE_END) {
    if (upFile) upFile.close();
  } else if (up.status == UPLOAD_FILE_ABORTED) {
    if (upFile) upFile.close();
    LittleFS.remove("/up.tmp");
  }
}

void handleAnimUploadDone() {
  wake();
  File f = LittleFS.open("/up.tmp", "r");
  bool ok = false;
  if (f && f.size() >= 4) {
    uint8_t h[4];
    f.read(h, 4);
    uint16_t n = h[0] | (h[1] << 8);
    ok = n > 0 && f.size() == 4 + (size_t)n * FRAME_REC;   // detects truncated / disk-full uploads
  }
  if (f) f.close();
  if (ok) {
    LittleFS.remove("/logo.anim");
    LittleFS.rename("/up.tmp", "/logo.anim");
    activeMode = 4;
    anim.lastTry = 0;
    server.send(200, "text/plain", "OK");
  } else {
    LittleFS.remove("/up.tmp");
    server.send(400, "text/plain", "Incomplete file (not enough space?)");
  }
}

// Free flash (counting the current animation, which is replaced on upload)
void handleFsInfo() {
  FSInfo i;
  LittleFS.info(i);
  size_t freeB = i.totalBytes - i.usedBytes;
  File a = LittleFS.open("/logo.anim", "r");
  if (a) { freeB += a.size(); a.close(); }
  server.send(200, "application/json", "{\"free\":" + String((unsigned long)freeB) + "}");
}

// ---------------- TO-DO HANDLERS ----------------
bool validTodoId(int id) { return id >= 0 && id < (int)todoList.size(); }

String cleanTask(String t) {
  t.replace("\r", " ");
  t.replace("\n", " ");
  t.trim();
  if (t.length() > 60) t = t.substring(0, 60);
  return t;
}

String jsonEsc(const String &s) {
  String o;
  o.reserve(s.length() + 8);
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c == '"' || c == '\\') { o += '\\'; o += c; }
    else if ((uint8_t)c < 0x20) o += ' ';
    else o += c;
  }
  return o;
}

void handleTodosJSON() {
  String j = "[";
  for (size_t i = 0; i < todoList.size(); i++) {
    if (i) j += ",";
    j += "{\"t\":\"" + jsonEsc(todoList[i].text) + "\",\"d\":" + String(todoList[i].done ? 1 : 0) + "}";
  }
  j += "]";
  server.send(200, "application/json", j);
}

void handleAddTodo() {
  String t = cleanTask(server.arg("task"));
  if (t.length() && todoList.size() < MAX_TODOS) {
    todoList.push_back({t, false});
    saveTodos();
  }
  server.send(204);
}

void handleDeleteTodo() {
  if (server.hasArg("id")) {
    int id = server.arg("id").toInt();
    if (validTodoId(id)) {
      todoList.erase(todoList.begin() + id);
      saveTodos();
    }
  }
  server.send(204);
}

void handleToggleTodo() {
  if (server.hasArg("id")) {
    int id = server.arg("id").toInt();
    if (validTodoId(id)) {
      todoList[id].done = !todoList[id].done;
      saveTodos();
    }
  }
  server.send(204);
}

void handleEditTodo() {
  if (server.hasArg("id")) {
    int id = server.arg("id").toInt();
    String t = cleanTask(server.arg("task"));
    if (validTodoId(id) && t.length()) {
      todoList[id].text = t;
      saveTodos();
    }
  }
  server.send(204);
}

void handleMoveTodo() {
  if (server.hasArg("id")) {
    int id = server.arg("id").toInt();
    int j = id + (server.arg("dir").toInt() < 0 ? -1 : 1);
    if (validTodoId(id) && validTodoId(j)) {
      Todo tmp = todoList[id];
      todoList[id] = todoList[j];
      todoList[j] = tmp;
      saveTodos();
    }
  }
  server.send(204);
}

void handleClearDone() {
  for (int i = (int)todoList.size() - 1; i >= 0; i--) {
    if (todoList[i].done) todoList.erase(todoList.begin() + i);
  }
  saveTodos();
  server.send(204);
}

void handleClearTodo() {
  todoList.clear();
  saveTodos();
  server.send(204);
}

void handleAnim() {
  if (server.hasArg("style")) {
    String st = server.arg("style");
    if (st == "Stars" || st == "Moon" || st == "DaySky" || st == "LofiGarden") currentAnimation = st;
  }
  activeMode = 6;
  cfg.lastMode = 6;
  markDirty();
  server.send(204);
}
