// Native test of the hub game engine: g++ -std=c++17 -I../arduino/CL_Hub hub_sim.cpp
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

#include "game.h"

using namespace proto;
static uint32_t rng = 12345;
static uint32_t rnd() { rng = rng * 1103515245 + 12345; return rng >> 8; }
static int claims = 0;
static void onEv(game::Event e, uint8_t) { if (e == game::EV_CLAIM) claims++; }

struct Sim {
  uint8_t mac[6];
  uint16_t boot;
  uint8_t slot;
  uint32_t scanMs = 0;
  uint8_t vote = CH_NONE, voteRound = 0, flags = 0;
  int8_t dbm = -80;
  bool on = true;
};

static game::Engine E;
static Sim sims[5];
static uint32_t now = 1000;

static void hello(Sim &s) {
  Hello h{};
  h.magic0 = MAGIC0; h.magic1 = MAGIC1; h.version = GAME_VERSION; h.type = MSG_HELLO;
  h.bootId = s.boot; h.slot = s.slot; h.vote = s.vote; h.voteRound = s.voteRound;
  h.flags = s.flags; h.scanMs = s.scanMs; h.beaconDbm = s.dbm; h.battMv = 3900; h.fwVersion = 2;
  E.onHello(s.mac, h, -60, now);
}
static void step(uint32_t ms) {
  for (uint32_t t = 0; t < ms; t += 250) {
    now += 250;
    if (now % 1000 == 0)
      for (auto &s : sims) if (s.on) hello(s);
    E.tick(now);
  }
}
static double bank(int i) { return E.bankMs(i) / 1000.0; }

int main() {
  E.rnd = rnd;
  E.onEvent = onEv;
  E.logHook = [](const char *l) { printf("  log: %s\n", l); };
  const char *names[] = {"maya", "Leo", "sam!", "", "AVA", "Finn-2"};
  E.setRoster(names, 6);
  assert(E.nPlayers == 5);
  assert(strcmp(E.pl[2].name, "SAM") == 0 && strcmp(E.pl[4].name, "FINN-2") == 0);
  for (int i = 0; i < 5; i++) {
    sims[i].mac[5] = i + 1; sims[i].boot = 100 + i; sims[i].slot = i;
  }
  step(3000);
  for (int i = 0; i < 5; i++) assert(E.pl[i].bound && E.present(i, now));

  // a second scanner can't steal a bound name
  Sim thief = sims[0]; thief.mac[5] = 99; hello(thief);
  assert(E.pl[0].mac[5] == 1);

  // usage before the game is forgiven
  sims[0].scanMs = 4000; step(1000);
  assert(E.startGame(now));
  for (int i = 0; i < 5; i++) assert(bank(i) == 15.0);

  // MAYA scans 3 s, then reboots (running total restarts) and scans 2 s more
  sims[0].scanMs += 3000; step(1000);
  assert(bank(0) == 12.0);
  sims[0].boot = 555; sims[0].scanMs = 0; step(1000);
  sims[0].scanMs = 2000; step(1000);
  assert(bank(0) == 10.0);

  // first POWER UP at 60 s
  step(60000 - (now - E.startedAt) + 250);
  assert(E.phase == PH_VOTE && E.round == 1);
  int hubPartnered = -1;
  for (int i = 0; i < 5; i++) {
    printf("%s partner %s\n", E.pl[i].name, E.nameOf(E.pl[i].partner));
    if (E.pl[i].partner == PARTNER_HUB) hubPartnered = i;
    else assert(E.pl[E.pl[i].partner].partner == i);
  }
  assert(hubPartnered >= 0);
  // votes: everyone shares except LEO steals; SAM doesn't vote (default share);
  // AVA's scanner goes silent (absent)
  for (int i = 0; i < 5; i++) { sims[i].voteRound = 1; sims[i].vote = CH_SHARE; }
  sims[1].vote = CH_STEAL;
  sims[2].vote = CH_NONE;
  step(3000);
  { std::string j; E.json(j, now); FILE *f = fopen("/tmp/state_vote.json", "w"); fputs(j.c_str(), f); fclose(f); }
  double before[5];
  for (int i = 0; i < 5; i++) before[i] = bank(i);
  step(15000);
  assert(E.phase == PH_HUNT);
  for (int i = 0; i < 5; i++) {
    auto &p = E.pl[i];
    printf("%s: %s vs %s(%s) vote %+d stipend %d  bank %.1f -> %.1f\n", p.name,
           E.choiceName(p.resMine), E.nameOf(p.resPartner), E.choiceName(p.resTheirs),
           p.resVoteS, p.resStipendS, before[i], bank(i));
    assert(bank(i) == before[i] + p.resVoteS + p.resStipendS);
    int expect = E.payoff(p.resMine, p.resTheirs);
    if (expect >= -before[i]) assert(p.resVoteS == expect);
  }
  assert(E.pl[2].resDefaulted && E.pl[2].resMine == CH_SHARE);
  assert(E.nDeals == 3);

  // absent player trickles seconds to partner during the vote
  sims[3].on = false;
  step(60000);
  assert(E.phase == PH_VOTE && !E.present(3, now));
  uint8_t pa = E.pl[3].partner;
  double avaBefore = bank(3);
  step(10000);
  printf("AVA absent: bank %.1f -> %.1f, partner %s\n", avaBefore, bank(3), E.nameOf(pa));
  if (pa < 5) assert(bank(3) < avaBefore);
  step(6000);
  assert(E.phase == PH_HUNT);
  assert(E.pl[3].resStipendS == 0);

  // hidden tell: SAM ON FIRE (pct >= 90 -> dbm >= -41) for 5 s
  sims[2].dbm = -38;
  step(4000);
  assert(!E.dropped);
  step(3000);
  assert(E.dropped && E.pl[2].close && !E.pl[2].claimReady);
  // reduced power: SAM reads 10 dB less
  sims[2].dbm = -48; step(4000);
  assert(!E.pl[2].claimReady);
  // early claim is ignored
  sims[2].flags = SF_CLAIM; step(1000); assert(E.winner == SLOT_NONE); sims[2].flags = 0;
  sims[2].dbm = -39; step(2000);
  assert(E.pl[2].claimReady);
  sims[2].flags = SF_CLAIM; step(1000);
  assert(E.winner == 2 && E.phase == PH_ENDED && claims == 1 && !E.dropped);

  State st;
  E.buildState(st, now);
  printf("STATE %zu bytes, HELLO %zu bytes, winner %s\n", sizeof(State), sizeof(Hello),
         st.names[st.winner]);
  std::string js;
  E.json(js, now);
  { FILE *f = fopen("/tmp/state_end.json", "w"); fputs(js.c_str(), f); fclose(f); }
  printf("JSON %zu bytes\n%.400s...\n", js.size(), js.c_str());

  // wander-off path: new game, close then leave
  E.toLobby(now); sims[2].flags = 0; sims[2].dbm = -80; step(2000); E.startGame(now);
  sims[1].dbm = -36; step(9000); assert(E.dropped && E.pl[1].close);
  sims[1].dbm = -80; step(12000); assert(!E.pl[1].close && !E.dropped);
  printf("ALL TESTS PASSED\n");
}
