// ============================================================================
// CRASH LANDING - controller UI mockup, LIVE beacon (XIAO ESP32C3)
//
// Same as CL_UIMockup, but the signal comes from the real beacon running the
// range-test firmware (CL_Beacon / beacon_s3) on ESP-NOW channel 1.
// The hub's "beacon power drop" is simulated on this controller: after 5 s at
// ON FIRE, this controller subtracts 10 dB from its own readings.
// Votes / partners are still faked locally.
//
// Tip for indoor tests: press B on the beacon until it shows ~2 dBm, so the
// hot/cold range fits inside a house.
// The LED stands in for the haptic motor (same timings / patterns).
// Serial Monitor (115200) prints a debug line every second.
//
// Controls:
//   power on while holding TRIGGER  -> player select
//   TRIGGER (hold)                  -> scan (drains power)
//   POWER UP: hold LEFT = SHARE, hold RIGHT = STEAL (can change until deadline)
//   CLAIM: hold CENTER 2 s when prompted
//
// Board: XIAO_ESP32C3, USB CDC On Boot: Enabled. Library: U8g2.
// ============================================================================
#include <Arduino.h>
#include <Preferences.h>
#include <U8g2lib.h>
#include <Wire.h>
#include <math.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>

// ---------------------------------------------------------------- pins
static const uint8_t PIN_SDA = 6, PIN_SCL = 7, PIN_LED = 10;
enum Btn : uint8_t { B_TRIG, B_CENTER, B_UP, B_DOWN, B_LEFT, B_RIGHT, NUM_BTN };
static const uint8_t BTN_PIN[NUM_BTN] = {4, 5, 20, 9, 2, 21};
enum Fx : uint8_t { FX_NONE, FX_RAMP_UP, FX_RAMP_DOWN, FX_TRIPLE, FX_BLIP };

// ---------------------------------------------------------------- tuning
static const float START_BANK = 15.0f;     // seconds of scanner power
static const float STIPEND = 5.0f;         // added after every vote
static const float PAY_BOTH_SHARE = 5.0f;  // payoff table
static const float PAY_STEAL_WIN = 10.0f;
static const float PAY_SUCKER = -5.0f;
static const float PAY_BOTH_STEAL = 0.0f;
static const uint32_t ROUND_MS = 60000;      // time between POWER UPs (mockup: short)
static const uint32_t VOTE_MS = 15000;       // decision window
static const uint32_t HOLD_CHOOSE_MS = 900;  // hold left/right to lock in
static const uint32_t HOLD_CLAIM_MS = 2000;  // hold center to claim
static const uint32_t CLOSE_DWELL_MS = 5000; // ON FIRE this long -> beacon drops power
static const uint32_t MIN_SCAN_MS = 1000;     // every scan costs at least this much
static const uint32_t DIAL_MS_PER_REV = 1000;// stopwatch hand: one turn per second
static const uint32_t SIGNAL_TIMEOUT_MS = 1500; // no ping this long = NO SIGNAL
static const float DROP_DB = 10.0f;          // simulated beacon power drop
static const int ON_FIRE_PCT = 90;
static const float PARTNER_SHARE_CHANCE = 0.55f; // fake partner behaviour

// ---------------------------------------------------------------- flavor
static const char *ROSTER[] = {"MAYA", "LEO", "SAM", "AVA", "FINN", "JASON", "ZOE", "MAX"};
static const uint8_t ROSTER_N = sizeof(ROSTER) / sizeof(ROSTER[0]);

