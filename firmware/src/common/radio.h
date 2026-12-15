#pragma once
#include <stdint.h>

// Starts Wi-Fi in station mode on ESPNOW_CHANNEL, applies LR mode if enabled,
// and initialises ESP-NOW. Returns false on failure.
bool radioBegin();

// Adds the FF:FF:FF:FF:FF:FF broadcast peer (needed to send broadcasts).
bool radioAddBroadcastPeer();

extern const uint8_t BROADCAST_ADDR[6];
