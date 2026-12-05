// Pruebas del motor de reglas y las plantillas (plan §4).
#include <unity.h>

#include "Rules.h"
#include "Templates.h"

void setUp() {}
void tearDown() {}

namespace {
constexpr uint32_t S = 1000, MIN = 60 * S, H = 60 * MIN;

SystemState state(bool grid, float soc, float pvW = 0, float loadW = 300, int16_t minute = -1) {
  SystemState s;
  s.inv.gridVoltageV = grid ? 120 : 0;
  s.inv.pvPowerW = pvW;
  s.inv.loadPowerW = loadW;
  s.socPct = soc;
  s.minuteOfDay = minute;
  return s;
}

void assertAction(const Action& expected, const Decision& d) {
  TEST_ASSERT_EQUAL(int(expected.type), int(d.action.type));
  TEST_ASSERT_EQUAL_UINT32(expected.onS, d.action.onS);
  TEST_ASSERT_EQUAL_UINT32(expected.offS, d.action.offS);
}

const Action NORMAL = Action::cycle(1 * 3600, 3 * 3600);
const Action AUSTERE = Action::cycle(1 * 3600, 5 * 3600);
}  // namespace

// El ejemplo del usuario: se va la luz -> rutina 1/3; SOC < 40 % -> 1/5; vuelve la luz -> encendido.
void test_fridge_scenario() {
  RelayConfig cfg = templates::essentialRationing("Nevera", NORMAL, AUSTERE, 40);
  RelayRules rr;
  uint32_t t = 0;
  assertAction(Action::on(), rr.evaluate(cfg, state(true, 90), true, t));

  t += S;  // se va la luz: hasta 30 s de confirmación sigue encendida
  assertAction(Action::on(), rr.evaluate(cfg, state(false, 90), true, t));
  t += 31 * S;
  Decision d = rr.evaluate(cfg, state(false, 90), true, t);
  assertAction(NORMAL, d);
  TEST_ASSERT_EQUAL(2, d.rule);

  t += 3 * H;  // SOC baja a 39 %: tras 60 s pasa a la rutina austera
  rr.evaluate(cfg, state(false, 39), true, t);
  t += 61 * S;
  d = rr.evaluate(cfg, state(false, 39), true, t);
  assertAction(AUSTERE, d);
  TEST_ASSERT_EQUAL(1, d.rule);

  t += 10 * MIN;  // 42 % está dentro de la histéresis (sale con > 45 %): sigue austera
  rr.evaluate(cfg, state(false, 42), true, t);
  t += 2 * MIN;
  assertAction(AUSTERE, rr.evaluate(cfg, state(false, 42), true, t));

  t += MIN;  // vuelve la luz
  rr.evaluate(cfg, state(true, 42), true, t);
  t += 31 * S;
  assertAction(Action::on(), rr.evaluate(cfg, state(true, 42), true, t));
}

void test_short_grid_flicker_is_ignored() {
  RelayConfig cfg = templates::essentialRationing("Nevera", NORMAL, AUSTERE, 40);
  RelayRules rr;
  rr.evaluate(cfg, state(true, 80), true, 0);
  rr.evaluate(cfg, state(false, 80), true, 1 * S);
  assertAction(Action::on(), rr.evaluate(cfg, state(false, 80), true, 10 * S));
  assertAction(Action::on(), rr.evaluate(cfg, state(true, 80), true, 11 * S));  // volvió antes de 30 s
  assertAction(Action::on(), rr.evaluate(cfg, state(true, 80), true, 60 * S));
}

void test_first_evaluation_needs_no_confirmation() {
  // Al arrancar el maestro en pleno apagón decide en el acto.
  RelayConfig cfg = templates::essentialRationing("Nevera", NORMAL, AUSTERE, 40);
  RelayRules rr;
  assertAction(AUSTERE, rr.evaluate(cfg, state(false, 30), false, 0));
}

void test_unknown_soc_does_not_trigger_low_soc_rule() {
  RelayConfig cfg = templates::essentialRationing("Nevera", NORMAL, AUSTERE, 40);
  RelayRules rr;
  assertAction(NORMAL, rr.evaluate(cfg, state(false, NAN), false, 0));
}

