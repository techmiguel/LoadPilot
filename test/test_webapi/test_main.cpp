// Pruebas de los formatos de la API web (JSON de estado y CSV de historial y eventos).
#include <ArduinoJson.h>
#include <string.h>
#include <unity.h>

#include "WebApi.h"

void setUp() {}
void tearDown() {}

void test_status_json_fields_and_nan_as_null() {
  SystemState s;
  s.inv.mode = WorkMode::Battery;
  s.inv.gridVoltageV = 0;
  s.inv.batteryVoltageV = 26.43f;
  s.inv.batteryCurrentA = -4;
  s.inv.loadPowerW = 71;
  s.socPct = 43.66f;  // pvPowerW queda NAN
  StatusView v;
  v.version = "0.2.0";
  v.state = &s;
  v.inverterOk = true;
  v.socVoltage = 40;
  v.nRelays = 1;
  v.relays[0].name = "Nevera";
  v.relays[0].cmd = {Action::cycle(3600, 10800), 2, Reason::Rule};
  v.relays[0].energized = true;
  v.relays[0].link = "ESP-NOW";
  v.relays[0].fw = "1.4.0";

  char buf[1024];
  size_t n = encodeStatus(v, buf, sizeof buf);
  TEST_ASSERT_TRUE(n > 0);
  JsonDocument doc;
  TEST_ASSERT_FALSE(deserializeJson(doc, buf, n));  // es JSON válido (sin NaN)
  TEST_ASSERT_TRUE(doc["inverter"]["pvW"].isNull());
  TEST_ASSERT_TRUE(doc["time"].isNull());
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 26.4f, doc["inverter"]["batV"].as<float>());
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 43.7f, doc["soc"]["combined"].as<float>());
  TEST_ASSERT_EQUAL_STRING("BATERIA", doc["inverter"]["mode"]);
  TEST_ASSERT_EQUAL_STRING("cycle", doc["relays"][0]["action"]);
  TEST_ASSERT_EQUAL(3, doc["relays"][0]["rule"].as<int>());  // regla 3 para las personas
  TEST_ASSERT_EQUAL(10800, doc["relays"][0]["offS"].as<int>());
  TEST_ASSERT_EQUAL_STRING("regla", doc["relays"][0]["reason"]);
  TEST_ASSERT_EQUAL_STRING("ESP-NOW", doc["relays"][0]["link"]);
  TEST_ASSERT_EQUAL_STRING("1.4.0", doc["relays"][0]["fw"]);
  TEST_ASSERT_TRUE(doc["espnowBadKey"].isNull());
}

void test_status_does_not_overflow_buffer() {
  StatusView v;
  char small[16];
  TEST_ASSERT_EQUAL(0, encodeStatus(v, small, sizeof small));
}

void test_sample_csv() {
  Sample s{};
  s.t = 1764000000;
  s.pvW = 0;
  s.loadW = 150;
  s.batCv = 2630;
  s.batDa = -40;
  s.gridDv = 0;
  s.socHalf = 88;
  s.flags = 0x02;
  s.relaysOn = 1;
  char buf[160];
  TEST_ASSERT_TRUE(sampleCsv(s, buf, sizeof buf) > 0);
  TEST_ASSERT_EQUAL_STRING("1764000000,0,0,150,26.30,-4.0,0.0,44.0,0,1,0,0,1,0.0\n", buf);
  s.t = TIME_UPTIME_FLAG | 120;
  s.socHalf = 255;
  sampleCsv(s, buf, sizeof buf);
  TEST_ASSERT_EQUAL_STRING("120,1,0,150,26.30,-4.0,0.0,,0,1,0,0,1,0.0\n", buf);
}

void test_event_csv() {
  Event e{};
  e.t = 1764000060;
  e.type = EventType::RelayChange;
  e.relay = 0;
  e.reason = uint8_t(Reason::Rule);
  e.rule = 1;
  e.actionType = uint8_t(ActionType::Cycle);
  e.onMin = 60;
  e.offMin = 300;
  char buf[160];
  TEST_ASSERT_TRUE(eventCsv(e, buf, sizeof buf) > 0);
  TEST_ASSERT_EQUAL_STRING("1764000060,0,cambio de rele,0,regla,2,cycle,60,300,0\n", buf);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_status_json_fields_and_nan_as_null);
  RUN_TEST(test_status_does_not_overflow_buffer);
  RUN_TEST(test_sample_csv);
  RUN_TEST(test_event_csv);
  return UNITY_END();
}
