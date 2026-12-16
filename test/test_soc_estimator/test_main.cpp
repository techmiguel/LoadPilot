// Pruebas del SOC combinado (ADR 0013).
#include <unity.h>

#include "BatterySoc.h"
#include "SocEstimator.h"

void setUp() {}
void tearDown() {}

namespace {
InverterState bat(float volts, float amps) {
  InverterState s;
  s.batteryVoltageV = volts;
  s.batteryCurrentA = amps;
  return s;
}
constexpr uint32_t MIN = 60 * 1000UL;
}  // namespace

void test_starts_from_voltage() {
  SocEstimator e;
  TEST_ASSERT_FLOAT_WITHIN(0.5f, socLfp24(26.2f, 0), e.update(bat(26.2f, 0), 0));
}

void test_restored_value_wins_over_voltage() {
  SocEstimator e;
  e.restore(75);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 75, e.update(bat(26.2f, 0), 0));
}

void test_counts_discharge() {
  // 10 A durante 1 h en 100 Ah = -10 %.
  SocEstimator e;
  e.restore(80);
  e.update(bat(26.0f, -10), 0);
  for (uint32_t t = 1; t <= 60; t++) e.update(bat(26.0f, -10), t * MIN);
  TEST_ASSERT_FLOAT_WITHIN(0.1f, 70, e.soc());
}

// Sin red con 90 W: el inversor marca 0 A (A enteros), pero la batería se gasta; antes quedaba en 100 % (reposo).
void test_no_grid_small_load_still_discharges() {
  SocEstimator e;
  e.restore(100);
  InverterState s = bat(27.3f, 0);
  s.gridVoltageV = 0;
  s.loadPowerW = 90;
  for (uint32_t t = 0; t <= 120; t++) e.update(s, t * MIN);  // 2 h
  // 90 W / 0,9 / 27,3 V = 3,66 A -> 7,3 Ah en 2 h -> 92,7 %
  TEST_ASSERT_FLOAT_WITHIN(0.5f, 92.7f, e.soc());
  s.gridVoltageV = 120;  // con red y 0 A sí es reposo: no cambia por el consumo
  float before = e.soc();
  e.update(s, 121 * MIN);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, before, e.soc());
}

void test_gap_is_capped() {
  // Un hueco de 2 h sin lecturas solo integra maxStepMs (1 min): no se inventa la descarga.
  SocEstimator e;
  e.restore(80);
  e.update(bat(26.0f, -10), 0);
  e.update(bat(26.0f, -10), 120 * MIN);
  TEST_ASSERT_FLOAT_WITHIN(0.05f, 80 - 10.0f / 60, e.soc());
}

void test_full_detection_forces_100() {
  SocEstimator e;
  e.restore(85);
  for (uint32_t t = 0; t <= 6; t++) e.update(bat(28.6f, 2), t * MIN);
  TEST_ASSERT_TRUE(e.isFull());
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 100, e.soc());
}

void test_high_voltage_with_big_charge_current_is_not_full() {
  // Cargando fuerte la tensión sube aunque no esté llena.
  SocEstimator e;
  e.restore(60);
  for (uint32_t t = 0; t <= 10; t++) e.update(bat(28.6f, 40), t * MIN);
  TEST_ASSERT_FALSE(e.isFull());
  TEST_ASSERT_TRUE(e.soc() < 100);
}

void test_rest_converges_to_voltage() {
  // El conteo dice 90 % pero en reposo la tensión dice ~40 %: tras horas en reposo se acerca.
  SocEstimator e;
  e.restore(90);
  for (uint32_t t = 0; t <= 4 * 60; t++) e.update(bat(26.2f, 0), t * MIN);
  TEST_ASSERT_FLOAT_WITHIN(5, 40, e.soc());
}

void test_no_rest_correction_before_hold_time() {
  SocEstimator e;
  e.restore(90);
  for (uint32_t t = 0; t <= 10; t++) e.update(bat(26.2f, 0), t * MIN);  // 10 min < 15 min
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 90, e.soc());
}

void test_clamped_and_nan_safe() {
  SocEstimator e;
  e.restore(1);
  for (uint32_t t = 0; t <= 3; t++) e.update(bat(25.0f, -50), t * MIN);  // -2,5 % desde 1 %
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 0, e.soc());
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 0, e.update(InverterState(), 4 * MIN));  // sin tensión: no cambia
}

// Banco de 48 V (16S): misma curva por celda; 52,4 V en reposo = 40 % como 26,2 V en 8S.
void test_48v_bank_uses_16s_curve_and_full_voltage() {
  SocConfig c;
  c.cells = 16;
  SocEstimator e(c);
  TEST_ASSERT_FLOAT_WITHIN(0.5f, 40, e.update(bat(52.4f, 0), 0));
  // 28,4 V (llena en 8S) no es llena en 48 V; 56,8 V sí.
  for (uint32_t t = 1; t <= 6; t++) e.update(bat(28.4f * 2 - 0.1f, 1), t * MIN);
  TEST_ASSERT_FALSE(e.isFull());
  for (uint32_t t = 7; t <= 13; t++) e.update(bat(57.0f, 1), t * MIN);
  TEST_ASSERT_TRUE(e.isFull());
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 100, e.soc());
}

// Con BMS: el SOC del inversor manda; sin dato del inversor, sigue el estimador.
void test_inverter_source_uses_inverter_soc() {
  SocConfig c;
  c.source = SocSource::Inverter;
  SocEstimator e(c);
  InverterState s = bat(26.2f, 0);
  s.batterySocPct = 99;
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 99, e.update(s, 0));
  TEST_ASSERT_FLOAT_WITHIN(0.5f, 40, e.voltageSoc());
  s.batterySocPct = NAN;
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 99, e.update(s, MIN));  // parte del último valor y sigue contando
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_starts_from_voltage);
  RUN_TEST(test_restored_value_wins_over_voltage);
  RUN_TEST(test_counts_discharge);
  RUN_TEST(test_gap_is_capped);
  RUN_TEST(test_no_grid_small_load_still_discharges);
  RUN_TEST(test_full_detection_forces_100);
  RUN_TEST(test_high_voltage_with_big_charge_current_is_not_full);
  RUN_TEST(test_rest_converges_to_voltage);
  RUN_TEST(test_no_rest_correction_before_hold_time);
  RUN_TEST(test_clamped_and_nan_safe);
  RUN_TEST(test_48v_bank_uses_16s_curve_and_full_voltage);
  RUN_TEST(test_inverter_source_uses_inverter_soc);
  return UNITY_END();
}
