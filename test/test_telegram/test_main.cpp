// Pruebas de F6: órdenes y textos de Telegram, y forzar un relé en el Controller.
#include <ArduinoJson.h>
#include <string.h>
#include <unity.h>

#include <string>
#include <vector>

#include "Controller.h"
#include "SimRelay.h"
#include "TelegramText.h"
#include "TelegramUi.h"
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


// ---------- menús con botones (ADR 0021) ----------

namespace {
bool validKeyboard(TgKeyboard& kb, JsonDocument& doc) { return !deserializeJson(doc, kb.json()) && doc["inline_keyboard"].is<JsonArray>(); }
std::vector<std::string> buttonData(JsonDocument& doc) {
  std::vector<std::string> out;
  for (JsonArray row : doc["inline_keyboard"].as<JsonArray>())
    for (JsonObject b : row) out.push_back(b["callback_data"].as<const char*>());
  return out;
}
bool has(const std::vector<std::string>& v, const char* x) {
  for (auto& s : v)
    if (s == x) return true;
  return false;
}
StatusView twoRelays(SystemState& s) {
  s.inv.gridVoltageV = 0;
  s.inv.mode = WorkMode::Battery;
  s.socPct = 62;
  StatusView v;
  v.state = &s;
  v.inverterOk = true;
  v.dryRun = false;
  v.nRelays = 2;
  v.relays[0].name = "Nevera";
  v.relays[0].cmd = {Action::cycle(3600, 10800), 3, Reason::Rule};
  v.relays[0].phaseKnown = true;
  v.relays[0].phaseOn = true;
  v.relays[0].phaseLeftS = 22 * 60;
  v.relays[0].link = "ESP-NOW";
  v.relays[0].fw = "1.4.0";
  v.relays[1].name = "Bomba \"grande\"";  // comillas: deben escaparse en el teclado
  v.relays[1].cmd = {Action::off(), -1, Reason::Forced};
  v.relays[1].forcedLeftS = 90 * 60;
  return v;
}
}  // namespace

void test_chats_with_roles() {
  TgChat c[TG_MAX_CHATS];
  const char* err = nullptr;
  TEST_ASSERT_EQUAL(3, parseChats("111, -222:ver,333:Control", c, TG_MAX_CHATS, &err));
  TEST_ASSERT_NULL(err);
  TEST_ASSERT_EQUAL(int(TgRole::Admin), int(c[0].role));  // sin rol: admin (como antes de los roles)
  TEST_ASSERT_EQUAL(int(TgRole::View), int(c[1].role));
  TEST_ASSERT_TRUE(c[1].id == -222);
  TEST_ASSERT_EQUAL(int(TgRole::Control), int(c[2].role));
  TEST_ASSERT_EQUAL(0, parseChats("1:jefe", c, TG_MAX_CHATS, &err));
  TEST_ASSERT_NOT_NULL(err);
  TEST_ASSERT_EQUAL(0, parseChats("1,2,3,4,5", c, TG_MAX_CHATS, &err));
  TEST_ASSERT_EQUAL(0, parseChats("", c, TG_MAX_CHATS, &err));
  TEST_ASSERT_NULL(err);
}

void test_roles_limit_actions() {
  TEST_ASSERT_TRUE(tgAllowed(TgRole::View, TgAct::Relay));
  TEST_ASSERT_FALSE(tgAllowed(TgRole::View, TgAct::Force));
  TEST_ASSERT_TRUE(tgAllowed(TgRole::Control, TgAct::Force));
  TEST_ASSERT_FALSE(tgAllowed(TgRole::Control, TgAct::FwRelay));
  TEST_ASSERT_TRUE(tgAllowed(TgRole::Admin, TgAct::FwAll));
  TEST_ASSERT_FALSE(tgAllowed(TgRole::Admin, TgAct::None));
}

