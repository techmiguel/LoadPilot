// Configuración de la aplicación (plan §8). Se guarda como JSON versionado (ConfigCodec) y se edita en
// términos de PLANTILLA + valores (lo que verá el usuario), no de reglas expandidas.
// Los secretos (Wi-Fi, contraseñas) NO están aquí: van en include/secrets.h. C++ puro.
#pragma once
#include "Rules.h"
#include "Safety.h"
#include "Templates.h"

constexpr uint8_t CONFIG_SCHEMA = 1;  // subir al cambiar el formato y añadir la migración en ConfigCodec

enum class Template : uint8_t { Fixed, Essential, Solar, GridOnly, Schedule, Outage };

struct RelaySpec {
  char name[16] = "";
  char host[40] = "";   // IP o nombre del SmartRele
  bool open = false;    // el relé no tiene contraseña de administrador (de fábrica): ESP-NOW con la clave vacía
  Template tpl = Template::Fixed;
  float nominalW = 0;
  bool essential = false;  // solo Fixed: las demás plantillas lo deciden ellas
  // Fixed
  Action fixed = Action::off();
  // Essential: con red encendido; sin red `normal`; sin red y SOC < socLow, `austere`
  Action normal = Action::cycle(3600, 10800), austere = Action::cycle(3600, 18000);
  float socLow = 40, hyst = 5;
  bool offFirst = false;  // al irse la red, empezar por la fase apagada
  float socOff = 0;       // sin red y SOC por debajo: apagado (0 = sin corte)
  templates::SchedMode sched = templates::SchedMode::None;  // horario sin red: usa startMin/endMin/socMin
  // Solar: excedente > surplusW y SOC > socMin, mínimo minOnS encendido · Schedule: franja si SOC > socMin
  float surplusW = 800, socMin = 60;
  uint32_t minOnS = 1200;
  uint16_t startMin = 19 * 60, endMin = 23 * 60;
  uint16_t offAfterMin = 10;  // Outage: se apaga estos minutos después de volver la red
};

// Por placa (platformio.ini): el ESP32-S3 del SPI-10K-UP lleva 48 V y el SOC del inversor; el D1 de casa, 24 V.
#ifndef LP_BATTERY_CELLS
#define LP_BATTERY_CELLS 8
#endif
#ifndef LP_SOC_FROM_INVERTER
#define LP_SOC_FROM_INVERTER 0
#endif

struct AppConfig {
  bool dryRun = true;     // modo observación: decide y lo registra, pero NO ordena a los relés
  bool solar = false;     // hay paneles: la web muestra la producción solar
  float batteryAh = 100;
  uint8_t batteryCells = LP_BATTERY_CELLS;  // LiFePO4 en serie: 8 = 24 V, 16 = 48 V (curva de SOC por tensión y "llena")
  bool socFromInverter = LP_SOC_FROM_INVERTER;  // true = las reglas usan el SOC del inversor (batería con BMS comunicado)
  SafetyConfig safety;
  uint8_t nRelays = 0;
  RelaySpec relays[MAX_RELAYS];
};

// Expande una plantilla a reglas. No valida: usar validate() después.
RelayConfig buildRelay(const RelaySpec& s);
const char* toString(Template t);
