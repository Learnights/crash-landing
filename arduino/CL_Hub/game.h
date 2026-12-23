// ============================================================================
// CRASH LANDING - hub game engine
//
// Plain C++ with no Arduino calls, so it can also be tested on a computer.
// The sketch feeds it HELLO packets and the time, and asks it for STATE
// packets, the dashboard JSON, and whether the beacon power should be dropped.
// ============================================================================
#pragma once
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <string>

#include "protocol.h"

namespace game {
using namespace proto;

// ---------------------------------------------------------------- settings
// Everything here can be changed from the dashboard and is saved on the hub.
struct Settings {
  uint16_t startBankS = 15;    // power bank at the start
  uint16_t roundS = 60;        // time between POWER UPs
  uint16_t voteS = 15;         // share/steal decision window
  uint8_t stipendS = 5;        // added to every present player after each vote
  int8_t payBothShare = 5;     // payoff table
  int8_t payStealWin = 10;
  int8_t paySucker = -5;
  int8_t payBothSteal = 0;
  uint8_t defaultChoice = CH_SHARE;  // used when a player doesn't vote
  int8_t sigMinDbm = -95;      // 0 % on the scanners
  int8_t sigMaxDbm = -35;      // 100 %
  uint8_t firePct = 90;        // ON FIRE
  uint8_t dwellS = 5;          // ON FIRE this long -> beacon drops power
  uint8_t dropDb = 10;         // how much it drops
  uint8_t claimPct = 90;       // at reduced power: claim offered
  uint8_t keepPct = 60;        // a close player below this...
  uint8_t loseS = 8;           // ...for this long stops being close
  uint8_t absentS = 20;        // no HELLO this long = absent
  int8_t claimMinHubDbm = -85; // hub must hear a claiming scanner at least this well
  uint8_t txPowerDbm = 21;     // beacon power at full (lower it for indoor tests)
  uint8_t volume = 60;         // claim tone volume, 0-100 (used by the sketch)
};

struct SettingInfo {
  const char *key;
  const char *label;
  uint8_t kind;  // 0 = u8, 1 = i8, 2 = u16
  size_t offset;
  int16_t lo, hi;
};

#define CL_SET(key, label, kind, lo, hi) {#key, label, kind, offsetof(Settings, key), lo, hi}
static const SettingInfo SETTINGS_TABLE[] = {
    CL_SET(startBankS, "Starting power (s)", 2, 0, 600),
    CL_SET(roundS, "Time between POWER UPs (s)", 2, 20, 1800),
    CL_SET(voteS, "Vote window (s)", 2, 5, 120),
    CL_SET(stipendS, "Stipend per round (s)", 0, 0, 60),
    CL_SET(payBothShare, "Both share (s)", 1, -60, 60),
    CL_SET(payStealWin, "Steal vs share: thief (s)", 1, -60, 60),
    CL_SET(paySucker, "Steal vs share: victim (s)", 1, -60, 60),
    CL_SET(payBothSteal, "Both steal (s)", 1, -60, 60),
    CL_SET(defaultChoice, "No vote counts as (1 share, 2 steal)", 0, 1, 2),
    CL_SET(sigMinDbm, "0% signal (dBm)", 1, -110, -40),
    CL_SET(sigMaxDbm, "100% signal (dBm)", 1, -80, 0),
    CL_SET(firePct, "ON FIRE (%)", 0, 50, 100),
    CL_SET(dwellS, "ON FIRE time before power drop (s)", 0, 1, 60),
    CL_SET(dropDb, "Power drop (dB)", 0, 0, 18),
    CL_SET(claimPct, "Claim offered at (%), reduced power", 0, 50, 100),
    CL_SET(keepPct, "Close player keeps it above (%)", 0, 0, 100),
    CL_SET(loseS, "...or loses it after (s)", 0, 1, 60),
    CL_SET(absentS, "Absent after silence (s)", 0, 5, 120),
    CL_SET(claimMinHubDbm, "Claim needs hub to hear scanner (dBm)", 1, -100, 0),
    CL_SET(txPowerDbm, "Beacon power, full (dBm, 2-21)", 0, 2, 21),
    CL_SET(volume, "Claim tone volume (0-100)", 0, 0, 100),
};
#undef CL_SET
static const size_t SETTINGS_N = sizeof(SETTINGS_TABLE) / sizeof(SETTINGS_TABLE[0]);

// ---------------------------------------------------------------- state
struct Player {
  char name[NAME_LEN + 1];
  bool bound;            // a scanner owns this name
  uint8_t mac[6];
  bool heard;            // owner heard at least once since binding
  uint32_t lastSeen;
  uint16_t bootId;
  uint32_t scanRaw;      // scanner's running total this boot
  uint32_t scanBase;     // totals from earlier boots
  int32_t earnedMs;      // everything ever credited; bank = earned - used
  uint32_t usedAtStart;
  uint8_t vote, voteRound;
  int8_t dbm;            // scanner's own beacon reading
  uint32_t dbmAt;
  int8_t hubDbm;         // how well the hub hears the scanner
  uint16_t battMv;
  uint8_t fw;
  bool scanning;
  uint32_t fireSince, lowSince, trickleAt;
  bool close, claimReady;
  uint8_t partner;
  uint8_t resRound, resPartner, resMine, resTheirs, resStipendS;
  int8_t resVoteS;
  bool resDefaulted;
  uint16_t shares, steals, defaults;
};

struct Scanner {  // every scanner heard, for the dashboard
  bool used;
  uint8_t mac[6];
  uint32_t lastSeen;
  uint8_t slot;
  uint16_t battMv;
  int8_t hubDbm;
  uint8_t fw;
  bool versionOk;
};

struct Deal {
  uint8_t round, a, b, ca, cb;
  bool da, db;      // defaulted
  int8_t pa, pb;    // vote payoff applied, seconds
};

enum Event : uint8_t { EV_START, EV_POWERUP, EV_RESOLVED, EV_DROP, EV_RESTORE, EV_CLAIM, EV_END };

class Engine {
 public:
  static const uint8_t MAX_SCANNERS = 12;
  static const uint8_t MAX_DEALS = 120;
  static const uint8_t LOG_N = 40;
  static const uint8_t LOG_LEN = 96;

