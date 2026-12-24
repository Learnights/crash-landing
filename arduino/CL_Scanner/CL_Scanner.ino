// ============================================================================
// CRASH LANDING - SCANNER (XIAO ESP32C3)  production firmware
//
// Talks to the hub (CL_Hub). The hub keeps the score: power banks, partners,
// votes, the hidden power drop and the claim. The scanner shows it, measures
// the beacon signal, charges scan time, and sends votes and claims back.
//
// Controls
//   power on holding TRIGGER  -> pick your name (also happens automatically
//                                if no name is saved or the name was removed)
//   TRIGGER (hold)            -> scan (drains power; every scan costs >= 1 s)
//   POWER UP: hold LEFT = SHARE, hold RIGHT = STEAL (can change until time's up)
//   CLAIM: hold CENTER 2 s when the screen says CLAIM BEACON
//   CENTER                    -> next page in the intro / close a result
//
// Wiring (XIAO C3 GPIO): TRIG 4 (D2), CENTER 5 (D3), UP 20 (D7), DOWN 9 (D9),
//   LEFT 2 (D0), RIGHT 21 (D6), OLED SDA 6 (D4) / SCL 7 (D5),
//   haptic driver 10 (D10), battery divider 220k/220k on 3 (D1).
//
// Arduino IDE: board XIAO_ESP32C3, USB CDC On Boot: Enabled. Library: U8g2.
// Keep protocol.h in this folder (identical to the hub's copy).
// ============================================================================
#include <Arduino.h>
#include <Preferences.h>
#include <U8g2lib.h>
#include <WiFi.h>
#include <Wire.h>
#include <esp_now.h>
#include <esp_random.h>
#include <esp_wifi.h>
#include <math.h>

#include "protocol.h"

// ---------------------------------------------------------------- pins
static const uint8_t PIN_SDA = 6, PIN_SCL = 7, PIN_HAPTIC = 10, PIN_BATT = 3;
enum Btn : uint8_t { B_TRIG, B_CENTER, B_UP, B_DOWN, B_LEFT, B_RIGHT, NUM_BTN };
static const uint8_t BTN_PIN[NUM_BTN] = {4, 5, 20, 9, 2, 21};

// ---------------------------------------------------------------- tuning
static const uint8_t FW_VERSION = 2;
static const uint8_t CHANNEL = 1;
static const uint8_t HAPTIC_MAX = 255;        // lower (e.g. 180) if the motor is too strong
static const uint8_t HAPTIC_MIN = 90;         // ~35 %: coin motors stall below this
static const uint32_t HOLD_CHOOSE_MS = 900;   // hold left/right to vote
static const uint32_t HOLD_CLAIM_MS = 2000;   // hold center to claim
static const uint32_t MIN_SCAN_MS = 1000;     // every scan costs at least this
static const uint32_t DIAL_MS_PER_REV = 1000; // stopwatch hand: one turn per second
static const uint32_t SIGNAL_TIMEOUT_MS = 1500;
static const uint32_t HUB_TIMEOUT_MS = 5000;  // no STATE this long = lost hub
static const uint32_t REVEAL_MS = 8000;

// ---------------------------------------------------------------- flavor
// Each line max ~21 chars (6x10 font).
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

// ---------------------------------------------------------------- types
// (all types are declared before the first function, for the Arduino IDE)
enum Fx : uint8_t { FX_NONE, FX_RAMP_UP, FX_RAMP_DOWN, FX_TRIPLE, FX_BLIP, FX_LONG };
struct BtnState { bool down, last; uint32_t changed, pressedAt; bool pressEvt; };