void test_callbacks() {
  TgCallback c = parseCallback("F1,1,120", 2);
  TEST_ASSERT_EQUAL(int(TgAct::Force), int(c.act));
  TEST_ASSERT_EQUAL(1, c.relay);
  TEST_ASSERT_TRUE(c.on);
  TEST_ASSERT_EQUAL(120, c.minutes);
  TEST_ASSERT_EQUAL(int(TgAct::None), int(parseCallback("F5,1,120", 2).act));   // relé que no existe
  TEST_ASSERT_EQUAL(int(TgAct::None), int(parseCallback("F1,1,99999", 2).act));  // más de 24 h
  TEST_ASSERT_EQUAL(int(TgAct::AskOff), int(parseCallback("f0", 2).act));
  TEST_ASSERT_EQUAL(int(TgAct::FwRelay), int(parseCallback("ur1", 2).act));
  TEST_ASSERT_EQUAL(int(TgAct::FwCancel), int(parseCallback("ux", 2).act));
  TEST_ASSERT_EQUAL(int(TgAct::Home), int(parseCallback("h", 2).act));
  TEST_ASSERT_EQUAL(int(TgAct::None), int(parseCallback("zz", 2).act));
}

void test_home_and_relay_screens() {
  SystemState s;
  StatusView v = twoRelays(s);
  char text[900];
  TgKeyboard kb;
  JsonDocument doc;
  TEST_ASSERT_TRUE(tgHome(v, text, sizeof text, kb) > 0);
  TEST_ASSERT_NOT_NULL(strstr(text, "SIN RED"));
  TEST_ASSERT_NOT_NULL(strstr(text, "62 %"));
  TEST_ASSERT_NOT_NULL(strstr(text, "🟢 Nevera · rutina 60/180 min"));
  TEST_ASSERT_TRUE(validKeyboard(kb, doc));
  auto d = buttonData(doc);
  TEST_ASSERT_TRUE(has(d, "r0") && has(d, "r1") && has(d, "h"));

  TEST_ASSERT_TRUE(tgRelay(v, 0, TgRole::Control, text, sizeof text, kb) > 0);
  TEST_ASSERT_NOT_NULL(strstr(text, "fase encendida, cambia en 22 min"));
  TEST_ASSERT_NOT_NULL(strstr(text, "regla 4"));
  TEST_ASSERT_NOT_NULL(strstr(text, "ESP-NOW · SmartRele 1.4.0"));
  TEST_ASSERT_TRUE(validKeyboard(kb, doc));
  d = buttonData(doc);
  TEST_ASSERT_TRUE(has(d, "n0") && has(d, "f0"));
  TEST_ASSERT_FALSE(has(d, "a0"));  // ni forzado ni manual: no hay "automático"

  TEST_ASSERT_TRUE(tgRelay(v, 1, TgRole::Control, text, sizeof text, kb) > 0);
  TEST_ASSERT_NOT_NULL(strstr(text, "Forzado: 1 h 30 min más"));
  TEST_ASSERT_TRUE(validKeyboard(kb, doc));
  TEST_ASSERT_TRUE(has(buttonData(doc), "a1"));

  TEST_ASSERT_TRUE(tgRelay(v, 1, TgRole::View, text, sizeof text, kb) > 0);  // solo ver: sin órdenes
  TEST_ASSERT_TRUE(validKeyboard(kb, doc));
  d = buttonData(doc);
  TEST_ASSERT_FALSE(has(d, "n1") || has(d, "f1") || has(d, "a1"));
  TEST_ASSERT_TRUE(has(d, "h"));

  TEST_ASSERT_TRUE(tgHome(v, text, sizeof text, kb) > 0);  // nombre con comillas: JSON válido
  TEST_ASSERT_TRUE(validKeyboard(kb, doc));
}

void test_duration_screen_buttons_force_until_grid_change() {
  SystemState s;
  StatusView v = twoRelays(s);
  char text[600];
  TgKeyboard kb;
  JsonDocument doc;
  tgAskDuration(v, 0, true, text, sizeof text, kb);
  TEST_ASSERT_NOT_NULL(strstr(text, "Nevera: ¿cuánto tiempo ENCENDIDO?"));
  TEST_ASSERT_TRUE(validKeyboard(kb, doc));
  auto d = buttonData(doc);
  TEST_ASSERT_TRUE(has(d, "F0,1,30") && has(d, "F0,1,480") && has(d, "F0,1,1440") && has(d, "r0"));
  for (auto& x : d)  // todo lo que ofrece se entiende al pulsarlo
    TEST_ASSERT_TRUE(parseCallback(x.c_str(), 2).act != TgAct::None);
}

