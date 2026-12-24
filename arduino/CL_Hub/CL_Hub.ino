// ============================================================================
// CRASH LANDING - HUB / BEACON  (ESP32-S3 DevKitC-1 clone, YD-ESP32-S3)
//
// The hidden beacon and the referee for the whole game:
//   - pings every 100 ms; scanners measure their signal from these
//   - runs the hunt, the POWER UP votes, the hidden power drop and the claim
//   - plays the shuttle fanfare on the speakers when someone claims it
//   - serves a dashboard for your phone or laptop on its own Wi-Fi
//
// DASHBOARD
//   The hub's Wi-Fi is HIDDEN, so the kids can't use their phone's Wi-Fi bars
//   to find it. Join it once on the iPhone: Settings > Wi-Fi > Other...
//     Name: CrashLanding-Hub   Security: WPA2/WPA3   Password: tx9escape
//   Then open http://192.168.4.1 in Safari (Share > Add to Home Screen helps).
//
// WIRING (see the wiring doc)
//   OLED      SDA 8, SCL 9, 3V3, GND
//   Buttons   A = GPIO 5 (hold 2 s: start game), B = GPIO 4 (tap: test tone,
//             hold 2 s: back to lobby). Each button to GND.
//   LED       GPIO 6 -> 330 ohm -> LED -> GND (blinks with each ping)
//   MAX98357A BCLK 15, LRC 16, DIN 17, VIN 5V, GND. SD and GAIN unconnected
//             (GAIN to GND = louder). Both speakers in parallel on its + / -.
//
// ARDUINO IDE: Board "ESP32S3 Dev Module", USB CDC On Boot: Enabled,
//   other settings default (the sketch fits the default partition).
//   Library: U8g2. Upload through the LEFT USB-C port (native USB).
// ============================================================================
#include <Arduino.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <U8g2lib.h>
#include <WebServer.h>
#include <WiFi.h>
#include <Wire.h>
#include <esp_now.h>
#include <esp_random.h>
#include <esp_wifi.h>

#include "dashboard.h"
#include "game.h"
#include "protocol.h"
#include "sound.h"

// ---------------------------------------------------------------- config
static const char *AP_SSID = "CrashLanding-Hub";
static const char *AP_PASS = "tx9escape";  // 8+ characters
static const bool AP_HIDDEN = true;        // false = shows in everyone's Wi-Fi list
static const uint8_t CHANNEL = 1;          // must match the scanners
static const uint8_t TX_FULL_QDBM = 84;    // 21 dBm, the maximum
static const uint32_t PING_MS = 100;
static const uint32_t STATE_MS = 500;

static const uint8_t PIN_SDA = 8, PIN_SCL = 9;
static const uint8_t PIN_BTN_A = 5, PIN_BTN_B = 4, PIN_LED = 6;
static const int PIN_I2S_BCLK = 15, PIN_I2S_LRC = 16, PIN_I2S_DIN = 17;

static const uint8_t BCAST[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

// ---------------------------------------------------------------- globals
U8G2_SSD1306_128X64_NONAME_F_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE);
Preferences prefs;
WebServer web(80);
game::Engine eng;

struct RxItem {
  uint8_t mac[6];
  int8_t rssi;
  proto::Hello h;
};
static QueueHandle_t rxQueue;
static uint32_t rxDropped = 0;  // only written by the radio callback

static uint32_t pingSeq = 0, sendFails = 0;
static uint32_t lastPing = 0, lastState = 0, lastDraw = 0, ledOff = 0;
static uint8_t burst = 0;       // extra STATE packets to send soon
static bool appliedDrop = false;
static uint8_t appliedTxQdbm = 0;
static int8_t actualTxQdbm = 0;
static bool needSave = false;
static uint32_t saveAt = 0;

// ---------------------------------------------------------------- radio
static void onRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
  if (!proto::isValid<proto::Hello>(data, len, proto::GAME_VERSION, proto::MSG_HELLO)) return;
  RxItem it;
  memcpy(it.mac, info->src_addr, 6);
  it.rssi = info->rx_ctrl->rssi;
  memcpy(&it.h, data, sizeof(it.h));
  if (xQueueSend(rxQueue, &it, 0) != pdTRUE) rxDropped++;
}