// ---------------------------------------------------------------- globals
U8G2_SSD1306_128X64_NONAME_F_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE);
Preferences prefs;
static const uint8_t BCAST[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
static BtnState btn[NUM_BTN];

// radio receive (written in the Wi-Fi task, read in loop)
static portMUX_TYPE rxMux = portMUX_INITIALIZER_UNLOCKED;
static volatile int8_t rxRssi = -127;
static volatile uint32_t rxCount = 0, rxLastMs = 0;
static proto::State rxState;
static volatile bool rxStateNew = false;
static volatile bool rxWrongVersion = false;

// hub state (copy owned by loop)
static proto::State hub;
static bool haveHub = false;
static uint32_t hubAt = 0;          // when the last STATE arrived
static bool wrongVersion = false;

// me
static uint8_t myMac[6];
static uint16_t myTag = 0, bootId = 0;
static char myName[proto::NAME_LEN + 1] = "";
static uint8_t mySlot = proto::SLOT_NONE;
static bool selecting = false;
static uint8_t selectIdx = 0;
static bool nameTaken = false;
static uint32_t pickedAt = 0;      // ignore "taken" briefly while the hub catches up

// game, local view
static uint16_t seenGameId = 0;
static bool introActive = false;
static uint8_t introPage = 0;
static uint8_t shownResRound = 0;
static uint32_t revealUntil = 0;
static uint8_t flavorIdx = 0;
static uint8_t myVote = proto::CH_NONE, myVoteRound = 0;
static uint32_t chooseFlashUntil = 0;
static bool claimSent = false;
static bool wasClose = false, wasClaimReady = false;
static uint32_t closeMsgUntil = 0;
static uint8_t lastRound = 0;
static bool tripleBuzzed = false;

// scanning: running total of charged ms since boot (the hub subtracts it)
static uint32_t scanTotalMs = 0;
static bool scanning = false;
static uint32_t scanStartMs = 0, lastTickMs = 0;

// signal
static bool hasSignal = false;
static float emaDbm = -90.0f;
static float lastDbm = -127;
static int sigPct = 0;
static float trendBuf[12];
static uint8_t trendIdx = 0, trendCount = 0;
static bool falling = false;

// battery
static uint16_t battMv = 0;

// haptics
static Fx fx = FX_NONE;
static uint32_t fxStart = 0, beatStart = 0;

// hello
static uint32_t lastHello = 0;
static bool helloNow = false;

// ---------------------------------------------------------------- buttons
static void readButtons() {
  uint32_t now = millis();
  for (uint8_t i = 0; i < NUM_BTN; i++) {
    bool r = digitalRead(BTN_PIN[i]) == LOW;
    BtnState &b = btn[i];
    if (r != b.last) { b.last = r; b.changed = now; }
    if (now - b.changed > 25 && r != b.down) {
      b.down = r;
      if (r) { b.pressedAt = now; b.pressEvt = true; }
    }
  }
}
static bool pressed(uint8_t b) { bool e = btn[b].pressEvt; btn[b].pressEvt = false; return e; }
static uint32_t held(uint8_t b) { return btn[b].down ? millis() - btn[b].pressedAt : 0; }
static void clearEvents() { for (auto &b : btn) b.pressEvt = false; }

// ---------------------------------------------------------------- haptics
static void playFx(Fx f) { fx = f; fxStart = millis(); }
static void motor(uint8_t v) { analogWrite(PIN_HAPTIC, (uint16_t)v * HAPTIC_MAX / 255); }

// ---------------------------------------------------------------- hub helpers
static bool playing() { return haveHub && (hub.phase == proto::PH_HUNT || hub.phase == proto::PH_VOTE); }
static const proto::PlayerState *me() { return (haveHub && mySlot < hub.nPlayers) ? &hub.p[mySlot] : nullptr; }
static void hubName(uint8_t slot, char *out) {
  if (slot == proto::PARTNER_HUB) { strcpy(out, "???"); return; }
  if (!haveHub || slot >= hub.nPlayers) { strcpy(out, "-"); return; }
  memcpy(out, hub.names[slot], proto::NAME_LEN);
  out[proto::NAME_LEN] = 0;
}
// time left in the hub's current countdown, adjusted for time since the STATE
static uint32_t hubLeftMs() {
  if (!haveHub) return 0;
  uint32_t total = (uint32_t)hub.nextDs * 100, since = millis() - hubAt;
  return total > since ? total - since : 0;
}
// power bank as the hub sees it, minus scanning the hub hasn't heard about yet
static float bankS() {
  const proto::PlayerState *p = me();
  if (!p) return 0;
  int32_t unacked = (int32_t)(scanTotalMs - p->scanAckMs);
  if (unacked < 0) unacked = 0;
  float b = p->bankDs / 10.0f - unacked / 1000.0f;
  return b > 0 ? b : 0;
}

// ---------------------------------------------------------------- radio
static void onRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
  if (len < 4 || data[0] != proto::MAGIC0 || data[1] != proto::MAGIC1) return;
  if (proto::isValid<proto::Ping>(data, len, proto::PING_VERSION, proto::MSG_PING)) {
    portENTER_CRITICAL(&rxMux);
    rxRssi = info->rx_ctrl->rssi;
    rxCount = rxCount + 1;
    rxLastMs = millis();
    portEXIT_CRITICAL(&rxMux);
  } else if (data[3] == proto::MSG_STATE) {
    if (proto::isValid<proto::State>(data, len, proto::GAME_VERSION, proto::MSG_STATE)) {
      portENTER_CRITICAL(&rxMux);
      memcpy(&rxState, data, sizeof(rxState));
      rxStateNew = true;
      portEXIT_CRITICAL(&rxMux);
    } else {
      rxWrongVersion = true;
    }
  }
}

