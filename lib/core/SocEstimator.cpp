#include "SocEstimator.h"

#include "BatterySoc.h"

namespace {
float clampPct(float v) { return v < 0 ? 0 : v > 100 ? 100 : v; }
}  // namespace

float SocEstimator::update(const InverterState& s, uint32_t nowMs) {
  if (isnan(s.batteryVoltageV)) return soc_;
  float current = isnan(s.batteryCurrentA) ? 0 : s.batteryCurrentA;
  // Sin red (misma regla que SystemState::gridPresent), lo que consume la casa sale de la batería
  bool grid = s.gridVoltageV > 80 || (s.gridFlag == 1 && !(current < -1));
  float net = s.loadPowerW - (isnan(s.pvPowerW) ? 0 : s.pvPowerW);  // NAN si no se sabe el consumo
  bool drawing = !grid && net > cfg_.restLoadW;
  if (drawing && s.batteryVoltageV > 0) {
    float est = -net / cfg_.inverterEff / s.batteryVoltageV;
    if (est < current) current = est;
  }
  voltageSoc_ = socLfp(s.batteryVoltageV, current, cfg_.cells);

  if (isnan(soc_)) soc_ = voltageSoc_;
  if (started_) {
    uint32_t dt = nowMs - lastMs_;  // aritmética sin signo: correcta aunque millis() dé la vuelta
    if (dt > cfg_.maxStepMs) dt = cfg_.maxStepMs;
    soc_ += current * (dt / 3600000.0f) / cfg_.capacityAh * 100.0f;
  }
  started_ = true;
  lastMs_ = nowMs;

  // Llena: tensión alta y corriente de carga baja (incluida 0) durante fullHoldMs.
  bool fullNow = s.batteryVoltageV >= cfg_.fullVoltageV * cfg_.cells / 8 && current >= 0 && current <= cfg_.fullCurrentA;
  if (fullNow && !fullCandidate_) fullSinceMs_ = nowMs;
  fullCandidate_ = fullNow;
  full_ = fullNow && nowMs - fullSinceMs_ >= cfg_.fullHoldMs;
  if (full_) soc_ = 100;

  // Reposo: corriente casi nula durante restHoldMs -> acercarse a la tensión.
  bool restNow = !drawing && current > -cfg_.restCurrentA && current < cfg_.restCurrentA;
  if (restNow && !restCandidate_) restSinceMs_ = nowMs;
  restCandidate_ = restNow;
  if (!full_ && restNow && nowMs - restSinceMs_ >= cfg_.restHoldMs) soc_ += cfg_.restBlend * (voltageSoc_ - soc_);

  soc_ = clampPct(soc_);
  // Con BMS comunicado, las reglas usan el SOC del inversor. El estimador sigue corriendo para tener a dónde volver
  // si el inversor deja de darlo.
  if (cfg_.source == SocSource::Inverter && s.batterySocPct >= 0 && s.batterySocPct <= 100) soc_ = s.batterySocPct;
  return soc_;
}