  Settings s;
  Player pl[MAX_PLAYERS];
  uint8_t nPlayers = 0;
  Scanner sc[MAX_SCANNERS];
  Deal deals[MAX_DEALS];
  uint8_t nDeals = 0;

  Phase phase = PH_LOBBY;
  uint8_t round = 0;
  uint16_t gameId = 0;
  uint32_t startedAt = 0, nextAt = 0, voteEndAt = 0, endedAt = 0;
  uint8_t winner = SLOT_NONE;
  bool dropped = false;
  uint32_t txChangedAt = 0;
  uint16_t seq = 0;

  uint32_t (*rnd)() = nullptr;                  // random numbers, must be set
  void (*onEvent)(Event e, uint8_t slot) = nullptr;

  Engine() {
    memset(pl, 0, sizeof(pl));
    memset(sc, 0, sizeof(sc));
    for (auto &p : pl) p.partner = PARTNER_NONE;
  }

  // ------------------------------------------------------------ roster
  static void cleanName(const char *in, char *out) {
    uint8_t n = 0;
    for (const char *c = in; *c && n < NAME_LEN; c++) {
      char ch = *c;
      if (ch >= 'a' && ch <= 'z') ch -= 32;
      bool ok = (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == ' ';
      if (ok && !(ch == ' ' && n == 0)) out[n++] = ch;
    }
    while (n > 0 && out[n - 1] == ' ') n--;
    out[n] = 0;
  }

  // Names can only change in the lobby or after a game. Empty names are dropped
  // and the rest move up. A scanner keeps its slot only if the name is unchanged.
  bool setRoster(const char *const names[], uint8_t count) {
    if (phase == PH_HUNT || phase == PH_VOTE) return false;
    Player old[MAX_PLAYERS];
    memcpy(old, pl, sizeof(pl));
    uint8_t oldN = nPlayers;
    memset(pl, 0, sizeof(pl));
    for (auto &p : pl) p.partner = PARTNER_NONE;
    nPlayers = 0;
    for (uint8_t i = 0; i < count && nPlayers < MAX_PLAYERS; i++) {
      char clean[NAME_LEN + 1];
      cleanName(names[i] ? names[i] : "", clean);
      if (!clean[0]) continue;
      Player &p = pl[nPlayers];
      strcpy(p.name, clean);
      for (uint8_t j = 0; j < oldN; j++) {  // keep the scanner that owned this name
        if (old[j].bound && strcmp(old[j].name, clean) == 0) {
          p = old[j];
          break;
        }
      }
      nPlayers++;
    }
    log("Roster: %u players", nPlayers);
    return true;
  }

  void unbind(uint8_t slot) {
    if (slot >= nPlayers) return;
    pl[slot].bound = false;
    pl[slot].heard = false;
    log("%s: scanner released", pl[slot].name);
  }

  // ------------------------------------------------------------ helpers
  int pct(int8_t dbm) const {
    if (dbm <= -127 || s.sigMaxDbm <= s.sigMinDbm) return 0;
    int v = (dbm - s.sigMinDbm) * 100 / (s.sigMaxDbm - s.sigMinDbm);
    return v < 0 ? 0 : (v > 100 ? 100 : v);
  }
  uint32_t used(const Player &p) const { return p.scanBase + p.scanRaw; }
  int32_t bankMs(uint8_t i) {
    Player &p = pl[i];
    int32_t u = (int32_t)used(p);
    if (p.earnedMs < u) p.earnedMs = u;  // never below zero, and no debt carried
    return p.earnedMs - u;
  }
  bool present(uint8_t i, uint32_t now) const {
    const Player &p = pl[i];
    return p.bound && p.heard && now - p.lastSeen < (uint32_t)s.absentS * 1000;
  }
  bool playing() const { return phase == PH_HUNT || phase == PH_VOTE; }
  const char *nameOf(uint8_t slot) const {
    if (slot == PARTNER_HUB) return "???";
    if (slot < nPlayers) return pl[slot].name;
    return "-";
  }
  static const char *choiceName(uint8_t c) {
    return c == CH_SHARE ? "SHARE" : (c == CH_STEAL ? "STEAL" : "");
  }
  int8_t payoff(uint8_t mine, uint8_t theirs) const {
    if (mine == CH_SHARE) return theirs == CH_SHARE ? s.payBothShare : s.paySucker;
    return theirs == CH_SHARE ? s.payStealWin : s.payBothSteal;
  }

  // ------------------------------------------------------------ game control
  bool startGame(uint32_t now) {
    clockNow = now;
    if (nPlayers == 0) { log("Can't start: no names in the roster"); return false; }
    gameId = (uint16_t)(rnd() | 1);
    phase = PH_HUNT;
    round = 0;
    winner = SLOT_NONE;
    nDeals = 0;
    startedAt = now;
    nextAt = now + (uint32_t)s.roundS * 1000;
    dropped = false;
    txChangedAt = now;
    for (uint8_t i = 0; i < nPlayers; i++) {
      Player &p = pl[i];
      p.usedAtStart = used(p);
      p.earnedMs = (int32_t)used(p) + (int32_t)s.startBankS * 1000;
      p.vote = CH_NONE; p.voteRound = 0;
      p.close = p.claimReady = false;
      p.fireSince = p.lowSince = 0;
      p.partner = PARTNER_NONE;
      p.resRound = 0; p.resPartner = PARTNER_NONE; p.resMine = p.resTheirs = CH_NONE;
      p.resVoteS = 0; p.resStipendS = 0; p.resDefaulted = false;
      p.shares = p.steals = p.defaults = 0;
    }
    log("GAME START. %u players, first POWER UP in %u s", nPlayers, s.roundS);
    emit(EV_START, SLOT_NONE);
    return true;
  }

  void forcePowerUp(uint32_t now) {
    clockNow = now;
    if (phase == PH_HUNT) startVote(now);
  }

  void endGame(uint32_t now) {
    clockNow = now;
    if (!playing()) return;
    phase = PH_ENDED;
    endedAt = now;
    dropped = false;
    txChangedAt = now;
    log("Game ended from the dashboard");
    emit(EV_END, SLOT_NONE);
  }

  void toLobby(uint32_t now) {
    clockNow = now;
    phase = PH_LOBBY;
    round = 0;
    winner = SLOT_NONE;
    dropped = false;
    txChangedAt = now;
    for (uint8_t i = 0; i < nPlayers; i++) {
      pl[i].partner = PARTNER_NONE;
      pl[i].close = pl[i].claimReady = false;
    }
    log("Back to lobby");
  }

  // ------------------------------------------------------------ incoming HELLO
  void onHello(const uint8_t mac[6], const Hello &h, int8_t hubDbm, uint32_t now) {
    clockNow = now;
    Scanner *sr = scannerFor(mac, now);
    if (sr) {
      sr->lastSeen = now; sr->slot = h.slot; sr->battMv = h.battMv;
      sr->hubDbm = hubDbm; sr->fw = h.fwVersion; sr->versionOk = true;
    }
    if (h.slot >= nPlayers) return;

    // Name binding: first scanner to pick a name owns it.
    uint8_t i = h.slot;
    Player &p = pl[i];
    if (!p.bound || memcmp(p.mac, mac, 6) != 0) {
      bool takeover = p.bound && phase == PH_LOBBY &&
                      (!p.heard || now - p.lastSeen > (uint32_t)s.absentS * 1000);
      if (p.bound && !takeover) return;  // name taken: scanner sees ownerTag mismatch
      for (uint8_t j = 0; j < nPlayers; j++) {  // this scanner leaves any other name
        if (j != i && pl[j].bound && memcmp(pl[j].mac, mac, 6) == 0) {
          pl[j].bound = false;
          pl[j].heard = false;
        }
      }
      p.bound = true;
      memcpy(p.mac, mac, 6);
      p.heard = false;
      p.bootId = h.bootId;
      p.scanBase += p.scanRaw;  // a different scanner: keep what was used so far
      p.scanRaw = 0;
      log("%s: scanner %04X joined", p.name, macTag(mac));
    }

    if (h.bootId != p.bootId) {  // scanner rebooted: its running total restarted
      p.scanBase += p.scanRaw;
      p.scanRaw = 0;
      p.bootId = h.bootId;
    }
    if (h.scanMs > p.scanRaw) p.scanRaw = h.scanMs;
    if (!p.heard || now - p.lastSeen > (uint32_t)s.absentS * 1000) {
      if (p.heard) log("%s is back", p.name);
    }
    p.heard = true;
    p.lastSeen = now;
    p.dbm = h.beaconDbm;
    p.dbmAt = now;
    p.hubDbm = hubDbm;
    p.battMv = h.battMv;
    p.fw = h.fwVersion;
    p.scanning = (h.flags & SF_SCANNING) && playing();
    bankMs(i);  // clamp to zero

    if (phase == PH_VOTE && p.partner != PARTNER_NONE && h.voteRound == round &&
        (h.vote == CH_SHARE || h.vote == CH_STEAL)) {
      p.vote = h.vote;
      p.voteRound = round;
    }

    if ((h.flags & SF_CLAIM) && playing() && winner == SLOT_NONE) {
      if (p.claimReady && hubDbm >= s.claimMinHubDbm) {
        winner = i;
        phase = PH_ENDED;
        endedAt = now;
        dropped = false;
        txChangedAt = now;
        log("*** %s CLAIMED THE BEACON ***", p.name);
        emit(EV_CLAIM, i);
      } else if (p.claimReady) {
        log("%s claim refused: hub hears scanner at %d dBm", p.name, hubDbm);
      }
    }
  }

  // ------------------------------------------------------------ clock
  void tick(uint32_t now) {
    clockNow = now;
    if (phase == PH_HUNT && (int32_t)(now - nextAt) >= 0) startVote(now);
    if (phase == PH_VOTE) {
      trickle(now);
      if ((int32_t)(now - voteEndAt) >= 0) resolve(now);
    }
    if (playing()) proximity(now);
  }

  // ------------------------------------------------------------ outgoing STATE
  void buildState(State &st, uint32_t now) {
    memset(&st, 0, sizeof(st));
    st.magic0 = MAGIC0; st.magic1 = MAGIC1; st.version = GAME_VERSION; st.type = MSG_STATE;
    st.gameId = gameId;
    st.seq = seq++;
    st.phase = phase;
    st.round = round;
    st.nPlayers = nPlayers;
    st.winner = winner;
    uint32_t left = 0;
    if (phase == PH_HUNT && (int32_t)(nextAt - now) > 0) left = nextAt - now;
    if (phase == PH_VOTE && (int32_t)(voteEndAt - now) > 0) left = voteEndAt - now;
    st.nextDs = (uint16_t)(left / 100 > 65535 ? 65535 : left / 100);
    st.voteWinDs = (uint16_t)(s.voteS * 10);
    st.sigMinDbm = s.sigMinDbm;
    st.sigMaxDbm = s.sigMaxDbm;
    st.firePct = s.firePct;
    if (phase == PH_HUNT && now - startedAt < 30000) st.flags |= HF_INTRO;
    for (uint8_t i = 0; i < nPlayers; i++) {
      Player &p = pl[i];
      memcpy(st.names[i], p.name, NAME_LEN);  // NUL padding comes from memset/strcpy
      PlayerState &o = st.p[i];
      int32_t b = bankMs(i);
      o.bankDs = (uint16_t)(b / 100 > 65535 ? 65535 : b / 100);
      o.scanAckMs = p.scanRaw;
      o.ownerTag = p.bound ? macTag(p.mac) : 0;
      if (p.bound) o.flags |= PF_BOUND;
      if (present(i, now)) o.flags |= PF_PRESENT;
      if (p.close && playing()) o.flags |= PF_CLOSE;
      if (p.claimReady && playing()) o.flags |= PF_CLAIM_READY;
      if (winner == i) o.flags |= PF_WINNER;
      if (p.resDefaulted) o.flags |= PF_DEFAULTED;
      o.partner = phase == PH_VOTE ? p.partner : PARTNER_NONE;
      o.voteSeen = (phase == PH_VOTE && p.voteRound == round) ? p.vote : CH_NONE;
      o.resRound = p.resRound;
      o.resPartner = p.resPartner;
      o.resMine = p.resMine;
      o.resTheirs = p.resTheirs;
      o.resVoteS = p.resVoteS;
      o.resStipendS = p.resStipendS;
    }
  }

  // ------------------------------------------------------------ dashboard JSON
  void json(std::string &o, uint32_t now) {
    static const char *PH[] = {"LOBBY", "HUNT", "POWER UP", "ENDED"};
    char b[200];
    o.reserve(8192);
    o = "{";
    uint32_t left = 0;
    if (phase == PH_HUNT && (int32_t)(nextAt - now) > 0) left = nextAt - now;
    if (phase == PH_VOTE && (int32_t)(voteEndAt - now) > 0) left = voteEndAt - now;
    uint32_t gameMs = playing() ? now - startedAt : (phase == PH_ENDED ? endedAt - startedAt : 0);
    snprintf(b, sizeof b,
             "\"phase\":\"%s\",\"round\":%u,\"left\":%.1f,\"gameTime\":%lu,\"dropped\":%s,"
             "\"winner\":",
             PH[phase], round, left / 1000.0, (unsigned long)(gameMs / 1000),
             dropped ? "true" : "false");
    o += b;
    if (winner < nPlayers) { o += '"'; o += pl[winner].name; o += '"'; } else o += "null";

    o += ",\"players\":[";
    for (uint8_t i = 0; i < nPlayers; i++) {
      Player &p = pl[i];
      bool fresh = p.heard && now - p.dbmAt < 3000;
      snprintf(b, sizeof b,
               "%s{\"name\":\"%s\",\"bound\":%s,\"tag\":\"%04X\",\"present\":%s,\"seen\":%ld,"
               "\"batt\":%u,\"bank\":%.1f,\"dbm\":%d,\"pct\":%d,\"hubDbm\":%d,",
               i ? "," : "", p.name, p.bound ? "true" : "false", p.bound ? macTag(p.mac) : 0,
               present(i, now) ? "true" : "false",
               p.heard ? (long)((now - p.lastSeen) / 1000) : -1L, p.battMv, bankMs(i) / 1000.0,
               fresh ? p.dbm : -127, fresh ? pct(p.dbm) : 0, p.hubDbm);
      o += b;
      snprintf(b, sizeof b,
               "\"scan\":%s,\"close\":%s,\"claim\":%s,\"partner\":\"%s\",\"vote\":\"%s\","
               "\"shares\":%u,\"steals\":%u,\"defaults\":%u,\"scanUsed\":%.1f}",
               p.scanning ? "true" : "false", p.close && playing() ? "true" : "false",
               p.claimReady && playing() ? "true" : "false",
               phase == PH_VOTE ? nameOf(p.partner) : "",
               (phase == PH_VOTE && p.voteRound == round) ? choiceName(p.vote) : "", p.shares,
               p.steals, p.defaults,
               playing() || phase == PH_ENDED ? (used(p) - p.usedAtStart) / 1000.0 : 0.0);
      o += b;
    }

    o += "],\"scanners\":[";
    bool first = true;
    for (auto &x : sc) {
      if (!x.used) continue;
      snprintf(b, sizeof b,
               "%s{\"tag\":\"%04X\",\"slot\":%d,\"seen\":%lu,\"batt\":%u,\"hubDbm\":%d,\"fw\":%u}",
               first ? "" : ",", macTag(x.mac), x.slot == SLOT_NONE ? -1 : x.slot,
               (unsigned long)((now - x.lastSeen) / 1000), x.battMv, x.hubDbm, x.fw);
      o += b;
      first = false;
    }

    o += "],\"deals\":[";
    for (uint8_t k = 0; k < nDeals; k++) {
      Deal &d = deals[k];
      snprintf(b, sizeof b,
               "%s{\"r\":%u,\"a\":%d,\"b\":%d,\"ca\":%u,\"cb\":%u,\"da\":%d,\"db\":%d,\"pa\":%d,"
               "\"pb\":%d}",
               k ? "," : "", d.round, d.a, d.b == PARTNER_HUB ? -1 : d.b, d.ca, d.cb, d.da, d.db,
               d.pa, d.pb);
      o += b;
    }

    o += "],\"settings\":{";
    for (size_t k = 0; k < SETTINGS_N; k++) {
      snprintf(b, sizeof b, "%s\"%s\":%d", k ? "," : "", SETTINGS_TABLE[k].key,
               getSetting(SETTINGS_TABLE[k]));
      o += b;
    }

    o += "},\"log\":[";
    for (uint8_t k = 0; k < logCount; k++) {
      const char *line = logBuf[(logHead + LOG_N - 1 - k) % LOG_N];  // newest first
      o += k ? ",\"" : "\"";
      for (const char *c = line; *c; c++) {
        if (*c == '"' || *c == '\\') o += '\\';
        o += *c;
      }
      o += '"';
    }
    o += "]}";
  }

  // ------------------------------------------------------------ settings access
  int getSetting(const SettingInfo &k) const {
    const uint8_t *base = reinterpret_cast<const uint8_t *>(&s) + k.offset;
    if (k.kind == 0) return *base;
    if (k.kind == 1) return *reinterpret_cast<const int8_t *>(base);
    uint16_t v;
    memcpy(&v, base, 2);
    return v;
  }
  bool setSetting(const char *key, int value) {
    for (size_t i = 0; i < SETTINGS_N; i++) {
      const SettingInfo &k = SETTINGS_TABLE[i];
      if (strcmp(k.key, key) != 0) continue;
      if (value < k.lo) value = k.lo;
      if (value > k.hi) value = k.hi;
      uint8_t *base = reinterpret_cast<uint8_t *>(&s) + k.offset;
      if (k.kind == 0) *base = (uint8_t)value;
      else if (k.kind == 1) *reinterpret_cast<int8_t *>(base) = (int8_t)value;
      else { uint16_t v = (uint16_t)value; memcpy(base, &v, 2); }
      return true;
    }
    return false;
  }

  // ------------------------------------------------------------ log
  void log(const char *fmt, ...) {
    char line[LOG_LEN - 12];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    bool inGame = phase != PH_LOBBY;
    uint32_t t = inGame ? (clockNow - startedAt) / 1000 : clockNow / 1000;
    snprintf(logBuf[logHead], LOG_LEN, "%s%lu:%02lu %s", inGame ? "" : "up ",
             (unsigned long)(t / 60), (unsigned long)(t % 60), line);
    logHead = (logHead + 1) % LOG_N;
    if (logCount < LOG_N) logCount++;
    if (logHook) logHook(logBuf[(logHead + LOG_N - 1) % LOG_N]);
  }
  void setClock(uint32_t now) { clockNow = now; }  // timestamps for log lines
  void (*logHook)(const char *line) = nullptr;

 private:
  char logBuf[LOG_N][LOG_LEN] = {};
  uint8_t logHead = 0, logCount = 0;
  uint32_t clockNow = 0;

  void emit(Event e, uint8_t slot) {
    if (onEvent) onEvent(e, slot);
  }

  Scanner *scannerFor(const uint8_t mac[6], uint32_t now) {
    Scanner *freeSlot = nullptr, *oldest = nullptr;
    for (auto &x : sc) {
      if (x.used && memcmp(x.mac, mac, 6) == 0) return &x;
      if (!x.used && !freeSlot) freeSlot = &x;
      if (x.used && (!oldest || now - x.lastSeen > now - oldest->lastSeen)) oldest = &x;
    }
    Scanner *x = freeSlot ? freeSlot : oldest;
    if (!x) return nullptr;
    memset(x, 0, sizeof(*x));
    x->used = true;
    memcpy(x->mac, mac, 6);
    return x;
  }

  void startVote(uint32_t now) {
    uint8_t list[MAX_PLAYERS], n = 0;
    for (uint8_t i = 0; i < nPlayers; i++) {
      pl[i].partner = PARTNER_NONE;
      if (pl[i].bound) list[n++] = i;
    }
    if (n == 0) {  // nobody has a scanner yet: try again later
      nextAt = now + (uint32_t)s.roundS * 1000;
      log("POWER UP skipped: no scanners");
      return;
    }
    round = (uint8_t)(round + 1);
    if (round == 0) round = 1;  // 0 means "no result yet"
    for (uint8_t k = n - 1; k > 0; k--) {  // shuffle
      uint8_t j = rnd() % (k + 1);
      uint8_t t = list[k]; list[k] = list[j]; list[j] = t;
    }
    for (uint8_t k = 0; k + 1 < n; k += 2) {
      pl[list[k]].partner = list[k + 1];
      pl[list[k + 1]].partner = list[k];
    }
    if (n % 2) pl[list[n - 1]].partner = PARTNER_HUB;
    for (uint8_t i = 0; i < nPlayers; i++) pl[i].trickleAt = now + 1000;
    phase = PH_VOTE;
    voteEndAt = now + (uint32_t)s.voteS * 1000;
    log("POWER UP %u", round);
    emit(EV_POWERUP, SLOT_NONE);
  }

  // Absent players' seconds move to their partner, one per second.
  void trickle(uint32_t now) {
    for (uint8_t i = 0; i < nPlayers; i++) {
      Player &p = pl[i];
      if (p.partner >= nPlayers || present(i, now) || !p.bound) continue;
      if (!present(p.partner, now)) continue;
      while ((int32_t)(now - p.trickleAt) >= 0) {
        p.trickleAt += 1000;
        if (bankMs(i) >= 1000) {
          p.earnedMs -= 1000;
          pl[p.partner].earnedMs += 1000;
        }
      }
    }
  }

  uint8_t choiceFor(uint8_t i, bool &defaulted) {
    Player &p = pl[i];
    defaulted = !(p.voteRound == round && (p.vote == CH_SHARE || p.vote == CH_STEAL));
    return defaulted ? s.defaultChoice : p.vote;
  }

  int8_t apply(uint8_t i, uint8_t partner, uint8_t mine, uint8_t theirs, bool def,
               uint32_t now) {
    Player &p = pl[i];
    int32_t pay = (int32_t)payoff(mine, theirs) * 1000;
    int32_t bank = bankMs(i);
    if (pay < -bank) pay = -bank;  // bank never goes below zero
    uint8_t stip = present(i, now) ? s.stipendS : 0;
    p.earnedMs += pay + (int32_t)stip * 1000;
    int8_t paidS = (int8_t)((pay >= 0 ? pay + 500 : pay - 500) / 1000);
    p.resRound = round;
    p.resPartner = partner;
    p.resMine = mine;
    p.resTheirs = theirs;
    p.resVoteS = paidS;
    p.resStipendS = stip;
    p.resDefaulted = def;
    if (mine == CH_SHARE) p.shares++; else p.steals++;
    if (def) p.defaults++;
    return paidS;
  }

  void resolve(uint32_t now) {
    for (uint8_t i = 0; i < nPlayers; i++) {
      uint8_t j = pl[i].partner;
      if (j == PARTNER_NONE) continue;
      if (j != PARTNER_HUB && j < i) continue;  // pair handled from the lower slot
      bool di, dj = false;
      uint8_t ci = choiceFor(i, di);
      uint8_t cj = (j == PARTNER_HUB) ? (rnd() % 2 ? CH_SHARE : CH_STEAL) : choiceFor(j, dj);
      int8_t pi = apply(i, j, ci, cj, di, now);
      int8_t pj = (j == PARTNER_HUB) ? payoff(cj, ci) : apply(j, i, cj, ci, dj, now);
      if (nDeals < MAX_DEALS) deals[nDeals++] = {round, i, j, ci, cj, di, dj, pi, pj};
      log("R%u %s %s%s / %s %s%s", round, pl[i].name, choiceName(ci), di ? "*" : "",
          nameOf(j), choiceName(cj), dj ? "*" : "");
    }
    for (uint8_t i = 0; i < nPlayers; i++) pl[i].partner = PARTNER_NONE;
    phase = PH_HUNT;
    nextAt = now + (uint32_t)s.roundS * 1000;
    emit(EV_RESOLVED, SLOT_NONE);
  }

  // Hidden tell: someone ON FIRE long enough drops the beacon's power.
  void proximity(uint32_t now) {
    bool settling = now - txChangedAt < 3000;  // scanners' smoothing catches up
    for (uint8_t i = 0; i < nPlayers; i++) {
      Player &p = pl[i];
      bool fresh = present(i, now) && now - p.dbmAt < 3000 && p.dbm > -127;
      int pc = fresh ? pct(p.dbm) : 0;
      if (!dropped) {
        if (!settling && pc >= s.firePct) {
          if (!p.fireSince) p.fireSince = now ? now : 1;
          if (now - p.fireSince >= (uint32_t)s.dwellS * 1000) {
            p.close = true;
            p.fireSince = 0;
            p.lowSince = 0;
            dropped = true;
            txChangedAt = now;
            log("%s is close: beacon power down %u dB", p.name, s.dropDb);
            emit(EV_DROP, i);
          }
        } else {
          p.fireSince = 0;
        }
      } else if (!settling) {
        if (pc >= s.firePct && !p.close) {
          p.close = true;
          p.lowSince = 0;
          log("%s is close too", p.name);
        }
        if (p.close) {
          if (pc >= s.claimPct && !p.claimReady) {
            p.claimReady = true;
            log("%s can claim the beacon", p.name);
          }
          if (pc < s.keepPct) {
            if (!p.lowSince) p.lowSince = now ? now : 1;
            if (now - p.lowSince >= (uint32_t)s.loseS * 1000) {
              p.close = p.claimReady = false;
              p.lowSince = 0;
              log("%s wandered off", p.name);
            }
          } else {
            p.lowSince = 0;
          }
        }
      }
    }
    if (dropped && !settling) {
      bool any = false;
      for (uint8_t i = 0; i < nPlayers; i++) any |= pl[i].close;
      if (!any) {
        dropped = false;
        txChangedAt = now;
        log("Nobody close: beacon back to full power");
        emit(EV_RESTORE, SLOT_NONE);
      }
    }
  }
};

}  // namespace game