// Each line max ~21 chars (6x10 font). Two lines per entry.
static const char *TXT_BOTH_SHARE[][2] = {
    {"Honor among", "thieves. Who knew?"},
    {"Cellmates today.", "Rivals tomorrow."},
    {"The warden would", "be shocked."},
    {"Trust +1.", "Don't get used to it."},
    {"Shared rations.", "Rare on this rock."},
};
static const char *TXT_YOU_STOLE[][2] = {
    {"They trusted a", "convict. Bold."},
    {"Old habits", "die hard."},
    {"One seat on that", "shuttle. Yours?"},
    {"You'll sleep fine.", "Probably."},
    {"Parole board would", "not approve."},
};
static const char *TXT_YOU_ROBBED[][2] = {
    {"Should have read", "their file."},
    {"Robbed again.", "Like old times."},
    {"They waved. With", "your power."},
    {"Lesson learned.", "Allegedly."},
    {"Never trust", "a lifer."},
};
static const char *TXT_BOTH_STEAL[][2] = {
    {"Two thieves.", "Empty hands."},
    {"Takes one", "to know one."},
    {"The warden saw", "that coming."},
    {"Mutual distrust.", "A classic."},
    {"Nobody wins.", "As usual."},
};
static const uint8_t TXT_N = 5;

static const char *INTRO[][3] = {
    {"TRANSPORT TX-9", "Prisoner manifest:", "6 souls. 1 hull breach."},
    {"CRASH LANDING", "Forest moon.", "Uncharted. Cold."},
    {"ESCAPE SHUTTLE", "Somewhere out there.", "It seats ONE."},
    {"YOUR SCANNER", "Almost worthless.", ""},
    {"POWER UPS", "Every minute.", ""},
    {"TRUST OR BETRAY", "Cooperation pays.", ""},
    {"", "....so does", "stealing...."},  // no heading: drawn large, centered
};
static const uint8_t INTRO_N = 7;

// ---------------------------------------------------------------- globals
U8G2_SSD1306_128X64_NONAME_F_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE);
Preferences prefs;

enum State : uint8_t { S_SELECT, S_LOBBY, S_INTRO, S_PLAY, S_VOTE, S_REVEAL, S_WIN };
static State state = S_LOBBY;
static uint32_t stateAt = 0;

static char myName[12] = "PLAYER";
static uint8_t selectIdx = 0, introPage = 0;

static float bank = START_BANK;
static uint32_t nextVoteAt = 0, voteEndsAt = 0;
static bool tripleBuzzed = false;

// vote
enum Choice : uint8_t { C_NONE, C_SHARE, C_STEAL };
static Choice myChoice = C_NONE;
static uint32_t chooseFlashUntil = 0;  // brief flash of the chosen word
static const char *partner = "LEO";
// reveal
static Choice partnerChoice = C_NONE;
static float voteDelta = 0;
static const char *flavor1 = "", *flavor2 = "";
static uint32_t revealUntil = 0;

// fake beacon / signal
static bool hasSignal = false;
// shared with the ESP-NOW receive callback
static volatile int8_t rxRssi = -127;
static volatile uint32_t rxCount = 0, rxLastMs = 0;
static portMUX_TYPE rxMux = portMUX_INITIALIZER_UNLOCKED;
static bool beaconDropped = false;
static float emaDbm = -60.0f;
static int sigPct = 0;
static uint32_t fireSince = 0;
static bool claimReady = false;
static uint32_t closeMsgUntil = 0;
static float trendBuf[12];          // 3 s of samples at 250 ms
static uint8_t trendIdx = 0, trendCount = 0;
static bool falling = false;
static uint32_t lastSigMs = 0;

// scanning
static bool scanning = false;
static uint32_t scanStartMs = 0;
static uint32_t lastTickMs = 0;

// ---------------------------------------------------------------- buttons
struct BtnState { bool down, last; uint32_t changed, pressedAt; bool pressEvt, relEvt; };
static BtnState btn[NUM_BTN];

static void readButtons() {
  uint32_t now = millis();
  for (uint8_t i = 0; i < NUM_BTN; i++) {
    bool r = digitalRead(BTN_PIN[i]) == LOW;
    BtnState &b = btn[i];
    if (r != b.last) { b.last = r; b.changed = now; }
    if (now - b.changed > 25 && r != b.down) {
      b.down = r;
      if (r) { b.pressedAt = now; b.pressEvt = true; } else b.relEvt = true;
    }
  }
}
static bool pressed(Btn b) { bool e = btn[b].pressEvt; btn[b].pressEvt = false; return e; }
static uint32_t held(Btn b) { return btn[b].down ? millis() - btn[b].pressedAt : 0; }
static void clearEvents() { for (auto &b : btn) b.pressEvt = b.relEvt = false; }

