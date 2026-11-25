// Pruebas del núcleo en PC (pio test -e native). Solo código sin Arduino: lib/core y lib/sim.
#include <unity.h>

#include "BatterySoc.h"
#include "SimDriver.h"

void setUp() {}
void tearDown() {}

void test_soc_selftest() { TEST_ASSERT_TRUE(batterySocSelfTest()); }

void test_soc_by_voltage() {
  TEST_ASSERT_FLOAT_WITHIN(0.5f, 40, socLfp24(26.2f, 0));    // punto de calibración medido
  TEST_ASSERT_FLOAT_WITHIN(0.5f, 100, socLfp24(28.0f, 0));   // por encima de la tabla: 100 %
  TEST_ASSERT_FLOAT_WITHIN(0.5f, 0, socLfp24(18.0f, 0));     // por debajo: 0 %
  TEST_ASSERT_TRUE(socLfp24(26.6f, 0) > socLfp24(26.3f, 0));  // monótona
}

void test_soc_compensates_discharge_sag() {
  // Con 10 A de descarga la tensión cae ~0,2 V: debe dar lo mismo que en reposo.
  TEST_ASSERT_FLOAT_WITHIN(0.5f, socLfp24(26.4f, 0), socLfp24(26.2f, -10));
}

void test_sim_selftest() { TEST_ASSERT_TRUE(SimDriver::selfTest()); }

void test_sim_grid_returns_to_bypass() {
  SimDriver sim;
  InverterState s;
  sim.gridOn = true;
  sim.step(60);
  TEST_ASSERT_TRUE(sim.read(s));
  TEST_ASSERT_EQUAL(int(WorkMode::Bypass), int(s.mode));
  TEST_ASSERT_FLOAT_WITHIN(0.1f, 120, s.gridVoltageV);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_soc_selftest);
  RUN_TEST(test_soc_by_voltage);
  RUN_TEST(test_soc_compensates_discharge_sag);
  RUN_TEST(test_sim_selftest);
  RUN_TEST(test_sim_grid_returns_to_bypass);
  return UNITY_END();
}
