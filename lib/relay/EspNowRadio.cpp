#include "EspNowRadio.h"

#if defined(ARDUINO_ARCH_ESP8266)
#include <espnow.h>

extern "C" {
#include <user_interface.h>
}
#define LP_LOCK() noInterrupts()
#define LP_UNLOCK() interrupts()
#else
#include <esp_now.h>
#include <esp_wifi.h>
// La llamada de recepción va en la tarea de la Wi-Fi (otro núcleo): cerrojo en vez de desactivar interrupciones.
static portMUX_TYPE qMux = portMUX_INITIALIZER_UNLOCKED;
#define LP_LOCK() portENTER_CRITICAL(&qMux)
#define LP_UNLOCK() portEXIT_CRITICAL(&qMux)
#endif

namespace {
struct Slot {
  uint8_t mac[6];
  uint8_t len;
  uint8_t data[EspNowMaster::MAX_RX];
};
#if defined(ARDUINO_ARCH_ESP8266)
constexpr uint8_t QUEUE = 2;  // ~270 B: el D1 Mini va justo de RAM con Telegram (ADR 0015); cada respuesta llega sola
#else
constexpr uint8_t QUEUE = 8;
#endif
Slot queue[QUEUE];
volatile uint8_t qHead = 0, qCount = 0;
volatile uint32_t qDropped = 0;

void enqueue(const uint8_t* mac, const uint8_t* data, int len) {
  if (len < 0 || size_t(len) > EspNowMaster::MAX_RX) return;
  LP_LOCK();
  if (qCount == QUEUE) {
    qDropped++;
  } else {
    Slot& s = queue[(qHead + qCount) % QUEUE];
    memcpy(s.mac, mac, 6);
    memcpy(s.data, data, len);
    s.len = len;
    qCount++;
  }
  LP_UNLOCK();
}

#if defined(ARDUINO_ARCH_ESP8266)
void onRecv(uint8_t* mac, uint8_t* data, uint8_t len) { enqueue(mac, data, len); }
#else
void onRecv(const esp_now_recv_info_t* info, const uint8_t* data, int len) { enqueue(info->src_addr, data, len); }

bool addPeer32(const uint8_t* mac) {
  esp_now_peer_info_t p = {};
  memcpy(p.peer_addr, mac, 6);
  p.channel = 0;  // el canal actual de la radio
  p.ifidx = WIFI_IF_STA;
  p.encrypt = false;
  return esp_now_add_peer(&p) == ESP_OK;
}
#endif
}  // namespace

bool EspNowRadio::begin(EspNowMaster& master) {
  master_ = &master;
  if (esp_now_init() != 0) return false;
  esp_now_register_recv_cb(onRecv);
  uint8_t bcast[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
#if defined(ARDUINO_ARCH_ESP8266)
  esp_now_set_self_role(ESP_NOW_ROLE_COMBO);
  esp_now_add_peer(bcast, ESP_NOW_ROLE_COMBO, 0, nullptr, 0);
#else
  addPeer32(bcast);
#endif
  return true;
}

void EspNowRadio::poll() {
  while (qCount && master_) {
    Slot s;
    LP_LOCK();
    s = queue[qHead];
    qHead = (qHead + 1) % QUEUE;
    qCount--;
    LP_UNLOCK();
    master_->receive(s.mac, s.data, s.len);
  }
}

#if defined(ARDUINO_ARCH_ESP8266)
bool EspNowRadio::send(const uint8_t mac[6], const uint8_t* d, size_t n) {
  return esp_now_send(const_cast<uint8_t*>(mac), const_cast<uint8_t*>(d), n) == 0;
}

void EspNowRadio::addPeer(const uint8_t mac[6]) {
  uint8_t* m = const_cast<uint8_t*>(mac);
  if (!esp_now_is_peer_exist(m)) esp_now_add_peer(m, ESP_NOW_ROLE_COMBO, 0, nullptr, 0);
}

uint8_t EspNowRadio::channel() { return wifi_get_channel(); }
#else
bool EspNowRadio::send(const uint8_t mac[6], const uint8_t* d, size_t n) { return esp_now_send(mac, d, n) == ESP_OK; }

void EspNowRadio::addPeer(const uint8_t mac[6]) {
  if (!esp_now_is_peer_exist(mac)) addPeer32(mac);
}

uint8_t EspNowRadio::channel() {
  uint8_t ch = 0;
  wifi_second_chan_t second;
  esp_wifi_get_channel(&ch, &second);
  return ch;
}
#endif

void EspNowRadio::pump(uint32_t ms) {
  poll();
  if (!qCount && ms) delay(1);  // cede la CPU: la Wi-Fi trabaja y llegan las respuestas
  poll();
}

uint32_t EspNowRadio::dropped() const { return qDropped; }
