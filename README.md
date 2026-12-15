# Crash Landing

A handheld hide-and-seek game built from ESP32 boards. Players have crash-landed in the woods and hunt
for a hidden rescue beacon using scanners that buzz hotter as they get closer. Scanning costs power,
and the only way to earn more is to share or steal with another survivor.

- **Controllers:** Seeed XIAO ESP32C3, 0.96" OLED, 5-way joystick, trigger, haptic motor, LiPo
- **Beacon / hub:** ESP32-S3 (or a spare XIAO C3), hidden in the woods, also runs the game
- **Radio:** ESP-NOW broadcast; signal strength (RSSI) drives the hot/cold feedback

## Repository

| Path | What |
|---|---|
| `docs/DESIGN.md` | Game design: rules, power economy, screens, haptics, networking, open decisions |
| `docs/HARDWARE.md` | Pinouts, wiring, parts, board quirks |
| `docs/RANGE_TEST.md` | Outdoor range-test procedure |
| `firmware/` | PlatformIO project (VS Code). Envs: `beacon_s3`, `beacon_c3`, `seeker_c3` |
| `arduino/` | Same firmware as Arduino IDE sketches, plus `CL_HardwareTest`, `CL_UITest` (controller wiring check) and `CL_UIMockup` (full controller UI with a simulated hub) and `CL_UIMockupLive` (same, using the real beacon signal) |

## Status

- [x] Range-test firmware: beacon pings, seeker shows smoothed RSSI, hot/cold bands, logging
- [x] Indoor link test (S3 beacon → XIAO seeker, 10 pkt/s, 0 % loss)
- [ ] Outdoor range test → real thresholds
- [ ] UI mockup (screens, joystick, trigger, haptic patterns)
- [ ] Hub game logic + networking
- [ ] Adult playtest
- [ ] Cases and full build

## Build

**PlatformIO:** open `firmware/` in VS Code, pick the env in the status bar, Upload. Uses the
pioarduino platform (Arduino core 3.x+) for ESP-NOW RSSI in the receive callback.

**Arduino IDE:** install "esp32 by Espressif" (3.0+) and the U8g2 library. See `arduino/README.md`
for board settings.
