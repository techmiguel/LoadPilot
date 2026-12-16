#include "SrneMap.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

namespace srne {

namespace {
constexpr uint16_t SOC = 0x0100, BAT_V = 0x0101, BAT_A = 0x0102, PV_V = 0x0107, PV_A = 0x0108, PV_W = 0x0109,
                   CHARGE = 0x010B, FAULT = 0x0204, STATE = 0x0210, GRID_V = 0x0213, GRID_HZ = 0x0215,
                   OUT_V = 0x0216, OUT_HZ = 0x0218, LOAD_W = 0x021B, LOAD_VA = 0x021C, LOAD_PCT = 0x021F,
                   TEMP0 = 0x0220, TEMP2 = 0x0222;
constexpr uint16_t USED[] = {SOC,     BAT_V,  BAT_A,   PV_V,   PV_A,   PV_W,    CHARGE,   FAULT, STATE, GRID_V,
                             GRID_HZ, OUT_V,  OUT_HZ,  LOAD_W, LOAD_VA, LOAD_PCT, TEMP0, TEMP0 + 1, TEMP2};
// Estados de 0x0210 según los proyectos SRNE. SIN VALIDAR en este modelo: con red marcó 2 ("inicialización").
constexpr uint16_t STATE_GRID = 4, STATE_INVERTER = 5, STATE_FAULT = 10;

float scaled(const Regs& r, uint16_t reg, float k, bool isSigned = false) {
  uint16_t v;
  if (!r.get(reg, v)) return NAN;
  return (isSigned ? float(int16_t(v)) : float(v)) * k;
}
}  // namespace

bool isUsed(uint16_t reg) {
  for (uint16_t u : USED)
    if (u == reg) return true;
  return false;
}

int Regs::slot(uint16_t reg) {
  int base = 0;
  for (const Block& b : LIVE) {
    if (reg >= b.first && reg < b.first + b.count) return base + (reg - b.first);
    base += b.count;
  }
  return -1;
}

void Regs::set(uint16_t reg, uint16_t value) {
  int i = slot(reg);
  if (i < 0) return;
  v[i] = value;
  ok |= 1UL << i;
}

bool Regs::get(uint16_t reg, uint16_t& value) const {
  int i = slot(reg);
  if (i < 0 || !(ok & (1UL << i))) return false;
  value = v[i];
  return true;
}

size_t rawText(const Regs& r, char* buf, size_t size) {
  size_t n = 0;
  if (size) buf[0] = 0;
  for (uint16_t reg : USED) {
    uint16_t v;
    bool signedReg = reg == BAT_A || (reg >= TEMP0 && reg <= TEMP2);
    int k = !r.get(reg, v) ? snprintf(buf + n, size - n, "%s%04X=?", n ? " " : "", reg)
            : signedReg  ? snprintf(buf + n, size - n, "%s%04X=%d", n ? " " : "", reg, int(int16_t(v)))
                         : snprintf(buf + n, size - n, "%s%04X=%u", n ? " " : "", reg, unsigned(v));
    if (k < 0 || size_t(k) >= size - n) {  // no cabe: se corta en el último registro entero
      buf[n] = 0;
      return n;
    }
    n += k;
  }
  return n;
}

bool decode(const Regs& r, InverterState& s) {
  s = InverterState();
  s.batteryVoltageV = scaled(r, BAT_V, 0.1f);
  if (isnan(s.batteryVoltageV)) return false;
  s.batterySocPct = scaled(r, SOC, 1);
  s.batteryCurrentA = scaled(r, BAT_A, 0.1f, true);  // + carga, - descarga: SIGNO SIN VALIDAR
  s.pvVoltageV = scaled(r, PV_V, 0.1f);
  s.pvPowerW = scaled(r, PV_W, 1);
  s.gridVoltageV = scaled(r, GRID_V, 0.1f);
  s.gridFrequencyHz = scaled(r, GRID_HZ, 0.01f);
  s.outputVoltageV = scaled(r, OUT_V, 0.1f);
  s.outputFrequencyHz = scaled(r, OUT_HZ, 0.01f);
  s.loadPowerW = scaled(r, LOAD_W, 1);
  s.loadApparentVA = scaled(r, LOAD_VA, 1);
  s.loadPercent = scaled(r, LOAD_PCT, 1);
  // Temperaturas (DC-DC, DC-AC, transformador según SRNE): la mayor. SIN VALIDAR (45/43/40 °C, plausibles).
  for (uint16_t reg = TEMP0; reg <= TEMP2; reg++) {
    float t = scaled(r, reg, 0.1f, true);
    if (!isnan(t) && (isnan(s.temperatureC) || t > s.temperatureC)) s.temperatureC = t;
  }

  uint16_t fault = 0, state = 0, charge = 0;
  r.get(FAULT, fault);
  bool haveState = r.get(STATE, state);
  r.get(CHARGE, charge);
  s.vendorFault = fault;
  s.vendorMode = state;
  s.vendorStatus[0] = charge;
  s.vendorStatus[1] = state;
  // Indicio de red del propio inversor solo con los estados de "red" e "inversor"; el resto no se sabe todavía.
  s.gridFlag = !haveState ? -1 : state == STATE_GRID ? 1 : state == STATE_INVERTER ? 0 : -1;

  s.alarms = 0;
  if (fault || state == STATE_FAULT) s.alarms |= ALARM_FAULT;
  if (s.loadPercent > 100) s.alarms |= ALARM_OVERLOAD;

  // La red se decide por tensión (validado: 120,8 V con red).
  if (s.alarms & ALARM_FAULT) s.mode = WorkMode::Fault;
  else if (s.gridVoltageV > 80 || s.gridFlag == 1) s.mode = WorkMode::Bypass;
  else if (s.gridFlag == 0 || (s.gridVoltageV < 30 && s.outputVoltageV > 80)) s.mode = WorkMode::Battery;
  else s.mode = WorkMode::Unknown;
  return true;
}

bool decodeIdentity(const uint16_t* vers, const uint16_t* serial, Identity& id) {
  Identity out;
  size_t n = 0;
  for (size_t i = 0; i < SERIAL_NO.count; i++) {
    uint8_t c = serial[i] & 0xFF;
    if (c == 0) break;
    if (c < 0x20 || c > 0x7E) return false;
    out.serial[n++] = char(c);
  }
  // Quitar espacios del final
  while (n && out.serial[n - 1] == ' ') out.serial[--n] = 0;
  if (n == 0) return false;
  for (size_t i = 0; i < 4; i++) out.versions[i] = vers[i];
  out.valid = true;
  id = out;
  return true;
}

bool selfTest() {
  // Lectura real del 27/11/2026 a las 11:08 (prueba "Reposo" + "Sol"), con red, 99 % y FV.
  Regs r;
  const uint16_t live[][2] = {{SOC, 99},        {BAT_V, 542},    {BAT_A, 0xFFFD}, {PV_V, 3604},    {PV_A, 57},
                              {PV_W, 2112},     {CHARGE, 2},     {FAULT, 0},      {STATE, 2},      {GRID_V, 1210},
                              {GRID_HZ, 5921},  {OUT_V, 1207},   {OUT_HZ, 5920},  {LOAD_W, 2392},  {LOAD_VA, 2498},
                              {LOAD_PCT, 51},   {TEMP0, 454},    {TEMP0 + 1, 433}, {TEMP2, 402}};
  for (auto& p : live) r.set(p[0], p[1]);
  char raw[200];
  rawText(r, raw, sizeof raw);
  bool okRaw = !strncmp(raw, "0100=99 0101=542 0102=-3 ", 25) && strstr(raw, " 0222=402");
  InverterState s;
  if (!decode(r, s)) return false;
  auto near = [](float a, float b) { return fabsf(a - b) < 0.01f; };
  bool okLive = near(s.batterySocPct, 99) && near(s.batteryVoltageV, 54.2f) && near(s.batteryCurrentA, -0.3f) &&
                near(s.pvVoltageV, 360.4f) && near(s.pvPowerW, 2112) && near(s.gridVoltageV, 121.0f) &&
                near(s.gridFrequencyHz, 59.21f) && near(s.outputVoltageV, 120.7f) && near(s.loadPowerW, 2392) &&
                near(s.loadApparentVA, 2498) && near(s.loadPercent, 51) && near(s.temperatureC, 45.4f) &&
                s.mode == WorkMode::Bypass && s.gridFlag == -1 && s.alarms == 0 && s.vendorMode == 2;

  // N.º de serie y versiones reales (0x0035.. y 0x0014..)
  const char* sn = "SR-2507290046-301680";
  uint16_t serial[SERIAL_NO.count] = {}, vers[4] = {820, 106, 300, 305};
  for (size_t i = 0; sn[i] && i < SERIAL_NO.count; i++) serial[i] = uint8_t(sn[i]);
  Identity id;
  bool okId = decodeIdentity(vers, serial, id) && id.valid && id.versions[0] == 820;
  for (size_t i = 0; okId && sn[i]; i++) okId = id.serial[i] == sn[i];
  return okLive && okId && okRaw;
}

}  // namespace srne