void test_keyboard_never_overflows_and_stays_valid() {
  TgKeyboard kb;
  for (int i = 0; i < 60; i++) {
    kb.button("Un nombre de botón bastante largo para llenar", "r0");
    if (i % 3 == 2) kb.row();
  }
  TEST_ASSERT_TRUE(kb.overflow());
  JsonDocument doc;
  TEST_ASSERT_FALSE(deserializeJson(doc, kb.json()));
  TgKeyboard empty;
  TEST_ASSERT_EQUAL_STRING("", empty.json());
}

void test_firmware_offers() {
  char text[700];
  TgKeyboard kb;
  JsonDocument doc;
  bool ok;
  FwInfo lp;
  const char* m = "LOADPILOT-FW:d1mini:0.3.0";
  lp.feed(reinterpret_cast<const uint8_t*>(m), strlen(m) + 1);
  TgRelayFw relays[2];
  relays[0].name = "Nevera";
  relays[0].espnow = true;
  relays[0].fw = "1.3.0";
  relays[1].name = "Bomba";
  tgFwOffer(lp, 640 * 1024, "d1mini", "0.2.7", relays, 2, text, sizeof text, kb, ok);
  TEST_ASSERT_TRUE(ok);
  TEST_ASSERT_NOT_NULL(strstr(text, "LoadPilot 0.3.0"));
  TEST_ASSERT_TRUE(validKeyboard(kb, doc));
  TEST_ASSERT_TRUE(has(buttonData(doc), "um"));
  tgFwOffer(lp, 640 * 1024, "esp32s3", "0.2.7", relays, 2, text, sizeof text, kb, ok);
  TEST_ASSERT_FALSE(ok);  // otra placa

  FwInfo sr;
  const char* r = "SMARTRELE-FW:esp12f:1.4.0";
  sr.feed(reinterpret_cast<const uint8_t*>(r), strlen(r) + 1);
  tgFwOffer(sr, 440 * 1024, "d1mini", "0.2.7", relays, 2, text, sizeof text, kb, ok);
  TEST_ASSERT_TRUE(ok);
  TEST_ASSERT_NOT_NULL(strstr(text, "Nevera: 1.3.0"));
  TEST_ASSERT_NOT_NULL(strstr(text, "Bomba: sin ESP-NOW"));
  TEST_ASSERT_TRUE(validKeyboard(kb, doc));
  auto d = buttonData(doc);
  TEST_ASSERT_TRUE(has(d, "ur0") && has(d, "ux"));
  TEST_ASSERT_FALSE(has(d, "ur1") || has(d, "ua"));  // Bomba no habla ESP-NOW; "Todos" solo con 2 o más

  relays[0].espnow = false;
  tgFwOffer(sr, 440 * 1024, "d1mini", "0.2.7", relays, 2, text, sizeof text, kb, ok);
  TEST_ASSERT_FALSE(ok);

  FwInfo none;
  tgFwOffer(none, 1000, "d1mini", "0.2.7", relays, 2, text, sizeof text, kb, ok);
  TEST_ASSERT_FALSE(ok);
  TEST_ASSERT_NOT_NULL(strstr(text, "No reconozco"));
}

void test_durations() {
  char b[24];
  tgDuration(40, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("40 s", b);
  tgDuration(22 * 60, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("22 min", b);
  tgDuration(2 * 3600, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("2 h", b);
  tgDuration(80 * 60, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("1 h 20 min", b);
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
  RUN_TEST(test_chats_with_roles);
  RUN_TEST(test_roles_limit_actions);
  RUN_TEST(test_callbacks);
  RUN_TEST(test_home_and_relay_screens);
  RUN_TEST(test_duration_screen_buttons_force_until_grid_change);
  RUN_TEST(test_keyboard_never_overflows_and_stays_valid);
  RUN_TEST(test_firmware_offers);
  RUN_TEST(test_durations);
  return UNITY_END();
}
