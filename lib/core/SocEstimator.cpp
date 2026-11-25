#include "SocEstimator.h"

#include "BatterySoc.h"

namespace {
float clampPct(float v) { return v < 0 ? 0 : v > 100 ? 100 : v; }
}  // namespace

float SocEstimator::update(const InverterState& s, uint32_t nowMs) {
  if (isnan(s.batteryVoltageV)) return soc_;
  float current = isnan(s.batteryCurrentA) ? 0 : s.batteryCurrentA;
  voltageSoc_ = socLfp24(s.batteryVoltageV, current);

  if (isnan(soc_)) soc_ = voltageSoc_;
  if (started_) {
    uint32_t dt = nowMs - lastMs_;  // aritmética sin signo: correcta aunque millis() dé la vuelta
    if (dt > cfg_.maxStepMs) dt = cfg_.maxStepMs;
    soc_ += current * (dt / 3600000.0f) / cfg_.capacityAh * 100.0f;
  }
  started_ = true;
  lastMs_ = nowMs;

  // Llena: tensión alta y corriente de carga baja (incluida 0) durante fullHoldMs.
  bool fullNow = s.batteryVoltageV >= cfg_.fullVoltageV && current >= 0 && current <= cfg_.fullCurrentA;
  if (fullNow && !fullCandidate_) fullSinceMs_ = nowMs;
  fullCandidate_ = fullNow;
  full_ = fullNow && nowMs - fullSinceMs_ >= cfg_.fullHoldMs;
  if (full_) soc_ = 100;

  // Reposo: corriente casi nula durante restHoldMs -> acercarse a la tensión.
  bool restNow = current > -cfg_.restCurrentA && current < cfg_.restCurrentA;
  if (restNow && !restCandidate_) restSinceMs_ = nowMs;
  restCandidate_ = restNow;
  if (!full_ && restNow && nowMs - restSinceMs_ >= cfg_.restHoldMs) soc_ += cfg_.restBlend * (voltageSoc_ - soc_);

  soc_ = clampPct(soc_);
  return soc_;
}