// ---------------------------------------------------------------- haptics (LED)
// One-shot effects override the background scan pattern.
static Fx fx = FX_NONE;
static uint32_t fxStart = 0;
static uint32_t beatStart = 0;

static void playFx(Fx f) { fx = f; fxStart = millis(); }

static void ledLevel(uint8_t v) { analogWrite(PIN_LED, v); }

static void updateHaptics() {
  uint32_t now = millis();
  uint32_t t = now - fxStart;
  const uint8_t MINV = 90, MAXV = 255;  // ~35% floor like a coin motor

  switch (fx) {
    case FX_RAMP_UP:
      if (t < 500) { ledLevel(MINV + (MAXV - MINV) * t / 500); return; }
      if (t < 650) { ledLevel(0); return; }
      fx = FX_NONE; break;
    case FX_RAMP_DOWN:
      if (t < 500) { ledLevel(MAXV - (MAXV - MINV) * t / 500); return; }
      if (t < 650) { ledLevel(0); return; }
      fx = FX_NONE; break;
    case FX_TRIPLE:
      if (t < 480) { ledLevel(((t / 80) % 2 == 0) ? MAXV : 0); return; }
      fx = FX_NONE; break;
    case FX_BLIP:
      if (t < 30) { ledLevel(MAXV); return; }
      fx = FX_NONE; break;
    default: break;
  }

  // Background pattern
  if (claimReady && (state == S_PLAY || state == S_VOTE)) {
    ledLevel(((now % 1000) < 400) ? MAXV : 0);  // long pulse every second
    return;
  }
  if (!scanning || !hasSignal) { ledLevel(0); return; }
  if (sigPct >= ON_FIRE_PCT) { ledLevel(MAXV); return; }  // steady buzz

  // Beat period: 1400 ms when cold, 260 ms when hot
  uint32_t period = 1400 - (uint32_t)(sigPct * (1400 - 260) / 100);
  if (now - beatStart >= period) beatStart = now;
  uint32_t b = now - beatStart;
  bool on;
  if (falling) on = b < 45;                          // single pulse: colder
  else on = (b < 45) || (b >= 115 && b < 160);       // double pulse: da-dum
  ledLevel(on ? MAXV : 0);
}

// ---------------------------------------------------------------- live signal
static float frand(float a, float b) { return a + (b - a) * (random(10000) / 10000.0f); }

// Range-test beacon packet (must match common/protocol.h)
struct __attribute__((packed)) Ping {
  uint8_t magic0, magic1, version, type;
  uint32_t seq;
  int8_t txPowerQdbm;
  uint8_t lrMode;
};

static void onRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
  if (len != (int)sizeof(Ping)) return;
  const Ping *p = reinterpret_cast<const Ping *>(data);
  if (p->magic0 != 'C' || p->magic1 != 'L' || p->version != 1 || p->type != 1) return;
  portENTER_CRITICAL(&rxMux);
  rxRssi = info->rx_ctrl->rssi;
  rxCount = rxCount + 1;
  rxLastMs = millis();
  portEXIT_CRITICAL(&rxMux);
}

static void radioBegin() {
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  esp_wifi_set_protocol(WIFI_IF_STA, WIFI_PROTOCOL_11B | WIFI_PROTOCOL_11G | WIFI_PROTOCOL_11N);
  esp_wifi_set_promiscuous(true);
  esp_wifi_set_channel(1, WIFI_SECOND_CHAN_NONE);
  esp_wifi_set_promiscuous(false);
  if (esp_now_init() == ESP_OK) {
    esp_now_register_recv_cb(onRecv);
    Serial.println("[radio] ESP-NOW listening on channel 1");
  } else {
    Serial.println("[radio] ESP-NOW init FAILED");
  }
}

static float lastDbm = -127;

