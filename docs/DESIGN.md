# Crash Landing: game design

Status as of 14 Dec 2026. Target: Christmas 2026, 6 players aged 7 (twins), 9, 13, 15, 15.
The devices should also be reusable by adults and other groups.

## Story

Prison transport **TX-9** has crash-landed on an uncharted, cold forest moon with its convicts aboard.
Somewhere in the woods is an escape shuttle, and **it seats one**. Each prisoner has a scanner that
can sense the shuttle's beacon, but scanning burns power, and the only way to get more is to deal with
the other prisoners. Betrayal is necessary, and so is cooperation, in moderation.

Flavor text (reveal screens, intro, win screen) leans into the convict theme: "Honor among thieves",
"Should have read their file", "The warden saw that coming". See `arduino/CL_UIMockup`.

## Pieces

| Piece | Hardware | Role |
|---|---|---|
| **Controller** (×6 + spare) | XIAO ESP32C3, 0.96" two-colour OLED, 5-way joystick, trigger, coin haptic motor, LiPo, rocker switch | Scanner, carried by each player |
| **Beacon / hub** | ESP32-S3 (or spare XIAO C3), OLED, speaker for chirps | Hidden in the woods; referee for the whole game |

Controller form factor: VR-controller style grip. Red joystick on top under the thumb, trigger
under the index finger (lever microswitch), screen on the top face angled toward the eyes, battery in
the handle, haptic glued to the inside of the grip wall, rocker power switch at the base.

## Game flow

1. **Setup.** The hub gets the player count and names (serial input for the prototype; later a
   joystick menu on the beacon box). Names are handed to controllers as they join, randomly for the
   prototype. Controller shows "You are: MAYA".
2. **Player select.** Power on while holding the trigger opens the player-select screen.
3. **Lobby.** Controllers wait for the hub to start the game.
4. **Hunt.** Players roam the woods. Holding the trigger scans, which drains the power bank in real time.
5. **POWER UP** events at intervals: countdown, then share or steal with a random partner.
6. **Claim.** Getting close to the beacon unlocks a claim. First valid claim wins.

## Power economy (all numbers to be tuned by playtest)

- Starting bank: **15 s**.
- Scanning drains the bank **immediately and continuously** while the trigger is held.
- **Minimum charge of 1 s per scan**, paid up front, so quick taps aren't a cheap way to read the
  first pulse. The first haptic beat fires immediately on pressing.
- **POWER UP** (share/steal), random named partner each round:

  | You \ Partner | Share | Steal |
  |---|---|---|
  | **Share** | +5 | −5 |
  | **Steal** | +10 | 0 |

  This is a true prisoner's dilemma (T > R > P > S, and 2R > T + S).
- **Stipend:** +5 s to every player after each vote.
- Bank never goes below 0.
- Number of rounds is never shown, so there is no "last round, everyone steals" unravelling.
  The game ends when someone claims the beacon.

### POWER UP rules

- Countdown "POWER UP IN 32, 31, 30…", then a triple buzz at 5 s out.
- Screen shows the partner's name. Players may talk, promise, bluff and shout.
- **Hold joystick LEFT ~1 s = SHARE. Hold RIGHT ~1 s = STEAL.** A fill bar shows the hold.
- After locking in, the screen shows only "LOCKED IN", never the choice. (Open idea: allow
  changing your mind until the deadline, so a visible thumb push proves nothing.)
- Scanning is disabled during the choice window. After voting, the player can scan again right away.
- **All pairs resolve at the same deadline** (not when the slower partner votes). Prevents partners
  from stalling to give each other free scanning.
- **Private reveal only.** "LEO STOLE / Vote −5s / Supply +5s / POWER 40s". No public tally, no
  history. Players have to remember who did what.

### Dropouts and absent players

- Each controller sends a heartbeat about once a second; the hub tracks last-seen times.
- **No heartbeat for ~20 s = absent** (quit, switched off, out of range). An absent player's seconds
  trickle to their partner one at a time. No announcement.
- **Heartbeat present but no vote** = still playing, just undecided. Apply a default (steal or
  forfeit; to decide). Protects a confused 7-year-old from losing their whole bank.
- Absent players stay in the random pairing. If they come back, they catch up from the next
  state broadcast.
- Odd player count: the unpaired player gets the stipend only, or is paired with the hub, which
  picks randomly and shows "Partner: ???" (to decide).

## Scanning and the beacon

- Signal shown as **0–100 %**, mapped from roughly −95 dBm (0 %) to −35 dBm (100 %), rounded to steps
  of 5 %. Endpoints to be set from range-test data. **ON FIRE ≥ 90 %.**
- **Hidden tell:** when a player stays ON FIRE for ~5 s, the hub drops beacon power by ~10 dB. Everyone
  else sees their percentage fall, with no explanation. It also keeps the close player's receiver out
  of saturation for fine-tuning. Restores when nobody is close.
- Only the triggering player's screen shows **"YOU'RE CLOSE!"**.
- When that player reaches hot again at reduced power: long repeating buzz and
  **"CLAIM BEACON! / PRESS CENTER"**. Claim = hold center ~2 s.
- Hub validates the claim against the player's recent readings, so nobody can claim from afar.
- Two players close at once: both see "YOU'RE CLOSE!", first valid claim wins.

## Haptics (10×3 mm coin ERM)