static void radioBegin() {
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  esp_wifi_set_protocol(WIFI_IF_STA, WIFI_PROTOCOL_11B | WIFI_PROTOCOL_11G | WIFI_PROTOCOL_11N);
  esp_wifi_set_promiscuous(true);
  esp_wifi_set_channel(CHANNEL, WIFI_SECOND_CHAN_NONE);
  esp_wifi_set_promiscuous(false);
  esp_wifi_set_max_tx_power(84);
  esp_wifi_get_mac(WIFI_IF_STA, myMac);
  myTag = proto::macTag(myMac);
  if (esp_now_init() != ESP_OK) { Serial.println("[radio] ESP-NOW init FAILED"); return; }
  esp_now_register_recv_cb(onRecv);
  esp_now_peer_info_t peer = {};
  memcpy(peer.peer_addr, BCAST, 6);
  peer.channel = 0;
  peer.ifidx = WIFI_IF_STA;
  esp_now_add_peer(&peer);
  Serial.printf("[radio] ESP-NOW on channel %d, scanner tag %04X\n", CHANNEL, myTag);
}

static void sendHello() {
  proto::Hello h = {};
  h.magic0 = proto::MAGIC0; h.magic1 = proto::MAGIC1;
  h.version = proto::GAME_VERSION; h.type = proto::MSG_HELLO;
  h.bootId = bootId;
  h.gameId = haveHub ? hub.gameId : 0;
  h.slot = selecting ? proto::SLOT_NONE : mySlot;
  h.voteRound = myVoteRound;
  h.vote = myVote;
  if (scanning) h.flags |= proto::SF_SCANNING;
  if (claimSent) h.flags |= proto::SF_CLAIM;
  h.scanMs = scanTotalMs;
  h.beaconDbm = hasSignal ? (int8_t)lroundf(emaDbm) : -127;
  h.fwVersion = FW_VERSION;
  h.battMv = battMv;
  esp_now_send(BCAST, (uint8_t *)&h, sizeof(h));
}

// ---------------------------------------------------------------- signal
static void updateSignal() {
  uint32_t now = millis();
  static uint32_t seenCount = 0;
  int8_t r; uint32_t c, last;
  portENTER_CRITICAL(&rxMux);
  r = rxRssi; c = rxCount; last = rxLastMs;
  portEXIT_CRITICAL(&rxMux);

  hasSignal = last && (now - last < SIGNAL_TIMEOUT_MS);
  if (!hasSignal) { sigPct = 0; trendCount = 0; return; }
  if (c != seenCount) {
    if (seenCount == 0 || trendCount == 0) emaDbm = r;  // first reading: jump straight there
    seenCount = c;
    lastDbm = r;
    emaDbm += 0.25f * (r - emaDbm);
  }
  int lo = haveHub ? hub.sigMinDbm : -95, hi = haveHub ? hub.sigMaxDbm : -35;
  if (hi <= lo) hi = lo + 1;
  int pct = (int)roundf((emaDbm - lo) * 100.0f / (hi - lo));
  pct = constrain(pct, 0, 100);
  sigPct = (pct / 5) * 5;

  static uint32_t lastTrend = 0;  // trend over ~3 s
  if (now - lastTrend >= 250) {
    lastTrend = now;
    trendBuf[trendIdx] = emaDbm;
    trendIdx = (trendIdx + 1) % 12;
    if (trendCount < 12) trendCount++;
    if (trendCount == 12) {
      float delta = emaDbm - trendBuf[trendIdx];
      if (!falling && delta < -2.5f) falling = true;
      else if (falling && delta > 1.0f) falling = false;
    }
  }
}
static int firePct() { return haveHub ? hub.firePct : 90; }

// ---------------------------------------------------------------- battery
static void updateBattery() {
  static uint32_t last = 0;
  if (last && millis() - last < 2000) return;
  last = millis();
  uint32_t sum = 0;
  for (int i = 0; i < 8; i++) sum += analogReadMilliVolts(PIN_BATT);
  uint16_t mv = (uint16_t)(sum / 8 * 2);  // 220k/220k divider halves it
  battMv = mv < 2500 ? 0 : mv;            // nothing connected / USB only
}
static int battPct() { return battMv ? constrain((battMv - 3300) / 9, 0, 100) : -1; }

// ---------------------------------------------------------------- hub updates
static void findMySlot() {
  mySlot = proto::SLOT_NONE;
  if (!haveHub || !myName[0]) return;
  for (uint8_t i = 0; i < hub.nPlayers; i++) {
    char n[proto::NAME_LEN + 1];
    hubName(i, n);
    if (strcmp(n, myName) == 0) { mySlot = i; break; }
  }
}

