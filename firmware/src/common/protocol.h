#pragma once
#include <stdint.h>

namespace proto {

constexpr uint8_t MAGIC0 = 'C';   // "Crash Landing"
constexpr uint8_t MAGIC1 = 'L';
constexpr uint8_t VERSION = 1;

enum MsgType : uint8_t {
  MSG_PING = 1,
};

struct __attribute__((packed)) Ping {
  uint8_t magic0;
  uint8_t magic1;
  uint8_t version;
  uint8_t type;
  uint32_t seq;         // increments every ping, used for loss counting
  int8_t txPowerQdbm;   // beacon TX power in 0.25 dBm units
  uint8_t lrMode;       // 1 if beacon is in Long Range mode
};

inline bool isValidPing(const uint8_t *data, int len) {
  if (len != (int)sizeof(Ping)) return false;
  const Ping *p = reinterpret_cast<const Ping *>(data);
  return p->magic0 == MAGIC0 && p->magic1 == MAGIC1 && p->version == VERSION &&
         p->type == MSG_PING;
}

}  // namespace proto
