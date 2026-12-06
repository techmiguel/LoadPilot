// Motor de reglas (plan §4). C++ puro, tamaños fijos (sin memoria dinámica, apto para ESP8266).
// Cada relé tiene reglas ordenadas: manda la primera cuyas condiciones se cumplen todas; si ninguna,
// la acción por defecto. El resultado es una INTENCIÓN que el relé ejecuta por sí mismo (ADR 0006).
#pragma once
#include <stdint.h>

#include "InverterDriver.h"

// Por placa: el D1 Mini compila con LP_MAX_RELAYS=2 (RAM, ADR 0015); el resto, 8.
#ifndef LP_MAX_RELAYS
#define LP_MAX_RELAYS 8
#endif
constexpr uint8_t MAX_RELAYS = LP_MAX_RELAYS;
constexpr uint8_t MAX_RULES = 7;       // por relé (el racionamiento con corte, horario y "primero apagado" usa 7)
constexpr uint8_t MAX_CONDITIONS = 3;  // por regla (se combinan con Y)
constexpr uint16_t SHORT_HOLD_S = 300;  // confirmaciones de hasta 5 min: filtran parpadeos; más largas miden duraciones

// Foto del sistema que ven las reglas.
struct SystemState {
  InverterState inv;
  float socPct = NAN;         // SOC combinado (SocEstimator), no el del inversor
  int16_t minuteOfDay = -1;   // 0..1439; -1 = hora desconocida (ADR 0010)

  // Red presente si su tensión supera 80 V O si el inversor la indica en sus bits de estado. Dos fuentes porque
  // ninguna está validada aún con red (docs/inverters/sumry.md); encender al volver la red no puede depender de una.
  bool gridByVoltage() const { return !isnan(inv.gridVoltageV) && inv.gridVoltageV > 80; }
  // El bit solo cuenta si la batería no se está descargando: con red el inversor alimenta la carga desde la red.
  // Así un bit mal interpretado no puede dejar un relé encendido toda la noche durante un apagón.
  bool gridByFlag() const { return inv.gridFlag == 1 && !(inv.batteryCurrentA < -1); }
  bool gridPresent() const { return gridByVoltage() || gridByFlag(); }
};

enum class Var : uint8_t {
  Grid,        // 1 = hay red
  Soc,         // %
  BatteryV,    // V
  PvW,         // W
  PvSurplusW,  // FV - consumo, sumando el consumo nominal del propio relé si está encendido
  LoadW,       // W
  TimeOfDay,   // franja [value, value2) en minutos del día; admite cruzar medianoche
  Alarm,       // 1 = alguna alarma del inversor
};

enum class Op : uint8_t { Lt, Gt, Is, InWindow };

// holdS va tras var/op para que no haya relleno: 12 bytes en vez de 16 (hay 7×3 por relé en RAM). El constructor
// mantiene el orden de siempre al escribirlas: {var, op, value, value2, holdS}.
struct Condition {
  Var var = Var::Grid;
  Op op = Op::Is;
  uint16_t holdS = 0;  // segundos que debe mantenerse el cambio antes de aceptarlo (en ambos sentidos)
  float value = 0;     // Lt/Gt: umbral · Is: 1 sí / 0 no · InWindow: inicio (min)
  float value2 = 0;    // Lt/Gt: histéresis (≥ 0) · InWindow: fin (min) · Is: espera para soltarse (s, 0 = holdS)
  Condition() = default;
  constexpr Condition(Var v, Op o, float a, float b = 0, uint16_t h = 0) : var(v), op(o), holdS(h), value(a), value2(b) {}
};
static_assert(sizeof(Condition) == 12, "Condition: 12 bytes sin relleno");

enum class ActionType : uint8_t { Off, On, Cycle, OnFor };

struct Action {
  ActionType type = ActionType::Off;
  uint32_t onS = 0;   // Cycle: fase encendida · OnFor: duración máxima
  uint32_t offS = 0;  // Cycle: fase apagada
  bool operator==(const Action& o) const { return type == o.type && onS == o.onS && offS == o.offS; }
  bool operator!=(const Action& o) const { return !(*this == o); }
  static Action off() { return {ActionType::Off, 0, 0}; }
  static Action on() { return {ActionType::On, 0, 0}; }
  static Action cycle(uint32_t onS, uint32_t offS) { return {ActionType::Cycle, onS, offS}; }
  static Action onFor(uint32_t s) { return {ActionType::OnFor, s, 0}; }
};

// Para decir en la web qué paso del comportamiento manda (cabe en el relleno tras nCond: no gasta RAM).
enum class RuleStep : uint8_t { None, BatteryCut, Schedule };

struct Rule {
  Condition cond[MAX_CONDITIONS];
  uint8_t nCond = 0;
  RuleStep step = RuleStep::None;
  Action action;
};

struct RelayConfig {
  char name[16] = "";
  Rule rules[MAX_RULES];
  uint8_t nRules = 0;
  Action defaultAction;
  bool essential = false;   // la protección de batería no lo apaga (plan §4.3)
  float nominalW = 0;       // consumo aproximado; para excedente FV y límite de potencia
  uint32_t minOnS = 0, minOffS = 0;
};

struct Decision {
  Action action;
  int8_t rule = -1;  // índice de la regla que manda; -1 = acción por defecto
};

// Estado de evaluación de un relé (histéresis y confirmaciones). Se reinicia si cambia su configuración.
class RelayRules {
 public:
  // relayOn: si el relé está encendido ahora (para el excedente FV). nowMs: tiempo monotónico.
  Decision evaluate(const RelayConfig& cfg, const SystemState& s, bool relayOn, uint32_t nowMs);
  void reset() { *this = RelayRules(); }
  // Tras arrancar el maestro: el relé ya ejecuta `running`. La primera regla que da esa acción se toma como la que
  // mandaba (sus condiciones, cumplidas): si ya no se cumplen, se suelta tras su espera, como sin el reinicio.
  void seed(const RelayConfig& cfg, const Action& running);
  // Próxima regla de más prioridad que `current` que va a mandar solo por paso del tiempo (sus condiciones ya
  // se cumplen y alguna espera su confirmación). rule/inS: cuál y en cuántos segundos. false = ninguna.
  // rule = cfg.nRules: la regla actual se suelta (espera de salida) y pasa a mandar la acción por defecto.
  bool nextChange(const RelayConfig& cfg, int8_t current, uint32_t nowMs, int8_t& rule, uint32_t& inS) const;

 private:
  struct CondState {
    bool latched = false, pending = false;
    uint32_t sinceMs = 0;
  };
  CondState st_[MAX_RULES][MAX_CONDITIONS];
  bool initialized_ = false;
  bool step(const Condition& c, CondState& st, const SystemState& s, const RelayConfig& cfg, bool relayOn,
            uint32_t nowMs);
};
