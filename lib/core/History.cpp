#include "History.h"

#include <math.h>
#include <string.h>

const char* toString(EventType t) {
  switch (t) {
    case EventType::Boot: return "arranque";
    case EventType::RelayChange: return "cambio de rele";
    case EventType::ManualOverride: return "anulacion manual";
    case EventType::GridLost: return "se fue la red";
    case EventType::GridBack: return "volvio la red";
    case EventType::InverterLost: return "inversor sin datos";
    case EventType::InverterBack: return "inversor OK";
    case EventType::Alarm: return "alarma";
    case EventType::BatteryCritical: return "bateria critica";
    case EventType::ConfigChange: return "configuracion";
  }
  return "?";
}

// ---------------------------------------------------------------- MinuteAggregator

namespace {
int16_t clamp16(double v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : int16_t(lround(v)); }
uint16_t clampU16(double v) { return v > 65535 ? 65535 : v < 0 ? 0 : uint16_t(lround(v)); }
}  // namespace

void MinuteAggregator::reset() {
  pv_ = load_ = batV_ = batA_ = gridV_ = gridF_ = soc_ = 0;
  n_ = nSoc_ = nPv_ = nGrid_ = nFreq_ = 0;
  flags_ = 0;
}

bool MinuteAggregator::add(const SystemState& s, bool inverterOk, uint8_t relaysOn, uint32_t timeS, bool hasWallTime,
                           Sample& out) {
  uint32_t minute = timeS / 60;
  bool closed = false;
  // Cambio de minuto, o paso de "sin hora" a "con hora": se cierra lo acumulado.
  if (started_ && (minute != minute_ || hasWallTime != wall_)) {
    if (n_ || flags_) {
      out = Sample{};
      out.t = minute_ * 60 | (wall_ ? 0 : TIME_UPTIME_FLAG);
      out.pvW = nPv_ ? clamp16(pv_ / nPv_) : 0;
      out.loadW = n_ ? clamp16(load_ / n_) : 0;
      out.batCv = n_ ? clampU16(batV_ / n_ * 100) : 0;
      out.batDa = n_ ? clamp16(batA_ / n_ * 10) : 0;
      out.gridDv = nGrid_ ? clampU16(gridV_ / nGrid_ * 10) : 0;
      out.gridDHz = nFreq_ ? clampU16(gridF_ / nFreq_ * 10) : 0;
      out.socHalf = nSoc_ ? uint8_t(lround(soc_ / nSoc_ * 2)) : 255;
      out.flags = flags_;
      out.relaysOn = relays_;
      closed = true;
    }
    reset();
  }
  started_ = true;
  minute_ = minute;
  wall_ = hasWallTime;
  relays_ = relaysOn;

  if (!inverterOk) {
    flags_ |= 0x08;
    return closed;
  }
  const InverterState& v = s.inv;
  if (!isnan(v.batteryVoltageV)) {  // las medias solo cuentan lecturas válidas
    n_++;
    batV_ += v.batteryVoltageV;
    batA_ += isnan(v.batteryCurrentA) ? 0 : v.batteryCurrentA;
    load_ += isnan(v.loadPowerW) ? 0 : v.loadPowerW;
  }
  if (!isnan(v.pvPowerW)) {
    nPv_++;
    pv_ += v.pvPowerW;
  }
  if (!isnan(v.gridVoltageV)) {
    nGrid_++;
    gridV_ += v.gridVoltageV;
  }
  if (!isnan(v.gridFrequencyHz) && v.gridFrequencyHz > 0) {  // sin red el inversor da 0: no es un dato
    nFreq_++;
    gridF_ += v.gridFrequencyHz;
  }
  if (!isnan(s.socPct)) {
    nSoc_++;
    soc_ += s.socPct;
  }
  if (s.gridPresent()) flags_ |= 0x01;
  if (v.mode == WorkMode::Battery) flags_ |= 0x02;
  if (v.alarms) flags_ |= 0x04;
  return closed;
}

// ---------------------------------------------------------------- RecordRing

bool RecordRing::writeHeader() {
  Header h{MAGIC, 1, recSize_, cap_, head_, count_};
  return f_.writeAt(0, &h, sizeof h);
}

bool RecordRing::open() {
  Header h{};
  if (f_.readAt(0, &h, sizeof h) && h.magic == MAGIC && h.version == 1 && h.recSize == recSize_ &&
      h.capacity == cap_ && h.head < cap_ && h.count <= cap_) {
    head_ = h.head;
    count_ = h.count;
    return true;
  }
  return clear();
}

bool RecordRing::clear() {
  head_ = count_ = 0;
  return writeHeader();
}

bool RecordRing::append(const void* recs, uint32_t n) {
  const uint8_t* p = static_cast<const uint8_t*>(recs);
  for (uint32_t i = 0; i < n; i++) {
    // Los registros van antes que la cabecera: un corte a mitad pierde el lote, no el anillo.
    if (!f_.writeAt(sizeof(Header) + head_ * recSize_, p + i * recSize_, recSize_)) return false;
    head_ = (head_ + 1) % cap_;
    if (count_ < cap_) count_++;
  }
  return writeHeader();
}

uint32_t RecordRing::readMany(uint32_t i, uint32_t n, void* recs) {
  if (i >= count_) return 0;
  if (n > count_ - i) n = count_ - i;
  uint32_t idx = (head_ + cap_ - count_ + i) % cap_;
  if (n > cap_ - idx) n = cap_ - idx;  // hasta el final del fichero; el resto, en la siguiente llamada
  return f_.readAt(sizeof(Header) + idx * recSize_, recs, n * recSize_) ? n : 0;
}

bool RecordRing::read(uint32_t i, void* rec) {
  if (i >= count_) return false;
  uint32_t idx = (head_ + cap_ - count_ + i) % cap_;
  return f_.readAt(sizeof(Header) + idx * recSize_, rec, recSize_);
}
