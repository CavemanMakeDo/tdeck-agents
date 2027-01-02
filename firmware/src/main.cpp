// tdeck-agents (https://github.com/CavemanMakeDo/tdeck-agents): type or talk to your AI agents
// from a LilyGO T-Deck / T-Deck Plus, through the tdeck-agents relay on your network.
// SPDX-License-Identifier: GPL-3.0-only
//
// First run: Wi-Fi from the web flasher (Improv serial) or the keyboard; the relay is found over
// mDNS (or typed in); the deck shows a 6-digit code to approve with `tdeck-agents pair <code>`.
// Controls: trackball left/right = agent, up/down = scroll, hold the trackball = talk (release to
// send), short press = stop speech. Enter sends; Enter on an empty line opens Settings.
// Commands: /new /again /mute /talk /vol N /lock /wifi /settings. USB serial: show | set <key> <value> | mic | reboot.
#include <Arduino.h>
#include <ArduinoJson.h>
#include <Audio.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <SD.h>
#include <SPI.h>
#include <TFT_eSPI.h>
#include <ESPmDNS.h>
#include <WiFi.h>
#include <Wire.h>
#include <driver/i2s.h>
#include <mbedtls/md.h>
#include <mbedtls/pkcs5.h>
#include <vector>

#include "battery.h"
#include "es7210.h"
#include "lock.h"
#include "trackball.h"
#include "version.h"

// ---- pins (LilyGO utilities.h) ----
#define PIN_POWERON 10
#define PIN_I2S_WS 5
#define PIN_I2S_BCK 7
#define PIN_I2S_DOUT 6
#define PIN_I2C_SDA 18
#define PIN_I2C_SCL 8
#define PIN_BAT_ADC 4
#define PIN_SD_CS 39
#define PIN_TFT_CS 12
#define PIN_RADIO_CS 9
#define PIN_TFT_BL 42
#define PIN_SPI_MOSI 41
#define PIN_SPI_MISO 38
#define PIN_SPI_SCK 40
#define PIN_TB_UP 3
#define PIN_TB_DOWN 15
#define PIN_TB_LEFT 1
#define PIN_TB_RIGHT 2
#define PIN_TB_PRESS 0
#define PIN_MIC_MCLK 48
#define PIN_MIC_LRCK 21
#define PIN_MIC_SCK 47
#define PIN_MIC_DIN 14
#define KB_ADDR 0x55
#define MIC_I2S I2S_NUM_1

static const int MAX_AGENTS = 6;
struct AgentInfo {
  String id, name;
  uint16_t color;
};
static std::vector<AgentInfo> agents;  // from the relay's /v1/agents
static volatile int nAgents = 0;
static String hostname = "tdeck-agents";
static volatile bool wifiBusy = false;    // a scan or new Wi-Fi settings: don't retry the old ones
static volatile bool improvDone = false;  // Wi-Fi arrived from the web flasher
static volatile bool demoMode = false;    // `demo <scene>` over serial: canned agents, no network
static String pairCode;                // shown while waiting for `tdeck-agents pair <code>`
static const int MAX_MSGS = 60, MAX_TEXT = 4000;
static const int RATE = 16000, MAX_REC_S = 20;

struct Msg {
  uint32_t seq;
  char role;  // u user, a agent, s system
  String text;
};

enum JobType { JOB_TEXT, JOB_VOICE, JOB_NEW };
struct Job {
  JobType type;
  int agent;
  String text;
  int16_t *pcm;
  size_t samples;
  bool speak;
};

// ---- shared state ----
static TFT_eSPI tft;
static TFT_eSprite spr(&tft);
static Preferences prefs;
static SemaphoreHandle_t dataMx, spiMx;
static QueueHandle_t jobQ, playQ;
static std::vector<Msg> msgs[MAX_AGENTS];
static bool unread[MAX_AGENTS];
static String lastReply[MAX_AGENTS];  // most recent spoken reply per agent, for /again
static volatile int cur = 0, scrollBack = 0;
static volatile bool dirty = true, sdOk = false, historyLoaded = false, settingsOpen = false;
static volatile int volume = 18, pending = 0;
// settings (NVS): speakMode 0 off / 1 voice messages / 2 always; sleepIdx into SLEEP_MS;
// talkTo 0 = this tab, 1 = by name ("Nova, ...")
static volatile int speakMode = 1, brightness = 16, sleepIdx = 1, talkTo = 0, selRow = 0;
static volatile bool pingOn = true, awaiting[MAX_AGENTS], expectAudio[MAX_AGENTS];
static volatile uint32_t lastActivity = 0;
static bool asleep = false;
// optional lock: a salted hash of the PIN in NVS; locked at boot, when the screen sleeps and by /lock
static bool lockOn = false, locked = false;
static uint8_t lockSalt[16], lockHash[32];
static int lockFails = 0;             // wrong tries in a row; in NVS, so a restart doesn't clear them
static uint32_t lockWaitFrom = 0;     // the current wait started here
static String lockInput, lockNote;
static const uint32_t SLEEP_MS[4] = {30000, 60000, 300000, 0};
static const char *SLEEP_NAMES[4] = {"30 s", "1 min", "5 min", "Never"};
static const char *SPEAK_NAMES[3] = {"Off", "Voice msgs", "Always"};
static volatile uint32_t lastSeq = 0;
static String input, status = "", ssid, pass, relay, token;
static volatile int tbUp, tbDown, tbLeft, tbRight;
static int micSlots = 2, micSlot = 0;  // ES7210 TDM layout: verified with the "mic" serial command
static BatteryMonitor batteryMonitor;

// ---------------------------------------------------------------- helpers
static String asciiOnly(const String &in) {
  // The built-in fonts are ASCII: fold common UTF-8 punctuation, drop the rest (emoji etc.).
  String out;
  out.reserve(in.length());
  for (size_t i = 0; i < in.length(); i++) {
    uint8_t c = in[i];
    if (c < 0x80) {
      if (c == '\t') c = ' ';
      if (c >= 0x20 || c == '\n') out += (char)c;
      continue;
    }
    uint32_t cp = 0;
    int extra = (c >= 0xF0) ? 3 : (c >= 0xE0) ? 2 : (c >= 0xC0) ? 1 : 0;
    cp = c & (0x3F >> extra);
    for (int k = 0; k < extra && i + 1 < in.length(); k++) cp = (cp << 6) | (in[++i] & 0x3F);
    if (cp == 0x2018 || cp == 0x2019) out += '\'';
    else if (cp == 0x201C || cp == 0x201D) out += '"';
    else if (cp == 0x2013 || cp == 0x2014) out += '-';
    else if (cp == 0x2026) out += "...";
    else if (cp == 0x00B0) out += " deg";
    else if (cp == 0x00A0) out += ' ';
  }
  return out;
}

static String plain(const String &md) {
  // Light markdown cleanup for a 320 px screen.
  String t = asciiOnly(md);
  t.replace("**", "");
  t.replace("__", "");
  t.replace("`", "");
  t.replace("\n\n\n", "\n\n");
  return t;
}

static int agentIndex(const char *id) {
  for (int i = 0; i < nAgents; i++)
    if (id && agents[i].id == id) return i;
  return -1;
}

static void setStatus(const String &s) {
  if (demoMode) return;  // demo scenes own the screen
  xSemaphoreTake(dataMx, portMAX_DELAY);
  status = s;
  dirty = true;
  xSemaphoreGive(dataMx);
}

static void addMsg(int agent, uint32_t seq, char role, const String &text) {
  if (agent < 0) return;
  xSemaphoreTake(dataMx, portMAX_DELAY);
  auto &v = msgs[agent];
  bool dup = false;
  for (auto &m : v)
    if (m.seq == seq && seq) dup = true;
  if (!dup) {
    String t = plain(text);
    if ((int)t.length() > MAX_TEXT) t = t.substring(0, MAX_TEXT) + "...";
    v.push_back({seq, role, t});
    if ((int)v.size() > MAX_MSGS) v.erase(v.begin());
    if (agent != cur && role == 'a') unread[agent] = true;
    if (agent == cur) scrollBack = 0;
    dirty = true;
  }
  xSemaphoreGive(dataMx);
}

static int batteryPct() { return batteryMonitor.percent(); }

static void sampleBattery() {
  static uint32_t lastSample = 0;
  static bool haveSample = false;
  uint32_t now = millis();
  if (haveSample && now - lastSample < 1000) return;
  haveSample = true;
  lastSample = now;
  int mv = analogReadMilliVolts(PIN_BAT_ADC) * 2;
  if (batteryMonitor.update(mv) && !demoMode)
    addMsg(cur, 0, 's', String("Battery low: ") + String(batteryPct()) + "%. Time to charge.");
}

static String url(const String &path) { return relay + path; }