static void updateSignal() {
  uint32_t now = millis();
  static uint32_t seenCount = 0;
  int8_t r; uint32_t c, last;
  portENTER_CRITICAL(&rxMux);
  r = rxRssi; c = rxCount; last = rxLastMs;
  portEXIT_CRITICAL(&rxMux);

  hasSignal = last && (now - last < SIGNAL_TIMEOUT_MS);
  if (!hasSignal) { sigPct = 0; fireSince = 0; claimReady = false; return; }

  if (c != seenCount) {  // new packet(s): feed the smoother
    seenCount = c;
    float dbm = r - (beaconDropped ? DROP_DB : 0.0f);
    lastDbm = dbm;
    emaDbm += 0.25f * (dbm - emaDbm);
  }

  int pct = (int)roundf((emaDbm + 95.0f) / 60.0f * 100.0f);
  pct = constrain(pct, 0, 100);
  sigPct = (pct / 5) * 5;  // steps of 5 %

  // Trend over ~3 s (sample every 250 ms)
  static uint32_t lastTrend = 0;
  if (now - lastTrend >= 250) {
    lastTrend = now;
    trendBuf[trendIdx] = emaDbm;
    trendIdx = (trendIdx + 1) % 12;
    if (trendCount < 12) trendCount++;
    if (trendCount == 12) {
      float oldest = trendBuf[trendIdx];
      float delta = emaDbm - oldest;
      if (!falling && delta < -2.5f) falling = true;
      else if (falling && delta > 1.0f) falling = false;
    }
  }

  // Hidden tell (simulated here): ON FIRE for 5 s -> -10 dB, only you are told
  if (!beaconDropped) {
    if (sigPct >= ON_FIRE_PCT) {
      if (!fireSince) fireSince = now;
      if (now - fireSince >= CLOSE_DWELL_MS) {
        beaconDropped = true;
        fireSince = 0;
        emaDbm -= DROP_DB;
        closeMsgUntil = now + 4000;
        Serial.println("[hub] (simulated) beacon power drop -10 dB. YOU'RE CLOSE!");
      }
    } else fireSince = 0;
  } else {
    claimReady = (sigPct >= ON_FIRE_PCT);
  }
}

// ---------------------------------------------------------------- game helpers
static void enter(State s) { state = s; stateAt = millis(); clearEvents(); }

static void resetGame() {
  bank = START_BANK;
  beaconDropped = false; claimReady = false; fireSince = 0;
  emaDbm = -60; trendCount = 0; falling = false;
  nextVoteAt = millis() + ROUND_MS;
  tripleBuzzed = false;
}

static void startVote() {
  do { partner = ROSTER[random(ROSTER_N)]; } while (strcmp(partner, myName) == 0);
  myChoice = C_NONE;
  voteEndsAt = millis() + VOTE_MS;
  scanning = false;
  enter(S_VOTE);
}

static void resolveVote() {
  Choice me = (myChoice == C_NONE) ? C_STEAL : myChoice;  // default if undecided
  partnerChoice = (frand(0, 1) < PARTNER_SHARE_CHANCE) ? C_SHARE : C_STEAL;
  uint8_t k = random(TXT_N);
  if (me == C_SHARE && partnerChoice == C_SHARE) {
    voteDelta = PAY_BOTH_SHARE; flavor1 = TXT_BOTH_SHARE[k][0]; flavor2 = TXT_BOTH_SHARE[k][1];
  } else if (me == C_STEAL && partnerChoice == C_SHARE) {
    voteDelta = PAY_STEAL_WIN; flavor1 = TXT_YOU_STOLE[k][0]; flavor2 = TXT_YOU_STOLE[k][1];
  } else if (me == C_SHARE && partnerChoice == C_STEAL) {
    voteDelta = PAY_SUCKER; flavor1 = TXT_YOU_ROBBED[k][0]; flavor2 = TXT_YOU_ROBBED[k][1];
  } else {
    voteDelta = PAY_BOTH_STEAL; flavor1 = TXT_BOTH_STEAL[k][0]; flavor2 = TXT_BOTH_STEAL[k][1];
  }
  bank = max(0.0f, bank + voteDelta) + STIPEND;
  Serial.printf("[vote] you %s, %s %s -> vote %+.0f, supply +%.0f, bank %.1f\n",
                me == C_SHARE ? "SHARED" : "STOLE", partner,
                partnerChoice == C_SHARE ? "SHARED" : "STOLE", voteDelta, STIPEND, bank);
  playFx(voteDelta < 0 ? FX_RAMP_DOWN : FX_RAMP_UP);
  revealUntil = millis() + 7000;
  nextVoteAt = millis() + ROUND_MS;
  tripleBuzzed = false;
  enter(S_REVEAL);
}

