// Pruebas de la capa de seguridad, el reconciliador y un escenario completo (plan §4.3, §3.2).
#include <unity.h>

#include "Controller.h"
#include "SimDriver.h"
#include "SimRelay.h"
#include "Templates.h"

void setUp() {}
void tearDown() {}

namespace {
constexpr uint32_t S = 1000, MIN = 60 * S, H = 60 * MIN;

SystemState soc(float pct) {
  SystemState s;
  s.inv.gridVoltageV = 0;
  s.socPct = pct;
  return s;
}
RelayConfig fixed(Action a, bool essential = false, float watts = 100) {
  RelayConfig c;
  c.defaultAction = a;
  c.essential = essential;
  c.nominalW = watts;
  return c;
}
Decision want(Action a) { return {a, -1}; }
}  // namespace

// ---------- Seguridad ----------

void test_battery_protection_spares_essentials_and_has_hysteresis() {
  RelayConfig cfg[2] = {fixed(Action::on(), true), fixed(Action::on(), false)};
  Decision in[2] = {want(Action::on()), want(Action::on())};
  Command out[2];
  SafetyConfig sc;
  sc.staggerS = 0;
  Safety safety(sc);
  safety.apply(cfg, 2, in, soc(50), 0, out);
  TEST_ASSERT_TRUE(energized(out[1].action));
  safety.apply(cfg, 2, in, soc(19), 1 * S, out);
  TEST_ASSERT_TRUE(energized(out[0].action));  // esencial: sigue
  TEST_ASSERT_FALSE(energized(out[1].action));
  TEST_ASSERT_EQUAL(int(Reason::BatteryProtection), int(out[1].reason));
  safety.apply(cfg, 2, in, soc(23), 2 * S, out);  // dentro de la histéresis (libera con > 25 %)
  TEST_ASSERT_FALSE(energized(out[1].action));
  safety.apply(cfg, 2, in, soc(26), 3 * S, out);
  TEST_ASSERT_TRUE(energized(out[1].action));
}

void test_min_off_time_delays_restart() {
  RelayConfig cfg[1] = {fixed(Action::on())};
  cfg[0].minOffS = 180;
  Command out[1];
  Safety safety;
  Decision on[1] = {want(Action::on())}, off[1] = {want(Action::off())};
  safety.apply(cfg, 1, on, soc(80), 0, out);
  safety.apply(cfg, 1, off, soc(80), 10 * S, out);
  safety.apply(cfg, 1, on, soc(80), 60 * S, out);  // solo 50 s apagado
  TEST_ASSERT_EQUAL(int(Reason::MinOffTime), int(out[0].reason));
  TEST_ASSERT_FALSE(energized(out[0].action));
  safety.apply(cfg, 1, on, soc(80), 200 * S, out);  // 190 s apagado
  TEST_ASSERT_TRUE(energized(out[0].action));
}

void test_min_on_time_holds_but_battery_protection_overrides() {
  RelayConfig cfg[1] = {fixed(Action::on())};
  cfg[0].minOnS = 600;
  Command out[1];
  Safety safety;
  Decision on[1] = {want(Action::on())}, off[1] = {want(Action::off())};
  safety.apply(cfg, 1, on, soc(80), 0, out);
  safety.apply(cfg, 1, off, soc(80), 60 * S, out);
  TEST_ASSERT_EQUAL(int(Reason::MinOnTime), int(out[0].reason));
  TEST_ASSERT_TRUE(energized(out[0].action));
  safety.apply(cfg, 1, off, soc(10), 61 * S, out);  // batería crítica: apaga ya
  TEST_ASSERT_FALSE(energized(out[0].action));
}

void test_staggered_start_and_power_limit() {
  RelayConfig cfg[3] = {fixed(Action::on(), false, 1500), fixed(Action::on(), false, 1000),
                        fixed(Action::on(), false, 1000)};
  Decision in[3] = {want(Action::on()), want(Action::on()), want(Action::on())};
  Command out[3];
  Safety safety;  // escalonado 10 s, límite 3000 W
  safety.apply(cfg, 3, in, soc(80), 0, out);
  TEST_ASSERT_TRUE(energized(out[0].action));
  TEST_ASSERT_EQUAL(int(Reason::Stagger), int(out[1].reason));
  TEST_ASSERT_EQUAL(int(Reason::Stagger), int(out[2].reason));
  safety.apply(cfg, 3, in, soc(80), 11 * S, out);
  TEST_ASSERT_TRUE(energized(out[1].action));
  safety.apply(cfg, 3, in, soc(80), 22 * S, out);  // 1500 + 1000 + 1000 > 3000
  TEST_ASSERT_EQUAL(int(Reason::PowerLimit), int(out[2].reason));
}

