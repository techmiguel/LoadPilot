// Radio ESP-NOW (ESP8266 y ESP32) para EspNowMaster (ADR 0019). Lo que llega se guarda en una cola desde la llamada del
// SDK y se entrega a EspNowMaster::receive() en pump()/poll(), fuera de esa llamada.
#pragma once
#include "Board.h"

#include "EspNowMaster.h"

class EspNowRadio : public EspNowMaster::Radio {
 public:
  bool begin(EspNowMaster& master);  // tras encender la Wi-Fi (AP y/o estación)
  void poll();                        // en cada vuelta de loop(): entrega lo recibido
  bool send(const uint8_t mac[6], const uint8_t* d, size_t n) override;
  void addPeer(const uint8_t mac[6]) override;
  uint32_t random32() override { return RANDOM_REG32; }  // generador hardware
  uint32_t nowMs() override { return millis(); }
  void pump(uint32_t ms) override;
  uint8_t channel() override;
  uint32_t dropped() const;  // paquetes perdidos por cola llena

 private:
  EspNowMaster* master_ = nullptr;
};
