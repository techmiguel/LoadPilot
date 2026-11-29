// Pruebas de los ajustes de conexión: fusión de campos, validación y que la web nunca vea los secretos.
#include <string.h>
#include <unity.h>

#include "NetSettings.h"

void setUp() {}
void tearDown() {}

static const char TOKEN[] = "123456789:AAbbCCddEEffGGhhIIjjKKllMMnnOOppQQr";

static NetSettings base() {
  NetSettings s;
  netDefaults(s, "casa", "clave-wifi", TOKEN, "111,-222", "");
  return s;
}

static const char* apply(NetSettings& s, const char* json) { return applyNetJson(json, strlen(json), s); }

void test_absent_fields_keep_their_value() {
  NetSettings s = base();
  TEST_ASSERT_NULL(apply(s, "{\"ssid\":\"movil\"}"));
  TEST_ASSERT_EQUAL_STRING("movil", s.ssid);
  TEST_ASSERT_EQUAL_STRING("clave-wifi", s.wifiPass);
  TEST_ASSERT_EQUAL_STRING(TOKEN, s.tgToken);
}

void test_invalid_change_leaves_settings_untouched() {
  NetSettings s = base();
  TEST_ASSERT_NOT_NULL(apply(s, "{\"ssid\":\"otra\",\"wifiPass\":\"corta\"}"));
  TEST_ASSERT_EQUAL_STRING("casa", s.ssid);
  TEST_ASSERT_NOT_NULL(apply(s, "{\"tgToken\":\"sin-dos-puntos\"}"));
  TEST_ASSERT_NOT_NULL(apply(s, "{\"tgChats\":\"12,abc\"}"));
  TEST_ASSERT_NOT_NULL(apply(s, "{\"tgChats\":\"1,2,3,4,5\"}"));
  TEST_ASSERT_NOT_NULL(apply(s, "{\"tgChats\":\"12:jefe\"}"));  // rol desconocido
  TEST_ASSERT_NOT_NULL(apply(s, "{\"ssid\":\"123456789012345678901234567890123\"}"));  // 33 caracteres
  TEST_ASSERT_NOT_NULL(apply(s, "{\"ssid\":5}"));
  TEST_ASSERT_NOT_NULL(apply(s, "no es json"));
  TEST_ASSERT_EQUAL_STRING("casa", s.ssid);
  TEST_ASSERT_EQUAL_STRING("111,-222", s.tgChats);
  // Roles por chat (ADR 0021)
  TEST_ASSERT_NULL(apply(s, "{\"tgChats\":\"12:admin, -34:ver,56:control\"}"));
  TEST_ASSERT_EQUAL_STRING("12:admin, -34:ver,56:control", s.tgChats);
}

void test_secrets_can_be_cleared_and_open_wifi_allowed() {
  NetSettings s = base();
  TEST_ASSERT_NULL(apply(s, "{\"wifiPass\":\"\",\"tgToken\":\"\",\"tgChats\":\"\",\"relayPass\":\"rele\"}"));
  TEST_ASSERT_EQUAL_STRING("", s.wifiPass);
  TEST_ASSERT_EQUAL_STRING("", s.tgToken);
  TEST_ASSERT_EQUAL_STRING("rele", s.relayPass);
}

void test_public_json_never_contains_secrets() {
  NetSettings s = base();
  TEST_ASSERT_NULL(apply(s, "{\"relayPass\":\"secreto-rele\"}"));
  char buf[256];
  TEST_ASSERT_TRUE(encodeNetPublic(s, "LoadPilot-ab12", buf, sizeof buf) > 0);
  TEST_ASSERT_NULL(strstr(buf, "clave-wifi"));
  TEST_ASSERT_NULL(strstr(buf, "AAbb"));
  TEST_ASSERT_NULL(strstr(buf, "secreto-rele"));
  TEST_ASSERT_NOT_NULL(strstr(buf, "\"wifiPass\":true"));
  TEST_ASSERT_NOT_NULL(strstr(buf, "\"ssid\":\"casa\""));
}

void test_file_round_trip() {
  NetSettings s = base(), back;
  char buf[320];
  size_t n = encodeNetFile(s, buf, sizeof buf);
  TEST_ASSERT_TRUE(n > 0);
  TEST_ASSERT_NULL(applyNetJson(buf, n, back));
  TEST_ASSERT_EQUAL_STRING("casa", back.ssid);
  TEST_ASSERT_EQUAL_STRING("clave-wifi", back.wifiPass);
  TEST_ASSERT_EQUAL_STRING(TOKEN, back.tgToken);
  TEST_ASSERT_EQUAL_STRING("111,-222", back.tgChats);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_absent_fields_keep_their_value);
  RUN_TEST(test_invalid_change_leaves_settings_untouched);
  RUN_TEST(test_secrets_can_be_cleared_and_open_wifi_allowed);
  RUN_TEST(test_public_json_never_contains_secrets);
  RUN_TEST(test_file_round_trip);
  return UNITY_END();
}