// ---------- Reconciliador ----------

void test_sends_only_on_change() {
  SimRelay link;
  Reconciler rec;
  Action a[1] = {Action::cycle(3600, 10800)};
  for (uint32_t t = 0; t < 10 * MIN; t += 5 * S) rec.tick(link, 1, a, t);
  TEST_ASSERT_EQUAL_UINT32(1, link.applyCount[0]);  // reenviar la rutina la reiniciaría
  a[0] = Action::on();
  rec.tick(link, 1, a, 11 * MIN);
  TEST_ASSERT_EQUAL_UINT32(2, link.applyCount[0]);
}

void test_retries_with_backoff_when_offline() {
  SimRelay link;
  link.online[0] = false;
  Reconciler rec;
  Action a[1] = {Action::on()};
  rec.tick(link, 1, a, 0);
  TEST_ASSERT_FALSE(rec.isReachable(0));
  link.online[0] = true;
  rec.tick(link, 1, a, 2 * S);  // aún dentro de la espera (5 s)
  TEST_ASSERT_EQUAL_UINT32(0, link.applyCount[0]);
  rec.tick(link, 1, a, 6 * S);
  TEST_ASSERT_EQUAL_UINT32(1, link.applyCount[0]);
  TEST_ASSERT_TRUE(rec.isReachable(0));
}

void test_manual_override_is_respected_then_expires() {
  SimRelay link;
  ReconcilerConfig rc;
  rc.overrideS = 3600;
  Reconciler rec(rc);
  Action a[1] = {Action::off()};
  rec.tick(link, 1, a, 0);
  link.running[0] = Action::on();  // alguien lo enciende desde la web del relé
  rec.tick(link, 1, a, 31 * S);    // siguiente consulta: lo detecta
  TEST_ASSERT_TRUE(rec.isManual(0));
  TEST_ASSERT_TRUE(rec.isEnergized(0));
  rec.tick(link, 1, a, 30 * MIN);
  TEST_ASSERT_EQUAL(int(ActionType::On), int(link.running[0].type));  // respetado
  rec.tick(link, 1, a, 31 * S + H);
  TEST_ASSERT_FALSE(rec.isManual(0));
  TEST_ASSERT_EQUAL(int(ActionType::Off), int(link.running[0].type));  // el maestro retoma
}

void test_relay_reboot_is_not_manual_and_intention_is_resent() {
  SimRelay link;
  Reconciler rec;
  Action a[1] = {Action::on()};
  rec.tick(link, 1, a, 0);
  TEST_ASSERT_EQUAL_UINT32(1, link.applyCount[0]);
  link.running[0] = Action::off();  // corte de luz en el relé: arranca apagado
  link.rebooted[0] = true;
  rec.tick(link, 1, a, 31 * S);
  TEST_ASSERT_FALSE(rec.isManual(0));
  TEST_ASSERT_EQUAL_UINT32(2, link.applyCount[0]);  // reenviado en el mismo paso
  TEST_ASSERT_EQUAL(int(ActionType::On), int(link.running[0].type));
}

void test_expired_on_for_is_not_manual() {
  SimRelay link;
  Reconciler rec;
  Action a[1] = {Action::onFor(600)};
  rec.tick(link, 1, a, 0);
  link.running[0] = Action::onFor(570);  // el relé informa del tiempo restante, no del original
  rec.tick(link, 1, a, 31 * S);
  TEST_ASSERT_FALSE(rec.isManual(0));
  link.running[0] = Action::off();  // el temporizador del relé terminó
  rec.tick(link, 1, a, 62 * S);
  TEST_ASSERT_FALSE(rec.isManual(0));
}

// ---------- Escenario completo ----------

