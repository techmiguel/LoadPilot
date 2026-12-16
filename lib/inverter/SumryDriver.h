// Driver Sumry / PowMr (ECO-LV 3.6KW PLUS): Modbus RTU sobre RS232, 2400 8N1, esclavo 5, solo función 0x03.
// SOLO LECTURA. Mapa basado en leodesigner/powmr_comm y odya/esphome-powmr-hybrid-inverter, contrastado con un
// volcado real. Lo marcado "SIN VALIDAR" no se ha podido comparar aún con la pantalla del inversor.
#pragma once
#include <Arduino.h>
#include "InverterDriver.h"

class SumryDriver : public InverterDriver {
 public:
  static constexpr uint16_t FIRST = 4501, COUNT = 61;  // bloque 4501..4561

  explicit SumryDriver(Stream& link, uint8_t slave = 5) : link_(link), slave_(slave) {}
  const char* name() const override { return "Sumry/PowMr Modbus RS232"; }
  bool read(InverterState& state) override;

  // Traduce el bloque 4501..4561 (bytes ya en su orden real) al modelo común. Separado para probarlo sin inversor.
  static void decode(const uint16_t* regs, InverterState& s);
  // Decodifica una captura real y comprueba los valores conocidos. false = no fiarse del driver.
  static bool selfTest();
  // Diagnóstico de la última lectura fallida: bytes recibidos (0 = silencio: cable, MAX3232 sin alimentación o
  // inversor callado; >0 = basura: ruido o velocidad equivocada).
  size_t lastRxBytes() const { return lastRx_; }

 private:
  Stream& link_;
  uint8_t slave_;
  size_t lastRx_ = 0;
};
