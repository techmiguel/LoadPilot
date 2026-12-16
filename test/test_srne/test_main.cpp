// Pruebas del mapa SRNE del SPI-10K-UP (lib/core/SrneMap), con datos reales de la visita del 27/11/2026.
#include <string.h>
#include <unity.h>

#include "Rules.h"
#include "SrneMap.h"

void setUp() {}
void tearDown() {}

namespace {
srne::Regs base() {
  // Fila real: con red, 99 %, FV 2112 W, carga 2392 W, estado 0x0210 = 2.
  srne::Regs r;
  const uint16_t live[][2] = {{0x0100, 99},   {0x0101, 542},  {0x0102, 0},    {0x0107, 3604}, {0x0108, 57},
                              {0x0109, 2112}, {0x010B, 2},    {0x0204, 0},    {0x0210, 2},    {0x0213, 1210},
                              {0x0215, 5921}, {0x0216, 1207}, {0x0218, 5920}, {0x021B, 2392}, {0x021C, 2498},
                              {0x021F, 51},   {0x0220, 454},  {0x0221, 433},  {0x0222, 402}};
  for (auto& p : live) r.set(p[0], p[1]);
  return r;
}
}  // namespace

void test_self_test_passes() { TEST_ASSERT_TRUE(srne::selfTest()); }

void test_slots_cover_blocks_and_used_registers() {
  int seen = 0;
  for (const auto& b : srne::LIVE)
    for (uint16_t reg = b.first; reg < b.first + b.count; reg++) {
      TEST_ASSERT_TRUE(srne::Regs::slot(reg) >= 0);
      seen++;
    }
  TEST_ASSERT_EQUAL(int(srne::N_SLOTS), seen);
  TEST_ASSERT_TRUE(int(srne::N_SLOTS) <= 32);  // máscara `ok` de 32 bits
  TEST_ASSERT_TRUE(srne::Regs::slot(0x0103) >= 0);  // dentro del bloque 0x0100, pero de uno en uno no se lee
  TEST_ASSERT_FALSE(srne::isUsed(0x0103));
  TEST_ASSERT_EQUAL(-1, srne::Regs::slot(0x0300));
  TEST_ASSERT_TRUE(srne::isUsed(0x0213));
  TEST_ASSERT_FALSE(srne::isUsed(0x0214));
}

void test_decode_real_row_with_grid() {
  InverterState s;
  TEST_ASSERT_TRUE(srne::decode(base(), s));
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 54.2f, s.batteryVoltageV);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 99, s.batterySocPct);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 121.0f, s.gridVoltageV);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 59.21f, s.gridFrequencyHz);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 2392, s.loadPowerW);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 2112, s.pvPowerW);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 45.4f, s.temperatureC);
  TEST_ASSERT_EQUAL(int(WorkMode::Bypass), int(s.mode));
  TEST_ASSERT_EQUAL(-1, s.gridFlag);  // estado 2: no se sabe qué significa en este modelo
  SystemState sys;
  sys.inv = s;
  TEST_ASSERT_TRUE(sys.gridPresent());
}

void test_negative_current_is_signed() {
  srne::Regs r = base();
  r.set(0x0102, 0xFFFD);  // -0,3 A visto en la visita
  InverterState s;
  srne::decode(r, s);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, -0.3f, s.batteryCurrentA);
}

void test_outage_by_voltage_and_by_state() {
  // Hipótesis SRNE (sin validar): sin red, 0 V en 0x0213 y estado 5 = inversor.
  srne::Regs r = base();
  r.set(0x0213, 0);
  r.set(0x0210, 5);
  InverterState s;
  srne::decode(r, s);
  TEST_ASSERT_EQUAL(int(WorkMode::Battery), int(s.mode));
  TEST_ASSERT_EQUAL(0, s.gridFlag);
  SystemState sys;
  sys.inv = s;
  TEST_ASSERT_FALSE(sys.gridPresent());
  // Aunque el estado no se entienda, 0 V de red con salida es batería.
  r.set(0x0210, 2);
  srne::decode(r, s);
  TEST_ASSERT_EQUAL(int(WorkMode::Battery), int(s.mode));
}

void test_fault_and_overload() {
  srne::Regs r = base();
  r.set(0x0204, 7);
  r.set(0x021F, 112);
  InverterState s;
  srne::decode(r, s);
  TEST_ASSERT_EQUAL(int(WorkMode::Fault), int(s.mode));
  TEST_ASSERT_TRUE(s.alarms & ALARM_FAULT);
  TEST_ASSERT_TRUE(s.alarms & ALARM_OVERLOAD);
  TEST_ASSERT_EQUAL(7, s.vendorFault);
}

void test_missing_registers_are_nan_and_battery_voltage_required() {
  srne::Regs r;
  r.set(0x0101, 520);  // solo la tensión (como si fallaran los demás registros sueltos)
  InverterState s;
  TEST_ASSERT_TRUE(srne::decode(r, s));
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 52.0f, s.batteryVoltageV);
  TEST_ASSERT_TRUE(isnan(s.gridVoltageV));
  TEST_ASSERT_TRUE(isnan(s.temperatureC));
  TEST_ASSERT_EQUAL(int(WorkMode::Unknown), int(s.mode));
  srne::Regs empty;
  TEST_ASSERT_FALSE(srne::decode(empty, s));
}

void test_identity_rejects_garbage() {
  uint16_t vers[4] = {820, 106, 300, 305}, serial[20] = {};
  srne::Identity id;
  TEST_ASSERT_FALSE(srne::decodeIdentity(vers, serial, id));  // vacío
  serial[0] = 0x01;
  TEST_ASSERT_FALSE(srne::decodeIdentity(vers, serial, id));  // no imprimible
  serial[0] = 'S';
  serial[1] = 'R';
  serial[2] = ' ';
  TEST_ASSERT_TRUE(srne::decodeIdentity(vers, serial, id));
  TEST_ASSERT_EQUAL_STRING("SR", id.serial);  // sin espacios al final
}

void test_raw_text_signed_missing_and_truncated() {
  srne::Regs r;
  r.set(0x0100, 99);
  r.set(0x0102, 0xFFE2);  // -3,0 A
  r.set(0x0220, 0xFF9C);  // -10,0 °C
  char buf[256];
  srne::rawText(r, buf, sizeof buf);
  TEST_ASSERT_NOT_NULL(strstr(buf, "0100=99 0101=? 0102=-30 "));
  TEST_ASSERT_NOT_NULL(strstr(buf, "0220=-100"));
  char small[20];
  size_t n = srne::rawText(r, small, sizeof small);
  TEST_ASSERT_EQUAL_STRING("0100=99 0101=?", small);  // cortado en un registro entero
  TEST_ASSERT_EQUAL(14, n);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_self_test_passes);
  RUN_TEST(test_slots_cover_blocks_and_used_registers);
  RUN_TEST(test_decode_real_row_with_grid);
  RUN_TEST(test_negative_current_is_signed);
  RUN_TEST(test_outage_by_voltage_and_by_state);
  RUN_TEST(test_fault_and_overload);
  RUN_TEST(test_missing_registers_are_nan_and_battery_voltage_required);
  RUN_TEST(test_identity_rejects_garbage);
  RUN_TEST(test_raw_text_signed_missing_and_truncated);
  return UNITY_END();
}
