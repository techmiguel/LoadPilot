#include "BootGuard.h"

#include <Arduino.h>

namespace {
constexpr uint32_t MAGIC = 0x4C50424F;  // "LPBO"
struct Record {
  uint32_t magic, count;
};
constexpr uint32_t SLOT = 32;  // bloques de 4 bytes; lejos del principio, que usa la OTA del ESP8266

void store(uint32_t count) {
  Record r{MAGIC, count};
  ESP.rtcUserMemoryWrite(SLOT, reinterpret_cast<uint32_t*>(&r), sizeof r);
}
}  // namespace

uint32_t bootguard::begin() {
  Record r{};
  ESP.rtcUserMemoryRead(SLOT, reinterpret_cast<uint32_t*>(&r), sizeof r);
  uint32_t count = r.magic == MAGIC ? r.count + 1 : 1;  // tras un corte de luz la memoria trae basura
  store(count);
  return count;
}

void bootguard::markHealthy() { store(0); }
