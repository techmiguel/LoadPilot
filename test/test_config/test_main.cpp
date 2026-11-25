// Pruebas de validación de configuración (plan §8).
#include <unity.h>

#include "ConfigValidate.h"
#include "Templates.h"

void setUp() {}
void tearDown() {}

void test_all_templates_are_valid() {
  TEST_ASSERT_NULL(validate(templates::essentialRationing("Nevera", Action::cycle(3600, 10800),
                                                          Action::cycle(3600, 18000), 40)));
  TEST_ASSERT_NULL(validate(templates::solarSurplus("Bomba", 800, 800, 60)));
  TEST_ASSERT_NULL(validate(templates::gridOnly("Horno")));
  TEST_ASSERT_NULL(validate(templates::scheduleIf("Patio", 22 * 60, 6 * 60, 50)));
  TEST_ASSERT_NULL(validate(SafetyConfig()));
}

void test_short_cycle_is_rejected() {
  RelayConfig c = templates::essentialRationing("Nevera", Action::cycle(60, 60), Action::cycle(3600, 18000), 40);
  TEST_ASSERT_NOT_NULL(validate(c));
}

void test_bad_conditions_are_rejected() {
  RelayConfig c = templates::gridOnly("Horno");
  c.rules[0].cond[0] = {Var::Soc, Op::Lt, 150, 5, 0};  // SOC imposible
  TEST_ASSERT_NOT_NULL(validate(c));
  c.rules[0].cond[0] = {Var::Soc, Op::Lt, 40, -1, 0};  // histéresis negativa
  TEST_ASSERT_NOT_NULL(validate(c));
  c.rules[0].cond[0] = {Var::Soc, Op::InWindow, 0, 60, 0};  // franja sobre algo que no es la hora
  TEST_ASSERT_NOT_NULL(validate(c));
  c.rules[0].cond[0] = {Var::TimeOfDay, Op::InWindow, 600, 600, 0};  // franja vacía
  TEST_ASSERT_NOT_NULL(validate(c));
  c.rules[0].cond[0] = {Var::Grid, Op::Lt, 1, 0, 0};  // "red < 1" no tiene sentido
  TEST_ASSERT_NOT_NULL(validate(c));
  c.rules[0].nCond = 0;  // regla sin condiciones
  TEST_ASSERT_NOT_NULL(validate(c));
}

void test_nameless_relay_and_bad_safety_are_rejected() {
  RelayConfig c = templates::gridOnly("");
  TEST_ASSERT_NOT_NULL(validate(c));
  SafetyConfig s;
  s.criticalSocPct = NAN;
  TEST_ASSERT_NOT_NULL(validate(s));
}

void test_first_bad_relay_is_reported() {
  RelayConfig cfgs[3] = {templates::gridOnly("A"), templates::gridOnly("B"), templates::gridOnly("C")};
  cfgs[1].defaultAction = Action::onFor(5);  // menos de 1 min
  int bad = 0;
  TEST_ASSERT_NOT_NULL(validate(cfgs, 3, bad));
  TEST_ASSERT_EQUAL(1, bad);
  cfgs[1].defaultAction = Action::off();
  TEST_ASSERT_NULL(validate(cfgs, 3, bad));
  TEST_ASSERT_EQUAL(-1, bad);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_all_templates_are_valid);
  RUN_TEST(test_short_cycle_is_rejected);
  RUN_TEST(test_bad_conditions_are_rejected);
  RUN_TEST(test_nameless_relay_and_bad_safety_are_rejected);
  RUN_TEST(test_first_bad_relay_is_reported);
  return UNITY_END();
}