static void onNewState() {
  uint32_t now = millis();
  bool firstOfGame = hub.gameId != seenGameId;
  findMySlot();

  // name missing from the roster, or owned by another scanner -> pick again
  const proto::PlayerState *p = me();
  nameTaken = p && p->ownerTag != 0 && p->ownerTag != myTag;
  bool grace = pickedAt && now - pickedAt < 3000;
  if (!selecting && !grace && (mySlot == proto::SLOT_NONE || nameTaken) && hub.nPlayers > 0) {
    selecting = true;
    selectIdx = 0;
    clearEvents();
  }

  if (firstOfGame && hub.phase != proto::PH_LOBBY) {
    seenGameId = hub.gameId;
    introActive = (hub.flags & proto::HF_INTRO) && hub.phase == proto::PH_HUNT;
    introPage = 0;
    shownResRound = p ? p->resRound : 0;  // don't replay an old result after a reboot
    myVote = proto::CH_NONE; myVoteRound = 0;
    claimSent = false;
    wasClose = wasClaimReady = false;
    tripleBuzzed = false;
    lastRound = hub.round;
    if (introActive) playFx(FX_RAMP_UP);
  }
  if (hub.phase == proto::PH_LOBBY) { seenGameId = 0; claimSent = false; introActive = false; }
  if (!p || !playing()) { scanning = scanning && playing(); return; }

  // new POWER UP
  if (hub.round != lastRound) {
    lastRound = hub.round;
    if (hub.phase == proto::PH_VOTE) {
      myVote = proto::CH_NONE;
      myVoteRound = hub.round;
      scanning = false;
      introActive = false;
      playFx(FX_LONG);
    }
  }
  if (hub.phase == proto::PH_HUNT) {
    if (hub.nextDs > 60) tripleBuzzed = false;
    if (!tripleBuzzed && hub.nextDs <= 50 && hub.nextDs > 0) { tripleBuzzed = true; playFx(FX_TRIPLE); }
  }

  // result of a vote
  if (p->resRound && p->resRound != shownResRound) {
    shownResRound = p->resRound;
    revealUntil = now + REVEAL_MS;
    flavorIdx = esp_random() % TXT_N;
    playFx(p->resVoteS < 0 ? FX_RAMP_DOWN : FX_RAMP_UP);
  }

  // hidden tell
  bool close = p->flags & proto::PF_CLOSE, ready = p->flags & proto::PF_CLAIM_READY;
  if (close && !wasClose) { closeMsgUntil = now + 4000; playFx(FX_RAMP_UP); }
  wasClose = close;
  wasClaimReady = ready;
  if (!ready) claimSent = false;
}

static void pollHub() {
  if (rxWrongVersion) { rxWrongVersion = false; wrongVersion = true; }
  bool fresh = false;
  portENTER_CRITICAL(&rxMux);
  if (rxStateNew) { memcpy(&hub, &rxState, sizeof(hub)); rxStateNew = false; fresh = true; }
  portEXIT_CRITICAL(&rxMux);
  if (fresh) {
    haveHub = true;
    wrongVersion = false;
    hubAt = millis();
    onNewState();
  }
  if (haveHub && millis() - hubAt > 60000) haveHub = false;  // hub gone for a minute
}
static bool hubLost() { return !haveHub || millis() - hubAt > HUB_TIMEOUT_MS; }

// ---------------------------------------------------------------- haptics engine
static void updateHaptics() {
  uint32_t now = millis(), t = now - fxStart;
  switch (fx) {
    case FX_RAMP_UP:
      if (t < 500) { motor(HAPTIC_MIN + (255 - HAPTIC_MIN) * t / 500); return; }
      if (t < 650) { motor(0); return; }
      fx = FX_NONE; break;
    case FX_RAMP_DOWN:
      if (t < 500) { motor(255 - (255 - HAPTIC_MIN) * t / 500); return; }
      if (t < 650) { motor(0); return; }
      fx = FX_NONE; break;
    case FX_TRIPLE:
      if (t < 480) { motor(((t / 80) % 2 == 0) ? 255 : 0); return; }
      fx = FX_NONE; break;
    case FX_BLIP:
      if (t < 40) { motor(255); return; }
      fx = FX_NONE; break;
    case FX_LONG:
      if (t < 800) { motor(255); return; }
      fx = FX_NONE; break;
    default: break;
  }
  const proto::PlayerState *p = me();
  bool ready = playing() && p && (p->flags & proto::PF_CLAIM_READY) && !claimSent;
  if (ready) { motor((now % 1000) < 400 ? 255 : 0); return; }  // long pulse every second
  if (!scanning || !hasSignal) { motor(0); return; }
  if (sigPct >= firePct()) { motor(255); return; }              // steady buzz

  uint32_t period = 1400 - (uint32_t)(sigPct * (1400 - 260) / 100);
  if (now - beatStart >= period) beatStart = now;
  uint32_t b = now - beatStart;
  bool on = falling ? b < 45 : (b < 45 || (b >= 115 && b < 160));
  motor(on ? 255 : 0);
}

// ---------------------------------------------------------------- drawing helpers
static void fmtMMSS(char *buf, size_t n, uint32_t ms) {
  uint32_t s = (ms + 999) / 1000;
  snprintf(buf, n, "%lu:%02lu", (unsigned long)(s / 60), (unsigned long)(s % 60));
}
static void centerStr(int y, const char *s) { oled.drawStr((128 - oled.getStrWidth(s)) / 2, y, s); }
static void drawYellow(const char *left, const char *right) {
  oled.setFont(u8g2_font_7x14B_tr);
  oled.drawStr(0, 12, left);
  if (right) {
    oled.setFont(u8g2_font_6x10_tr);
    oled.drawStr(128 - oled.getStrWidth(right), 11, right);
  }
}
static void drawHubLostMark() {  // small "!" in the corner when the hub is silent
  if (playing() && hubLost()) {
    oled.setFont(u8g2_font_5x7_tr);
    oled.drawStr(122, 22, "!");
  }
}

