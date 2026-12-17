#include "Board.h"

#include <string.h>

#if defined(ARDUINO_ARCH_ESP8266)
#include <umm_malloc/umm_malloc.h>

uint32_t board::chipId() { return ESP.getChipId(); }
String board::resetReason() { return ESP.getResetReason(); }
bool board::resetWasFault() {
  const rst_info* r = ESP.getResetInfoPtr();
  return r && (r->reason == REASON_EXCEPTION_RST || r->reason == REASON_SOFT_WDT_RST || r->reason == REASON_WDT_RST);
}
uint32_t board::maxFreeBlock() { return ESP.getMaxFreeBlockSize(); }
uint32_t board::freeStack() { return ESP.getFreeContStack(); }
uint32_t board::heapLow() {
  uint32_t low = umm_free_heap_size_min();
  umm_free_heap_size_min_reset();
  return low;
}
uint32_t board::heapLowPeek() { return umm_free_heap_size_min(); }
void board::mdnsUpdate() { MDNS.update(); }
void board::wifiNoSleep() { WiFi.setSleepMode(WIFI_NONE_SLEEP); }
bool board::hostByName(const char* host, IPAddress& ip, uint32_t timeoutMs) {
  return WiFi.hostByName(host, ip, timeoutMs) == 1;
}
void board::rtcRead(uint32_t slot, void* data, size_t size) {
  ESP.rtcUserMemoryRead(slot, static_cast<uint32_t*>(data), size);
}
void board::rtcWrite(uint32_t slot, const void* data, size_t size) {
  ESP.rtcUserMemoryWrite(slot, static_cast<uint32_t*>(const_cast<void*>(data)), size);
}

#else  // ESP32

#include <esp_attr.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

namespace {
// Sin inicializar: tras un reinicio conserva lo escrito; tras un corte de luz trae basura (por eso cada uso lleva
// su número mágico, igual que en el ESP8266).
RTC_NOINIT_ATTR uint32_t rtcMem[128];
}  // namespace

uint32_t board::chipId() {
  uint64_t mac = ESP.getEfuseMac();
  return uint32_t(mac >> 24) ^ uint32_t(mac);
}

String board::resetReason() {
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON: return F("encendido");
    case ESP_RST_EXT: return F("botón de reinicio");
    case ESP_RST_SW: return F("reinicio pedido");
    case ESP_RST_PANIC: return F("excepción");
    case ESP_RST_INT_WDT: return F("watchdog de interrupciones");
    case ESP_RST_TASK_WDT: return F("watchdog de tareas");
    case ESP_RST_WDT: return F("watchdog");
    case ESP_RST_BROWNOUT: return F("caída de tensión");
    case ESP_RST_DEEPSLEEP: return F("despertar");
    default: return F("desconocido");
  }
}

bool board::resetWasFault() {
  esp_reset_reason_t r = esp_reset_reason();
  return r == ESP_RST_PANIC || r == ESP_RST_INT_WDT || r == ESP_RST_TASK_WDT || r == ESP_RST_WDT;
}

uint32_t board::maxFreeBlock() { return ESP.getMaxAllocHeap(); }
uint32_t board::freeStack() { return uxTaskGetStackHighWaterMark(nullptr); }
uint32_t board::heapLow() { return ESP.getFreeHeap(); }
uint32_t board::heapLowPeek() { return ESP.getFreeHeap(); }
void board::mdnsUpdate() {}  // el mDNS del ESP32 va en su propia tarea
void board::wifiNoSleep() { WiFi.setSleep(false); }
bool board::hostByName(const char* host, IPAddress& ip, uint32_t timeoutMs) {
  (void)timeoutMs;  // shortcut: el ESP32 usa su tiempo de DNS fijo (~5 s); basta para el vigilante de internet
  return WiFi.hostByName(host, ip) == 1;
}

void board::rtcRead(uint32_t slot, void* data, size_t size) {
  if (slot * 4 + size > sizeof rtcMem) return memset(data, 0, size), void();
  memcpy(data, reinterpret_cast<uint8_t*>(rtcMem) + slot * 4, size);
}

void board::rtcWrite(uint32_t slot, const void* data, size_t size) {
  if (slot * 4 + size > sizeof rtcMem) return;
  memcpy(reinterpret_cast<uint8_t*>(rtcMem) + slot * 4, data, size);
}

#endif
