// Pruebas de F6: órdenes y textos de Telegram, y forzar un relé en el Controller.
#include <string.h>
#include <unity.h>

#include "Controller.h"
#include "SimRelay.h"
#include "TelegramText.h"
#include "Templates.h"

void setUp() {}
void tearDown() {}

namespace {
const char* const NAMES[] = {"Nevera", "Bomba agua"};
constexpr uint32_t S = 1000, MIN = 60 * S;
}  // namespace

// ---------- órdenes ----------

void test_parse_force_with_number_name_and_duration() {
  TgRequest r = parseTelegram("/forzar 2 on 30m", NAMES, 2);
  TEST_ASSERT_EQUAL(int(TgCmd::Force), int(r.cmd));
  TEST_ASSERT_NULL(r.error);
  TEST_ASSERT_EQUAL(1, r.relay);
  TEST_ASSERT_TRUE(r.action == Action::on());
  TEST_ASSERT_EQUAL_UINT32(1800, r.durationS);

  r = parseTelegram("/forzar NEV off", NAMES, 2);  // nombre parcial, sin tiempo: 2 h
  TEST_ASSERT_EQUAL(0, r.relay);
  TEST_ASSERT_TRUE(r.action == Action::off());
  TEST_ASSERT_EQUAL_UINT32(TG_DEFAULT_FORCE_S, r.durationS);

  r = parseTelegram("/forzar 1 on 48h", NAMES, 2);  // tope de 24 h
  TEST_ASSERT_EQUAL_UINT32(24 * 3600UL, r.durationS);

  r = parseTelegram("/forzar 1 on 90", NAMES, 2);  // número solo = minutos
  TEST_ASSERT_EQUAL_UINT32(90 * 60UL, r.durationS);
}

void test_parse_errors_and_other_commands() {
  TEST_ASSERT_NOT_NULL(parseTelegram("/forzar 3 on", NAMES, 2).error);     // no existe
  TEST_ASSERT_NOT_NULL(parseTelegram("/forzar 1 encender", NAMES, 2).error);
  TEST_ASSERT_NOT_NULL(parseTelegram("/forzar 1 on mucho", NAMES, 2).error);
  TEST_ASSERT_NOT_NULL(parseTelegram("/forzar", NAMES, 2).error);
  TEST_ASSERT_EQUAL(int(TgCmd::Status), int(parseTelegram("/estado@LoadPilotBot", NAMES, 2).cmd));
  TEST_ASSERT_EQUAL(int(TgCmd::Help), int(parseTelegram("/start", NAMES, 2).cmd));
  TEST_ASSERT_EQUAL(int(TgCmd::Update), int(parseTelegram("/actualizar", NAMES, 2).cmd));
  TEST_ASSERT_EQUAL(int(TgCmd::Unknown), int(parseTelegram("hola", NAMES, 2).cmd));
  TEST_ASSERT_EQUAL(int(TgCmd::Unknown), int(parseTelegram("", NAMES, 2).cmd));
  TgRequest r = parseTelegram("/liberar bomba", NAMES, 2);
  TEST_ASSERT_EQUAL(int(TgCmd::Release), int(r.cmd));
  TEST_ASSERT_EQUAL(1, r.relay);
}

// ---------- textos ----------

void test_status_text() {
  SystemState s;
  s.inv.gridVoltageV = 0;
  s.inv.mode = WorkMode::Battery;
  s.inv.batteryVoltageV = 26.2f;
  s.inv.batteryCurrentA = -4;
  s.inv.loadPowerW = 80;
  s.socPct = 43;
  StatusView v;
  v.state = &s;
  v.inverterOk = true;
  v.nRelays = 1;
  v.relays[0].name = "Nevera";
  v.relays[0].cmd = {Action::cycle(3600, 10800), 2, Reason::Rule};
  char buf[512];
  TEST_ASSERT_TRUE(formatStatusText(v, buf, sizeof buf) > 0);
  TEST_ASSERT_NOT_NULL(strstr(buf, "SIN RED"));
  TEST_ASSERT_NOT_NULL(strstr(buf, "43 %"));
  TEST_ASSERT_NOT_NULL(strstr(buf, "1. Nevera: rutina 60/180 min (regla)"));
  TEST_ASSERT_NOT_NULL(strstr(buf, "Modo observacion"));
  char tiny[20];
  TEST_ASSERT_TRUE(formatStatusText(v, tiny, sizeof tiny) < sizeof tiny);  // trunca sin desbordar
}