// ---------------------------------------------------------------- screens
static void drawSelect() {
  drawYellow("WHO ARE YOU?", nullptr);
  oled.setFont(u8g2_font_6x10_tr);
  if (!haveHub || hub.nPlayers == 0) {
    centerStr(34, haveHub ? "No names yet." : "Looking for hub...");
    oled.setFont(u8g2_font_5x7_tr);
    centerStr(52, haveHub ? "Add them on the dashboard" : "Is the hub switched on?");
    return;
  }
  uint8_t n = hub.nPlayers;
  char a[12], b[12], c[16];
  hubName((selectIdx + n - 1) % n, a);
  hubName((selectIdx + 1) % n, b);
  char cur[proto::NAME_LEN + 1];
  hubName(selectIdx, cur);
  if (n > 2) oled.drawStr(4, 27, a);
  if (n > 1) oled.drawStr(4, 62, b);
  oled.setFont(u8g2_font_logisoso16_tr);
  snprintf(c, sizeof c, ">%s", cur);
  oled.drawStr(2, 48, c);
  const proto::PlayerState &ps = hub.p[selectIdx];
  bool taken = ps.ownerTag && ps.ownerTag != myTag && (ps.flags & proto::PF_PRESENT);
  oled.setFont(u8g2_font_5x7_tr);
  oled.drawStr(98, 40, taken ? "TAKEN" : "CENTER");
  oled.drawStr(98, 48, taken ? "" : "= pick");
}

static void drawSearching() {
  drawYellow("CRASH LANDING", nullptr);
  oled.setFont(u8g2_font_6x10_tr);
  if (wrongVersion) {
    centerStr(32, "UPDATE ME");
    oled.setFont(u8g2_font_5x7_tr);
    centerStr(46, "Hub firmware doesn't");
    centerStr(55, "match this scanner.");
    return;
  }
  char buf[24];
  snprintf(buf, sizeof buf, "You are: %s", myName[0] ? myName : "?");
  oled.drawStr(0, 28, buf);
  static const char *dots[] = {"", ".", "..", "..."};
  snprintf(buf, sizeof buf, "Looking for hub%s", dots[(millis() / 400) % 4]);
  oled.drawStr(0, 42, buf);
  oled.setFont(u8g2_font_5x7_tr);
  snprintf(buf, sizeof buf, "beacon %s", hasSignal ? "heard" : "not heard");
  oled.drawStr(0, 56, buf);
  if (battPct() >= 0) { snprintf(buf, sizeof buf, "batt %d%%", battPct()); oled.drawStr(80, 56, buf); }
}

static void drawLobby() {
  drawYellow("CRASH LANDING", nullptr);
  char buf[24];
  oled.setFont(u8g2_font_6x10_tr);
  snprintf(buf, sizeof buf, "You are: %s", myName);
  oled.drawStr(0, 28, buf);
  uint8_t here = 0;
  for (uint8_t i = 0; i < hub.nPlayers; i++) if (hub.p[i].flags & proto::PF_PRESENT) here++;
  snprintf(buf, sizeof buf, "Prisoners %u/%u", here, hub.nPlayers);
  oled.drawStr(0, 40, buf);
  oled.drawStr(0, 52, hasSignal ? "Beacon: heard" : "Beacon: not heard");
  oled.setFont(u8g2_font_5x7_tr);
  oled.drawStr(0, 63, "Waiting for the warden");
  if (battPct() >= 0) {
    snprintf(buf, sizeof buf, "%d%%", battPct());
    oled.drawStr(128 - oled.getStrWidth(buf), 63, buf);
  }
}

static void drawIntro() {
  char buf[16];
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
  snprintf(buf, sizeof buf, "%d/%d  CENTER >", introPage + 1, INTRO_N);
  oled.drawStr(128 - oled.getStrWidth(buf), 63, buf);
}

