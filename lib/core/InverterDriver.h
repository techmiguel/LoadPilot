// Capa de abstracción: cada marca de inversor traduce sus registros a este modelo común.
// La lógica del maestro (qué relés encender) solo ve InverterState, nunca registros.
#pragma once
#include <math.h>
#include <stdint.h>

enum class WorkMode : uint8_t {
  Unknown,
  Battery,  // las cargas se alimentan de batería/FV a través del inversor
  Bypass,   // la red alimenta las cargas directamente
  Fault,    // el inversor reporta fallo
};

inline const char* toString(WorkMode m) {
  switch (m) {
    case WorkMode::Battery: return "BATERIA";
    case WorkMode::Bypass:  return "BYPASS";
    case WorkMode::Fault:   return "FALLO";
    default:                return "DESCONOCIDO";
  }
}

// Bits de InverterState::alarms. Cada driver activa los que su inversor sabe reportar.
enum Alarm : uint16_t {
  ALARM_FAULT       = 1 << 0,  // el inversor tiene un código de fallo activo
  ALARM_OVERLOAD    = 1 << 1,
  ALARM_BATTERY_LOW = 1 << 2,
  ALARM_OVERTEMP    = 1 << 3,
};

// NAN = este driver no conoce ese dato.
struct InverterState {
  float pvPowerW = NAN, pvVoltageV = NAN;
  float loadPowerW = NAN, loadApparentVA = NAN, loadPercent = NAN;
  float batteryVoltageV = NAN;
  float batteryCurrentA = NAN;  // + carga, - descarga
  float batterySocPct = NAN;    // SOC tal como lo reporta el inversor; puede no ser fiable (ver BatterySoc.h)
  float gridVoltageV = NAN, gridFrequencyHz = NAN;
  float outputVoltageV = NAN, outputFrequencyHz = NAN;
  float temperatureC = NAN;
  WorkMode mode = WorkMode::Unknown;
  uint16_t alarms = 0;       // bits de Alarm
  uint16_t vendorFault = 0;  // código de fallo tal cual lo da el fabricante (0 = ninguno)
  uint16_t vendorMode = 0;   // modo crudo del fabricante, para depurar
  // Indicación de red del propio inversor (bits de estado), independiente de la tensión medida:
  // -1 = el driver no la conoce, 0 = sin red, 1 = con red. Ver SystemState::gridPresent().
  int8_t gridFlag = -1;
  uint16_t vendorStatus[2] = {0, 0};  // palabras de estado crudas (Sumry: 4553, 4554), para validar
};

class InverterDriver {
 public:
  virtual ~InverterDriver() = default;
  virtual const char* name() const = 0;
  // Lee el inversor. false = sin datos válidos y `state` queda sin tocar.
  virtual bool read(InverterState& state) = 0;
};