void test_event_texts() {
  Event e{};
  e.type = EventType::GridLost;
  char buf[160];
  TEST_ASSERT_TRUE(isAlert(e.type));
  TEST_ASSERT_TRUE(formatEventText(e, nullptr, buf, sizeof buf) > 0);
  TEST_ASSERT_NOT_NULL(strstr(buf, "Se fue la red"));
  e.type = EventType::BatteryCritical;
  e.value = 38;  // 19 %
  formatEventText(e, nullptr, buf, sizeof buf);
  TEST_ASSERT_NOT_NULL(strstr(buf, "19 %"));
  e.type = EventType::GridBack;
  e.value = 2;
  formatEventText(e, nullptr, buf, sizeof buf);
  TEST_ASSERT_NOT_NULL(strstr(buf, "bits del inversor"));
  e.type = EventType::RelayChange;
  TEST_ASSERT_FALSE(isAlert(e.type));
}

// ---------- forzar en el Controller ----------

void test_force_overrides_rules_and_expires() {
  SimRelay link;
  RelayConfig cfg[1] = {templates::gridOnly("Horno")};  // sin red: apagado
  Controller ctl(link);
  ctl.setRelays(cfg, 1);
  SystemState s;
  s.inv.gridVoltageV = 0;
  s.socPct = 80;
  ctl.tick(s, 0);
  TEST_ASSERT_EQUAL(int(ActionType::Off), int(link.running[0].type));

  ctl.force(0, Action::on(), 600, 1 * S);
  ctl.tick(s, 2 * S);
  TEST_ASSERT_EQUAL(int(ActionType::On), int(link.running[0].type));
  TEST_ASSERT_EQUAL(int(Reason::Forced), int(ctl.command(0).reason));
  TEST_ASSERT_TRUE(ctl.isForced(0));

  ctl.tick(s, 1 * S + 601 * S);  // caducó: vuelve a sus reglas
  TEST_ASSERT_FALSE(ctl.isForced(0));
  TEST_ASSERT_EQUAL(int(ActionType::Off), int(link.running[0].type));
}

void test_force_does_not_beat_battery_protection() {
  SimRelay link;
  RelayConfig cfg[1] = {templates::gridOnly("Horno")};  // no esencial
  Controller ctl(link);
  ctl.setRelays(cfg, 1);
  SystemState s;
  s.inv.gridVoltageV = 0;
  s.socPct = 10;  // crítica
  ctl.force(0, Action::on(), 600, 0);
  ctl.tick(s, 0);
  TEST_ASSERT_EQUAL(int(ActionType::Off), int(link.running[0].type));
  TEST_ASSERT_EQUAL(int(Reason::BatteryProtection), int(ctl.command(0).reason));
}

void test_release_returns_to_rules() {
  SimRelay link;
  RelayConfig cfg[1] = {templates::gridOnly("Horno")};
  Controller ctl(link);
  ctl.setRelays(cfg, 1);
  SystemState s;
  s.inv.gridVoltageV = 0;
  s.socPct = 80;
  ctl.force(0, Action::on(), 3600, 0);
  ctl.tick(s, 0);
  ctl.force(0, Action::off(), 0, MIN);  // liberar
  ctl.tick(s, MIN + S);
  TEST_ASSERT_FALSE(ctl.isForced(0));
  TEST_ASSERT_EQUAL(int(Reason::Default), int(ctl.command(0).reason));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_parse_force_with_number_name_and_duration);
  RUN_TEST(test_parse_errors_and_other_commands);
  RUN_TEST(test_status_text);
  RUN_TEST(test_event_texts);
  RUN_TEST(test_force_overrides_rules_and_expires);
  RUN_TEST(test_force_does_not_beat_battery_protection);
  RUN_TEST(test_release_returns_to_rules);
  return UNITY_END();
}