// ---------------------------------------------------------------- drawing
static void fmtMMSS(char *buf, size_t n, uint32_t ms) {
  uint32_t s = (ms + 999) / 1000;
  snprintf(buf, n, "%lu:%02lu", (unsigned long)(s / 60), (unsigned long)(s % 60));
}

static void centerStr(int y, const char *s) {
  oled.drawStr((128 - oled.getStrWidth(s)) / 2, y, s);
}

static void drawYellow(const char *left, const char *right) {
  oled.setFont(u8g2_font_7x14B_tr);
  oled.drawStr(0, 12, left);
  if (right) {
    oled.setFont(u8g2_font_6x10_tr);
    oled.drawStr(128 - oled.getStrWidth(right), 11, right);
  }
}

static void drawScan(const char *yellowLeft, const char *yellowRight) {
  drawYellow(yellowLeft, yellowRight);
  // Stopwatch dial (inside blue area)
  const int cx = 22, cy = 34, r = 16;
  oled.drawCircle(cx, cy, r);
  for (int i = 0; i < 12; i++) {
    float a = i * PI / 6;
    oled.drawPixel(cx + (int)((r - 2) * sinf(a)), cy - (int)((r - 2) * cosf(a)));
  }
  // Hand sweeps counter-clockwise: time running out
  float a = -2 * PI * ((millis() - scanStartMs) % DIAL_MS_PER_REV) / DIAL_MS_PER_REV;
  oled.drawLine(cx, cy, cx + (int)((r - 3) * sinf(a)), cy - (int)((r - 3) * cosf(a)));
  oled.drawDisc(cx, cy, 2);
  char buf[16];
  oled.setFont(u8g2_font_6x10_tr);
  snprintf(buf, sizeof(buf), "%.1fs", bank);
  oled.drawStr(cx - oled.getStrWidth(buf) / 2, 63, buf);

  // Signal bar + %
  const int bx = 70, by = 18, bw = 14, bh = 45;
  oled.drawFrame(bx, by, bw, bh);
  int fill = (bh - 2) * sigPct / 100;
  oled.drawBox(bx + 1, by + bh - 1 - fill, bw - 2, fill);
  oled.setFont(u8g2_font_logisoso16_tr);
  if (hasSignal) snprintf(buf, sizeof(buf), "%d%%", sigPct);
  else snprintf(buf, sizeof(buf), "--");
  oled.drawStr(90, 48, buf);
  oled.setFont(u8g2_font_5x7_tr);
  oled.drawStr(92, 60, "SIGNAL");
}

static void drawIdle() {
  char buf[16];
  if (millis() < closeMsgUntil) drawYellow("YOU'RE CLOSE!", nullptr);
  else if (claimReady) drawYellow("CLAIM BEACON!", nullptr);
  else drawYellow(myName, nullptr);

  if (claimReady) {
    oled.setFont(u8g2_font_6x10_tr);
    centerStr(30, "HOLD CENTER");
    oled.drawFrame(14, 38, 100, 10);
    oled.drawBox(16, 40, 96 * min(held(B_CENTER), HOLD_CLAIM_MS) / HOLD_CLAIM_MS, 6);
    snprintf(buf, sizeof(buf), "power %.0fs", bank);
    centerStr(62, buf);
    return;
  }
  oled.setFont(u8g2_font_6x10_tr);
  oled.drawStr(4, 27, "POWER");
  oled.drawStr(70, 27, "NEXT VOTE");
  oled.setFont(u8g2_font_logisoso16_tr);
  snprintf(buf, sizeof(buf), "%.0fs", bank);
  oled.drawStr(4, 52, buf);
  uint32_t left = (nextVoteAt > millis()) ? nextVoteAt - millis() : 0;
  fmtMMSS(buf, sizeof(buf), left);
  oled.drawStr(70, 52, buf);
  oled.setFont(u8g2_font_5x7_tr);
  oled.drawStr(4, 63, bank > 0.05f ? "hold trigger to scan" : "SCANNER DEAD - wait");
}

