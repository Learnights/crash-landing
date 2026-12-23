// ============================================================================
// CRASH LANDING - radio protocol (shared by hub and scanners)
//
// All messages are ESP-NOW broadcasts on channel 1. Every message starts with
// 'C','L', a version byte and a type byte.
//
//   PING   hub -> all, every 100 ms. Unchanged from the range-test firmware
//          (version 1), so scanners measure signal strength from it only.
//   STATE  hub -> all, about once a second and right after anything changes.
//          Full game state, including every player's private fields.
//   HELLO  scanner -> hub, once a second (4x/s when close, and immediately
//          when the vote or claim changes). Carries the scanner's whole state.
//
// Nothing relies on a single packet arriving: STATE and HELLO each carry the
// complete current state, so a lost packet is fixed by the next one.
// Scan usage is a running total since the scanner booted, for the same reason.
// ============================================================================
#pragma once
#include <stdint.h>
#include <string.h>

namespace proto {

constexpr uint8_t MAGIC0 = 'C';
constexpr uint8_t MAGIC1 = 'L';
constexpr uint8_t PING_VERSION = 1;   // ping format kept from the range test
constexpr uint8_t GAME_VERSION = 2;   // STATE / HELLO format

enum MsgType : uint8_t { MSG_PING = 1, MSG_STATE = 2, MSG_HELLO = 3 };

constexpr uint8_t MAX_PLAYERS = 8;
constexpr uint8_t NAME_LEN = 8;       // names are up to 8 characters, not NUL-terminated
constexpr uint8_t SLOT_NONE = 0xFF;
constexpr uint8_t PARTNER_NONE = 0xFF;
constexpr uint8_t PARTNER_HUB = 0xFE; // odd player count: hub plays the partner ("???")

enum Phase : uint8_t { PH_LOBBY = 0, PH_HUNT = 1, PH_VOTE = 2, PH_ENDED = 3 };
enum Choice : uint8_t { CH_NONE = 0, CH_SHARE = 1, CH_STEAL = 2 };

// ---- PING (hub -> all), version 1 ----
struct __attribute__((packed)) Ping {
  uint8_t magic0, magic1, version, type;
  uint32_t seq;        // +1 every ping
  int8_t txPowerQdbm;  // hub TX power, 0.25 dBm units
  uint8_t lrMode;      // 1 = Espressif Long Range mode
};

// ---- STATE (hub -> all), version 2 ----
// Player flags
constexpr uint8_t PF_BOUND = 0x01;        // a scanner owns this name
constexpr uint8_t PF_PRESENT = 0x02;      // that scanner was heard recently
constexpr uint8_t PF_CLOSE = 0x04;        // show "YOU'RE CLOSE!"
constexpr uint8_t PF_CLAIM_READY = 0x08;  // show "CLAIM BEACON! PRESS CENTER"
constexpr uint8_t PF_WINNER = 0x10;
constexpr uint8_t PF_DEFAULTED = 0x20;    // last result used the default (didn't vote)

struct __attribute__((packed)) PlayerState {
  uint16_t bankDs;      // power bank in 0.1 s, already counting scanAckMs
  uint32_t scanAckMs;   // scanner's running scan total that bankDs includes
  uint16_t ownerTag;    // last two MAC bytes of the scanner that owns this name, 0 = none
  uint8_t flags;        // PF_*
  uint8_t partner;      // this round's partner slot / PARTNER_HUB / PARTNER_NONE
  uint8_t voteSeen;     // choice the hub has recorded this round (CH_*)
  uint8_t resRound;     // round of the latest result, 0 = none yet
  uint8_t resPartner;   // partner in that result
  uint8_t resMine;      // my choice as counted (after defaults)
  uint8_t resTheirs;    // partner's choice
  int8_t resVoteS;      // vote payoff applied, seconds
  uint8_t resStipendS;  // stipend applied, seconds
};

// Hub flags
constexpr uint8_t HF_INTRO = 0x01;  // game just started: scanners may show the intro

struct __attribute__((packed)) State {
  uint8_t magic0, magic1, version, type;
  uint16_t gameId;     // new random value every game
  uint16_t seq;
  uint8_t phase;       // Phase
  uint8_t round;       // POWER UP number, 0 before the first
  uint8_t nPlayers;    // names in the roster
  uint8_t winner;      // slot, or SLOT_NONE
  uint16_t nextDs;     // HUNT: time to next POWER UP; VOTE: time to deadline (0.1 s)
  uint16_t voteWinDs;  // length of the vote window (0.1 s)
  int8_t sigMinDbm;    // 0 % signal
  int8_t sigMaxDbm;    // 100 % signal
  uint8_t firePct;     // ON FIRE threshold
  uint8_t flags;       // HF_*
  char names[MAX_PLAYERS][NAME_LEN];
  PlayerState p[MAX_PLAYERS];
};
static_assert(sizeof(State) <= 250, "STATE must fit one ESP-NOW packet");

// ---- HELLO (scanner -> hub), version 2 ----
constexpr uint8_t SF_SCANNING = 0x01;  // trigger held, scanning
constexpr uint8_t SF_CLAIM = 0x02;     // center held 2 s while claim was offered

struct __attribute__((packed)) Hello {
  uint8_t magic0, magic1, version, type;
  uint16_t bootId;     // random at power-on, so the hub can spot a reboot
  uint16_t gameId;     // game this scanner thinks it is in
  uint8_t slot;        // chosen name slot, SLOT_NONE if not picked yet
  uint8_t voteRound;   // round this vote is for
  uint8_t vote;        // Choice
  uint8_t flags;       // SF_*
  uint32_t scanMs;     // total scan time charged since power-on, ms (incl. 1 s minimums)
  int8_t beaconDbm;    // smoothed beacon signal, -127 = none
  uint8_t fwVersion;
  uint16_t battMv;     // battery voltage, 0 = unknown
};

template <typename T>
inline bool isValid(const uint8_t *data, int len, uint8_t version, uint8_t type) {
  if (len != (int)sizeof(T)) return false;
  return data[0] == MAGIC0 && data[1] == MAGIC1 && data[2] == version && data[3] == type;
}

inline uint16_t macTag(const uint8_t mac[6]) { return (uint16_t)(mac[4] << 8 | mac[5]); }

}  // namespace proto