// ---------------------------------------------------------------- display (Storm Noir)
// Palette from Sean's Home Assistant theme (home-assistant/server/config/themes/storm-noir.yaml).
static constexpr uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) {
  return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
}
static uint16_t blend(uint16_t fg, uint16_t bg, float a) {  // a = fg opacity 0..1
  int fr = (fg >> 11) & 31, fgc = (fg >> 5) & 63, fb = fg & 31;
  int br = (bg >> 11) & 31, bgc = (bg >> 5) & 63, bb = bg & 31;
  return ((int)(br + (fr - br) * a) << 11) | ((int)(bgc + (fgc - bgc) * a) << 5) | (int)(bb + (fb - bb) * a);
}
static const uint16_t C_BG = rgb(0x07, 0x09, 0x0D), C_BG2 = rgb(0x0D, 0x11, 0x17), C_CARD = rgb(0x12, 0x18, 0x22);
static const uint16_t C_TEXT = rgb(0xE6, 0xF0, 0xFA), C_TEXT2 = rgb(0x9A, 0xA4, 0xB2), C_DIM = rgb(0x5B, 0x65, 0x73);
static const uint16_t C_ICON = rgb(0x6B, 0x76, 0x86), C_CYAN = rgb(0x5E, 0xC8, 0xFF), C_VIOLET = rgb(0xA7, 0x8B, 0xFA);
static const uint16_t C_OK = rgb(0x9B, 0xE1, 0x5D), C_WARN = rgb(0xF6, 0xE0, 0x5E), C_ERR = rgb(0xFF, 0x6B, 0x5B);
static uint16_t hexColor(const char *h) {  // "#5EC8FF" -> RGB565
  if (!h || h[0] != '#' || strlen(h) != 7) return C_CYAN;
  long v = strtol(h + 1, nullptr, 16);
  return rgb((v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF);
}
#define COLOR(i) (agents[i].color)
#define NAME(i) (agents[i].name)
#define AID(i) (agents[i].id)
#define F_BODY &FreeSans9pt7b
#define F_BOLD &FreeSansBold9pt7b
#define F_TITLE &FreeSansBold12pt7b

static TFT_eSprite bgSpr(&tft);
static volatile int micLevel = 0;  // 0..100 while recording, for the meter

static void makeBackground() {
  // Vertical #07090D -> #0A0F16 -> #06080B, a cyan glow top-left and a violet glow top-right.
  bgSpr.setColorDepth(16);
  bgSpr.createSprite(320, 240);
  for (int y = 0; y < 240; y++) {
    float t = y / 239.0f;
    uint16_t base = t < 0.55f ? blend(rgb(0x0A, 0x0F, 0x16), C_BG, t / 0.55f)
                              : blend(rgb(0x06, 0x08, 0x0B), rgb(0x0A, 0x0F, 0x16), (t - 0.55f) / 0.45f);
    for (int x = 0; x < 320; x++) {
      float d1 = sqrtf(sq((x - 38) / 190.0f) + sq((y + 20) / 110.0f));
      float d2 = sqrtf(sq((x - 336) / 150.0f) + sq((y - 5) / 95.0f));
      uint16_t c = base;
      if (d1 < 1) c = blend(C_CYAN, c, 0.20f * (1 - d1) * (1 - d1));
      if (d2 < 1) c = blend(C_VIOLET, c, 0.13f * (1 - d2) * (1 - d2));
      bgSpr.drawPixel(x, y, c);
    }
  }
}

static void paintBackground() { memcpy(spr.getPointer(), bgSpr.getPointer(), 320 * 240 * 2); }

static int textW(const String &s, const GFXfont *f) {
  spr.setFreeFont(f);
  return spr.textWidth(s);
}

static void text(const String &s, int x, int y, uint16_t col, const GFXfont *f, uint8_t datum = TL_DATUM) {
  spr.setFreeFont(f);
  spr.setTextDatum(datum);
  spr.setTextColor(col);
  spr.drawString(s, x, y);
}

static void wrapLines(const String &txt, int width, std::vector<String> &out) {
  spr.setFreeFont(F_BODY);
  int start = 0, n = txt.length();
  while (start <= n) {
    int nl = txt.indexOf('\n', start);
    String para = txt.substring(start, nl < 0 ? n : nl);
    String line;
    int i = 0;
    while (i < (int)para.length()) {
      int sp = para.indexOf(' ', i);
      String word = para.substring(i, sp < 0 ? para.length() : sp);
      String trial = line.length() ? line + " " + word : word;
      if (spr.textWidth(trial) > width && line.length()) {
        out.push_back(line);
        line = word;
      } else {
        line = trial;
      }
      while (spr.textWidth(line) > width) {  // a very long word (URL): hard split
        int k = line.length() - 1;
        while (k > 1 && spr.textWidth(line.substring(0, k)) > width) k--;
        out.push_back(line.substring(0, k));
        line = line.substring(k);
      }
      i = (sp < 0) ? para.length() : sp + 1;
    }
    out.push_back(line);
    if (nl < 0) break;
    start = nl + 1;
  }
}

static void drawWifi(int x, int y) {  // three bars, bottom-aligned at y
  bool on = WiFi.isConnected();
  if (demoMode) on = true;
  int rssi = demoMode ? -48 : on ? WiFi.RSSI() : -100, bars = rssi > -60 ? 3 : rssi > -72 ? 2 : rssi > -85 ? 1 : 0;
  for (int i = 0; i < 3; i++) {
    int h = 4 + i * 3;
    spr.fillRoundRect(x + i * 4, y - h, 3, h, 1, i < bars ? C_CYAN : blend(C_ICON, C_BG, 0.35f));
  }
  if (!on) spr.drawLine(x - 1, y - 11, x + 11, y + 1, C_ERR);
}

static void drawBattery(int x, int y) {
  int p = batteryPct();
  uint16_t c = p > 40 ? C_OK : p > 15 ? C_WARN : C_ERR;
  spr.drawRoundRect(x, y, 20, 10, 2, C_ICON);
  spr.fillRect(x + 20, y + 3, 2, 4, C_ICON);
  spr.fillRoundRect(x + 2, y + 2, max(1, 16 * p / 100), 6, 1, c);
}

struct Block {
  std::vector<String> lines;
  char role;
  int h;
};

static const int HEADER_H = 27, INPUT_TOP = 208, LINE_H = 19, BUBBLE_W = 252, PAD = 6;

static void splash(const String &line1, const String &line2);
static void renderPairing();
static void renderLock();

static void render() {
  if (locked) return renderLock();
  if (pairCode.length()) return renderPairing();
  if (nAgents == 0) {
    dirty = false;
    return splash(WiFi.isConnected() ? "Looking for the relay..." : "Joining Wi-Fi...", status);
  }
  xSemaphoreTake(dataMx, portMAX_DELAY);
  dirty = false;
  int agent = cur;
  std::vector<Block> blocks;
  for (auto &m : msgs[agent]) {
    Block b;
    b.role = m.role;
    wrapLines(m.text, m.role == 's' ? 300 : BUBBLE_W - 2 * PAD - 4, b.lines);
    b.h = b.lines.size() * LINE_H + (m.role == 's' ? 4 : 2 * PAD + 2);
    blocks.push_back(b);
  }
  if (awaiting[agent]) {  // "thinking" bubble until the reply lands
    Block t;
    t.role = 't';
    t.h = 26;
    blocks.push_back(t);
  }
  String st = status, in = input;
  bool un[MAX_AGENTS];
  for (int i = 0; i < MAX_AGENTS; i++) un[i] = unread[i];
  int na = nAgents;
  int back = scrollBack;
  xSemaphoreGive(dataMx);
  uint16_t ac = COLOR(agent);

  paintBackground();

  // ---- messages: laid out bottom-up; trackball up scrolls back (in lines)
  const int top = HEADER_H + 4, bottom = INPUT_TOP - 6, gap = 6;
  int total = 0;
  for (auto &b : blocks) total += b.h + gap;
  int maxBack = max(0, total - (bottom - top));
  int offset = min(back * LINE_H, maxBack);
  int y = bottom + offset;
  for (int i = blocks.size() - 1; i >= 0 && y > top; i--) {
    Block &b = blocks[i];
    y -= b.h;
    if (y + b.h < top - LINE_H || y > bottom) {
      y -= gap;
      continue;
    }
    if (b.role == 't') {
      spr.fillRoundRect(6, y, 56, b.h, 8, C_CARD);
      spr.drawRoundRect(6, y, 56, b.h, 8, blend(ac, C_CARD, 0.30f));
      int ph = (millis() / 300) % 3;
      for (int k = 0; k < 3; k++) spr.fillCircle(21 + k * 13, y + 13, 3, k == ph ? ac : blend(ac, C_CARD, 0.35f));
      y -= gap;
      continue;
    }
    if (b.role == 's') {
      for (size_t j = 0; j < b.lines.size(); j++) text(b.lines[j], 160, y + 2 + j * LINE_H, C_DIM, F_BODY, TC_DATUM);
    } else {
      int w = 0;
      for (auto &l : b.lines) w = max(w, textW(l, F_BODY));
      w = min(BUBBLE_W, w + 2 * PAD + 4);
      bool mine = b.role == 'u';
      int x = mine ? 314 - w : 6;
      uint16_t fill = mine ? blend(C_CYAN, C_BG2, 0.14f) : C_CARD;
      uint16_t edge = mine ? blend(C_CYAN, C_BG2, 0.35f) : blend(ac, C_CARD, 0.30f);
      spr.fillRoundRect(x, y, w, b.h, 8, fill);
      spr.drawRoundRect(x, y, w, b.h, 8, edge);
      if (!mine) spr.fillRoundRect(x, y + 6, 3, b.h - 12, 1, ac);  // agent accent bar
      for (size_t j = 0; j < b.lines.size(); j++)
        text(b.lines[j], x + PAD + (mine ? 2 : 5), y + PAD + 1 + j * LINE_H, C_TEXT, F_BODY);
    }
    y -= gap;
  }
  if (blocks.empty()) {
    text(NAME(agent), 160, 92, ac, F_TITLE, TC_DATUM);
    text("type, or hold the trackball to talk", 160, 124, C_TEXT2, F_BODY, TC_DATUM);
  }
  if (offset > 0) text("more below", 160, bottom - 14, C_DIM, F_BODY, TC_DATUM);

  // ---- header (drawn last so scrolled bubbles slide under it)
  spr.fillRect(0, 0, 320, HEADER_H, blend(C_BG, C_BG2, 0.85f));
  spr.drawFastHLine(0, HEADER_H, 320, blend(C_CYAN, C_BG, 0.12f));
  // tabs: all of them when they fit, else a window that keeps the current agent visible
  int firstTab = 0, tabsW = 8;
  for (int i = 0; i < na; i++) tabsW += textW(NAME(i), F_BOLD) + 21;
  if (tabsW > 268)
    while (firstTab < agent) {
      int w = 8;
      for (int i = firstTab; i <= agent; i++) w += textW(NAME(i), F_BOLD) + 21;
      if (w <= 268) break;
      firstTab++;
    }
  int x = 4;
  for (int i = firstTab; i < na && x < 268; i++) {
    int w = textW(NAME(i), F_BOLD) + 18;
    if (i == agent) {
      spr.fillRoundRect(x, 3, w, 21, 10, blend(COLOR(i), C_BG, 0.18f));
      spr.drawRoundRect(x, 3, w, 21, 10, blend(COLOR(i), C_BG, 0.55f));
    }
    text(NAME(i), x + 9, 6, i == agent ? COLOR(i) : C_ICON, F_BOLD);
    if (un[i] && i != agent) spr.fillCircle(x + w - 4, 7, 3, C_ERR);
    x += w + 3;
  }
  drawWifi(276, 18);
  drawBattery(293, 9);

  // ---- input field
  spr.fillRect(0, INPUT_TOP, 320, 240 - INPUT_TOP, C_BG);
  bool listening = st.startsWith("Listening");
  spr.fillRoundRect(4, INPUT_TOP + 4, 312, 26, 12, C_BG2);
  spr.drawRoundRect(4, INPUT_TOP + 4, 312, 26, 12, listening ? ac : blend(C_CYAN, C_BG2, 0.25f));
  if (listening) {
    spr.fillCircle(18, INPUT_TOP + 17, 5, C_ERR);
    text(st.substring(10), 30, INPUT_TOP + 9, C_TEXT, F_BODY);
    int mw = 110, mx = 196, lv = constrain((int)micLevel, 0, 100);
    spr.fillRoundRect(mx, INPUT_TOP + 13, mw, 8, 4, blend(ac, C_BG2, 0.15f));
    spr.fillRoundRect(mx, INPUT_TOP + 13, max(8, mw * lv / 100), 8, 4, ac);
  } else if (st.length()) {
    text(st, 16, INPUT_TOP + 9, C_WARN, F_BODY);
  } else if (in.length()) {
    String shown = in;
    while (textW(shown, F_BODY) > 280) shown = shown.substring(1);
    text(shown, 16, INPUT_TOP + 9, C_TEXT, F_BODY);
    int cx = 16 + textW(shown, F_BODY) + 2;
    if ((millis() / 500) % 2) spr.fillRect(cx, INPUT_TOP + 10, 2, 15, C_CYAN);
  } else {
    text(String("Message ") + NAME(agent), 16, INPUT_TOP + 9, C_DIM, F_BODY);
    spr.fillRect(14, INPUT_TOP + 10, 2, 15, (millis() / 500) % 2 ? C_CYAN : C_BG2);
  }

  xSemaphoreTake(spiMx, portMAX_DELAY);
  spr.pushSprite(0, 0);
  xSemaphoreGive(spiMx);
}

static void splash(const String &line1, const String &line2) {
  Serial.printf("[splash] %s | %s\n", line1.c_str(), line2.c_str());
  paintBackground();
  text("tdeck-agents", 160, 78, C_CYAN, F_TITLE, TC_DATUM);
  spr.drawFastHLine(110, 108, 100, blend(C_CYAN, C_BG, 0.4f));
  static const uint16_t dots[3] = {C_CYAN, C_OK, C_VIOLET};
  for (int i = 0; i < 3; i++) spr.fillCircle(140 + i * 20, 120, 3, dots[i]);
  text(line1, 160, 140, C_TEXT, F_BODY, TC_DATUM);
  text(line2, 160, 164, C_TEXT2, F_BODY, TC_DATUM);
  xSemaphoreTake(spiMx, portMAX_DELAY);
  spr.pushSprite(0, 0);
  xSemaphoreGive(spiMx);
}

static void renderPairing() {
  dirty = false;
  paintBackground();
  text("Pair this deck", 160, 40, C_CYAN, F_TITLE, TC_DATUM);
  text("On the relay, run:", 160, 82, C_TEXT2, F_BODY, TC_DATUM);
  text("tdeck-agents pair", 160, 106, C_TEXT, F_BODY, TC_DATUM);
  String code = pairCode.substring(0, 3) + " " + pairCode.substring(3);
  spr.fillRoundRect(80, 132, 160, 44, 12, blend(C_CYAN, C_BG2, 0.14f));
  spr.drawRoundRect(80, 132, 160, 44, 12, blend(C_CYAN, C_BG2, 0.5f));
  text(code, 160, 142, C_CYAN, F_TITLE, TC_DATUM);
  text("the code is good for 10 minutes", 160, 196, C_DIM, F_BODY, TC_DATUM);
  xSemaphoreTake(spiMx, portMAX_DELAY);
  spr.pushSprite(0, 0);
  xSemaphoreGive(spiMx);
}

// ---------------------------------------------------------------- lock screen
static uint32_t lockWaitLeft() {  // ms until the next try is allowed
  uint32_t wait = lockWaitMs(lockFails), gone = millis() - lockWaitFrom;
  return gone < wait ? wait - gone : 0;
}

static void renderLock() {
  dirty = false;
  paintBackground();
  spr.drawRoundRect(150, 34, 20, 26, 9, C_CYAN);  // padlock: shackle, body, keyhole
  spr.drawRoundRect(151, 35, 18, 24, 8, C_CYAN);
  spr.fillRoundRect(143, 48, 34, 26, 5, C_CYAN);
  spr.fillCircle(160, 59, 3, C_BG);
  spr.fillRect(159, 60, 3, 7, C_BG);
  text("Locked", 160, 84, C_CYAN, F_TITLE, TC_DATUM);
  spr.fillRoundRect(60, 120, 200, 34, 12, C_BG2);
  spr.drawRoundRect(60, 120, 200, 34, 12, blend(C_CYAN, C_BG2, 0.5f));
  uint32_t left = lockWaitLeft();
  int n = min((int)lockInput.length(), 14);  // enough dots to see typing; longer ones stop growing
  if (n && !left)
    for (int i = 0; i < n; i++) spr.fillCircle(160 - (n - 1) * 6 + i * 12, 137, 4, C_TEXT);
  else
    text(left ? "Wait" : "PIN or password", 160, 129, C_DIM, F_BODY, TC_DATUM);
  String note = lockNote;
  if (left) {
    uint32_t sec = (left + 999) / 1000;
    note = "Too many tries. Wait " + (sec >= 60 ? String(sec / 60) + "m " + String(sec % 60) + "s" : String(sec) + "s");
  }
  text(note.length() ? note : String("then Enter"), 160, 170, note.length() ? C_WARN : C_DIM, F_BODY, TC_DATUM);
  drawWifi(276, 18);
  drawBattery(293, 9);
  xSemaphoreTake(spiMx, portMAX_DELAY);
  spr.pushSprite(0, 0);
  xSemaphoreGive(spiMx);
}

// ---------------------------------------------------------------- settings screen
static const int N_ROWS = 12;

static String rowValue(int r) {
  switch (r) {
    case 0: return String((int)volume);
    case 1: return SPEAK_NAMES[speakMode];
    case 2: return pingOn ? "On" : "Off";
    case 3: return String((int)brightness);
    case 4: return SLEEP_NAMES[sleepIdx];
    case 5: return String("Alt+B");  // the keyboard has its own switch
    case 6: return talkTo ? "By name" : "This tab";
    case 11: return lockOn && !demoMode ? "On" : "Off";
    case 8: return relay.length() && !demoMode ? relay.substring(relay.indexOf("//") + 2) : String("auto (mDNS)");
    default: return "";
  }
}

static String rowLabel(int r) {
  static const char *L[] = {"Volume", "Voice replies", "Message chime", "Brightness", "Screen sleep",
                            "Keyboard light", "Talk to"};
  if (r < 7) return L[r];
  if (r == 7) return nAgents ? String("New conversation with ") + NAME(cur) : String("New conversation");
  if (r == 8) return "Relay address";
  if (r == 9) return "Pair again";
  if (r == 11) return "Lock screen";
  return "Change Wi-Fi";
}

static void renderSettings() {
  dirty = false;
  uint16_t ac = nAgents ? COLOR(cur) : C_CYAN;
  paintBackground();
  text("Settings", 12, 3, C_CYAN, F_TITLE);
  text("Enter to close", 308, 7, C_DIM, F_BODY, TR_DATUM);
  spr.drawFastHLine(0, 27, 320, blend(C_CYAN, C_BG, 0.12f));
  const int top = 29, rh = 16;  // 12 rows end at y = 221, just above the status line (#8)
  for (int r = 0; r < N_ROWS; r++) {
    int y = top + r * rh;
    bool sel = r == selRow;
    if (sel) {
      spr.fillRoundRect(4, y, 312, rh - 1, 8, blend(C_CYAN, C_BG, 0.14f));
      spr.drawRoundRect(4, y, 312, rh - 1, 8, blend(C_CYAN, C_BG, 0.45f));
    }
    text(rowLabel(r), 14, y + 1, r >= 7 && r != 8 && r != 11 ? (sel ? ac : C_TEXT2) : C_TEXT, F_BODY);
    if (r == 0 || r == 3) {  // slider
      int maxv = r == 0 ? 21 : 16, v = r == 0 ? volume : brightness, bx = 170, bw = 110;
      spr.fillRoundRect(bx, y + 6, bw, 6, 3, blend(C_CYAN, C_BG2, 0.15f));
      spr.fillRoundRect(bx, y + 6, max(6, bw * v / maxv), 6, 3, C_CYAN);
      text(rowValue(r), 308, y + 1, C_TEXT, F_BODY, TR_DATUM);
    } else if (r < 7 || r == 8 || r == 11) {
      String v = rowValue(r);
      text(sel && r < 7 ? "< " + v + " >" : v, 308, y + 1, sel ? C_CYAN : C_TEXT2, F_BODY, TR_DATUM);
    }
  }
  char info[96];
  snprintf(info, sizeof info, "%s  %d dBm  %d%%  %s", WiFi.isConnected() ? WiFi.localIP().toString().c_str() : "offline",
           WiFi.isConnected() ? WiFi.RSSI() : 0, batteryPct(),
           historyLoaded ? "relay ok" : "relay ?");
  if (demoMode) snprintf(info, sizeof info, "192.168.1.42  -48 dBm  96%%  relay ok");  // no real network in shots
  text(info, 160, 222, C_DIM, F_BODY, TC_DATUM);
  xSemaphoreTake(spiMx, portMAX_DELAY);
  spr.pushSprite(0, 0);
  xSemaphoreGive(spiMx);
}

// ---------------------------------------------------------------- input devices
static char readKey() {
  if (Wire.requestFrom(KB_ADDR, 1) != 1) return 0;
  return (char)Wire.read();
}

// Backlight: the T-Deck's driver dims by pulse count, 16 levels (LilyGO setBrightness).
static void setBrightness(int value) {
  static int level = 0;
  const int steps = 16;
  if (value <= 0) {
    digitalWrite(PIN_TFT_BL, 0);
    delay(3);
    level = 0;
    return;
  }
  if (level == 0) {
    digitalWrite(PIN_TFT_BL, 1);
    level = steps;
    delayMicroseconds(30);
  }
  int from = steps - level, to = steps - value, num = (steps + to - from) % steps;
  for (int i = 0; i < num; i++) {
    digitalWrite(PIN_TFT_BL, 0);
    digitalWrite(PIN_TFT_BL, 1);
  }
  level = value;
}

static void IRAM_ATTR onUp() { tbUp++; }
static void IRAM_ATTR onDown() { tbDown++; }
static void IRAM_ATTR onLeft() { tbLeft++; }
static void IRAM_ATTR onRight() { tbRight++; }

static Trackball ball;

// After a press: forget the ticks that came in while the ball was held.
static void ballReleased() {
  tbLeft = tbRight = tbUp = tbDown = 0;
  ball.hold(millis());
}

static void serialCommands();

// wifi: a Wi-Fi prompt, which gives way when the web flasher sends Wi-Fi over Improv.
static String promptLine(const String &title, const String &hint, bool secret, bool wifi = false) {
  String v;
  for (;;) {
    String shown = secret ? String(v.length() ? "" : "") : v;
    if (secret)
      for (size_t i = 0; i < v.length(); i++) shown += '*';
    splash(title, shown.length() ? shown + "_" : hint);
    char k = 0;
    while (!(k = readKey())) {
      serialCommands();  // the web flasher can send Wi-Fi (Improv) while this waits
      if ((wifi && improvDone) || demoMode) return "";
      delay(20);
    }
    if (k == '\r' || k == '\n') return v;
    if (k == 8 || k == 127) {
      if (v.length()) v.remove(v.length() - 1);
    } else if (k >= 0x20 && k < 0x7F) {
      v += k;
    }
  }
}

// ---------------------------------------------------------------- lock: PIN check and setup
static bool lockDerive(const String &pin, const uint8_t *salt, uint8_t *out) {  // PBKDF2-HMAC-SHA256
  mbedtls_md_context_t md;
  mbedtls_md_init(&md);
  bool ok = mbedtls_md_setup(&md, mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), 1) == 0 &&
            mbedtls_pkcs5_pbkdf2_hmac(&md, (const uint8_t *)pin.c_str(), pin.length(), salt, sizeof lockSalt, 4000,
                                      sizeof lockHash, out) == 0;
  mbedtls_md_free(&md);
  return ok;
}

