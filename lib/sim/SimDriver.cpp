#include "SimDriver.h"

namespace {
constexpr float NOMINAL_V = 25.6f;  // 8 celdas LiFePO4
float batteryVoltage(float soc) { return 24.0f + 2.8f * soc / 100.0f; }  // shortcut: curva lineal, basta para la lógica
}

void SimDriver::step(float dtS) {
  // Con red, la red alimenta las cargas y la FV carga la batería. Sin red, la batería cubre lo que falte.
  outputOn_ = gridOn || socPct > cutoffSoc || pvW >= loadW;
  float served = outputOn_ ? loadW : 0;
  batteryW_ = gridOn ? pvW : pvW - served;
  if (socPct >= 100 && batteryW_ > 0) batteryW_ = 0;  // batería llena: la FV se recorta
  socPct += batteryW_ * dtS / 3600.0f / (NOMINAL_V * batteryAh) * 100.0f;
  socPct = socPct < 0 ? 0 : socPct > 100 ? 100 : socPct;
}

bool SimDriver::read(InverterState& s) {
  s = InverterState();
  float served = outputOn_ ? loadW : 0;
  s.pvPowerW = pvW;
  s.pvVoltageV = pvW > 0 ? 80 : 0;
  s.loadPowerW = served;
  s.loadApparentVA = served * 1.25f;
  s.loadPercent = served / 36.0f;
  s.batterySocPct = socPct;
  s.batteryVoltageV = batteryVoltage(socPct);
  s.batteryCurrentA = batteryW_ / s.batteryVoltageV;
  s.gridVoltageV = gridOn ? 120 : 0;
  s.gridFrequencyHz = gridOn ? 60 : 0;
  s.outputVoltageV = outputOn_ ? 120 : 0;
  s.outputFrequencyHz = outputOn_ ? 60 : 0;
  s.temperatureC = 35;
  s.mode = gridOn ? WorkMode::Bypass : WorkMode::Battery;
  if (!outputOn_) s.alarms |= ALARM_BATTERY_LOW;
  if (served > 3600) s.alarms |= ALARM_OVERLOAD;
  return true;
}

bool SimDriver::selfTest() {
  SimDriver sim;
  sim.socPct = 50;
  sim.loadW = 1280;  // 1280 W durante 1 h = 50 % de 2560 Wh
  InverterState s;
  sim.step(3600);
  sim.read(s);
  bool ok = s.mode == WorkMode::Battery && s.batterySocPct < 1 && s.batteryCurrentA < 0 && s.alarms == 0;
  sim.step(60);  // ya bajo el corte: la salida se apaga
  sim.read(s);
  ok = ok && (s.alarms & ALARM_BATTERY_LOW) && s.loadPowerW == 0;
  sim.gridOn = true;  // vuelve la red: bypass y salida restablecida
  sim.step(60);
  sim.read(s);
  return ok && s.mode == WorkMode::Bypass && s.loadPowerW == 1280 && s.alarms == 0;
}