// Apagón de 6 h de noche con la nevera y una bomba solar, y vuelta de la red.
void test_scenario_night_outage() {
  SimDriver inv;
  inv.gridOn = false;
  inv.loadW = 400;
  inv.socPct = 60;
  SimRelay link;
  RelayConfig cfg[2] = {
      templates::essentialRationing("Nevera", Action::cycle(3600, 10800), Action::cycle(3600, 18000), 40),
      templates::solarSurplus("Bomba", 800, 800, 60)};
  Controller ctl(link);
  ctl.setRelays(cfg, 2);

  bool sawAustere = false;
  for (uint32_t t = 0; t <= 8 * H; t += 5 * S) {
    if (t == 6 * H) inv.gridOn = true;
    inv.step(5);
    SystemState s;
    inv.read(s.inv);
    s.socPct = inv.socPct;
    ctl.tick(s, t);
    if (link.running[0] == Action::cycle(3600, 18000)) sawAustere = true;
    TEST_ASSERT_EQUAL(int(ActionType::Off), int(link.running[1].type));  // de noche la bomba no arranca
  }
  TEST_ASSERT_TRUE(sawAustere);                                      // el SOC cruzó el 40 %
  TEST_ASSERT_EQUAL(int(ActionType::On), int(link.running[0].type));  // volvió la red: encendida
  TEST_ASSERT_EQUAL_UINT32(3, link.applyCount[0]);                   // normal, austera, encendida: sin repeticiones
}

// ---------- Garantía: al volver la red, el relé se enciende ----------

namespace {
SystemState gridState(bool grid, float soc = 80, int8_t flag = -1, float volts = -1) {
  SystemState s;
  s.inv.gridVoltageV = volts >= 0 ? volts : (grid ? 120 : 0);
  s.inv.gridFlag = flag;
  s.socPct = soc;
  return s;
}
const Action NORMAL = Action::cycle(3600, 10800), AUSTERE = Action::cycle(3600, 18000);
}  // namespace

void test_grid_return_beats_forced_off() {
  SimRelay link;
  RelayConfig cfg[1] = {templates::essentialRationing("Rele 1", NORMAL, AUSTERE, 40, 5, true)};
  Controller ctl(link);
  ctl.setRelays(cfg, 1);
  uint32_t t = 0;
  for (; t <= 10 * MIN; t += 5 * S) ctl.tick(gridState(false), t);  // apagón
  ctl.force(0, Action::off(), 2 * 3600, t);                        // el usuario lo apaga por Telegram
  for (; t <= 20 * MIN; t += 5 * S) ctl.tick(gridState(false), t);
  TEST_ASSERT_EQUAL(int(ActionType::Off), int(link.running[0].type));
  uint32_t back = t;
  for (; t <= back + 2 * MIN; t += 5 * S) ctl.tick(gridState(true), t);  // vuelve la luz
  TEST_ASSERT_FALSE(ctl.isForced(0));
  TEST_ASSERT_EQUAL(int(ActionType::On), int(link.running[0].type));
  TEST_ASSERT_EQUAL(1, ctl.grid());
}

// Sin datos del inversor (ADR 0006) las reglas no tocan nada, pero Encender/Apagar a mano sí llega al relé,
// respetando el tiempo mínimo apagado (protección del motor). Visto en placa: "Encender" no hacía nada.
void test_frozen_passes_manual_orders_only() {
  SimRelay link;
  RelayConfig cfg[1] = {fixed(Action::off())};
  cfg[0].minOffS = 120;
  Controller ctl(link);
  ctl.setRelays(cfg, 1);
  uint32_t t = 0;
  for (; t <= 1 * MIN; t += 5 * S) ctl.tickFrozen(t);  // sin datos: lo que ejecuta el relé se queda
  TEST_ASSERT_EQUAL(int(ActionType::Off), int(link.running[0].type));
  ctl.force(0, Action::on(), 2 * 3600, t);
  for (uint32_t end = t + 10 * S; t <= end; t += 5 * S) ctl.tickFrozen(t);
  TEST_ASSERT_EQUAL(int(ActionType::On), int(link.running[0].type));  // adoptado hace "24 días": sin espera
  ctl.force(0, Action::off(), 2 * 3600, t);
  for (uint32_t end = t + 10 * S; t <= end; t += 5 * S) ctl.tickFrozen(t);
  TEST_ASSERT_EQUAL(int(ActionType::Off), int(link.running[0].type));
  ctl.force(0, Action::on(), 2 * 3600, t);
  for (uint32_t end = t + 60 * S; t <= end; t += 5 * S) ctl.tickFrozen(t);
  TEST_ASSERT_EQUAL(int(ActionType::Off), int(link.running[0].type));  // aún dentro de los 120 s apagado
  TEST_ASSERT_EQUAL(int(Reason::MinOffTime), int(ctl.command(0).reason));
  for (uint32_t end = t + 90 * S; t <= end; t += 5 * S) ctl.tickFrozen(t);
  TEST_ASSERT_EQUAL(int(ActionType::On), int(link.running[0].type));
  ctl.force(0, Action::on(), 0, t);  // se libera: sin datos, el relé sigue como está
  for (uint32_t end = t + 1 * MIN; t <= end; t += 5 * S) ctl.tickFrozen(t);
  TEST_ASSERT_EQUAL(int(ActionType::On), int(link.running[0].type));
}