static void drawVote() {
  char t[12];
  fmtMMSS(t, sizeof(t), voteEndsAt > millis() ? voteEndsAt - millis() : 0);
  drawYellow("POWER UP!", t);
  oled.setFont(u8g2_font_6x10_tr);
  char buf[24];
  snprintf(buf, sizeof(buf), "Partner: %s", partner);
  centerStr(28, buf);

  uint32_t hl = held(B_LEFT), hr = held(B_RIGHT);
  if (millis() < chooseFlashUntil) {  // ~200 ms inverted flash of the choice
    oled.drawBox(0, 16, 128, 48);
    oled.setDrawColor(0);
    oled.setFont(u8g2_font_logisoso16_tr);
    centerStr(48, myChoice == C_SHARE ? "SHARE" : "STEAL");
    oled.setDrawColor(1);
    return;
  }
  if (myChoice != C_NONE && !hl && !hr) {
    oled.setFont(u8g2_font_7x14B_tr);
    centerStr(46, "LOCKED IN");
    oled.setFont(u8g2_font_5x7_tr);
    centerStr(56, "hold other side to change");
    centerStr(64, "hold trigger to scan");
    return;
  }
  oled.setFont(u8g2_font_7x14B_tr);
  oled.drawStr(0, 46, "<SHARE");
  oled.drawStr(128 - oled.getStrWidth("STEAL>"), 46, "STEAL>");
  uint32_t h = max(hl, hr);
  if (h) {
    // Bar travels toward the chosen word, with a pointer at its leading edge
    const int x0 = 2, x1 = 126, y = 52;
    int w = (x1 - x0) * min(h, HOLD_CHOOSE_MS) / HOLD_CHOOSE_MS;
    oled.drawFrame(0, y, 128, 10);
    if (hl) {               // SHARE: grows right -> left
      int lead = x1 - w;
      oled.drawBox(lead, y + 2, w, 6);
      oled.drawTriangle(lead - 5, y + 5, lead, y, lead, y + 10);
    } else {                // STEAL: grows left -> right
      int lead = x0 + w;
      oled.drawBox(x0, y + 2, w, 6);
      oled.drawTriangle(lead + 5, y + 5, lead, y, lead, y + 10);
    }
  } else {
    oled.setFont(u8g2_font_5x7_tr);
    centerStr(60, "hold a direction");
  }
}

static void drawReveal() {
  char buf[24];
  snprintf(buf, sizeof(buf), "%s %s", partner, partnerChoice == C_SHARE ? "SHARED" : "STOLE");
  drawYellow(buf, nullptr);
  oled.setFont(u8g2_font_6x10_tr);
  oled.drawStr(0, 27, flavor1);
  oled.drawStr(0, 38, flavor2);
  snprintf(buf, sizeof(buf), "Vote %+.0fs  Supply +%.0fs", voteDelta, STIPEND);
  oled.drawStr(0, 51, buf);
  snprintf(buf, sizeof(buf), "POWER %.0fs", bank);
  oled.drawStr(0, 63, buf);
}

// ---------------------------------------------------------------- setup / loop
void setup() {
  Serial.begin(115200);
  pinMode(PIN_LED, OUTPUT);
  for (uint8_t i = 0; i < NUM_BTN; i++) pinMode(BTN_PIN[i], INPUT_PULLUP);
  delay(30);
  for (uint8_t i = 0; i < NUM_BTN; i++) {
    btn[i].down = btn[i].last = digitalRead(BTN_PIN[i]) == LOW;
    btn[i].pressedAt = millis();
  }
  randomSeed(esp_random());

  Wire.begin(PIN_SDA, PIN_SCL);
  oled.setBusClock(400000);
  oled.begin();

  radioBegin();

  prefs.begin("cl", false);
  String n = prefs.getString("name", "");
  if (n.length()) strncpy(myName, n.c_str(), sizeof(myName) - 1);

  // Trigger held at power-on (or no name saved yet) -> player select
  if (btn[B_TRIG].down || n.length() == 0) enter(S_SELECT);
  else enter(S_LOBBY);

  delay(800);
  Serial.println("\n=== CRASH LANDING : UI MOCKUP (LIVE BEACON) ===");
}