static void lockLoad() {  // at boot: a deck with a PIN starts locked
  uint8_t rec[sizeof lockSalt + sizeof lockHash];
  if (!prefs.isKey("lock")) return;
  lockOn = locked = true;  // an unreadable record stays locked rather than falling open
  if (prefs.getBytes("lock", rec, sizeof rec) == sizeof rec) {
    memcpy(lockSalt, rec, sizeof lockSalt);
    memcpy(lockHash, rec + sizeof lockSalt, sizeof lockHash);
  }
  lockFails = max(0, prefs.getInt("lockfails", 0));
  lockWaitFrom = millis();
}

static void lockNow() {
  if (!lockOn) return;
  settingsOpen = false;
  lockInput = lockNote = "";
  locked = dirty = true;
}

static bool lockCheck(const String &pin) {
  if (lockWaitLeft()) return false;
  prefs.putInt("lockfails", ++lockFails);  // counted before the check: pulling the power saves no tries
  lockWaitFrom = millis();
  uint8_t h[sizeof lockHash];
  if (!lockDerive(pin, lockSalt, h) || !lockSame(h, lockHash, sizeof h)) return false;
  lockFails = 0;
  prefs.putInt("lockfails", 0);
  return true;
}

static void lockKey(char k) {  // a key on the lock screen
  if (lockWaitLeft()) {
    lockInput = "";
  } else if (k == '\r' || k == '\n') {
    if (!lockInput.length()) return;
    if (demoMode || lockCheck(lockInput)) {
      locked = false;
      lockNote = "";
    } else {
      lockNote = "That's not it";
    }
    lockInput = "";
  } else if (k == 8 || k == 127) {
    if (lockInput.length()) lockInput.remove(lockInput.length() - 1);
  } else if (k >= 0x20 && k < 0x7F && lockInput.length() < LOCK_MAX) {
    lockInput += k;
    lockNote = "";
  }
  dirty = true;
}