static void radioBegin() {
  WiFi.mode(WIFI_AP_STA);
  WiFi.setSleep(false);
  WiFi.softAPConfig(IPAddress(192, 168, 4, 1), IPAddress(192, 168, 4, 1),
                    IPAddress(255, 255, 255, 0));
  WiFi.softAP(AP_SSID, AP_PASS, CHANNEL, AP_HIDDEN ? 1 : 0, 4);
  esp_wifi_set_channel(CHANNEL, WIFI_SECOND_CHAN_NONE);

  if (esp_now_init() != ESP_OK) {
    Serial.println("[radio] esp_now_init FAILED");
    return;
  }
  esp_now_register_recv_cb(onRecv);
  esp_now_peer_info_t peer = {};
  memcpy(peer.peer_addr, BCAST, 6);
  peer.channel = 0;
  peer.ifidx = WIFI_IF_AP;
  peer.encrypt = false;
  esp_now_add_peer(&peer);
  Serial.printf("[radio] AP %s (%s) ch %d, ESP-NOW up, MAC %s\n", AP_SSID,
                AP_HIDDEN ? "hidden" : "visible", CHANNEL, WiFi.macAddress().c_str());
}

static uint8_t wantedTxQdbm() {
  int q = eng.s.txPowerDbm * 4;
  if (eng.dropped) q -= eng.s.dropDb * 4;
  if (q > TX_FULL_QDBM) q = TX_FULL_QDBM;
  if (q < 8) q = 8;  // 2 dBm is the lowest the radio allows
  return (uint8_t)q;
}

static void applyTxPower() {
  uint8_t q = wantedTxQdbm();
  esp_wifi_set_max_tx_power((int8_t)q);
  esp_wifi_get_max_tx_power(&actualTxQdbm);
  appliedDrop = eng.dropped;
  appliedTxQdbm = q;
  Serial.printf("[radio] TX power %.1f dBm%s\n", actualTxQdbm / 4.0f,
                eng.dropped ? " (DROPPED)" : "");
}

static void sendPing() {
  proto::Ping p = {};
  p.magic0 = proto::MAGIC0;
  p.magic1 = proto::MAGIC1;
  p.version = proto::PING_VERSION;
  p.type = proto::MSG_PING;
  p.seq = pingSeq++;
  p.txPowerQdbm = actualTxQdbm;
  p.lrMode = 0;
  if (esp_now_send(BCAST, (uint8_t *)&p, sizeof(p)) != ESP_OK) sendFails++;
  digitalWrite(PIN_LED, HIGH);
  ledOff = millis() + 15;
}

static void sendState() {
  static proto::State st;
  eng.buildState(st, millis());
  if (esp_now_send(BCAST, (uint8_t *)&st, sizeof(st)) != ESP_OK) sendFails++;
}

// ---------------------------------------------------------------- events
static void onGameEvent(game::Event e, uint8_t slot) {
  (void)slot;
  burst = 3;  // tell the scanners straight away, a few times
  if (e == game::EV_CLAIM) snd::play(snd::SND_CLAIM);
}

static void onLogLine(const char *line) { Serial.printf("[game] %s\n", line); }

static uint32_t hwRandom() { return esp_random(); }

// ---------------------------------------------------------------- storage
static void saveAll() {
  prefs.putBytes("set", &eng.s, sizeof(eng.s));
  String names;
  for (uint8_t i = 0; i < eng.nPlayers; i++) {
    if (i) names += ',';
    names += eng.pl[i].name;
  }
  prefs.putString("names", names);
  Serial.println("[hub] settings and roster saved");
}

static void loadAll() {
  if (prefs.getBytesLength("set") == sizeof(eng.s)) prefs.getBytes("set", &eng.s, sizeof(eng.s));
  String names = prefs.getString("names", "");
  if (names.length() == 0) return;
  static char buf[proto::MAX_PLAYERS * 10];
  strncpy(buf, names.c_str(), sizeof(buf) - 1);
  const char *list[proto::MAX_PLAYERS];
  uint8_t n = 0;
  char *tok = strtok(buf, ",");
  while (tok && n < proto::MAX_PLAYERS) { list[n++] = tok; tok = strtok(nullptr, ","); }
  eng.setRoster(list, n);
}

static void markDirty() { needSave = true; saveAt = millis() + 1000; }

// ---------------------------------------------------------------- web
static void sendText(int code, const char *msg) { web.send(code, "text/plain", msg); }

static void handleState() {
  static std::string js;
  eng.json(js, millis());
  web.sendHeader("Cache-Control", "no-store");
  web.send(200, "application/json", js.c_str());
}