void test_solar_surplus_counts_own_load() {
  // 1500 W FV, 300 W de consumo: sobran 1200 W > 800 W -> enciende tras 120 s.
  RelayConfig cfg = templates::solarSurplus("Bomba", 800, 800, 60);
  RelayRules rr;
  assertAction(Action::off(), rr.evaluate(cfg, state(false, 80, 0, 300), false, 0));
  rr.evaluate(cfg, state(false, 80, 1500, 300), false, 1 * S);
  assertAction(Action::on(), rr.evaluate(cfg, state(false, 80, 1500, 300), false, 122 * S));
  // Ya encendida, el consumo sube a 1100 W: el excedente "real" sigue siendo 1200 W -> no oscila.
  assertAction(Action::on(), rr.evaluate(cfg, state(false, 80, 1500, 1100), true, 10 * MIN));
  // Se nubla: 700 W FV -> 700 - 1100 + 800 = 400 W < 600 W (800 - 200 de histéresis) -> apaga tras 120 s.
  rr.evaluate(cfg, state(false, 80, 700, 1100), true, 11 * MIN);
  assertAction(Action::off(), rr.evaluate(cfg, state(false, 80, 700, 1100), true, 14 * MIN));
}

void test_solar_surplus_respects_soc_minimum() {
  RelayConfig cfg = templates::solarSurplus("Bomba", 800, 800, 60);
  RelayRules rr;
  assertAction(Action::off(), rr.evaluate(cfg, state(false, 50, 3000, 300), false, 0));
}

void test_schedule_window_across_midnight_and_unknown_time() {
  RelayConfig cfg = templates::scheduleIf("Patio", 22 * 60, 6 * 60, 50);
  RelayRules a, b, c, d;
  assertAction(Action::on(), a.evaluate(cfg, state(false, 80, 0, 300, 23 * 60), false, 0));
  assertAction(Action::on(), b.evaluate(cfg, state(false, 80, 0, 300, 5 * 60), false, 0));
  assertAction(Action::off(), c.evaluate(cfg, state(false, 80, 0, 300, 12 * 60), false, 0));
  assertAction(Action::off(), d.evaluate(cfg, state(false, 80, 0, 300, -1), false, 0));  // sin hora: no
}

void test_grid_only() {
  RelayConfig cfg = templates::gridOnly("Horno");
  RelayRules rr;
  assertAction(Action::off(), rr.evaluate(cfg, state(false, 100), false, 0));
  RelayRules rr2;
  assertAction(Action::on(), rr2.evaluate(cfg, state(true, 10), false, 0));
}

// En apagón: se enciende 30 s después de irse la red y se apaga 10 min después de que vuelva.
void test_on_outage_turns_off_minutes_after_grid_returns() {
  RelayConfig cfg = templates::onOutage("Emergencia", 10 * 60);
  RelayRules rr;
  uint32_t t = 0;
  assertAction(Action::off(), rr.evaluate(cfg, state(true, 80), false, t));  // arranca con red: apagado
  t += 10 * S;
  assertAction(Action::off(), rr.evaluate(cfg, state(false, 80), false, t));  // parpadeo: aún no
  t += 30 * S;
  Decision d = rr.evaluate(cfg, state(false, 80), false, t);
  assertAction(Action::on(), d);
  t += 2 * H;
  rr.evaluate(cfg, state(false, 60), true, t);
  t += S;  // vuelve la red: sigue encendido y dice cuándo se apaga
  assertAction(Action::on(), rr.evaluate(cfg, state(true, 60), true, t));
  int8_t rule;
  uint32_t inS;
  t += 4 * MIN;
  assertAction(Action::on(), rr.evaluate(cfg, state(true, 60), true, t));
  TEST_ASSERT_TRUE(rr.nextChange(cfg, d.rule, t, rule, inS));
  TEST_ASSERT_EQUAL(cfg.nRules, rule);  // la acción por defecto (apagado)
  TEST_ASSERT_EQUAL_UINT32(6 * 60, inS);
  t += 6 * MIN;
  assertAction(Action::off(), rr.evaluate(cfg, state(true, 60), true, t));
  TEST_ASSERT_FALSE(rr.nextChange(cfg, -1, t, rule, inS));
}

void test_on_outage_stays_on_if_grid_drops_again() {
  RelayConfig cfg = templates::onOutage("Emergencia", 10 * 60);
  RelayRules rr;
  uint32_t t = 0;
  assertAction(Action::on(), rr.evaluate(cfg, state(false, 80), false, t));  // arranca sin red: encendido ya
  t += 5 * MIN;
  rr.evaluate(cfg, state(true, 80), true, t);  // vuelve 5 min...
  t += 5 * MIN;
  assertAction(Action::on(), rr.evaluate(cfg, state(false, 80), true, t));  // ...y se va otra vez
  t += 9 * MIN;
  assertAction(Action::on(), rr.evaluate(cfg, state(false, 80), true, t));
}

