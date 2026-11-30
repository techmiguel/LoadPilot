#include "SumryDriver.h"
#include "modbus_ro.h"

bool SumryDriver::read(InverterState& state) {
  uint16_t r[COUNT];
  // Dos peticiones, igual que el dongle WiFi de PowMr (45 + 16 registros).
  if (readRegs(link_, slave_, 0x03, FIRST, 45, r, 2, &lastRx_) != 0) return false;
  if (readRegs(link_, slave_, 0x03, FIRST + 45, COUNT - 45, r + 45, 2, &lastRx_) != 0) return false;
  for (uint16_t& w : r) w = swapBytes(w);  // el bloque 45xx llega con el byte bajo primero
  InverterState s;
  decode(r, s);
  state = s;
  return true;
}

void SumryDriver::decode(const uint16_t* regs, InverterState& s) {
  auto at = [regs](uint16_t reg) { return regs[reg - FIRST]; };

  s.vendorMode = at(4501);                     // 3 = batería, 4 = con red (validados); el resto, desconocidos
  s.gridVoltageV = at(4502) / 10.0f;           // validado: 1230 = 123 V con red, 0 en apagón
  s.gridFrequencyHz = at(4503) / 10.0f;        // SIN VALIDAR
  s.pvVoltageV = at(4504) / 10.0f;             // SIN VALIDAR (leía 0 de día)
  s.pvPowerW = at(4505);                       // SIN VALIDAR
  s.batteryVoltageV = at(4506) / 10.0f;        // 265 = 26,5 V
  s.batterySocPct = at(4507);                  // SOC propio del inversor: NO FIABLE con LiFePO4 sin BMS
                                               // (marca 100 % con 26,2 V, que es ~40 %). Ver BatterySoc.h
  s.batteryCurrentA = float(at(4508)) - float(at(4509));  // carga - descarga, en A enteros
  s.outputVoltageV = at(4510) / 10.0f;         // 1199 = 119,9 V
  s.outputFrequencyHz = at(4511) / 10.0f;      // 600 = 60,0 Hz
  s.loadApparentVA = at(4512);                 // SIN VALIDAR: 4512 > 4513 siempre, por eso 4512 = VA y 4513 = W
  s.loadPowerW = at(4513);
  s.loadPercent = at(4514);                    // 3 % = 108 VA / 3600
  s.temperatureC = at(4557);                   // SIN VALIDAR (39 °C, plausible)
  s.vendorFault = at(4530);
  s.vendorStatus[0] = at(4553);
  s.vendorStatus[1] = at(4554);
  // Segunda fuente de "hay red" junto a la tensión de 4502 (SystemState::gridPresent). Validado en casa el
  // 26/11/2026 al volver la luz: 4501 pasó de 3 (batería) a 4 con red, 4554 de 0x0007 a 0x0000/0x0002 y
  // 4553 de 0x0441 a 0x0561/0x0562. Los bits de "red activa" de odya (4553 0x2200, 4554 0x8100) NO se activaron
  // en este modelo, así que se usa el modo 4.
  s.gridFlag = at(4501) == 4 ? 1 : 0;

  s.alarms = 0;
  if (s.vendorFault) s.alarms |= ALARM_FAULT;
  if (at(4516) & 0x100) s.alarms |= ALARM_OVERLOAD;  // según odya, SIN VALIDAR

  if (s.vendorFault) s.mode = WorkMode::Fault;
  else if (at(4554) & 0x1) s.mode = WorkMode::Battery;  // bit "en batería" (odya), visto activo en batería
  else if (s.gridVoltageV > 80 || s.gridFlag == 1) s.mode = WorkMode::Bypass;  // validado con red: 4554 = 0x0000
  else s.mode = WorkMode::Unknown;
}

bool SumryDriver::selfTest() {
  // Con red (26/11/2026, 01:32): modo 4, 123 V, cargando +29 A. Solo cambian los registros que importan aquí.
  {
    uint16_t grid[COUNT] = {};
    grid[4501 - FIRST] = 4;
    grid[4502 - FIRST] = 1230;
    grid[4506 - FIRST] = 270;
    grid[4508 - FIRST] = 29;
    grid[4553 - FIRST] = 0x0561;
    grid[4554 - FIRST] = 0x0000;
    InverterState g;
    decode(grid, g);
    if (g.gridFlag != 1 || g.mode != WorkMode::Bypass || fabsf(g.gridVoltageV - 123) > 0.01f) return false;
  }
  // Fila real del volcado del 25/11/2026 (en batería, apagón): registros 4501..4561 ya con bytes intercambiados.
  const uint16_t cap[COUNT] = {
      3, 0, 0, 0, 1, 265, 100, 0, 4, 1198, 600, 107, 69, 3, 3, 0, 220, 8106, 0, 1, 3600, 3600, 120, 15, 240, 120,
      500, 15, 0, 0, 5535, 5535, 5535, 55, 356, 1, 1, 0, 3, 1, 80, 120, 30, 230, 270, 292, 286, 200, 292, 60, 120,
      30, 1089, 7, 10, 0, 39, 0, 0, 5, 1};
  InverterState s;
  decode(cap, s);
  auto near = [](float a, float b) { return fabsf(a - b) < 0.01f; };
  return near(s.batteryVoltageV, 26.5f) && near(s.batterySocPct, 100) && near(s.batteryCurrentA, -4) &&
         near(s.outputVoltageV, 119.8f) && near(s.outputFrequencyHz, 60.0f) && near(s.loadPowerW, 69) &&
         near(s.loadApparentVA, 107) && near(s.gridVoltageV, 0) && near(s.temperatureC, 39) &&
         s.mode == WorkMode::Battery && s.alarms == 0 && s.vendorMode == 3 && s.gridFlag == 0 &&
         s.vendorStatus[0] == 0x0441 && s.vendorStatus[1] == 7;
}