static void handleMeta() {
  String o = "[";
  for (size_t i = 0; i < game::SETTINGS_N; i++) {
    const game::SettingInfo &k = game::SETTINGS_TABLE[i];
    char b[160];
    snprintf(b, sizeof b, "%s{\"key\":\"%s\",\"label\":\"%s\",\"lo\":%d,\"hi\":%d}", i ? "," : "",
             k.key, k.label, k.lo, k.hi);
    o += b;
  }
  o += "]";
  web.send(200, "application/json", o);
}

static void handleCmd() {
  String c = web.arg("do");
  uint32_t now = millis();
  if (c == "start") {
    if (!eng.startGame(now)) return sendText(400, "Add some names to the roster first.");
  } else if (c == "powerup") eng.forcePowerUp(now);
  else if (c == "end") eng.endGame(now);
  else if (c == "lobby") eng.toLobby(now);
  else if (c == "tone") snd::play(snd::SND_TEST);
  else if (c == "find") snd::play(snd::SND_FIND);
  else if (c == "stop") snd::stop();
  else if (c == "unbind") { eng.unbind((uint8_t)web.arg("slot").toInt()); }
  else if (c == "defaults") { eng.s = game::Settings(); snd::setVolume(eng.s.volume); markDirty(); }
  else return sendText(400, "Unknown command");
  burst = 3;
  sendText(200, "ok");
}

static void handleRoster() {
  String names[proto::MAX_PLAYERS];
  const char *list[proto::MAX_PLAYERS];
  for (uint8_t i = 0; i < proto::MAX_PLAYERS; i++) {
    names[i] = web.arg("n" + String(i));
    list[i] = names[i].c_str();
  }
  if (!eng.setRoster(list, proto::MAX_PLAYERS))
    return sendText(409, "The roster can't change during a game. End the game first.");
  markDirty();
  burst = 3;
  sendText(200, "ok");
}

static void handleSettings() {
  for (size_t i = 0; i < game::SETTINGS_N; i++) {
    const char *key = game::SETTINGS_TABLE[i].key;
    if (web.hasArg(key)) eng.setSetting(key, web.arg(key).toInt());
  }
  snd::setVolume(eng.s.volume);
  markDirty();
  burst = 3;
  sendText(200, "ok");
}

static void webBegin() {
  web.on("/", HTTP_GET, [] { web.send_P(200, "text/html", DASHBOARD_HTML); });
  web.on("/api/state", HTTP_GET, handleState);
  web.on("/api/meta", HTTP_GET, handleMeta);
  web.on("/api/cmd", HTTP_POST, handleCmd);
  web.on("/api/roster", HTTP_POST, handleRoster);
  web.on("/api/settings", HTTP_POST, handleSettings);
  web.onNotFound([] {  // phones probing for internet get sent to the dashboard
    web.sendHeader("Location", "http://192.168.4.1/");
    web.send(302, "text/plain", "");
  });
  web.begin();
  if (MDNS.begin("hub")) MDNS.addService("http", "tcp", 80);  // http://hub.local
}

// ---------------------------------------------------------------- buttons
// poll() returns 1 = short press (on release), 2 = long press (2 s, while held)
struct Btn {
  uint8_t pin;
  bool down = false, last = false, longFired = false;
  uint32_t changed = 0, pressedAt = 0;
  uint8_t poll() {
    uint32_t now = millis();
    bool r = digitalRead(pin) == LOW;
    if (r != last) { last = r; changed = now; }
    if (now - changed > 25 && r != down) {
      down = r;
      if (r) { pressedAt = now; longFired = false; }
      else if (!longFired) return 1;
    }
    if (down && !longFired && now - pressedAt > 2000) { longFired = true; return 2; }
    return 0;
  }
};
static Btn btnA{PIN_BTN_A}, btnB{PIN_BTN_B};

static void handleButtons() {
  uint32_t now = millis();
  uint8_t a = btnA.poll(), b = btnB.poll();
  if (a == 2 && (eng.phase == proto::PH_LOBBY || eng.phase == proto::PH_ENDED)) eng.startGame(now);
  if (b == 1) snd::playing() ? snd::stop() : snd::play(snd::SND_TEST);
  if (b == 2) eng.toLobby(now);
  if (a || b) burst = 3;
}