void test_grid_return_beats_manual_change() {
  SimRelay link;
  RelayConfig cfg[1] = {templates::essentialRationing("Rele 1", NORMAL, AUSTERE, 40)};
  Controller ctl(link);
  ctl.setRelays(cfg, 1);
  uint32_t t = 0;
  for (; t <= 2 * MIN; t += 5 * S) ctl.tick(gridState(false), t);
  link.running[0] = Action::off();  // alguien lo apaga desde la web del relé
  for (; t <= 4 * MIN; t += 5 * S) ctl.tick(gridState(false), t);
  TEST_ASSERT_TRUE(ctl.reconciler().isManual(0));
  uint32_t back = t;
  for (; t <= back + 2 * MIN; t += 5 * S) ctl.tick(gridState(true), t);
  TEST_ASSERT_FALSE(ctl.reconciler().isManual(0));
  TEST_ASSERT_EQUAL(int(ActionType::On), int(link.running[0].type));
}

void test_grid_detected_by_inverter_flag_when_voltage_reads_zero() {
  // Si el registro de tensión de red no la mostrara, basta con el bit de "red activa" del inversor.
  SimRelay link;
  RelayConfig cfg[1] = {templates::essentialRationing("Rele 1", NORMAL, AUSTERE, 40, 5, true)};
  Controller ctl(link);
  ctl.setRelays(cfg, 1);
  uint32_t t = 0;
  for (; t <= 5 * MIN; t += 5 * S) ctl.tick(gridState(false, 80, 0, 0), t);
  TEST_ASSERT_EQUAL(int(ActionType::Off), int(link.running[0].type));
  uint32_t back = t;
  for (; t <= back + 2 * MIN; t += 5 * S) ctl.tick(gridState(true, 80, 1, 0), t);
  TEST_ASSERT_EQUAL(int(ActionType::On), int(link.running[0].type));
}

void test_flag_alone_ignored_while_battery_discharges() {
  // Un bit de "red" con la batería descargándose a -8 A no cuenta: evita encender toda la noche por un falso positivo.
  SystemState s = gridState(false, 80, 1, 0);
  s.inv.batteryCurrentA = -8;
  TEST_ASSERT_FALSE(s.gridPresent());
  s.inv.batteryCurrentA = 3;  // cargando: coherente con que haya red
  TEST_ASSERT_TRUE(s.gridPresent());
  s.inv.gridFlag = 0;
  s.inv.gridVoltageV = 121;  // la tensión siempre basta
  s.inv.batteryCurrentA = -8;
  TEST_ASSERT_TRUE(s.gridPresent());
}

void test_short_grid_flicker_keeps_overrides() {
  SimRelay link;
  RelayConfig cfg[1] = {templates::gridOnly("Horno")};
  Controller ctl(link);
  ctl.setRelays(cfg, 1);
  ctl.tick(gridState(true), 0);
  ctl.force(0, Action::off(), 3600, 0);
  ctl.tick(gridState(false), 5 * S);  // parpadeo de 10 s
  ctl.tick(gridState(true), 15 * S);
  ctl.tick(gridState(true), 60 * S);
  TEST_ASSERT_TRUE(ctl.isForced(0));
  TEST_ASSERT_EQUAL(1, ctl.grid());  // el parpadeo no cambió el estado confirmado
}

// ---------- Estado actual de cada relé (pantalla principal) ----------

void test_advance_phase() {
  bool on = true;
  uint32_t left = 100;
  advancePhase(3600, 10800, on, left, 50);
  TEST_ASSERT_TRUE(on);
  TEST_ASSERT_EQUAL_UINT32(50, left);
  advancePhase(3600, 10800, on, left, 50 + 3605);  // acaba la fase encendida y 3605 s del periodo siguiente
  TEST_ASSERT_FALSE(on);
  TEST_ASSERT_EQUAL_UINT32(10800 - 3605, left);
}