void test_first_matching_rule_wins_and_default_applies() {
  RelayConfig cfg;
  cfg.defaultAction = Action::onFor(600);
  cfg.nRules = 2;
  cfg.rules[0].nCond = 1;
  cfg.rules[0].cond[0] = {Var::Soc, Op::Lt, 20, 0, 0};
  cfg.rules[0].action = Action::off();
  cfg.rules[1].nCond = 1;
  cfg.rules[1].cond[0] = {Var::Soc, Op::Lt, 50, 0, 0};
  cfg.rules[1].action = Action::cycle(600, 600);
  RelayRules a, b, c;
  assertAction(Action::off(), a.evaluate(cfg, state(false, 10), false, 0));
  assertAction(Action::cycle(600, 600), b.evaluate(cfg, state(false, 30), false, 0));
  Decision d = c.evaluate(cfg, state(false, 80), false, 0);
  assertAction(Action::onFor(600), d);
  TEST_ASSERT_EQUAL(-1, d.rule);
}

// "Cuando se vaya la luz: 3 h apagado, 1 h encendido" (empezar por la fase apagada).
void test_off_first_starts_off_then_cycles() {
  RelayConfig cfg = templates::essentialRationing("Rele", NORMAL, AUSTERE, 40, 5, true);
  RelayRules rr;
  uint32_t t = 0;
  assertAction(Action::on(), rr.evaluate(cfg, state(true, 90), true, t));
  t += S;  // se va la luz
  rr.evaluate(cfg, state(false, 90), true, t);
  Decision d = rr.evaluate(cfg, state(false, 90), true, t + 31 * S);
  assertAction(Action::off(), d);  // primero apagado
  TEST_ASSERT_EQUAL(4, d.rule);
  assertAction(Action::off(), rr.evaluate(cfg, state(false, 90), false, t + 3 * H - S));
  d = rr.evaluate(cfg, state(false, 90), false, t + 3 * H);  // 3 h sin red: arranca la rutina (1 h encendido…)
  assertAction(NORMAL, d);
  TEST_ASSERT_EQUAL(3, d.rule);
  rr.evaluate(cfg, state(true, 90), true, t + 5 * H);  // vuelve la luz
  assertAction(Action::on(), rr.evaluate(cfg, state(true, 90), true, t + 5 * H + 31 * S));
}

void test_off_first_after_restart_mid_outage_waits_full_off_phase() {
  // Tras reiniciar el maestro no se sabe cuánto lleva el apagón: se espera la fase apagada entera.
  RelayConfig cfg = templates::essentialRationing("Rele", NORMAL, AUSTERE, 40, 5, true);
  RelayRules rr;
  assertAction(Action::off(), rr.evaluate(cfg, state(false, 80), true, 0));
  assertAction(Action::off(), rr.evaluate(cfg, state(false, 80), false, 2 * H));
  assertAction(NORMAL, rr.evaluate(cfg, state(false, 80), false, 3 * H));
}

void test_off_first_low_soc_uses_austere_off_phase() {
  RelayConfig cfg = templates::essentialRationing("Rele", NORMAL, AUSTERE, 40, 5, true);
  RelayRules rr;
  rr.evaluate(cfg, state(false, 30), false, 0);
  assertAction(Action::off(), rr.evaluate(cfg, state(false, 30), false, 4 * H));  // 4 h < 5 h de la austera
  assertAction(AUSTERE, rr.evaluate(cfg, state(false, 30), false, 5 * H));
}

// Sin red y SOC < 20 %: apagado hasta que vuelva la red o el SOC pase de 25 %.
void test_battery_cut_rations_until_empty() {
  RelayConfig cfg = templates::essentialRationing("Nevera", NORMAL, AUSTERE, 40, 5, false, 20);
  RelayRules rr;
  uint32_t t = 0;
  rr.evaluate(cfg, state(false, 30), true, t);
  assertAction(AUSTERE, rr.evaluate(cfg, state(false, 30), true, t += 61 * S));
  rr.evaluate(cfg, state(false, 19), true, t += S);
  Decision d = rr.evaluate(cfg, state(false, 19), true, t += 61 * S);
  assertAction(Action::off(), d);
  TEST_ASSERT_EQUAL(int(RuleStep::BatteryCut), int(cfg.rules[d.rule].step));
  rr.evaluate(cfg, state(false, 23), false, t += S);  // dentro de la histéresis: sigue apagado
  assertAction(Action::off(), rr.evaluate(cfg, state(false, 23), false, t += 2 * MIN));
  rr.evaluate(cfg, state(true, 19), false, t += S);  // vuelve la luz: encendido aunque la batería esté baja
  assertAction(Action::on(), rr.evaluate(cfg, state(true, 19), false, t += 31 * S));
}