// ---------------------------------------------------------------- OLED
static void draw() {
  uint32_t now = millis();
  static const char *PH[] = {"LOBBY", "HUNT", "POWER UP", "ENDED"};
  char line[32];
  oled.clearBuffer();
  oled.setFont(u8g2_font_6x10_tf);
  // yellow strip (rows 0-15)
  oled.drawStr(0, 11, "TX-9 HUB");
  if (eng.round && eng.phase != proto::PH_LOBBY) snprintf(line, sizeof line, "%s R%u", PH[eng.phase], eng.round);
  else snprintf(line, sizeof line, "%s", PH[eng.phase]);
  oled.drawStr(128 - oled.getStrWidth(line), 11, line);

  // blue area
  uint8_t here = 0, bound = 0;
  for (uint8_t i = 0; i < eng.nPlayers; i++) {
    if (eng.pl[i].bound) bound++;
    if (eng.present(i, now)) here++;
  }
  if (eng.phase == proto::PH_ENDED && eng.winner < eng.nPlayers) {
    snprintf(line, sizeof line, "%s FOUND IT", eng.pl[eng.winner].name);
  } else if (eng.phase == proto::PH_HUNT) {
    uint32_t s = (int32_t)(eng.nextAt - now) > 0 ? (eng.nextAt - now + 999) / 1000 : 0;
    snprintf(line, sizeof line, "POWER UP in %lu:%02lu", (unsigned long)(s / 60), (unsigned long)(s % 60));
  } else if (eng.phase == proto::PH_VOTE) {
    uint32_t s = (int32_t)(eng.voteEndAt - now) > 0 ? (eng.voteEndAt - now + 999) / 1000 : 0;
    snprintf(line, sizeof line, "Vote closes in %lus", (unsigned long)s);
  } else if (eng.phase == proto::PH_LOBBY) {
    snprintf(line, sizeof line, eng.nPlayers ? "Start from phone" : "Add names on phone");
  } else {
    snprintf(line, sizeof line, "Game over");
  }
  oled.drawStr(0, 28, line);
  snprintf(line, sizeof line, "Scanners %u here/%u", here, eng.nPlayers);
  oled.drawStr(0, 40, line);
  snprintf(line, sizeof line, "Beacon %.0f dBm%s", actualTxQdbm / 4.0f, eng.dropped ? " LOW" : "");
  oled.drawStr(0, 52, line);
  snprintf(line, sizeof line, "Phones %d  192.168.4.1", WiFi.softAPgetStationNum());
  oled.drawStr(0, 63, line);
  oled.sendBuffer();
}

// ---------------------------------------------------------------- setup / loop
void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("\n=== CRASH LANDING HUB ===");
  pinMode(PIN_LED, OUTPUT);
  pinMode(PIN_BTN_A, INPUT_PULLUP);
  pinMode(PIN_BTN_B, INPUT_PULLUP);

  Wire.begin(PIN_SDA, PIN_SCL);
  oled.begin();
  oled.setFont(u8g2_font_6x10_tf);
  oled.drawStr(0, 11, "TX-9 HUB");
  oled.drawStr(0, 34, "Starting...");
  oled.sendBuffer();

  rxQueue = xQueueCreate(24, sizeof(RxItem));
  eng.rnd = hwRandom;
  eng.onEvent = onGameEvent;
  eng.logHook = onLogLine;
  eng.setClock(millis());

  prefs.begin("clhub", false);
  loadAll();

  radioBegin();
  applyTxPower();
  webBegin();

  snd::setVolume(eng.s.volume);
  snd::begin(PIN_I2S_BCLK, PIN_I2S_LRC, PIN_I2S_DIN);  // start-up chirp plays from loop(), 3 s in

  eng.log("Hub ready. %u names in roster", eng.nPlayers);
}

void loop() {
  uint32_t now = millis();

  RxItem it;
  while (xQueueReceive(rxQueue, &it, 0) == pdTRUE) eng.onHello(it.mac, it.h, it.rssi, now);
  eng.tick(now);

  if (eng.dropped != appliedDrop || appliedTxQdbm != wantedTxQdbm()) applyTxPower();

  if (now - lastPing >= PING_MS) { lastPing = now; sendPing(); }
  if (now - lastState >= (burst ? 100u : STATE_MS)) {
    lastState = now;
    sendState();
    if (burst) burst--;
  }
  if (ledOff && (int32_t)(now - ledOff) >= 0) { digitalWrite(PIN_LED, LOW); ledOff = 0; }

  web.handleClient();
  handleButtons();

  static bool chirped = false;  // quiet chirp once power has settled, to show the speakers work
  if (!chirped && now > 3000) { chirped = true; snd::play(snd::SND_BOOT); }

  if (needSave && (int32_t)(now - saveAt) >= 0) { needSave = false; saveAll(); }
  if (now - lastDraw >= 250) { lastDraw = now; draw(); }
  delay(1);
}
