#include "EspNowRadio.h"

#include <ESP8266WiFi.h>
#include <espnow.h>

extern "C" {
#include <user_interface.h>
}

namespace {
struct Slot {
  uint8_t mac[6];
  uint8_t len;
  uint8_t data[EspNowMaster::MAX_RX];
};
constexpr uint8_t QUEUE = 2;  // ~270 B: el D1 Mini va justo de RAM con Telegram (ADR 0015); cada respuesta llega sola
Slot queue[QUEUE];
volatile uint8_t qHead = 0, qCount = 0;
volatile uint32_t qDropped = 0;

void onRecv(uint8_t* mac, uint8_t* data, uint8_t len) {
  if (len > EspNowMaster::MAX_RX) return;
  if (qCount == QUEUE) {
    qDropped++;
    return;
  }
  Slot& s = queue[(qHead + qCount) % QUEUE];
  memcpy(s.mac, mac, 6);
  memcpy(s.data, data, len);
  s.len = len;
  qCount++;
}
}  // namespace

bool EspNowRadio::begin(EspNowMaster& master) {
  master_ = &master;
  if (esp_now_init() != 0) return false;
  esp_now_set_self_role(ESP_NOW_ROLE_COMBO);
  esp_now_register_recv_cb(onRecv);
  uint8_t bcast[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
  esp_now_add_peer(bcast, ESP_NOW_ROLE_COMBO, 0, nullptr, 0);
  return true;
}

void EspNowRadio::poll() {
  while (qCount && master_) {
    Slot s;
    noInterrupts();
    s = queue[qHead];
    qHead = (qHead + 1) % QUEUE;
    qCount--;
    interrupts();
    master_->receive(s.mac, s.data, s.len);
  }
}

bool EspNowRadio::send(const uint8_t mac[6], const uint8_t* d, size_t n) {
  return esp_now_send(const_cast<uint8_t*>(mac), const_cast<uint8_t*>(d), n) == 0;
}

void EspNowRadio::addPeer(const uint8_t mac[6]) {
  uint8_t* m = const_cast<uint8_t*>(mac);
  if (!esp_now_is_peer_exist(m)) esp_now_add_peer(m, ESP_NOW_ROLE_COMBO, 0, nullptr, 0);
}

void EspNowRadio::pump(uint32_t ms) {
  poll();
  if (!qCount && ms) delay(1);  // cede la CPU: la Wi-Fi trabaja y llegan las respuestas
  poll();
}

uint8_t EspNowRadio::channel() { return wifi_get_channel(); }

uint32_t EspNowRadio::dropped() const { return qDropped; }