// Horario de noche 19:00-07:00: sin red encendido mientras el SOC pase de 30 %; luego la rutina; el corte manda.
void test_night_schedule_keeps_on_above_soc() {
  templates::RationSchedule night{templates::SchedMode::On, 19 * 60, 7 * 60, 30};
  RelayConfig cfg = templates::essentialRationing("Nevera", NORMAL, AUSTERE, 40, 5, true, 20, night);
  TEST_ASSERT_EQUAL(7, cfg.nRules);
  RelayRules rr;
  uint32_t t = 0;
  rr.evaluate(cfg, state(false, 60, 0, 300, 23 * 60), true, t);
  Decision d = rr.evaluate(cfg, state(false, 60, 0, 300, 23 * 60), true, t += 31 * S);
  assertAction(Action::on(), d);
  TEST_ASSERT_EQUAL(int(RuleStep::Schedule), int(cfg.rules[d.rule].step));
  // De día, fuera de la franja: deja de mandar el horario (empieza la fase apagada de "primero apagado")
  assertAction(Action::off(), rr.evaluate(cfg, state(false, 60, 0, 300, 8 * 60), true, t += S));
  // De noche con SOC 28 %: ya no se mantiene encendido
  rr.evaluate(cfg, state(false, 28, 0, 300, 23 * 60), true, t += S);
  d = rr.evaluate(cfg, state(false, 28, 0, 300, 23 * 60), true, t += 61 * S);
  TEST_ASSERT_NOT_EQUAL(int(RuleStep::Schedule), int(cfg.rules[d.rule].step));
  // Sin hora conocida el horario no aplica
  RelayRules r2;
  r2.evaluate(cfg, state(false, 60), true, 0);
  d = r2.evaluate(cfg, state(false, 60), true, 31 * S);
  TEST_ASSERT_TRUE(d.rule < 0 || cfg.rules[d.rule].step != RuleStep::Schedule);
}

void test_schedule_off_mode() {
  templates::RationSchedule quiet{templates::SchedMode::Off, 1 * 60, 5 * 60, 30};
  RelayConfig cfg = templates::essentialRationing("Bomba", NORMAL, AUSTERE, 40, 5, false, 0, quiet);
  RelayRules rr;
  rr.evaluate(cfg, state(false, 90, 0, 300, 2 * 60), true, 0);
  assertAction(Action::off(), rr.evaluate(cfg, state(false, 90, 0, 300, 2 * 60), true, 31 * S));
  assertAction(NORMAL, rr.evaluate(cfg, state(false, 90, 0, 300, 6 * 60), true, 32 * S));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_fridge_scenario);
  RUN_TEST(test_short_grid_flicker_is_ignored);
  RUN_TEST(test_first_evaluation_needs_no_confirmation);
  RUN_TEST(test_unknown_soc_does_not_trigger_low_soc_rule);
  RUN_TEST(test_solar_surplus_counts_own_load);
  RUN_TEST(test_solar_surplus_respects_soc_minimum);
  RUN_TEST(test_schedule_window_across_midnight_and_unknown_time);
  RUN_TEST(test_grid_only);
  RUN_TEST(test_first_matching_rule_wins_and_default_applies);
  RUN_TEST(test_off_first_starts_off_then_cycles);
  RUN_TEST(test_off_first_after_restart_mid_outage_waits_full_off_phase);
  RUN_TEST(test_off_first_low_soc_uses_austere_off_phase);
  RUN_TEST(test_battery_cut_rations_until_empty);
  RUN_TEST(test_night_schedule_keeps_on_above_soc);
  RUN_TEST(test_schedule_off_mode);
  RUN_TEST(test_on_outage_turns_off_minutes_after_grid_returns);
  RUN_TEST(test_on_outage_stays_on_if_grid_drops_again);
  return UNITY_END();
}
