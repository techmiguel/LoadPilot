// Pruebas de la configuración JSON versionada (plan §8).
#include <string.h>
#include <unity.h>

#include "ConfigCodec.h"

void setUp() {}
void tearDown() {}

namespace {
const char* HOME = R"({"schema":1,"dryRun":false,"batteryAh":100,
  "safety":{"criticalSoc":25,"maxTotalW":2500},
  "relays":[{"name":"Nevera","host":"192.168.159.251","template":"essential","nominalW":150,
             "normal":{"on":3600,"off":10800},"austere":{"on":3600,"off":18000},"socLow":40,"hyst":5},
            {"name":"Bomba","host":"10.0.0.2","template":"solar","nominalW":800,"surplusW":900,"socMin":70}]})";

const char* decode(const char* json, AppConfig& cfg, RelayConfig* built) {
  return decodeConfig(json, strlen(json), cfg, built);
}
}  // namespace

void test_decodes_home_config() {
  AppConfig cfg;
  RelayConfig built[MAX_RELAYS];
  TEST_ASSERT_NULL(decode(HOME, cfg, built));
  TEST_ASSERT_FALSE(cfg.dryRun);
  TEST_ASSERT_EQUAL(2, cfg.nRelays);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 25, cfg.safety.criticalSocPct);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 5, cfg.safety.criticalHystPct);  // ausente: valor por defecto
  TEST_ASSERT_EQUAL_STRING("192.168.159.251", cfg.relays[0].host);
  TEST_ASSERT_EQUAL(int(Template::Essential), int(cfg.relays[0].tpl));
  TEST_ASSERT_TRUE(built[0].essential);
  TEST_ASSERT_EQUAL(3, built[0].nRules);
  TEST_ASSERT_TRUE(built[0].rules[1].action == Action::cycle(3600, 18000));
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 900, built[1].rules[0].cond[0].value);
}

void test_round_trip() {
  AppConfig a, b;
  RelayConfig built[MAX_RELAYS];
  TEST_ASSERT_NULL(decode(HOME, a, built));
  char buf[2048];
  size_t n = encodeConfig(a, buf, sizeof buf);
  TEST_ASSERT_TRUE(n > 0);
  TEST_ASSERT_NULL(decodeConfig(buf, n, b, built));
  TEST_ASSERT_EQUAL(a.nRelays, b.nRelays);
  TEST_ASSERT_EQUAL_STRING(a.relays[1].name, b.relays[1].name);
  TEST_ASSERT_TRUE(a.relays[0].austere == b.relays[0].austere);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, a.relays[1].surplusW, b.relays[1].surplusW);
}

void test_invalid_config_is_rejected_whole() {
  AppConfig cfg;
  RelayConfig built[MAX_RELAYS];
  TEST_ASSERT_NULL(decode(HOME, cfg, built));
  // Segundo relé con una rutina de 1 min: se rechaza todo y la configuración anterior queda intacta.
  const char* bad = R"({"schema":1,"dryRun":true,"relays":[
    {"name":"A","host":"h","template":"gridOnly"},
    {"name":"B","host":"h","template":"essential","normal":{"on":60,"off":60}}]})";
  TEST_ASSERT_NOT_NULL(decode(bad, cfg, built));
  TEST_ASSERT_FALSE(cfg.dryRun);
  TEST_ASSERT_EQUAL(2, cfg.nRelays);
  TEST_ASSERT_EQUAL_STRING("Nevera", cfg.relays[0].name);
}

void test_rejects_unknown_schema_template_and_garbage() {
  AppConfig cfg;
  RelayConfig built[MAX_RELAYS];
  TEST_ASSERT_NOT_NULL(decode(R"({"schema":2,"relays":[]})", cfg, built));
  TEST_ASSERT_NOT_NULL(decode(R"({"schema":1,"relays":[{"name":"A","host":"h","template":"magia"}]})", cfg, built));
  TEST_ASSERT_NOT_NULL(decode(R"({"schema":1,"relays":[{"name":"A","template":"gridOnly"}]})", cfg, built));
  TEST_ASSERT_NOT_NULL(decode("{esto no es json", cfg, built));
}

void test_defaults_to_dry_run() {
  AppConfig cfg;
  RelayConfig built[MAX_RELAYS];
  TEST_ASSERT_TRUE(cfg.dryRun);
  TEST_ASSERT_NULL(decode(R"({"schema":1,"relays":[]})", cfg, built));
  TEST_ASSERT_TRUE(cfg.dryRun);  // si no se indica, modo observación
  TEST_ASSERT_FALSE(cfg.solar);   // y sin paneles
}

