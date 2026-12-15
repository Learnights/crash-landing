#pragma once

// ---- Radio settings: MUST match on beacon and seeker ----
#define ESPNOW_CHANNEL 1

// 0 = normal 802.11b/g/n (1 Mbps ESP-NOW)
// 1 = Espressif Long Range mode (slower, more range).
// Change it, then reflash BOTH boards.
#define USE_LR_MODE 0

// Beacon ping interval
#define PING_INTERVAL_MS 100
