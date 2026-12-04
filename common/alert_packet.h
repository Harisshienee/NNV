#pragma once
// ESP-NOW payload shared by Node 1 (shoe wearable) and Node 2 (street pole).
// Keep this file identical for both nodes; bump NNV_PROTO_VERSION on any layout change.

#include <stddef.h>
#include <stdint.h>

#define NNV_MAGIC 0x4E4E5631UL  // "NNV1"
#define NNV_PROTO_VERSION 1
#define NNV_ESPNOW_CHANNEL 1

enum PacketType : uint8_t { PKT_ALERT = 1, PKT_CANCEL = 2 };

enum TriggerSource : uint8_t { TRIG_NONE = 0, TRIG_BUTTON = 1, TRIG_STOMP = 2, TRIG_FALL = 3, TRIG_TEST = 4 };

enum GpsSource : uint8_t { GPS_NONE = 0, GPS_LIVE = 1, GPS_LAST_KNOWN = 2, GPS_SIMULATED = 3 };

struct __attribute__((packed)) AlertPacket {
  uint32_t magic;
  uint8_t version;
  uint8_t type;       // PacketType
  uint8_t trigger;    // TriggerSource
  uint8_t gpsSource;  // GpsSource
  uint32_t deviceId;  // lower 32 bits of the wearable's MAC
  uint16_t alertId;   // increments for every new emergency
  uint16_t seq;       // increments for every rebroadcast
  float lat;
  float lon;
  uint32_t uptimeMs;
  uint16_t crc;  // CRC-16/CCITT-FALSE over all preceding bytes
};

inline uint16_t nnvCrc16(const uint8_t *data, size_t len) {
  uint16_t crc = 0xFFFF;
  for (size_t i = 0; i < len; i++) {
    crc ^= (uint16_t)data[i] << 8;
    for (int b = 0; b < 8; b++) crc = (crc & 0x8000) ? (crc << 1) ^ 0x1021 : crc << 1;
  }
  return crc;
}

inline void nnvSeal(AlertPacket &p) {
  p.magic = NNV_MAGIC;
  p.version = NNV_PROTO_VERSION;
  p.crc = nnvCrc16(reinterpret_cast<const uint8_t *>(&p), offsetof(AlertPacket, crc));
}

inline bool nnvValidate(const uint8_t *data, int len, AlertPacket &out) {
  if (len != (int)sizeof(AlertPacket)) return false;
  const AlertPacket *p = reinterpret_cast<const AlertPacket *>(data);
  if (p->magic != NNV_MAGIC || p->version != NNV_PROTO_VERSION) return false;
  if (p->crc != nnvCrc16(data, offsetof(AlertPacket, crc))) return false;
  out = *p;
  return true;
}

inline const char *nnvTriggerName(uint8_t t) {
  switch (t) {
    case TRIG_BUTTON: return "BUTTON";
    case TRIG_STOMP: return "STOMP";
    case TRIG_FALL: return "FALL";
    case TRIG_TEST: return "TEST";
    default: return "NONE";
  }
}

inline const char *nnvGpsName(uint8_t g) {
  switch (g) {
    case GPS_LIVE: return "LIVE";
    case GPS_LAST_KNOWN: return "LAST";
    case GPS_SIMULATED: return "SIM";
    default: return "NONE";
  }
}