static void lockSetup() {  // Settings > Lock screen: set, change or turn off
  if (demoMode) return;
  if (lockOn) {
    String old = promptLine("Current PIN or password", "type it, then Enter", true);
    if (demoMode || !old.length()) return;
    if (!lockCheck(old)) return lockNow();  // wrong: the lock screen takes over, with its waits
  }
  String title = lockOn ? "New PIN or password" : "Choose a PIN or password";
  for (;;) {
    String a = promptLine(title, lockOn ? "blank turns the lock off" : "4 to 32 characters (blank: cancel)", true);
    if (demoMode) return;
    if (!a.length()) {
      if (lockOn) {
        prefs.remove("lock");
        prefs.remove("lockfails");
        lockOn = false;
      }
      return;
    }
    if (!lockLengthOk(a.length())) {
      title = "Use 4 to 32 characters";
      continue;
    }
    String b = promptLine("Type it again", "to make sure", true);
    if (demoMode) return;
    if (a != b) {
      title = "Those didn't match. Try again";
      continue;
    }
    uint8_t rec[sizeof lockSalt + sizeof lockHash];
    esp_fill_random(rec, sizeof lockSalt);
    if (!lockDerive(a, rec, rec + sizeof lockSalt) || prefs.putBytes("lock", rec, sizeof rec) != sizeof rec) {
      title = "Couldn't save it. Try again";
      continue;
    }
    memcpy(lockSalt, rec, sizeof lockSalt);
    memcpy(lockHash, rec + sizeof lockSalt, sizeof lockHash);
    lockFails = 0;
    prefs.putInt("lockfails", 0);
    lockOn = true;
    return;
  }
}

static void wifiSetup() {
  improvDone = false;
  String s1 = promptLine("Wi-Fi name", "type it, or set it from the web flasher", false, true);
  if (improvDone || demoMode) return;
  String p1 = promptLine("Wi-Fi password", "type it, then Enter", true, true);
  if (improvDone || demoMode) return;
  ssid = s1;
  pass = p1;
  prefs.putString("ssid", ssid);
  prefs.putString("pass", pass);
}

// ---------------------------------------------------------------- microphone (ES7210, I2S1)
static bool micInit() {
  audio_hal_codec_config_t cfg = {};
  cfg.adc_input = AUDIO_HAL_ADC_INPUT_ALL;
  cfg.codec_mode = AUDIO_HAL_CODEC_MODE_ENCODE;
  cfg.i2s_iface.mode = AUDIO_HAL_MODE_SLAVE;
  cfg.i2s_iface.fmt = AUDIO_HAL_I2S_NORMAL;
  cfg.i2s_iface.samples = AUDIO_HAL_16K_SAMPLES;
  cfg.i2s_iface.bits = AUDIO_HAL_BIT_LENGTH_16BITS;
  uint32_t r = ESP_OK;
  r |= es7210_adc_init(&Wire, &cfg);
  r |= es7210_adc_config_i2s(cfg.codec_mode, &cfg.i2s_iface);
  r |= es7210_adc_set_gain((es7210_input_mics_t)(ES7210_INPUT_MIC1 | ES7210_INPUT_MIC2), (es7210_gain_value_t)GAIN_30DB);
  r |= es7210_adc_set_gain((es7210_input_mics_t)(ES7210_INPUT_MIC3 | ES7210_INPUT_MIC4), (es7210_gain_value_t)GAIN_30DB);
  r |= es7210_adc_ctrl_state(cfg.codec_mode, AUDIO_HAL_CTRL_START);
  i2s_config_t ic = {};
  ic.mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_RX);
  ic.sample_rate = RATE;
  ic.bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT;
  ic.channel_format = I2S_CHANNEL_FMT_ALL_LEFT;
  ic.communication_format = I2S_COMM_FORMAT_STAND_I2S;
  ic.intr_alloc_flags = ESP_INTR_FLAG_LEVEL1;
  ic.dma_buf_count = 8;
  ic.dma_buf_len = 256;
  ic.use_apll = false;
  ic.tx_desc_auto_clear = true;
  ic.fixed_mclk = 0;
  ic.mclk_multiple = I2S_MCLK_MULTIPLE_256;
  ic.bits_per_chan = I2S_BITS_PER_CHAN_16BIT;
  ic.chan_mask = (i2s_channel_t)(I2S_TDM_ACTIVE_CH0 | I2S_TDM_ACTIVE_CH1);
  i2s_pin_config_t pc = {};
  pc.bck_io_num = PIN_MIC_SCK;
  pc.ws_io_num = PIN_MIC_LRCK;
  pc.data_in_num = PIN_MIC_DIN;
  pc.data_out_num = I2S_PIN_NO_CHANGE;
  pc.mck_io_num = PIN_MIC_MCLK;
  r |= i2s_driver_install(MIC_I2S, &ic, 0, NULL);
  r |= i2s_set_pin(MIC_I2S, &pc);
  i2s_zero_dma_buffer(MIC_I2S);
  return r == ESP_OK;
}

// Record while the trackball is held. Returns mono 16 kHz samples in PSRAM (caller frees).
static int16_t *recordHeld(size_t &outSamples) {
  const size_t maxRaw = (size_t)RATE * MAX_REC_S * micSlots;
  int16_t *raw = (int16_t *)ps_malloc(maxRaw * 2);
  if (!raw) return nullptr;
  size_t got = 0;
  uint32_t t0 = millis(), lastDraw = 0;
  i2s_zero_dma_buffer(MIC_I2S);
  while (digitalRead(PIN_TB_PRESS) == LOW && got < maxRaw) {
    size_t br = 0;
    size_t want = min((size_t)1024, maxRaw - got);
    i2s_read(MIC_I2S, (char *)(raw + got), want * 2, &br, 100);
    if (br) {  // level for the on-screen meter (log-ish scale)
      double sum = 0;
      size_t n = br / 2;
      for (size_t i = 0; i < n; i++) sum += (double)raw[got + i] * raw[got + i];
      double rms = sqrt(sum / n);
      micLevel = (int)constrain(20.0 * log10(rms + 1) * 2.2 - 60, 0, 100);
    }
    got += br / 2;
    if (millis() - lastDraw > 120) {
      lastDraw = millis();
      setStatus(String("Listening ") + String((millis() - t0) / 1000.0, 1) + "s");
      render();
    }
  }
  size_t n = got / micSlots;
  int16_t *mono = (int16_t *)ps_malloc(n * 2 + 2);
  if (!mono) {
    free(raw);
    return nullptr;
  }
  for (size_t i = 0; i < n; i++) {
    int32_t v = (int32_t)raw[i * micSlots + micSlot] * 2;  // a little make-up gain
    mono[i] = (int16_t)constrain(v, -32768, 32767);
  }
  free(raw);
  outSamples = n;
  return mono;
}