void loop() {
  uint32_t now = millis();
  readButtons();

  switch (state) {
    // ------------------------------------------------ player select
    case S_SELECT:
      if (pressed(B_UP)) { selectIdx = (selectIdx + ROSTER_N - 1) % ROSTER_N; playFx(FX_BLIP); }
      if (pressed(B_DOWN)) { selectIdx = (selectIdx + 1) % ROSTER_N; playFx(FX_BLIP); }
      if (pressed(B_CENTER)) {
        strncpy(myName, ROSTER[selectIdx], sizeof(myName) - 1);
        prefs.putString("name", myName);
        playFx(FX_RAMP_UP);
        enter(S_LOBBY);
      }
      break;

    // ------------------------------------------------ lobby / intro
    case S_LOBBY:
      if (pressed(B_CENTER)) { introPage = 0; enter(S_INTRO); }
      break;
    case S_INTRO:
      if (pressed(B_CENTER)) {
        playFx(FX_BLIP);
        if (++introPage >= INTRO_N) { resetGame(); enter(S_PLAY); }
      }
      break;

    // ------------------------------------------------ hunting
    case S_PLAY:
    case S_VOTE:
    case S_REVEAL: {
      updateSignal();

      // Scanning: allowed except during the vote before locking in
      bool canScan = bank > 0.05f && !(state == S_VOTE && myChoice == C_NONE);
      bool wantScan = btn[B_TRIG].down && canScan;
      if (wantScan && !scanning) {
        // Minimum charge: the first second is paid up front, even for a tap
        scanning = true; scanStartMs = now; lastTickMs = now;
        bank -= min(MIN_SCAN_MS / 1000.0f, bank);
        beatStart = 0;  // first haptic beat immediately
      }
      if (!wantScan) scanning = false;
      if (scanning) {
        uint32_t paidUntil = scanStartMs + MIN_SCAN_MS;
        if (now > paidUntil) bank -= (now - max(lastTickMs, paidUntil)) / 1000.0f;
        lastTickMs = now;
        if (bank <= 0) { bank = 0; scanning = false; playFx(FX_RAMP_DOWN); }
      }

      // POWER UP timing
      if (state == S_PLAY) {
        if (!tripleBuzzed && nextVoteAt - now <= 5000 && nextVoteAt > now) {
          tripleBuzzed = true; playFx(FX_TRIPLE);
        }
        if ((int32_t)(now - nextVoteAt) >= 0) startVote();
      }
      if (state == S_VOTE) {
        if (held(B_LEFT) >= HOLD_CHOOSE_MS && myChoice != C_SHARE) {
          myChoice = C_SHARE; playFx(FX_BLIP); chooseFlashUntil = now + 200;
        }
        if (held(B_RIGHT) >= HOLD_CHOOSE_MS && myChoice != C_STEAL) {
          myChoice = C_STEAL; playFx(FX_BLIP); chooseFlashUntil = now + 200;
        }
        if ((int32_t)(now - voteEndsAt) >= 0) resolveVote();
      }
      if (state == S_REVEAL && (now > revealUntil || pressed(B_CENTER))) enter(S_PLAY);

      // Claim
      if (claimReady && state == S_PLAY && held(B_CENTER) >= HOLD_CLAIM_MS) {
        playFx(FX_RAMP_UP);
        scanning = false;
        enter(S_WIN);
      }
      break;
    }

    // ------------------------------------------------ win
    case S_WIN:
      if (now - stateAt > 3000 && pressed(B_CENTER)) enter(S_LOBBY);
      break;
  }

  updateHaptics();

  // ---- draw (~30 fps)
  static uint32_t lastDraw = 0;
  if (now - lastDraw >= 33) {
    lastDraw = now;
    oled.clearBuffer();
    char buf[24];
    switch (state) {
      case S_SELECT: {
        drawYellow("WHO ARE YOU?", nullptr);
        oled.setFont(u8g2_font_6x10_tr);
        oled.drawStr(4, 28, ROSTER[(selectIdx + ROSTER_N - 1) % ROSTER_N]);
        oled.drawStr(4, 62, ROSTER[(selectIdx + 1) % ROSTER_N]);
        oled.setFont(u8g2_font_logisoso16_tr);
        snprintf(buf, sizeof(buf), "> %s", ROSTER[selectIdx]);
        oled.drawStr(4, 48, buf);
        oled.setFont(u8g2_font_5x7_tr);
        oled.drawStr(88, 48, "CENTER");
        oled.drawStr(88, 56, "= pick");
        break;
      }
      case S_LOBBY:
        drawYellow("CRASH LANDING", nullptr);
        oled.setFont(u8g2_font_6x10_tr);
        snprintf(buf, sizeof(buf), "You are: %s", myName);
        oled.drawStr(0, 28, buf);
        oled.drawStr(0, 40, "Hub: SIMULATED");
        oled.drawStr(0, 52, "Players 6/6");
        oled.setFont(u8g2_font_5x7_tr);
        oled.drawStr(0, 63, "CENTER to begin");
        break;
      case S_INTRO:
        if (INTRO[introPage][0][0]) {
          drawYellow(INTRO[introPage][0], nullptr);
          oled.setFont(u8g2_font_6x10_tr);
          oled.drawStr(0, 32, INTRO[introPage][1]);
          oled.drawStr(0, 46, INTRO[introPage][2]);
        } else {
          oled.setFont(u8g2_font_7x14B_tr);
          centerStr(32, INTRO[introPage][1]);
          centerStr(48, INTRO[introPage][2]);
        }
        oled.setFont(u8g2_font_5x7_tr);
        snprintf(buf, sizeof(buf), "%d/%d  CENTER >", introPage + 1, INTRO_N);
        oled.drawStr(128 - oled.getStrWidth(buf), 63, buf);
        break;
      case S_PLAY:
        if (scanning) {
          char t[12];
          uint32_t left = nextVoteAt > now ? nextVoteAt - now : 0;
          if (now < closeMsgUntil) drawScan("YOU'RE CLOSE!", nullptr);
          else if (claimReady) drawScan("CLAIM! CENTER", nullptr);
          else if (left <= 10000) { fmtMMSS(t, sizeof(t), left); drawScan("POWER UP IN", t); }
          else drawScan("SCANNING", nullptr);
        } else drawIdle();
        break;
      case S_VOTE:
        if (scanning) {
          char t[12];
          fmtMMSS(t, sizeof(t), voteEndsAt > now ? voteEndsAt - now : 0);
          drawScan("LOCKED IN", t);
        } else drawVote();
        break;
      case S_REVEAL:
        if (scanning) drawScan("SCANNING", nullptr);
        else drawReveal();
        break;
      case S_WIN:
        drawYellow("SHUTTLE LAUNCHED", nullptr);
        oled.setFont(u8g2_font_6x10_tr);
        oled.drawStr(0, 30, "One seat. One escape.");
        snprintf(buf, sizeof(buf), "%s is free.", myName);
        oled.drawStr(0, 44, buf);
        oled.drawStr(0, 56, "The others... aren't.");
        break;
    }
    oled.sendBuffer();
  }

  // ---- debug line once a second
  static uint32_t lastDbg = 0;
  if (now - lastDbg >= 1000 && (state == S_PLAY || state == S_VOTE || state == S_REVEAL)) {
    lastDbg = now;
    Serial.printf("rssi %.0f dBm  sig %d%%  %s  bank %.1fs  %s%s%s\n", lastDbm, sigPct,
                  !hasSignal ? "NO SIGNAL" : (falling ? "falling" : "steady/rising"), bank, scanning ? "SCANNING " : "",
                  beaconDropped ? "[beacon low] " : "", claimReady ? "[CLAIM READY]" : "");
  }
}