| Event | Pattern |
|---|---|
| Scanning, signal steady or rising | **Double pulse** (≈45 ms on, 70 off, 45 on) per beat; gap shrinks as signal rises until it merges into a steady buzz |
| Scanning, signal falling (trend over ~5 s, try 3 s too) | **Single pulse** per beat, same rate; hysteresis so it doesn't flicker |
| Power gained | Ramp **up** soft → strong over ~0.5 s |
| Power lost to a steal | Ramp **down** strong → soft |
| POWER UP in 5 s | Triple buzz |
| Claim available | Long pulse repeating every second |

ERM motors need ≥ ~40 ms per pulse to spin up and won't run below ~35 % PWM, so ramps run 35 % → max.
Cap PWM at ~70 % on a full LiPo (motor rated ~3 V).

## Screens (128×64, top 16 rows yellow, rest blue)

- **Player select:** WHO ARE YOU? / up-down to scroll roster / center to pick.
- **Lobby:** CRASH LANDING / You are: MAYA / Hub found / Players 4/6 / Waiting to start.
- **Idle (trigger released):** name in yellow strip; two big times: **POWER** (bank) and **NEXT VOTE**.
- **Scanning (trigger held):** split screen. Left: stopwatch dial (hand sweeping to show time
  burning) with power seconds below. Right: vertical signal bar with %. Dial stays inside the blue area.
- **POWER UP:** partner name, ◀ SHARE / STEAL ▶, hold-fill bar, countdown.
- **Locked in:** LOCKED IN / waiting / hold trigger to scan.
- **Reveal:** partner's choice, vote line, supply line, new bank.
- **End:** OUT OF POWER / YOU'RE CLOSE! / CLAIM BEACON! / BEACON FOUND, YOU WIN / MAYA FOUND IT.

## Networking

- ESP-NOW broadcast, channel 1, normal 802.11b/g/n mode (Long Range mode to be compared in the field).
- **Hub broadcasts the full game state about every second**, including private per-player fields.
  Nothing relies on a single packet arriving.
- Controller → hub messages (votes, claims) are acknowledged and resent until confirmed.
- Every message carries a **protocol version byte**. Mismatched firmware shows "UPDATE ME".
- Hot/cold readings use **only direct beacon pings**, never relayed packets.
- Optional later: flooding relay (message ID + hop limit) so controllers and bonus boxes extend range.

## Hub firmware (arduino/CL_Hub), 23 Dec 2026

- Runs on the S3 DevKit. Game engine in `game.h` is plain C++ and tested on a PC (`tests/hub_sim.cpp`).
- Protocol v2 (`protocol.h`): PING unchanged (v1, every 100 ms), STATE hub->all every 0.5 s plus
  bursts on events (220 bytes, all players' private fields), HELLO scanner->hub (20 bytes, running
  scan total, vote, claim flag, beacon dBm, battery). Everything is state, not events, so lost
  packets don't matter.
- Hub owns every bank: bank = credits - scanner's running scan total (survives scanner reboots).
- Decisions taken: votes can change until the deadline; no vote = SHARE (setting); odd count =
  hub partners one player and picks at random ("???"); absent players get no stipend and trickle
  1 s/s to a present partner during the vote; claim needs the hub to hear the scanner >= -85 dBm.
- Sound: MAX98357A (BCLK 15, LRC 16, DIN 17), two 8 ohm speakers in parallel. Fanfare + launch
  roar x3 on claim; "Find beacon" beeps for packing up. No other sounds (they'd give it away).
- Dashboard on the hub's own **hidden** Wi-Fi (so phones can't hot/cold it): roster, start/end,
  live banks/signal/votes, trust report, settings (all tuning numbers), sound test.

## Scanner firmware (arduino/CL_Scanner), 23 Dec 2026

- XIAO ESP32C3 only. Same screens and haptics as CL_UIMockupLive, driven by the hub.
- Name: picked from the hub's roster (power on holding the trigger, or automatically if the saved
  name isn't in the roster or another scanner owns it). Saved on the scanner.
- Shows the hub's bank minus scan time the hub hasn't acknowledged yet; sends its running scan
  total, so lost packets never lose or double-count time.
- Votes: hold left/right; "SENDING..." until the hub echoes the vote, then "LOCKED IN".
- Intro pages play only when the scanner sees a game start (not when rejoining mid-game).
- A small "!" appears top right if the hub hasn't been heard for 5 s during a game.
- Sends battery voltage (divider on D1) to the dashboard; "LOW BATTERY" under 3.45 V.

## Later / optional ideas

- **Bonus boxes:** Super Mini + piezo hidden in the woods; beep when someone is near; claim for +15 s.
- **Long Range mode** if the woods range is short.
- **Out-of-contact alarm** for safety: buzz "come back" if a controller hears nothing for ~20 s.
- **Saboteur variant** (earlier concept): one player reads a decoy beacon and wins by destroying the
  real one or running out the clock; regroups reshuffle pairs.
- Beacon box with its own joystick menu, replacing serial setup.

## Open decisions

- Default outcome for a present player who doesn't vote (steal or forfeit).
- Odd-player-count rule.
- Whether players may change their vote until the deadline.
- Stopwatch sweep speed (1 turn per second or per 5 s).
- Trend window for the single-pulse "colder" cue (3 s or 5 s).
- All economy numbers.

## Plan

1. ~~Range-test firmware, beacon + seeker~~ (working indoors 13 Dec).
2. Outdoor range test, then replace placeholder thresholds with real data.
3. **UI mockup on breadboard** (`arduino/CL_UIMockup`, in testing): screens, joystick, trigger, LED standing in for haptics,
   simulated signal via joystick up/down.
4. Hub game logic + controller networking.
5. One adult playtest to tune the economy.
6. Cases, wiring, build the remaining units.

Priority if time runs short: the hunt alone is a complete gift. POWER UP can be switched on later
with a firmware update.