// Serial "mic": 3 s capture; prints the sample rate actually read and the level of each slot.
static void micDiagnose() {
  const size_t cap = RATE * 4 * 4;
  int16_t *buf = (int16_t *)ps_malloc(cap * 2);
  if (!buf) return;
  size_t got = 0;
  uint32_t t0 = millis();
  while (millis() - t0 < 3000 && got < cap) {
    size_t br = 0;
    i2s_read(MIC_I2S, (char *)(buf + got), 2048, &br, 100);
    got += br / 2;
  }
  float secs = (millis() - t0) / 1000.0;
  Serial.printf("mic: %u samples in %.2f s = %.0f samples/s\n", (unsigned)got, secs, got / secs);
  for (int slots = 1; slots <= 4; slots *= 2) {
    Serial.printf("  if %d slot(s):", slots);
    for (int s = 0; s < slots; s++) {
      double sum = 0;
      size_t n = 0;
      for (size_t i = s; i < got; i += slots, n++) sum += (double)buf[i] * buf[i];
      Serial.printf("  slot%d rms=%.0f", s, n ? sqrt(sum / n) : 0);
    }
    Serial.println();
  }
  free(buf);
}

// ---------------------------------------------------------------- network
static bool authed(HTTPClient &h) {
  h.addHeader("Authorization", "Bearer " + token);
  return true;
}

static String soundPath(const String &name) { return "/tdeck-agents/sounds/" + name + ".wav"; }

static void playFile(const String &path) {
  char *p = strdup(path.c_str());
  if (xQueueSend(playQ, &p, 0) != pdTRUE) free(p);
}

static bool fileExists(const String &path) {
  xSemaphoreTake(spiMx, portMAX_DELAY);
  bool ok = sdOk && SD.exists(path);
  xSemaphoreGive(spiMx);
  return ok;
}

static void playChime(int agent) {  // the agent's rising chime: message ping and volume test
  String p = soundPath(AID(agent) + "-in");
  if (fileExists(p)) playFile(p);
}

static bool download(const String &path, const String &to);

static void fetchSounds() {  // once, cached on the SD card
  for (int a = 0; a < nAgents; a++)
    for (const char *part : {"-in", "-out"}) {
      String name = AID(a) + part;
      if (!fileExists(soundPath(name))) download("/v1/sound/" + name + ".wav", soundPath(name));
    }
}

// A spoken reply: the agent's rising chime, the speech, the falling chime. Resolves the agent
// under dataMx (pollTask can replace the agent list on the other core); false if it went away.
static bool playReply(int agent, const String &path) {
  String in, out;
  xSemaphoreTake(dataMx, portMAX_DELAY);
  bool valid = agent >= 0 && agent < nAgents;
  if (valid) {
    in = soundPath(AID(agent) + "-in");
    out = soundPath(AID(agent) + "-out");
  }
  xSemaphoreGive(dataMx);
  if (!valid) return false;
  if (fileExists(in)) playFile(in);
  playFile(path);
  if (fileExists(out)) playFile(out);
  return true;
}

static void handleEvents(JsonArray evs, bool playAudio, std::vector<std::pair<int, uint32_t>> &audio) {
  if (demoMode) return;  // a request that was in flight when the demo started
  for (JsonObject e : evs) {
    uint32_t seq = e["seq"] | 0;
    int a = agentIndex(e["agent"] | "");
    const char *role = e["role"] | "";
    if (seq > lastSeq) lastSeq = seq;
    if (!strcmp(role, "audio")) {
      if (playAudio && a >= 0) audio.push_back({a, (uint32_t)(e["ref"] | 0)});
    } else if (!strcmp(role, "user")) {
      addMsg(a, seq, 'u', e["text"] | "");
      if (playAudio && a >= 0) awaiting[a] = true;
    } else {
      addMsg(a, seq, !strcmp(role, "agent") ? 'a' : 's', e["text"] | "");
      if (playAudio && a >= 0) {
        bool wasWaiting = awaiting[a];
        awaiting[a] = false;
        lastActivity = millis();  // a reply wakes the screen
        if (wasWaiting && pingOn && !expectAudio[a] && !strcmp(role, "agent")) playChime(a);
      }
    }
  }
}

static bool fetchAudio(uint32_t ref, String &path) {
  path = "/tdeck-agents/audio/" + String(ref) + ".mp3";
  return download("/v1/audio/" + String(ref) + ".mp3", path);
}

static bool download(const String &from, const String &path) {
  if (!sdOk) return false;
  HTTPClient h;
  h.begin(url(from));
  authed(h);
  h.setTimeout(20000);
  int code = h.GET();
  if (code != 200) {
    h.end();
    return false;
  }
  WiFiClient *s = h.getStreamPtr();
  int left = h.getSize();
  xSemaphoreTake(spiMx, portMAX_DELAY);
  File f = SD.open(path, FILE_WRITE);
  xSemaphoreGive(spiMx);
  if (!f) {
    h.end();
    return false;
  }
  uint8_t buf[2048];
  uint32_t idle = millis();
  while (h.connected() && (left > 0 || left == -1)) {
    size_t avail = s->available();
    if (!avail) {
      if (millis() - idle > 10000) break;
      delay(2);
      continue;
    }
    int n = s->readBytes(buf, min(avail, sizeof(buf)));
    idle = millis();
    xSemaphoreTake(spiMx, portMAX_DELAY);
    f.write(buf, n);
    xSemaphoreGive(spiMx);
    if (left > 0) left -= n;
  }
  xSemaphoreTake(spiMx, portMAX_DELAY);
  f.close();
  xSemaphoreGive(spiMx);
  h.end();
  return left <= 0;
}

static String discoverRelay() {  // mDNS: _tdeck-agents._tcp
  static bool mdnsUp = false;
  if (!mdnsUp) mdnsUp = MDNS.begin(hostname.c_str());
  int n = MDNS.queryService("tdeck-agents", "tcp");
  if (n <= 0) return "";
  return "http://" + MDNS.IP(0).toString() + ":" + String(MDNS.port(0));
}

static bool pairDeck() {  // show a code until `tdeck-agents pair <code>` approves it
  HTTPClient h;
  h.begin(url("/v1/pair/start"));
  h.addHeader("Content-Type", "application/json");
  h.setTimeout(8000);
  int code = h.POST("{\"device\":\"" + hostname + "\"}");
  String body = h.getString();
  h.end();
  if (code != 200) {
    setStatus(code == 429 ? "Relay busy pairing; retrying" : "Relay refused pairing");
    delay(15000);
    return false;
  }
  JsonDocument doc;
  if (deserializeJson(doc, body)) return false;
  String id = doc["pair_id"] | "";
  pairCode = String((const char *)(doc["code"] | "000000"));
  dirty = true;
  for (int i = 0; i < 300; i++) {  // ~10 minutes
    delay(2000);
    HTTPClient s;
    s.begin(url("/v1/pair/status?pair_id=" + id));
    s.setTimeout(8000);
    if (s.GET() == 200) {
      JsonDocument st;
      if (!deserializeJson(st, s.getString())) {
        String state = st["status"] | "";
        if (state == "approved") {
          token = String((const char *)(st["token"] | ""));
          prefs.putString("token", token);
          s.end();
          pairCode = "";
          dirty = true;
          return true;
        }
        if (state == "expired") {
          s.end();
          break;
        }
      }
    }
    s.end();
  }
  pairCode = "";
  return false;
}

static bool loadAgents() {
  HTTPClient h;
  h.begin(url("/v1/agents"));
  authed(h);
  h.setTimeout(8000);
  int code = h.GET();
  if (code == 401) {  // unpaired on the relay: pair again
    token = "";
    prefs.remove("token");
  }
  bool ok = false;
  if (code == 200) {
    JsonDocument doc;
    if (!deserializeJson(doc, h.getString())) {
      xSemaphoreTake(dataMx, portMAX_DELAY);
      agents.clear();
      for (int i = 0; i < MAX_AGENTS; i++) lastReply[i] = "";  // the list changed: forget replay state
      for (JsonObject a : doc["agents"].as<JsonArray>()) {
        if ((int)agents.size() >= MAX_AGENTS) break;
        agents.push_back({String((const char *)(a["id"] | "")), String((const char *)(a["name"] | "")),
                          hexColor(a["color"] | "")});
      }
      nAgents = agents.size();
      if (cur >= nAgents) cur = 0;
      dirty = true;
      xSemaphoreGive(dataMx);
      ok = nAgents > 0;
    }
  }
  h.end();
  return ok;
}

static void pollTask(void *) {
  String found;
  for (;;) {
    if (demoMode) {
      delay(500);
      continue;
    }
    if (!WiFi.isConnected()) {
      // The core gives up after a refused sign-in (reason 202), which an access point can send even
      // when the password is right. Keep trying, or the deck stays offline until a restart.
      static uint32_t lastTry = 0;
      if (ssid.length() && !wifiBusy && millis() - lastTry > 15000) {
        lastTry = millis();
        WiFi.disconnect();
        WiFi.begin(ssid.c_str(), pass.c_str());
      }
      delay(1000);
      continue;
    }
    if (relay.isEmpty() && found.isEmpty()) {
      found = discoverRelay();
      if (found.isEmpty()) {
        setStatus("No relay found. Press Enter, then Relay address");
        delay(5000);
        continue;
      }
    }
    if (relay.isEmpty()) relay = found;
    if (token.isEmpty()) {
      if (!pairDeck()) continue;
    }
    if (nAgents == 0 && !loadAgents()) {
      delay(4000);
      continue;
    }
    HTTPClient h;
    std::vector<std::pair<int, uint32_t>> audio;
    if (!historyLoaded) {
      h.begin(url("/v1/history?n=150"));
      authed(h);
      h.setTimeout(15000);
      if (h.GET() == 200) {
        JsonDocument doc;
        if (!deserializeJson(doc, h.getString())) {
          handleEvents(doc["events"].as<JsonArray>(), false, audio);
          lastSeq = max((uint32_t)lastSeq, (uint32_t)(doc["last"] | 0));
          historyLoaded = true;
          setStatus("");
          fetchSounds();
        }
      } else {
        setStatus("Can't reach the relay");
        delay(5000);
      }
      h.end();
      continue;
    }
    h.begin(url("/v1/events?since=" + String(lastSeq) + "&wait=25"));
    authed(h);
    h.setTimeout(40000);
    int code = h.GET();
    if (code == 200) {
      JsonDocument doc;
      if (!deserializeJson(doc, h.getString())) handleEvents(doc["events"].as<JsonArray>(), true, audio);
    } else if (code == 401) {  // unpaired on the relay
      token = "";
      prefs.remove("token");
      nAgents = 0;
      historyLoaded = false;
    } else {
      delay(3000);
    }
    h.end();
    for (auto &a : audio) {
      String path;
      expectAudio[a.first] = false;
      if (speakMode != 0 && fetchAudio(a.second, path)) {  // rising chime, speech, falling chime
        playReply(a.first, path);
        xSemaphoreTake(dataMx, portMAX_DELAY);
        lastReply[a.first] = path;  // /again replays this
        xSemaphoreGive(dataMx);
      }
    }
  }
}

