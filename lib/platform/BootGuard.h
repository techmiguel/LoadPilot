// Modo seguro (plan §6b, ADR 0016): cuenta los arranques seguidos en la memoria RTC del ESP8266, que
// sobrevive a reinicios y excepciones pero no a un corte de alimentación. Si el firmware se reinicia
// SAFE_MODE_AFTER veces sin llegar a markHealthy(), se arranca en modo seguro (sin reglas ni relés).
#pragma once
#include <stdint.h>

namespace bootguard {
constexpr uint32_t SAFE_MODE_AFTER = 3;
uint32_t begin();     // llamar al principio de setup(): devuelve el número de arranques seguidos
void markHealthy();   // llamar tras ~2 min de funcionamiento normal
}  // namespace bootguard
