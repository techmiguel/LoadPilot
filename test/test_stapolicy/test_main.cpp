// Política de reconexión al router (ADR 0019): sin router no se busca en bucle (rompería ESP-NOW).
#include <unity.h>

#include "StaPolicy.h"

void setUp() {}
void tearDown() {}

using Do = StaPolicy::Do;
constexpr uint32_t S = 1000, MIN = 60 * S;

void test_connected_does_nothing_and_learns_channel() {
  StaPolicy p;
  TEST_ASSERT_EQUAL(int(Do::Nothing), int(p.tick(0, true, true, 6)));
  TEST_ASSERT_EQUAL_UINT8(6, p.knownChannel());
  TEST_ASSERT_FALSE(p.trying());
}

void test_not_configured_never_tries() {
  StaPolicy p;
  for (uint32_t t = 0; t < 30 * MIN; t += S) TEST_ASSERT_EQUAL(int(Do::Nothing), int(p.tick(t, false, false, 1)));
  TEST_ASSERT_FALSE(p.trying());
}

void test_router_lost_switches_to_spaced_probes() {
  StaPolicy p;
  p.tick(0, true, true, 6);
  TEST_ASSERT_EQUAL(int(Do::Nothing), int(p.tick(1 * S, true, false, 6)));
  TEST_ASSERT_TRUE(p.trying());  // el núcleo reconecta solo durante el primer minuto
  TEST_ASSERT_EQUAL(int(Do::Disconnect), int(p.tick(61 * S, true, false, 6)));
  TEST_ASSERT_TRUE(p.windowed());
  TEST_ASSERT_FALSE(p.trying());  // ya no se mueve la radio
  TEST_ASSERT_EQUAL(int(Do::Nothing), int(p.tick(90 * S, true, false, 6)));
  TEST_ASSERT_EQUAL(int(Do::ProbeChannel), int(p.tick(121 * S, true, false, 6)));
  p.probeResult(false);
  TEST_ASSERT_EQUAL(int(Do::Nothing), int(p.tick(122 * S, true, false, 6)));
  // el router vuelve: el siguiente sondeo lo ve y se conecta directo
  TEST_ASSERT_EQUAL(int(Do::ProbeChannel), int(p.tick(181 * S, true, false, 6)));
  p.probeResult(true);
  TEST_ASSERT_EQUAL(int(Do::ConnectFast), int(p.tick(182 * S, true, false, 6)));
  TEST_ASSERT_TRUE(p.trying());
  TEST_ASSERT_EQUAL(int(Do::Restore), int(p.tick(185 * S, true, true, 6)));
  TEST_ASSERT_FALSE(p.windowed());
}

void test_failed_attempt_window_ends_with_disconnect_and_full_retry_later() {
  StaPolicy p;
  p.tick(0, true, true, 6);
  p.tick(1 * S, true, false, 6);
  p.tick(61 * S, true, false, 6);
  int probes = 0, fulls = 0, disconnects = 0;
  for (uint32_t t = 62 * S; t < 62 * S + 11 * MIN; t += S) {
    Do d = p.tick(t, true, false, 6);
    if (d == Do::ProbeChannel) probes++, p.probeResult(false);
    if (d == Do::Connect) fulls++;
    if (d == Do::Disconnect) disconnects++;
  }
  TEST_ASSERT_EQUAL(1, fulls);  // un intento completo cada 10 min (por si cambió de canal)
  TEST_ASSERT_EQUAL(1, disconnects);
  TEST_ASSERT_TRUE(probes >= 9);
}

void test_busy_postpones_probes() {
  StaPolicy p;
  p.tick(0, true, true, 6);
  p.tick(1 * S, true, false, 6);
  p.tick(61 * S, true, false, 6);
  for (uint32_t t = 62 * S; t < 30 * MIN; t += S) TEST_ASSERT_EQUAL(int(Do::Nothing), int(p.tick(t, true, false, 6, true)));
  TEST_ASSERT_EQUAL(int(Do::ProbeChannel), int(p.tick(30 * MIN, true, false, 6, false)));
}

void test_never_connected_has_no_channel_to_probe() {
  StaPolicy p;
  p.tick(0, true, false, 1);
  TEST_ASSERT_EQUAL(int(Do::Disconnect), int(p.tick(61 * S, true, false, 1)));
  Do d = Do::Nothing;
  for (uint32_t t = 62 * S; t < 12 * MIN && d == Do::Nothing; t += S) d = p.tick(t, true, false, 1);
  TEST_ASSERT_EQUAL(int(Do::Connect), int(d));  // solo intentos completos
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_connected_does_nothing_and_learns_channel);
  RUN_TEST(test_not_configured_never_tries);
  RUN_TEST(test_router_lost_switches_to_spaced_probes);
  RUN_TEST(test_failed_attempt_window_ends_with_disconnect_and_full_retry_later);
  RUN_TEST(test_busy_postpones_probes);
  RUN_TEST(test_never_connected_has_no_channel_to_probe);
  return UNITY_END();
}