static bool doJob(Job &j) {
  HTTPClient h;
  int code = -1;
  if (j.type == JOB_VOICE) {
    h.begin(url("/v1/voice?agent=" + String(talkTo ? "auto" : AID(j.agent)) + "&speak=" + (j.speak ? "1" : "0")));
    authed(h);
    h.addHeader("Content-Type", "application/octet-stream");
    h.setTimeout(30000);
    code = h.POST((uint8_t *)j.pcm, j.samples * 2);
    if (code == 200) {
      JsonDocument doc;
      if (!deserializeJson(doc, h.getString())) {
        if (!(doc["text"] | "")[0]) addMsg(j.agent, 0, 's', "(didn't catch that)");
        int routed = agentIndex(doc["agent"] | "");
        if (routed >= 0 && routed != j.agent) {  // "Nova, ..." said on another tab: follow it to Nova
          expectAudio[routed] = j.speak;
          xSemaphoreTake(dataMx, portMAX_DELAY);
          cur = routed;
          unread[routed] = false;
          dirty = true;
          xSemaphoreGive(dataMx);
        }
      }
    }
  } else {
    JsonDocument doc;
    doc["agent"] = AID(j.agent);
    if (j.type == JOB_TEXT) {
      doc["text"] = j.text;
      doc["speak"] = j.speak;
    }
    String body;
    serializeJson(doc, body);
    h.begin(url(j.type == JOB_NEW ? "/v1/new" : "/v1/send"));
    authed(h);
    h.addHeader("Content-Type", "application/json");
    h.setTimeout(15000);
    code = h.POST(body);
  }
  h.end();
  return code == 200 || (code >= 400 && code < 500);  // 4xx: retrying won't help
}

static void sendTask(void *) {
  for (;;) {
    Job *j;
    if (xQueueReceive(jobQ, &j, portMAX_DELAY) != pdTRUE) continue;
    while (!(WiFi.isConnected() && !token.isEmpty() && doJob(*j))) {
      setStatus(String("Offline: ") + String((int)pending) + " waiting to send");
      delay(4000);
    }
    pending--;
    setStatus(pending > 0 ? String((int)pending) + " sending..." : String(""));
    if (j->pcm) free(j->pcm);
    delete j;
  }
}

static void queueJob(Job *j) {
  pending++;
  xQueueSend(jobQ, &j, portMAX_DELAY);
}

// ---------------------------------------------------------------- speaker (I2S0, MP3 from SD)
static Audio *player;
static volatile bool stopPlay = false;

static void audioTask(void *) {
  player = new Audio(false, 3, I2S_NUM_0);
  player->setPinout(PIN_I2S_BCK, PIN_I2S_WS, PIN_I2S_DOUT);
  player->setVolume(volume);
  for (;;) {
    char *p = nullptr;
    if (!player->isRunning() && xQueueReceive(playQ, &p, pdMS_TO_TICKS(50)) == pdTRUE) {
      player->setVolume(volume);
      xSemaphoreTake(spiMx, portMAX_DELAY);
      player->connecttoFS(SD, p);
      xSemaphoreGive(spiMx);
      free(p);
    }
    if (stopPlay) {
      stopPlay = false;
      player->stopSong();
      while (xQueueReceive(playQ, &p, 0) == pdTRUE) free(p);
    }
    if (player->isRunning()) {
      xSemaphoreTake(spiMx, portMAX_DELAY);
      player->loop();
      xSemaphoreGive(spiMx);
      vTaskDelay(1);
    }
  }
}

// ---------------------------------------------------------------- demo scenes and screenshots
// `demo chat|think|listen|settings|pair|lock|splash` renders a canned scene (docs screenshots, UI work)
// and `screenshot` dumps the framebuffer: "SCREENSHOT 320 240 RGB565\n" + 153600 bytes + "\nEND\n".
static void demoScene(const String &scene) {
  demoMode = true;
  WiFi.setAutoReconnect(false);  // a staged scene: no radio, so no log lines land in a screenshot
  WiFi.disconnect(true);
  xSemaphoreTake(dataMx, portMAX_DELAY);
  agents = {{"nova", "Nova", hexColor("#5EC8FF")}, {"atlas", "Atlas", hexColor("#9BE15D")},
            {"sage", "Sage", hexColor("#A78BFA")}};
  nAgents = 3;
  cur = 0;
  for (auto &v : msgs) v.clear();
  msgs[0] = {{1, 'u', "what's the weather doing tomorrow?"},
             {2, 'a', "Sunny, 59F, light wind. Garage day."},
             {3, 'u', "remind me at 5 to bring the chickens in"},
             {4, 'a', "Done. I'll ping you at 5:00 PM: bring the chickens in."}};
  msgs[1] = {{5, 'u', "turn the living room lights purple"}, {6, 'a', "Both living room lights are purple."}};
  for (int i = 0; i < MAX_AGENTS; i++) unread[i] = awaiting[i] = false;
  unread[1] = true;
  status = "";
  input = "";
  settingsOpen = false;
  pairCode = "";
  locked = scene == "lock";
  lockInput = locked ? "1234" : "";
  lockNote = "";
  scrollBack = 0;
  xSemaphoreGive(dataMx);
  if (scene == "think") {
    msgs[0].push_back({7, 'u', "how long do I boil an egg for soft yolks?"});
    awaiting[0] = true;
  } else if (scene == "listen") {
    status = "Listening 3.4s";
    micLevel = 72;
  } else if (scene == "typing") {
    input = "what's on my calendar this week";
  } else if (scene == "settings") {
    settingsOpen = true;
    selRow = 1;
  } else if (scene == "pair") {
    pairCode = "482913";
  } else if (scene == "atlas") {
    cur = 1;
    unread[1] = false;
  }
  if (scene == "splash") splash("joining HomeWiFi", "");
  else if (settingsOpen) renderSettings();
  else render();
}

static void screenshot() {
  Serial.flush();
  Serial.print("SCREENSHOT 320 240 RGB565\n");
  const uint8_t *px = (const uint8_t *)spr.getPointer();
  const size_t total = 320 * 240 * 2;
  for (size_t off = 0; off < total; off += 1024) {
    Serial.write(px + off, min((size_t)1024, total - off));
    delay(1);
  }
  Serial.print("\nEND\n");
  Serial.flush();
}

// ---------------------------------------------------------------- Improv Wi-Fi (serial)
// Lets the web flasher (ESP Web Tools) set Wi-Fi right after flashing. Spec: https://www.improv-wifi.com/serial/
// Packet: "IMPROV" 0x01 <type> <len> <data...> <checksum = sum of all previous bytes>.
static void improvSend(uint8_t type, const uint8_t *data, uint8_t len) {
  uint8_t pkt[9 + 256];
  memcpy(pkt, "IMPROV", 6);
  pkt[6] = 1;
  pkt[7] = type;
  pkt[8] = len;
  memcpy(pkt + 9, data, len);
  uint8_t sum = 0;
  for (int i = 0; i < 9 + len; i++) sum += pkt[i];
  pkt[9 + len] = sum;
  pkt[10 + len] = '\n';
  Serial.write(pkt, 11 + len);
  Serial.flush();
}

static void improvState(uint8_t st) { improvSend(0x01, &st, 1); }
static void improvError(uint8_t e) { improvSend(0x02, &e, 1); }

static void improvResult(uint8_t cmd, const std::vector<String> &strs) {
  uint8_t d[250];
  int n = 2;
  for (auto &x : strs) {
    int l = min((int)x.length(), 240 - n);
    if (l < 0) break;
    d[n++] = l;
    memcpy(d + n, x.c_str(), l);
    n += l;
  }
  d[0] = cmd;
  d[1] = n - 2;
  improvSend(0x04, d, n);
}

static void improvHandle(const uint8_t *p, int len) {
  uint8_t sum = 0;
  for (int i = 0; i < len - 1; i++) sum += p[i];
  if (p[6] != 1 || sum != p[len - 1]) return improvError(0x01);
  if (p[7] != 0x03) return;  // only RPC commands come from the client
  const uint8_t *d = p + 9;
  uint8_t cmd = d[0];
  if (cmd == 0x01) {  // send Wi-Fi settings: [ssid_len ssid pass_len pass]
    if (locked && ssid.length()) return improvError(0xFF);  // locked: only a deck without Wi-Fi takes it
    uint8_t sl = d[2];
    uint8_t pl = d[3 + sl];
    if (sl == 0 || sl > 32 || pl > 63 || 4 + sl + pl > d[1] + 2) return improvError(0x01);  // invalid RPC
    String newSsid, newPass;
    for (int i = 0; i < sl; i++) newSsid += (char)d[3 + i];
    for (int i = 0; i < pl; i++) newPass += (char)d[4 + sl + i];
    improvState(0x03);  // provisioning
    wifiBusy = true;
    WiFi.disconnect();
    WiFi.begin(newSsid.c_str(), newPass.c_str());
    for (int i = 0; i < 60 && !WiFi.isConnected(); i++) delay(250);
    if (!WiFi.isConnected()) {
      wifiBusy = false;
      return improvError(0x03);  // unable to connect
    }
    ssid = newSsid;
    pass = newPass;
    wifiBusy = false;
    prefs.putString("ssid", ssid);
    prefs.putString("pass", pass);
    improvDone = true;
    improvState(0x04);  // provisioned
    improvResult(0x01, {});
  } else if (cmd == 0x02) {  // current state
    improvState(WiFi.isConnected() ? 0x04 : 0x02);
    if (WiFi.isConnected()) improvResult(0x02, {});
  } else if (cmd == 0x03) {  // device info
    improvResult(0x03, {"tdeck-agents", TDECK_AGENTS_VERSION, "ESP32-S3", hostname});
  } else if (cmd == 0x04) {  // scan
    wifiBusy = true;
    int n = WiFi.scanNetworks();
    wifiBusy = false;
    for (int i = 0; i < n; i++)
      improvResult(0x04, {WiFi.SSID(i), String(WiFi.RSSI(i)), WiFi.encryptionType(i) == WIFI_AUTH_OPEN ? "NO" : "YES"});
    improvResult(0x04, {});
  } else {
    improvError(0x02);  // unknown command
  }
}