static void drawScan(const char *yellowLeft, const char *yellowRight) {
  drawYellow(yellowLeft, yellowRight);
  const int cx = 22, cy = 34, r = 16;
  oled.drawCircle(cx, cy, r);
  for (int i = 0; i < 12; i++) {
    float a = i * PI / 6;
    oled.drawPixel(cx + (int)((r - 2) * sinf(a)), cy - (int)((r - 2) * cosf(a)));
  }
  float a = -2 * PI * ((millis() - scanStartMs) % DIAL_MS_PER_REV) / DIAL_MS_PER_REV;
  oled.drawLine(cx, cy, cx + (int)((r - 3) * sinf(a)), cy - (int)((r - 3) * cosf(a)));
  oled.drawDisc(cx, cy, 2);
  char buf[16];
  oled.setFont(u8g2_font_6x10_tr);
  snprintf(buf, sizeof buf, "%.1fs", bankS());
  oled.drawStr(cx - oled.getStrWidth(buf) / 2, 63, buf);

  const int bx = 70, by = 18, bw = 14, bh = 45;
  oled.drawFrame(bx, by, bw, bh);
  int fill = (bh - 2) * sigPct / 100;
  oled.drawBox(bx + 1, by + bh - 1 - fill, bw - 2, fill);
  oled.setFont(u8g2_font_logisoso16_tr);
  if (hasSignal) snprintf(buf, sizeof buf, "%d%%", sigPct);
  else snprintf(buf, sizeof buf, "--");
  oled.drawStr(90, 48, buf);
  oled.setFont(u8g2_font_5x7_tr);
  oled.drawStr(92, 60, sigPct >= firePct() && hasSignal ? "ON FIRE" : "SIGNAL");
}

static void drawIdle() {
  const proto::PlayerState *p = me();
  char buf[24];
  bool ready = p && (p->flags & proto::PF_CLAIM_READY);
  if (millis() < closeMsgUntil) drawYellow("YOU'RE CLOSE!", nullptr);
  else if (ready) drawYellow("CLAIM BEACON!", nullptr);
  else drawYellow(myName, nullptr);
  drawHubLostMark();

  if (ready) {
    oled.setFont(u8g2_font_6x10_tr);
    centerStr(30, claimSent ? "CLAIMING..." : "HOLD CENTER");
    oled.drawFrame(14, 38, 100, 10);
    uint32_t h = claimSent ? HOLD_CLAIM_MS : min(held(B_CENTER), HOLD_CLAIM_MS);
    oled.drawBox(16, 40, 96 * h / HOLD_CLAIM_MS, 6);
    snprintf(buf, sizeof buf, "power %.0fs", bankS());
    centerStr(62, buf);
    return;
  }
  oled.setFont(u8g2_font_6x10_tr);
  oled.drawStr(4, 27, "POWER");
  oled.drawStr(70, 27, "POWER UP");
  oled.setFont(u8g2_font_logisoso16_tr);
  snprintf(buf, sizeof buf, "%.0fs", bankS());
  oled.drawStr(4, 52, buf);
  fmtMMSS(buf, sizeof buf, hubLeftMs());
  oled.drawStr(70, 52, buf);
  oled.setFont(u8g2_font_5x7_tr);
  const char *hint = bankS() > 0.05f ? "hold trigger to scan" : "SCANNER DEAD - wait";
  if (battMv && battMv < 3450) hint = "LOW BATTERY";
  oled.drawStr(4, 63, hint);
}

