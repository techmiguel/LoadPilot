// Capa de seguridad (plan §4.3): se aplica sobre las decisiones de las reglas antes de enviarlas.
// Protección de batería, tiempos mínimos, arranque escalonado y límite de potencia. C++ puro.
#pragma once
#include <stdint.h>

#include "Rules.h"

struct SafetyConfig {
  float criticalSocPct = 20;   // por debajo, apaga todo lo no esencial
  float criticalHystPct = 5;   // se libera por encima de critical + hyst
  uint32_t staggerS = 10;      // entre dos arranques de relés
  float maxTotalW = 3000;      // suma de consumos nominales encendidos (inversor de 3600 W)
};

enum class Reason : uint8_t {
  Rule,               // manda una regla
  Default,            // acción por defecto del relé
  BatteryProtection,  // SOC crítico: apagado
  MinOnTime,          // se mantiene encendido hasta cumplir su mínimo
  MinOffTime,         // se mantiene apagado hasta cumplir su mínimo
  Stagger,            // espera su turno de arranque
  PowerLimit,         // encenderlo superaría el límite de potencia
  Forced,             // forzado por el usuario (Telegram), hasta que caduque
};

const char* toString(Reason r);

struct Command {
  Action action;
  int8_t rule = -1;  // regla de origen (-1 = por defecto)
  Reason reason = Reason::Default;
};

inline bool energized(const Action& a) { return a.type != ActionType::Off; }

class Safety {
 public:
  explicit Safety(const SafetyConfig& cfg = SafetyConfig()) : cfg_(cfg) {}
  // cfgs/in/out: arrays de n relés. Devuelve en out lo que realmente se debe ejecutar y por qué.
  void apply(const RelayConfig* cfgs, uint8_t n, const Decision* in, const SystemState& s, uint32_t nowMs,
             Command* out);
  bool batteryCritical() const { return critical_; }

 private:
  SafetyConfig cfg_;
  bool critical_ = false;
  Action approved_[MAX_RELAYS];
  uint32_t changedMs_[MAX_RELAYS] = {};
  bool known_[MAX_RELAYS] = {};
  uint32_t lastStartMs_ = 0;
  bool anyStart_ = false;
};