// ---------------------------------------------------------------- serial provisioning
static void serialCommands() {
  static String line;
  static uint8_t ib[9 + 256 + 1];
  static int in = 0;
  while (Serial.available()) {
    char c = Serial.read();
    if (in > 0 || (line.length() == 0 && c == 'I')) {  // maybe an Improv packet
      ib[in++] = (uint8_t)c;
      if (in <= 6 && memcmp(ib, "IMPROV", in) != 0) {  // no: it was text
        for (int i = 0; i < in; i++) line += (char)ib[i];
        in = 0;
      } else if (in >= 9 && in == 10 + ib[8]) {
        improvHandle(ib, in);
        in = 0;
      }
      continue;
    }
    if (c != '\n' && c != '\r') {
      line += c;
      continue;
    }
    line.trim();
    if (!line.length()) continue;
    if (locked && !demoMode && (line.startsWith("set ") || line.startsWith("demo") || line == "mic")) {
      Serial.println("locked: enter the PIN on the deck first");
    } else if (line.startsWith("set ")) {
      int sp = line.indexOf(' ', 4);
      String key = line.substring(4, sp < 0 ? line.length() : sp), val = sp < 0 ? "" : line.substring(sp + 1);
      if ((key == "pass" && val.length() > 63) || (key == "ssid" && val.length() > 32)) {
        Serial.printf("err %s too long (%u chars; Wi-Fi allows %d)\n", key.c_str(), (unsigned)val.length(),
                      key == "pass" ? 63 : 32);
      } else if (key == "token" || key == "ssid" || key == "pass" || key == "relay" || key == "hostname") {
        prefs.putString(key.c_str(), val);
        if (key == "token") token = val;
        if (key == "relay") relay = val;
        Serial.printf("ok %s set (%u chars)\n", key.c_str(), (unsigned)val.length());
        historyLoaded = false;
      } else if (key == "micslots" || key == "micslot") {
        prefs.putInt(key.c_str(), val.toInt());
        if (key == "micslots") micSlots = max(1, (int)val.toInt());
        else micSlot = val.toInt();
        Serial.printf("ok %s=%d\n", key.c_str(), (int)val.toInt());
      } else {
        Serial.println("keys: ssid pass relay hostname token micslots micslot");
      }
    } else if (line == "show") {
      Serial.printf("wifi status=%d rssi=%d mac=%s\n", (int)WiFi.status(), WiFi.RSSI(), WiFi.macAddress().c_str());
      Serial.printf("battery=%d%% %d mV\n", batteryPct(), batteryMonitor.millivolts());
      Serial.printf("host=%s ip=%s ssid=%s relay=%s token=%s mic=%d/%d sd=%d psram=%u\n", hostname.c_str(),
                    WiFi.localIP().toString().c_str(), ssid.c_str(), relay.c_str(),
                    token.length() ? "set" : "MISSING", micSlot, micSlots, (int)sdOk, (unsigned)ESP.getPsramSize());
    } else if (line == "scan") {
      wifiBusy = true;
      int n = WiFi.scanNetworks();
      wifiBusy = false;
      for (int i = 0; i < n; i++)
        Serial.printf("  %-24s ch%-3d %4d dBm %s\n", WiFi.SSID(i).c_str(), WiFi.channel(i), WiFi.RSSI(i),
                      WiFi.encryptionType(i) == WIFI_AUTH_OPEN ? "open" : "secured");
      Serial.printf("scan: %d networks; status=%d\n", n, (int)WiFi.status());
    } else if (line.startsWith("demo")) {
      demoScene(line.length() > 5 ? line.substring(5) : String("chat"));
      Serial.println("ok demo");
    } else if (line == "screenshot") {
      screenshot();
    } else if (line.startsWith("kb ")) {  // raw keyboard backlight test: kb <0-255> [cmd 1|2]
      int sp = line.indexOf(' ', 3);
      int v = constrain(line.substring(3, sp < 0 ? line.length() : sp).toInt(), 0, 255);
      int cmd = sp < 0 ? 1 : line.substring(sp + 1).toInt();
      Wire.beginTransmission(KB_ADDR);
      Wire.write((uint8_t)cmd);
      Wire.write((uint8_t)v);
      Serial.printf("kb cmd 0x%02x value %d -> i2c %d\n", cmd, v, Wire.endTransmission());
    } else if (line == "mic") {
      micDiagnose();
    } else if (line == "reboot") {
      ESP.restart();
    } else {
      Serial.println("commands: show | set <key> <value> | mic | reboot");
    }
    line = "";
  }
}

// ---------------------------------------------------------------- setup / loop
void setup() {
  Serial.begin(115200);
  pinMode(PIN_POWERON, OUTPUT);
  digitalWrite(PIN_POWERON, HIGH);
  delay(100);
  pinMode(PIN_SD_CS, OUTPUT);
  pinMode(PIN_RADIO_CS, OUTPUT);
  pinMode(PIN_TFT_CS, OUTPUT);
  digitalWrite(PIN_SD_CS, HIGH);
  digitalWrite(PIN_RADIO_CS, HIGH);  // LoRa radio unused: keep it off the SPI bus
  digitalWrite(PIN_TFT_CS, HIGH);
  pinMode(PIN_SPI_MISO, INPUT_PULLUP);
  SPI.begin(PIN_SPI_SCK, PIN_SPI_MISO, PIN_SPI_MOSI);

  dataMx = xSemaphoreCreateMutex();
  spiMx = xSemaphoreCreateMutex();
  jobQ = xQueueCreate(16, sizeof(Job *));
  playQ = xQueueCreate(8, sizeof(char *));
  sampleBattery();

  // SD first, at LilyGO's 800 kHz: started after the display at 4 MHz, the panel stopped updating.
  sdOk = SD.begin(PIN_SD_CS, SPI, 800000U);
  if (sdOk) SD.mkdir("/tdeck-agents"), SD.mkdir("/tdeck-agents/audio"), SD.mkdir("/tdeck-agents/sounds");
  Serial.printf("[boot] sd=%d %lu ms\n", (int)sdOk, millis());
  tft.begin();
  // LilyGO's ST7789 init for the T-Deck Plus panel (the stock TFT_eSPI sequence differs)
  static const struct { uint8_t cmd, data[14], len; } init[] = {
      {0x11, {0}, 0x80}, {0x3A, {0x05}, 1}, {0x36, {0x55}, 1},
      {0xB2, {0x0C, 0x0C, 0x00, 0x33, 0x33}, 5}, {0xB7, {0x75}, 1}, {0xBB, {0x1A}, 1},
      {0xC0, {0x2C}, 1}, {0xC2, {0x01}, 1}, {0xC3, {0x13}, 1}, {0xC4, {0x20}, 1}, {0xC6, {0x0F}, 1},
      {0xD0, {0xA4, 0xA1}, 2}, {0xD6, {0xA1}, 1},
      {0xE0, {0xD0, 0x0D, 0x14, 0x0D, 0x0D, 0x09, 0x38, 0x44, 0x4E, 0x3A, 0x17, 0x18, 0x2F, 0x30}, 14},
      {0xE1, {0xD0, 0x09, 0x0F, 0x08, 0x07, 0x14, 0x37, 0x44, 0x4D, 0x38, 0x15, 0x16, 0x2C, 0x3E}, 14},
      {0x21, {0}, 0}, {0x29, {0}, 0}};
  for (auto &c : init) {
    tft.writecommand(c.cmd);
    for (int j = 0; j < (c.len & 0x7F); j++) tft.writedata(c.data[j]);
    if (c.len & 0x80) delay(120);
  }
  tft.setRotation(1);
  pinMode(PIN_TFT_BL, OUTPUT);
  digitalWrite(PIN_TFT_BL, LOW);
  spr.setColorDepth(16);
  spr.createSprite(320, 240);
  makeBackground();

  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL);
  for (int p : {PIN_TB_UP, PIN_TB_DOWN, PIN_TB_LEFT, PIN_TB_RIGHT, PIN_TB_PRESS}) pinMode(p, INPUT_PULLUP);
  attachInterrupt(PIN_TB_UP, onUp, FALLING);
  attachInterrupt(PIN_TB_DOWN, onDown, FALLING);
  attachInterrupt(PIN_TB_LEFT, onLeft, FALLING);
  attachInterrupt(PIN_TB_RIGHT, onRight, FALLING);

  prefs.begin("tdeck-agents", false);
  ssid = prefs.getString("ssid", "");
  pass = prefs.getString("pass", "");
  relay = prefs.getString("relay", "");
  hostname = prefs.getString("hostname", "tdeck-agents");
  token = prefs.getString("token", "");
  micSlots = max(1, prefs.getInt("micslots", 2));
  micSlot = prefs.getInt("micslot", 0);
  volume = prefs.getInt("vol", 18);
  speakMode = constrain(prefs.getInt("speak", 1), 0, 2);
  pingOn = prefs.getBool("ping", true);
  brightness = constrain(prefs.getInt("bright", 16), 1, 16);
  sleepIdx = constrain(prefs.getInt("sleep", 1), 0, 3);
  talkTo = constrain(prefs.getInt("talkto", 0), 0, 1);
  lockLoad();
  setBrightness(brightness);
  lastActivity = millis();

  splash("starting...", "v" TDECK_AGENTS_VERSION);
  Serial.printf("[boot] display up %lu ms\n", millis());
  if (!micInit()) Serial.println("mic init failed");
  Serial.printf("[boot] mic done %lu ms\n", millis());

  WiFi.onEvent([](WiFiEvent_t e, WiFiEventInfo_t info) {
    if (e == ARDUINO_EVENT_WIFI_STA_DISCONNECTED)
      Serial.printf("[wifi] disconnected, reason %d\n", info.wifi_sta_disconnected.reason);
    else if (e == ARDUINO_EVENT_WIFI_STA_GOT_IP)
      Serial.printf("[wifi] got ip %s\n", WiFi.localIP().toString().c_str());
  });
  if (ssid.isEmpty()) wifiSetup();
  WiFi.mode(WIFI_STA);
  WiFi.setHostname(hostname.c_str());
  WiFi.setAutoReconnect(true);
  if (!demoMode) {
    WiFi.begin(ssid.c_str(), pass.c_str());
    splash(locked ? String("joining Wi-Fi") : "joining " + ssid, "");
    for (int i = 0; i < 40 && !WiFi.isConnected(); i++) {
      serialCommands();
      delay(250);
    }
  }

  xTaskCreatePinnedToCore(pollTask, "poll", 12288, nullptr, 1, nullptr, 0);
  xTaskCreatePinnedToCore(sendTask, "send", 8192, nullptr, 1, nullptr, 0);
  xTaskCreatePinnedToCore(audioTask, "audio", 8192, nullptr, 3, nullptr, 1);
  setStatus(WiFi.isConnected() ? "Loading conversations..." : "Wi-Fi not connected yet");
}

