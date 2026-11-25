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

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_starts_from_voltage);
  RUN_TEST(test_restored_value_wins_over_voltage);
  RUN_TEST(test_counts_discharge);
  RUN_TEST(test_gap_is_capped);
  RUN_TEST(test_full_detection_forces_100);
  RUN_TEST(test_high_voltage_with_big_charge_current_is_not_full);
  RUN_TEST(test_rest_converges_to_voltage);
  RUN_TEST(test_no_rest_correction_before_hold_time);
  RUN_TEST(test_clamped_and_nan_safe);
  return UNITY_END();
}