void test_solar_round_trip() {
  AppConfig a, b;
  RelayConfig built[MAX_RELAYS];
  TEST_ASSERT_NULL(decode(R"({"schema":1,"solar":true,"relays":[]})", a, built));
  TEST_ASSERT_TRUE(a.solar);
  char buf[512];
  size_t n = encodeConfig(a, buf, sizeof buf);
  TEST_ASSERT_NULL(decodeConfig(buf, n, b, built));
  TEST_ASSERT_TRUE(b.solar);
}

// JSON tal cual lo genera la página web del maestro (web_ui.html) con las cinco plantillas.
void test_accepts_web_ui_output() {
  const char* fromUi =
      R"({"schema":1,"dryRun":true,"batteryAh":100,"safety":{"criticalSoc":20,"criticalHyst":5,"staggerS":10,"maxTotalW":3000},"relays":[)"
      R"({"name":"Rele 1","host":"smartrele-5c7450.local","nominalW":150,"template":"solar","surplusW":800,"socMin":60,"minOnS":1200},)"
      R"({"name":"Nevera","host":"10.0.0.5","nominalW":150,"template":"essential","normal":{"type":"cycle","on":3600,"off":10800},"austere":{"type":"cycle","on":3600,"off":18000},"socLow":40,"hyst":5},)"
      R"({"name":"Patio","host":"10.0.0.6","nominalW":0,"template":"schedule","startMin":1140,"endMin":1380,"socMin":50},)"
      R"({"name":"Bomba","host":"10.0.0.7","nominalW":0,"template":"fixed","fixed":{"type":"off"},"essential":false},)"
      R"({"name":"Horno","host":"10.0.0.8","nominalW":0,"template":"gridOnly"}]})";
  AppConfig cfg;
  RelayConfig built[MAX_RELAYS];
  TEST_ASSERT_NULL(decode(fromUi, cfg, built));
  TEST_ASSERT_EQUAL(5, cfg.nRelays);
  TEST_ASSERT_EQUAL(int(Template::Solar), int(cfg.relays[0].tpl));
  TEST_ASSERT_TRUE(built[1].rules[1].action == Action::cycle(3600, 18000));
  TEST_ASSERT_EQUAL(1140, cfg.relays[2].startMin);
  TEST_ASSERT_TRUE(built[3].defaultAction == Action::off());
}

void test_outage_and_open_relay_round_trip() {
  const char* json = R"({"schema":1,"relays":[{"name":"Luz","host":"smartrele-cc0005","open":true,
    "template":"outage","offAfterMin":15}]})";
  AppConfig a, b;
  RelayConfig built[MAX_RELAYS];
  TEST_ASSERT_NULL(decode(json, a, built));
  TEST_ASSERT_EQUAL(int(Template::Outage), int(a.relays[0].tpl));
  TEST_ASSERT_TRUE(a.relays[0].open);
  TEST_ASSERT_FLOAT_WITHIN(0.5f, 900, built[0].rules[0].cond[0].value2);
  char buf[512];
  size_t n = encodeConfig(a, buf, sizeof buf);
  TEST_ASSERT_NULL(decodeConfig(buf, n, b, built));
  TEST_ASSERT_TRUE(b.relays[0].open);
  TEST_ASSERT_EQUAL(15, b.relays[0].offAfterMin);
  TEST_ASSERT_NOT_NULL(decode(R"({"schema":1,"relays":[{"name":"L","host":"h","template":"outage","offAfterMin":0}]})", a, built));
  TEST_ASSERT_NOT_NULL(decode(R"({"schema":1,"relays":[{"name":"L","host":"h","template":"outage","offAfterMin":721}]})", a, built));
}

// "Solo en corte de red" con horario: la franja se añade como segunda condición y sobrevive al guardado.
void test_outage_with_schedule_round_trip() {
  const char* json = R"({"schema":1,"relays":[{"name":"Luz","host":"h","template":"outage","offAfterMin":10,
    "sched":"on","startMin":1140,"endMin":420}]})";
  AppConfig a, b;
  RelayConfig built[MAX_RELAYS];
  TEST_ASSERT_NULL(decode(json, a, built));
  TEST_ASSERT_EQUAL_UINT8(2, built[0].rules[0].nCond);
  TEST_ASSERT_EQUAL(int(Op::InWindow), int(built[0].rules[0].cond[1].op));
  char buf[512];
  size_t n = encodeConfig(a, buf, sizeof buf);
  TEST_ASSERT_NULL(decodeConfig(buf, n, b, built));
  TEST_ASSERT_EQUAL(1140, b.relays[0].startMin);
  TEST_ASSERT_EQUAL(420, b.relays[0].endMin);
  TEST_ASSERT_EQUAL_UINT8(2, built[0].rules[0].nCond);
  TEST_ASSERT_NULL(decode(R"({"schema":1,"relays":[{"name":"L","host":"h","template":"outage"}]})", a, built));
  TEST_ASSERT_EQUAL_UINT8(1, built[0].rules[0].nCond);  // sin horario: como antes
}

