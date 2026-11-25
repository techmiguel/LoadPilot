// Inversor simulado para probar la lógica sin hardware. Los "mandos" son públicos: la demo o un test los cambian
// y llaman a step() para avanzar el tiempo simulado; read() solo informa del estado actual.
#pragma once
#include "InverterDriver.h"

class SimDriver : public InverterDriver {
 public:
  // Mandos del escenario
  float pvW = 0;           // FV disponible
  float loadW = 300;       // consumo de las cargas
  bool gridOn = false;     // hay red (false = apagón)
  float batteryAh = 100;   // banco LiFePO4 de 24 V
  float cutoffSoc = 10;    // por debajo, el inversor corta la salida
  float socPct = 80;

  const char* name() const override { return "Simulado"; }
  bool read(InverterState& state) override;
  void step(float dtS);    // avanza dtS segundos de simulación
  static bool selfTest();

 private:
  float batteryW_ = 0;     // + carga, - descarga
  bool outputOn_ = true;
};