void test_off_first_reports_stage_and_time_left() {
  // Casa: al irse la luz, 3 h apagado y después rutina 1 h / 3 h (que empieza encendida).
  SimRelay link;
  RelayConfig cfg[1] = {templates::essentialRationing("Rele 1", NORMAL, AUSTERE, 40, 5, true)};
  SafetyConfig sc;
  sc.staggerS = 0;
  Controller ctl(link, sc);
  ctl.setRelays(cfg, 1);
  uint32_t t = 0;
  for (; t <= MIN; t += 5 * S) ctl.tick(gridState(true), t);
  uint32_t cut = t;
  for (; t <= cut + H; t += 5 * S) ctl.tick(gridState(false), t);
  TEST_ASSERT_EQUAL(int(ActionType::Off), int(ctl.command(0).action.type));
  int8_t rule;
  Action next;
  uint32_t in;
  TEST_ASSERT_TRUE(ctl.nextChange(0, t, rule, next, in));  // la rutina empieza cuando se cumplan 3 h sin luz
  TEST_ASSERT_EQUAL(int(ActionType::Cycle), int(next.type));
  TEST_ASSERT_UINT32_WITHIN(10, 2 * 3600, in);
  bool on;
  uint32_t left;
  TEST_ASSERT_FALSE(ctl.reconciler().phase(0, t, on, left));  // apagado: sin fase

  for (; t <= cut + 3 * H + 30 * MIN; t += 5 * S) ctl.tick(gridState(false), t);
  TEST_ASSERT_EQUAL(int(ActionType::Cycle), int(ctl.command(0).action.type));
  TEST_ASSERT_FALSE(ctl.nextChange(0, t, rule, next, in));
  TEST_ASSERT_TRUE(ctl.reconciler().phase(0, t, on, left));
  TEST_ASSERT_TRUE(on);  // 30 min dentro de la hora encendida
  TEST_ASSERT_UINT32_WITHIN(10, 30 * 60, left);
  for (; t <= cut + 4 * H + 40 * MIN; t += 5 * S) ctl.tick(gridState(false), t);
  TEST_ASSERT_TRUE(ctl.reconciler().phase(0, t, on, left));
  TEST_ASSERT_FALSE(on);  // ya en las 3 h apagado
  TEST_ASSERT_UINT32_WITHIN(10, 3 * 3600 - 40 * 60, left);
}

void test_phase_reported_by_relay_wins() {
  struct Reporting : SimRelay {
    bool status(uint8_t i, RelayStatus& out) override {
      if (!SimRelay::status(i, out)) return false;
      out.on = false;  // el relé dice: fase apagada, faltan 500 s
      out.leftS = 500;
      return true;
    }
  } link;
  RelayConfig cfg[1] = {fixed(NORMAL)};
  SafetyConfig sc;
  sc.staggerS = 0;
  Controller ctl(link, sc);
  ctl.setRelays(cfg, 1);
  ctl.tick(soc(80), 0);       // envía la rutina (empezaría encendida)
  ctl.tick(soc(80), 31 * S);  // consulta el relé
  bool on;
  uint32_t left;
  TEST_ASSERT_TRUE(ctl.reconciler().phase(0, 41 * S, on, left));
  TEST_ASSERT_FALSE(on);
  TEST_ASSERT_EQUAL_UINT32(490, left);
}

// ---------- Reinicio del maestro ----------

// Rutina 60/180 que lleva 100 min apagada: tras reiniciar el maestro, sigue por el minuto 100 (no se reenvía).
void test_master_restart_keeps_cycle_phase() {
  struct Reporting : SimRelay {
    bool status(uint8_t i, RelayStatus& out) override {
      if (!SimRelay::status(i, out)) return false;
      out.on = false;
      out.leftS = 80 * 60;  // 180 - 100 min
      return true;
    }
  } link;
  link.running[0] = NORMAL;
  RelayConfig cfg[2] = {fixed(NORMAL), fixed(NORMAL)};
  link.running[1] = NORMAL;
  Controller ctl(link);  // escalonado de 10 s: no debe apagar el segundo
  ctl.setRelays(cfg, 2);
  for (uint32_t t = 0; t <= 2 * MIN; t += 5 * S) ctl.tick(soc(80), t);
  TEST_ASSERT_EQUAL_UINT32(0, link.applyCount[0]);
  TEST_ASSERT_EQUAL_UINT32(0, link.applyCount[1]);
  bool on;
  uint32_t left;
  TEST_ASSERT_TRUE(ctl.reconciler().phase(0, 2 * MIN, on, left));
  TEST_ASSERT_FALSE(on);
  TEST_ASSERT_EQUAL_UINT32(80 * 60, left);  // lo último que dijo el relé (consulta a los 2 min)
}