void test_off_first_round_trip_and_limit() {
  const char* json = R"({"schema":1,"relays":[{"name":"Rele 1","host":"h","template":"essential",
    "normal":{"on":3600,"off":10800},"offFirst":true}]})";
  AppConfig a, b;
  RelayConfig built[MAX_RELAYS];
  TEST_ASSERT_NULL(decode(json, a, built));
  TEST_ASSERT_TRUE(a.relays[0].offFirst);
  TEST_ASSERT_EQUAL(5, built[0].nRules);
  char buf[1024];
  size_t n = encodeConfig(a, buf, sizeof buf);
  TEST_ASSERT_NULL(decodeConfig(buf, n, b, built));
  TEST_ASSERT_TRUE(b.relays[0].offFirst);
  // Empezar apagado con una fase apagada de 13 h: la espera superaría 12 h -> se rechaza.
  const char* tooLong = R"({"schema":1,"relays":[{"name":"R","host":"h","template":"essential",
    "normal":{"on":3600,"off":46800},"offFirst":true}]})";
  TEST_ASSERT_NOT_NULL(decode(tooLong, a, built));
}

void test_ration_cut_and_schedule_round_trip() {
  const char* json = R"({"schema":1,"relays":[{"name":"Nevera","host":"h","template":"essential",
    "normal":{"on":3600,"off":10800},"offFirst":true,"socOff":20,"sched":"on","startMin":1140,"endMin":420,"socMin":30}]})";
  AppConfig a, b;
  RelayConfig built[MAX_RELAYS];
  TEST_ASSERT_NULL(decode(json, a, built));
  TEST_ASSERT_EQUAL(7, built[0].nRules);
  char buf[1024];
  size_t n = encodeConfig(a, buf, sizeof buf);
  TEST_ASSERT_NULL(decodeConfig(buf, n, b, built));
  TEST_ASSERT_EQUAL_FLOAT(20, b.relays[0].socOff);
  TEST_ASSERT_EQUAL(int(templates::SchedMode::On), int(b.relays[0].sched));
  TEST_ASSERT_EQUAL(420, b.relays[0].endMin);
  TEST_ASSERT_EQUAL_FLOAT(30, b.relays[0].socMin);
  const char* bad = R"({"schema":1,"relays":[{"name":"R","host":"h","template":"essential","sched":"siempre"}]})";
  TEST_ASSERT_NOT_NULL(decode(bad, a, built));
}

// 48 V con BMS (SPI-10K-UP del cliente). Sin indicarlo: 24 V y SOC propio, como la casa.
void test_battery_cells_and_soc_source_round_trip() {
  AppConfig a, b;
  RelayConfig built[MAX_RELAYS];
  TEST_ASSERT_NULL(decode(R"({"schema":1,"relays":[]})", a, built));
  TEST_ASSERT_EQUAL_UINT8(8, a.batteryCells);
  TEST_ASSERT_FALSE(a.socFromInverter);
  TEST_ASSERT_NULL(decode(R"({"schema":1,"batteryCells":16,"socSource":"inverter","relays":[]})", a, built));
  char buf[4096];
  size_t n = encodeConfig(a, buf, sizeof buf);
  TEST_ASSERT_TRUE(n > 0 && n < sizeof buf);
  TEST_ASSERT_NULL(decode(buf, b, built));
  TEST_ASSERT_EQUAL_UINT8(16, b.batteryCells);
  TEST_ASSERT_TRUE(b.socFromInverter);
  TEST_ASSERT_NOT_NULL(decode(R"({"schema":1,"batteryCells":32,"relays":[]})", a, built));
  TEST_ASSERT_NOT_NULL(decode(R"({"schema":1,"socSource":"bms","relays":[]})", a, built));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_decodes_home_config);
  RUN_TEST(test_round_trip);
  RUN_TEST(test_invalid_config_is_rejected_whole);
  RUN_TEST(test_rejects_unknown_schema_template_and_garbage);
  RUN_TEST(test_defaults_to_dry_run);
  RUN_TEST(test_accepts_web_ui_output);
  RUN_TEST(test_off_first_round_trip_and_limit);
  RUN_TEST(test_solar_round_trip);
  RUN_TEST(test_ration_cut_and_schedule_round_trip);
  RUN_TEST(test_outage_and_open_relay_round_trip);
  RUN_TEST(test_outage_with_schedule_round_trip);
  RUN_TEST(test_battery_cells_and_soc_source_round_trip);
  return UNITY_END();
}