static void drawVote() {
  const proto::PlayerState *p = me();
  char t[12], buf[24], partner[proto::NAME_LEN + 1];
  fmtMMSS(t, sizeof t, hubLeftMs());
  drawYellow("POWER UP!", t);
  drawHubLostMark();
  oled.setFont(u8g2_font_6x10_tr);
  if (!p || p->partner == proto::PARTNER_NONE) {
    centerStr(36, "No partner this time.");
    oled.setFont(u8g2_font_5x7_tr);
    centerStr(52, "hold trigger to scan");
    return;
  }
  hubName(p->partner, partner);
  snprintf(buf, sizeof buf, "Partner: %s", partner);
  centerStr(28, buf);

  uint32_t hl = held(B_LEFT), hr = held(B_RIGHT);
  if (millis() < chooseFlashUntil) {
    oled.drawBox(0, 16, 128, 48);
    oled.setDrawColor(0);
    oled.setFont(u8g2_font_logisoso16_tr);
    centerStr(48, myVote == proto::CH_SHARE ? "SHARE" : "STEAL");
    oled.setDrawColor(1);
    return;
  }
  if (myVote != proto::CH_NONE && !hl && !hr) {
    bool confirmed = p->voteSeen == myVote;
    oled.setFont(u8g2_font_7x14B_tr);
    centerStr(46, confirmed ? "LOCKED IN" : "SENDING...");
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
    const int x0 = 2, x1 = 126, y = 52;
    int w = (x1 - x0) * min(h, HOLD_CHOOSE_MS) / HOLD_CHOOSE_MS;
    oled.drawFrame(0, y, 128, 10);
    if (hl) {
      int lead = x1 - w;
      oled.drawBox(lead, y + 2, w, 6);
      oled.drawTriangle(lead - 5, y + 5, lead, y, lead, y + 10);
    } else {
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
  const proto::PlayerState *p = me();
  if (!p) return;
  char buf[28], partner[proto::NAME_LEN + 1];
  hubName(p->resPartner, partner);
  bool theyShared = p->resTheirs == proto::CH_SHARE, iShared = p->resMine == proto::CH_SHARE;
  snprintf(buf, sizeof buf, "%s %s", partner, theyShared ? "SHARED" : "STOLE");
  drawYellow(buf, nullptr);
  const char *(*txt)[2] = iShared ? (theyShared ? TXT_BOTH_SHARE : TXT_YOU_ROBBED)
                                  : (theyShared ? TXT_YOU_STOLE : TXT_BOTH_STEAL);
  oled.setFont(u8g2_font_6x10_tr);
  if (p->flags & proto::PF_DEFAULTED) {
    oled.drawStr(0, 27, "You didn't vote.");
    snprintf(buf, sizeof buf, "Counted as %s.", iShared ? "SHARE" : "STEAL");
    oled.drawStr(0, 38, buf);
  } else {
    oled.drawStr(0, 27, txt[flavorIdx][0]);
    oled.drawStr(0, 38, txt[flavorIdx][1]);
  }
  snprintf(buf, sizeof buf, "Vote %+ds  Supply +%ds", p->resVoteS, p->resStipendS);
  oled.drawStr(0, 51, buf);
  snprintf(buf, sizeof buf, "POWER %.0fs", bankS());
  oled.drawStr(0, 63, buf);
}

static void drawEnded() {
  char buf[28], w[proto::NAME_LEN + 1];
  if (hub.winner == mySlot && mySlot != proto::SLOT_NONE) {
    drawYellow("SHUTTLE LAUNCHED", nullptr);
    oled.setFont(u8g2_font_6x10_tr);
    oled.drawStr(0, 30, "One seat. One escape.");
    snprintf(buf, sizeof buf, "%s is free.", myName);
    oled.drawStr(0, 44, buf);
    oled.drawStr(0, 56, "The others... aren't.");
  } else if (hub.winner < hub.nPlayers) {
    hubName(hub.winner, w);
    snprintf(buf, sizeof buf, "%s ESCAPED", w);
    drawYellow(buf, nullptr);
    oled.setFont(u8g2_font_6x10_tr);
    oled.drawStr(0, 30, "The shuttle is gone.");
    oled.drawStr(0, 44, "The guards are coming.");
    oled.drawStr(0, 56, "Back to your cell.");
  } else {
    drawYellow("GAME OVER", nullptr);
    oled.setFont(u8g2_font_6x10_tr);
    oled.drawStr(0, 36, "The warden ended it.");
    oled.drawStr(0, 50, "Nobody escaped.");
  }
}

// ---------------------------------------------------------------- game input
static void handleSelect() {
  if (!haveHub || hub.nPlayers == 0) return;
  uint8_t n = hub.nPlayers;
  if (selectIdx >= n) selectIdx = 0;
  if (pressed(B_UP)) { selectIdx = (selectIdx + n - 1) % n; playFx(FX_BLIP); }
  if (pressed(B_DOWN)) { selectIdx = (selectIdx + 1) % n; playFx(FX_BLIP); }
  if (pressed(B_CENTER)) {
    const proto::PlayerState &ps = hub.p[selectIdx];
    if (ps.ownerTag && ps.ownerTag != myTag && (ps.flags & proto::PF_PRESENT)) {
      playFx(FX_RAMP_DOWN);  // taken
      return;
    }
    hubName(selectIdx, myName);
    prefs.putString("name", myName);
    mySlot = selectIdx;
    selecting = false;
    nameTaken = false;
    pickedAt = millis();
    helloNow = true;
    playFx(FX_RAMP_UP);
    clearEvents();
    Serial.printf("[me] I am %s\n", myName);
  }
}

static void handlePlay() {
  uint32_t now = millis();
  const proto::PlayerState *p = me();
  if (!p) { scanning = false; return; }

  if (introActive) {
    scanning = false;
    if (pressed(B_CENTER)) {
      playFx(FX_BLIP);
      if (++introPage >= INTRO_N) introActive = false;
    }
    return;
  }
  bool voting = hub.phase == proto::PH_VOTE && p->partner != proto::PARTNER_NONE;
  bool revealing = now < revealUntil && hub.phase == proto::PH_HUNT;
  if (revealing && pressed(B_CENTER)) revealUntil = 0;

  // scanning (not while choosing, before locking in)
  bool canScan = bankS() > 0.05f && !(voting && myVote == proto::CH_NONE);
  bool wantScan = btn[B_TRIG].down && canScan;
  if (wantScan && !scanning) {
    scanning = true;
    scanStartMs = lastTickMs = now;
    float b = bankS();
    scanTotalMs += (uint32_t)(min((float)MIN_SCAN_MS, b * 1000.0f));  // 1 s paid up front
    beatStart = 0;
    helloNow = true;
  }
  if (!wantScan && scanning) { scanning = false; helloNow = true; }
  if (scanning) {
    uint32_t paidUntil = scanStartMs + MIN_SCAN_MS;
    if (now > paidUntil) scanTotalMs += now - max(lastTickMs, paidUntil);
    lastTickMs = now;
    if (bankS() <= 0) { scanning = false; playFx(FX_RAMP_DOWN); helloNow = true; }
  }

  // vote
  if (voting) {
    uint8_t want = proto::CH_NONE;
    if (held(B_LEFT) >= HOLD_CHOOSE_MS) want = proto::CH_SHARE;
    if (held(B_RIGHT) >= HOLD_CHOOSE_MS) want = proto::CH_STEAL;
    if (want != proto::CH_NONE && (want != myVote || myVoteRound != hub.round)) {
      myVote = want;
      myVoteRound = hub.round;
      chooseFlashUntil = now + 200;
      playFx(FX_BLIP);
      helloNow = true;
    }
  }

  // claim
  bool ready = p->flags & proto::PF_CLAIM_READY;
  if (ready && !claimSent && !scanning && held(B_CENTER) >= HOLD_CLAIM_MS) {
    claimSent = true;
    helloNow = true;
    playFx(FX_LONG);
    Serial.println("[me] CLAIM sent");
  }
}

// ---------------------------------------------------------------- setup / loop
void setup() {
  Serial.begin(115200);
  pinMode(PIN_HAPTIC, OUTPUT);
  analogWrite(PIN_HAPTIC, 0);
  for (uint8_t i = 0; i < NUM_BTN; i++) pinMode(BTN_PIN[i], INPUT_PULLUP);
  pinMode(PIN_BATT, INPUT);
  analogReadResolution(12);
  delay(30);
  for (uint8_t i = 0; i < NUM_BTN; i++) {
    btn[i].down = btn[i].last = digitalRead(BTN_PIN[i]) == LOW;
    btn[i].pressedAt = millis();
  }
  bootId = (uint16_t)(esp_random() | 1);

  Wire.begin(PIN_SDA, PIN_SCL);
  oled.setBusClock(400000);
  oled.begin();

  radioBegin();

  prefs.begin("cl", false);
  String n = prefs.getString("name", "");
  strncpy(myName, n.c_str(), proto::NAME_LEN);
  myName[proto::NAME_LEN] = 0;
  selecting = btn[B_TRIG].down || !myName[0];  // trigger held at power-on: pick a name

  playFx(FX_BLIP);
  Serial.printf("\n=== CRASH LANDING SCANNER fw %u ===  name '%s'\n", FW_VERSION, myName);
}

void loop() {
  uint32_t now = millis();
  readButtons();
  pollHub();
  updateSignal();
  updateBattery();

  if (selecting) handleSelect();
  else if (playing()) handlePlay();
  else { scanning = false; clearEvents(); }

  updateHaptics();

  // HELLO: 1/s normally, 4/s when close or claiming, at once when something changes
  uint32_t interval = (sigPct >= 70 || claimSent) ? 250 : 1000;
  if (helloNow || now - lastHello >= interval) {
    helloNow = false;
    lastHello = now;
    sendHello();
  }

  static uint32_t lastDraw = 0;
  if (now - lastDraw >= 33) {
    lastDraw = now;
    oled.clearBuffer();
    const proto::PlayerState *p = me();
    if (selecting) drawSelect();
    else if (!haveHub || wrongVersion) drawSearching();
    else if (hub.phase == proto::PH_LOBBY) drawLobby();
    else if (hub.phase == proto::PH_ENDED) drawEnded();
    else if (!p) drawSearching();
    else if (introActive) drawIntro();
    else {
      bool voting = hub.phase == proto::PH_VOTE && p->partner != proto::PARTNER_NONE;
      bool ready = p->flags & proto::PF_CLAIM_READY;
      char t[12];
      if (scanning) {
        if (now < closeMsgUntil) drawScan("YOU'RE CLOSE!", nullptr);
        else if (ready) drawScan("CLAIM! CENTER", nullptr);
        else if (voting) { fmtMMSS(t, sizeof t, hubLeftMs()); drawScan("LOCKED IN", t); }
        else if (hub.phase == proto::PH_HUNT && hubLeftMs() <= 10000) {
          fmtMMSS(t, sizeof t, hubLeftMs());
          drawScan("POWER UP IN", t);
        } else drawScan("SCANNING", nullptr);
      } else if (hub.phase == proto::PH_VOTE) drawVote();
      else if (now < revealUntil) drawReveal();
      else drawIdle();
    }
    oled.sendBuffer();
  }

  static uint32_t lastDbg = 0;
  if (now - lastDbg >= 1000) {
    lastDbg = now;
    static const char *PH[] = {"LOBBY", "HUNT", "VOTE", "ENDED"};
    Serial.printf("%s slot %d %s | hub %s | rssi %.0f sig %d%% %s | bank %.1fs scan %lums %s| batt %umV\n",
                  myName, mySlot == proto::SLOT_NONE ? -1 : mySlot, selecting ? "(picking)" : "",
                  !haveHub ? "none" : (hubLost() ? "LOST" : PH[hub.phase & 3]), lastDbm, sigPct,
                  !hasSignal ? "NO SIGNAL" : (falling ? "falling" : "steady"), bankS(),
                  (unsigned long)scanTotalMs, scanning ? "SCANNING " : "", battMv);
  }
}