// Sin oír al relé no se le ordena nada: en cuanto contesta, si ya hace lo que toca, se adopta.
void test_master_restart_waits_for_relay_before_sending() {
  SimRelay link;
  link.online[0] = false;
  link.running[0] = NORMAL;
  RelayConfig cfg[1] = {fixed(NORMAL)};
  Controller ctl(link);
  ctl.setRelays(cfg, 1);
  for (uint32_t t = 0; t <= MIN; t += 5 * S) ctl.tick(soc(80), t);
  link.online[0] = true;
  ctl.pollNow(0);  // se anuncia por ESP-NOW
  ctl.tick(soc(80), MIN + 5 * S);
  TEST_ASSERT_EQUAL_UINT32(0, link.applyCount[0]);
  cfg[0].defaultAction = Action::on();  // y si toca otra cosa, se envía
  ctl.tick(soc(80), MIN + 10 * S);
  TEST_ASSERT_EQUAL_UINT32(1, link.applyCount[0]);
}

// "Solo en corte de red", 10 min tras volver: el maestro se reinicia con la red ya de vuelta y el relé encendido.
// Sigue encendido su espera de salida, no se apaga en el acto.
void test_master_restart_keeps_outage_rule() {
  SimRelay link;
  link.running[0] = Action::on();
  RelayConfig cfg[1] = {templates::onOutage("Luces", 600)};
  SafetyConfig sc;
  sc.staggerS = 0;
  Controller ctl(link, sc);
  ctl.setRelays(cfg, 1);
  uint32_t t = 0;
  for (; t <= 5 * MIN; t += 5 * S) ctl.tick(gridState(true), t);
  TEST_ASSERT_EQUAL(int(ActionType::On), int(link.running[0].type));
  for (; t <= 11 * MIN; t += 5 * S) ctl.tick(gridState(true), t);
  TEST_ASSERT_EQUAL(int(ActionType::Off), int(link.running[0].type));
}

// Lo forzado a mano se guarda y se recupera tras reiniciar (la app lo pasa por la memoria RTC).
void test_held_state_survives_restart() {
  SimRelay link;
  RelayConfig cfg[2] = {fixed(Action::off()), fixed(Action::off())};
  Controller a(link);
  a.setRelays(cfg, 2);
  a.force(0, Action::on(), 7200, 0);
  a.setAuto(1, false, 0);
  Controller::Held h0 = a.held(0, 100 * MIN), h1 = a.held(1, 0);
  TEST_ASSERT_EQUAL_UINT8(1, h0.mode);
  TEST_ASSERT_EQUAL_UINT8(2, h1.mode);
  Controller b(link);
  b.setRelays(cfg, 2);
  b.restore(0, h0, 0);
  b.restore(1, h1, 0);
  TEST_ASSERT_TRUE(b.forcedOn(0));
  TEST_ASSERT_UINT32_WITHIN(2, 7200 - 100 * 60, b.forcedLeftS(0, 0));
  TEST_ASSERT_FALSE(b.isAuto(1));
  TEST_ASSERT_TRUE(b.isAuto(0));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_advance_phase);
  RUN_TEST(test_off_first_reports_stage_and_time_left);
  RUN_TEST(test_phase_reported_by_relay_wins);
  RUN_TEST(test_battery_protection_spares_essentials_and_has_hysteresis);
  RUN_TEST(test_min_off_time_delays_restart);
  RUN_TEST(test_min_on_time_holds_but_battery_protection_overrides);
  RUN_TEST(test_staggered_start_and_power_limit);
  RUN_TEST(test_sends_only_on_change);
  RUN_TEST(test_retries_with_backoff_when_offline);
  RUN_TEST(test_manual_override_is_respected_then_expires);
  RUN_TEST(test_expired_on_for_is_not_manual);
  RUN_TEST(test_relay_reboot_is_not_manual_and_intention_is_resent);
  RUN_TEST(test_scenario_night_outage);
  RUN_TEST(test_grid_return_beats_forced_off);
  RUN_TEST(test_grid_return_beats_manual_change);
  RUN_TEST(test_grid_detected_by_inverter_flag_when_voltage_reads_zero);
  RUN_TEST(test_flag_alone_ignored_while_battery_discharges);
  RUN_TEST(test_short_grid_flicker_keeps_overrides);
  RUN_TEST(test_master_restart_keeps_cycle_phase);
  RUN_TEST(test_master_restart_waits_for_relay_before_sending);
  RUN_TEST(test_master_restart_keeps_outage_rule);
  RUN_TEST(test_held_state_survives_restart);
  RUN_TEST(test_frozen_passes_manual_orders_only);
  return UNITY_END();
}