static void command(const String &c) {
  if (c == "/new") {
    queueJob(new Job{JOB_NEW, cur, "", nullptr, 0, false});
  } else if (c == "/again") {
    String path;
    if (nAgents && cur < nAgents) {  // unpaired or mid-reload: nothing to replay
      xSemaphoreTake(dataMx, portMAX_DELAY);
      path = lastReply[cur];
      xSemaphoreGive(dataMx);
    }
    bool played = path.length() && fileExists(path) && playReply(cur, path);
    if (!played) addMsg(cur, 0, 's', "Nothing to replay yet.");
  } else if (c == "/mute") {
    speakMode = 0;
    prefs.putInt("speak", 0);
    stopPlay = true;
    addMsg(cur, 0, 's', "Voice replies off.");
  } else if (c == "/talk") {
    speakMode = 2;
    prefs.putInt("speak", 2);
    addMsg(cur, 0, 's', "Voice replies for everything.");
  } else if (c.startsWith("/vol")) {
    volume = constrain(c.substring(4).toInt(), 0, 21);
    prefs.putInt("vol", volume);
    addMsg(cur, 0, 's', "Volume " + String((int)volume) + " of 21.");
  } else if (c == "/lock") {
    if (lockOn) lockNow();
    else addMsg(cur, 0, 's', "No PIN yet. Set one in Settings, Lock screen.");
  } else if (c == "/wifi") {
    prefs.remove("ssid");
    ESP.restart();
  } else if (c == "/settings") {
    settingsOpen = true;
    dirty = true;
  } else {
    addMsg(cur, 0, 's', "Enter on an empty line opens Settings. Commands: /new /again /mute /talk /vol N /lock /wifi");
  }
}

static void settingsAdjust(int dir) {
  switch (selRow) {
    case 0:
      volume = constrain(volume + dir, 0, 21);
      prefs.putInt("vol", volume);
      stopPlay = true;
      playChime(cur);
      break;
    case 1:
      speakMode = (speakMode + dir + 3) % 3;
      prefs.putInt("speak", speakMode);
      if (!speakMode) stopPlay = true;
      break;
    case 2:
      pingOn = !pingOn;
      prefs.putBool("ping", pingOn);
      if (pingOn) playChime(cur);
      break;
    case 3:
      brightness = constrain(brightness + dir, 1, 16);
      prefs.putInt("bright", brightness);
      setBrightness(brightness);
      break;
    case 4:
      sleepIdx = (sleepIdx + dir + 4) % 4;
      prefs.putInt("sleep", sleepIdx);
      break;
    case 5:  // T-Deck keyboards ship with firmware that ignores the brightness command: Alt+B is the switch
      if (nAgents) addMsg(cur, 0, 's', "The keyboard light has its own switch: press Alt+B.");
      settingsOpen = false;
      break;
    case 6:
      talkTo = !talkTo;
      prefs.putInt("talkto", talkTo);
      break;
  }
}

static String promptLine(const String &title, const String &hint, bool secret, bool wifi);

static void settingsPress() {
  if (selRow == 8) {
    String v = promptLine("Relay address", "e.g. 192.168.1.20:8790 (blank: find it)", false);
    v.trim();
    if (v.length() && !v.startsWith("http")) v = "http://" + v;
    relay = v;
    prefs.putString("relay", relay);
    token = "";
    prefs.remove("token");
    historyLoaded = false;
    nAgents = 0;
    settingsOpen = false;
  } else if (selRow == 9) {
    token = "";
    prefs.remove("token");
    historyLoaded = false;
    nAgents = 0;
    settingsOpen = false;
  } else if (selRow == 7) {
    if (!nAgents) return;
    queueJob(new Job{JOB_NEW, cur, "", nullptr, 0, false});
    settingsOpen = false;
  } else if (selRow == 10) {
    prefs.remove("ssid");
    ESP.restart();
  } else if (selRow == 11) {
    lockSetup();
    lastActivity = millis();  // typing in the prompts doesn't count as activity on its own
  } else {
    settingsAdjust(1);
  }
}

static bool anyInput(int l, int r, int u, int d, char k, bool press) { return l || r || u || d || k || press; }

void loop() {
  sampleBattery();
  serialCommands();
  int l = tbLeft, r = tbRight, u = tbUp, d = tbDown;
  tbLeft = tbRight = tbUp = tbDown = 0;
  bool press = digitalRead(PIN_TB_PRESS) == LOW;
  char k = readKey();

  // screen sleep: dark after the idle timeout; the first touch only wakes it
  if (anyInput(l, r, u, d, k, press)) {
    lastActivity = millis();
    if (asleep) {
      asleep = false;
      setBrightness(brightness);
      dirty = true;
      while (digitalRead(PIN_TB_PRESS) == LOW) delay(10);
      ballReleased();
      return;
    }
  }
  if (asleep && millis() - lastActivity < 1000) {  // woken by a reply
    asleep = false;
    setBrightness(brightness);
    dirty = true;
  }
  // Settings keeps the screen on, unless there's a lock to put up. Signed: a reply on the other core
  // can move lastActivity past the millis() read here.
  int32_t idle = (int32_t)(millis() - lastActivity);
  if (!asleep && SLEEP_MS[sleepIdx] && idle > (int32_t)SLEEP_MS[sleepIdx] && (!settingsOpen || lockOn)) {
    asleep = true;
    setBrightness(0);
    lockNow();
    if (locked) render();  // in the dark, so waking never shows the chat first
  }
  if (asleep) {
    delay(30);
    return;
  }

  if (locked) {
    static uint32_t lastLockDraw = 0;
    if (press) stopPlay = true;  // a tap still stops speech
    if (k) lockKey(k);
    if (millis() - lastLockDraw > 500) dirty = true;  // the countdown
    if (dirty) {
      lastLockDraw = millis();
      render();
    }
    ballReleased();
    delay(15);
    return;
  }

  ball.update(r - l, d - u, press, !settingsOpen, millis());

  if (settingsOpen) {
    if (ball.stepY) selRow = constrain(selRow + ball.stepY, 0, N_ROWS - 1);
    if (ball.stepX) settingsAdjust(ball.stepX);
    if (press) {
      settingsPress();
      while (digitalRead(PIN_TB_PRESS) == LOW) delay(10);
      ballReleased();
    }
    if (k == '\r' || k == '\n' || k == 'q') settingsOpen = false;
    if (anyInput(l, r, u, d, k, press)) dirty = true;
    if (dirty) {
      if (settingsOpen) renderSettings();
      else render();
    }
    delay(15);
    return;
  }

  // trackball: left/right picks the agent, up/down scrolls
  if (ball.stepX || ball.stepY) {
    xSemaphoreTake(dataMx, portMAX_DELAY);
    if (nAgents > 1 && ball.stepX) {
      cur = (cur + (ball.stepX > 0 ? 1 : nAgents - 1)) % nAgents;
      unread[cur] = false;
      scrollBack = 0;
    }
    scrollBack = max(0, scrollBack - ball.stepY);
    dirty = true;
    xSemaphoreGive(dataMx);
  }

  // trackball press: hold to talk, tap to stop speech
  if (press && nAgents) {
    uint32_t t0 = millis();
    while (digitalRead(PIN_TB_PRESS) == LOW && millis() - t0 < 300) delay(5);
    if (digitalRead(PIN_TB_PRESS) == LOW) {
      stopPlay = true;
      size_t n = 0;
      int16_t *pcm = recordHeld(n);
      lastActivity = millis();
      if (pcm && n > RATE / 2) {
        bool speak = speakMode >= 1;
        expectAudio[cur] = speak;
        queueJob(new Job{JOB_VOICE, cur, "", pcm, n, speak});
        setStatus("Sending to " + String(NAME(cur)) + "...");
      } else {
        if (pcm) free(pcm);
        setStatus("");
      }
    } else {
      stopPlay = true;
    }
    ballReleased();
  }

  // keyboard: Enter sends; Enter on an empty line opens Settings
  if (k) {
    xSemaphoreTake(dataMx, portMAX_DELAY);
    if (k == '\r' || k == '\n') {
      String t = input;
      input = "";
      xSemaphoreGive(dataMx);
      t.trim();
      if (!t.length()) {
        settingsOpen = true;
        selRow = 0;
      } else if (t.startsWith("/")) {
        command(t);
      } else if (nAgents) {
        bool speak = speakMode == 2;
        expectAudio[cur] = speak;
        queueJob(new Job{JOB_TEXT, cur, t, nullptr, 0, speak});
      }
      xSemaphoreTake(dataMx, portMAX_DELAY);
    } else if (k == 8 || k == 127) {
      if (input.length()) input.remove(input.length() - 1);
    } else if (k >= 0x20 && k < 0x7F && input.length() < 1000) {
      input += k;
    }
    dirty = true;
    xSemaphoreGive(dataMx);
  }

  static uint32_t lastTick = 0;
  if (millis() - lastTick > (awaiting[cur] ? 300u : 500u)) {  // caret, thinking dots, indicators
    lastTick = millis();
    dirty = true;
  }
  if (dirty) {
    if (settingsOpen) renderSettings();
    else render();
  }
  delay(15);
}
