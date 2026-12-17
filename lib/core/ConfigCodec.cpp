#include "ConfigCodec.h"
#include "Text.h"

#include <ArduinoJson.h>
#include <string.h>

#include <memory>

#include "ConfigValidate.h"
#include "Templates.h"

// ---------------------------------------------------------------- plantillas

const char* toString(Template t) {
  switch (t) {
    case Template::Fixed: return "fixed";
    case Template::Essential: return "essential";
    case Template::Solar: return "solar";
    case Template::GridOnly: return "gridOnly";
    case Template::Schedule: return "schedule";
    case Template::Outage: return "outage";
  }
  return "?";
}

RelayConfig buildRelay(const RelaySpec& s) {
  RelayConfig c;
  switch (s.tpl) {
    case Template::Fixed:
      c.defaultAction = s.fixed;
      c.essential = s.essential;
      break;
    case Template::Essential: c = templates::essentialRationing(s.name, s.normal, s.austere, s.socLow, s.hyst, s.offFirst, s.socOff,
                                                                   {s.sched, s.startMin, s.endMin, s.socMin});
      break;
    case Template::Solar: c = templates::solarSurplus(s.name, s.nominalW, s.surplusW, s.socMin, s.minOnS); break;
    case Template::GridOnly: c = templates::gridOnly(s.name); break;
    case Template::Schedule: c = templates::scheduleIf(s.name, s.startMin, s.endMin, s.socMin); break;
    case Template::Outage:
      c = s.sched == templates::SchedMode::None
              ? templates::onOutage(s.name, uint32_t(s.offAfterMin) * 60)
              : templates::onOutage(s.name, uint32_t(s.offAfterMin) * 60, int16_t(s.startMin), int16_t(s.endMin));
      break;
  }
  strncpy(c.name, s.name, sizeof c.name - 1);
  c.name[sizeof c.name - 1] = 0;
  c.nominalW = s.nominalW;
  return c;
}

// ---------------------------------------------------------------- JSON

namespace {

const char* const ACTIONS[] = {"off", "on", "cycle", "onfor"};

bool parseTemplate(const char* s, Template& t) {
  for (uint8_t i = 0; i <= uint8_t(Template::Outage); i++)
    if (s && strcmp(s, toString(Template(i))) == 0) {
      t = Template(i);
      return true;
    }
  return false;
}

bool parseAction(JsonVariantConst v, Action& a, ActionType defaultType) {
  if (v.isNull()) return true;  // ausente: se queda el valor por defecto
  const char* type = v["type"] | ACTIONS[uint8_t(defaultType)];
  for (uint8_t i = 0; i < 4; i++)
    if (strcmp(type, ACTIONS[i]) == 0) {
      a = {ActionType(i), uint32_t(v["on"] | 0UL), uint32_t(v["off"] | 0UL)};
      return true;
    }
  return false;
}

void writeAction(JsonObject o, const Action& a) {
  o["type"] = ACTIONS[uint8_t(a.type)];
  if (a.type == ActionType::Cycle || a.type == ActionType::OnFor) o["on"] = a.onS;
  if (a.type == ActionType::Cycle) o["off"] = a.offS;
}

void copyStr(char* dst, size_t size, const char* src) {
  strncpy(dst, src ? src : "", size - 1);
  dst[size - 1] = 0;
}

}  // namespace

const char* decodeConfig(const char* json, size_t len, AppConfig& out, RelayConfig* built) {
  JsonDocument doc;
  if (deserializeJson(doc, json, len)) return TXT("configuracion: JSON no valido");
  int schema = doc["schema"] | 0;
  if (schema != CONFIG_SCHEMA) return TXT("configuracion: version de esquema no soportada");

  // En el montón, no en la pila: AppConfig + 8 RelayConfig son ~4,5 KB y la pila principal del ESP8266 es
  // de 4 KB (desbordarla corrompía la memoria del sistema y colgaba la placa). Se rellena aparte y solo se
  // copia a `out` si todo es válido.
  std::unique_ptr<AppConfig> cfgPtr(new AppConfig());
  std::unique_ptr<RelayConfig[]> tmp(new RelayConfig[MAX_RELAYS]);
  if (!cfgPtr || !tmp) return TXT("configuracion: sin memoria");
  AppConfig& cfg = *cfgPtr;
  cfg.dryRun = doc["dryRun"] | true;
  cfg.solar = doc["solar"] | false;
  cfg.batteryAh = doc["batteryAh"] | 100.0f;
  cfg.batteryCells = doc["batteryCells"] | cfg.batteryCells;
  const char* socSrc = doc["socSource"] | (cfg.socFromInverter ? "inverter" : "estimator");
  cfg.socFromInverter = !strcmp(socSrc, "inverter");
  if (!cfg.socFromInverter && strcmp(socSrc, "estimator")) return TXT("configuracion: fuente de SOC desconocida");
  JsonObjectConst sf = doc["safety"];
  cfg.safety.criticalSocPct = sf["criticalSoc"] | cfg.safety.criticalSocPct;
  cfg.safety.criticalHystPct = sf["criticalHyst"] | cfg.safety.criticalHystPct;
  cfg.safety.staggerS = sf["staggerS"] | cfg.safety.staggerS;
  cfg.safety.maxTotalW = sf["maxTotalW"] | cfg.safety.maxTotalW;
  if (const char* e = validate(cfg.safety)) return e;
  if (!(cfg.batteryAh >= 10 && cfg.batteryAh <= 2000)) return TXT("configuracion: capacidad de bateria fuera de rango");
  if (cfg.batteryCells < 4 || cfg.batteryCells > 16) return TXT("configuracion: celdas de bateria entre 4 y 16");

  JsonArrayConst relays = doc["relays"];
  if (relays.size() > MAX_RELAYS) return TXT("configuracion: demasiados reles");
  for (JsonObjectConst r : relays) {
    RelaySpec& s = cfg.relays[cfg.nRelays];
    copyStr(s.name, sizeof s.name, r["name"]);
    copyStr(s.host, sizeof s.host, r["host"]);
    if (!s.host[0]) return TXT("rele: falta la direccion (host)");
    s.open = r["open"] | false;
    if (!parseTemplate(r["template"], s.tpl)) return TXT("rele: plantilla desconocida");
    s.nominalW = r["nominalW"] | 0.0f;
    s.essential = r["essential"] | false;
    if (!parseAction(r["fixed"], s.fixed, ActionType::Off)) return TXT("rele: accion fija desconocida");
    if (!parseAction(r["normal"], s.normal, ActionType::Cycle)) return TXT("rele: rutina normal no valida");
    if (!parseAction(r["austere"], s.austere, ActionType::Cycle)) return TXT("rele: rutina austera no valida");
    s.socLow = r["socLow"] | s.socLow;
    s.hyst = r["hyst"] | s.hyst;
    s.offFirst = r["offFirst"] | false;
    s.socOff = r["socOff"] | 0.0f;
    if (!(s.socOff >= 0 && s.socOff < 100)) return TXT("rele: corte por bateria fuera de 0-99 %");
    const char* sched = r["sched"] | "";
    s.sched = !strcmp(sched, "on") ? templates::SchedMode::On : !strcmp(sched, "off") ? templates::SchedMode::Off
                                                                                    : templates::SchedMode::None;
    if (sched[0] && s.sched == templates::SchedMode::None) return TXT("rele: horario desconocido");
    s.surplusW = r["surplusW"] | s.surplusW;
    s.socMin = r["socMin"] | s.socMin;
    s.minOnS = r["minOnS"] | s.minOnS;
    s.startMin = r["startMin"] | s.startMin;
    s.endMin = r["endMin"] | s.endMin;
    s.offAfterMin = r["offAfterMin"] | s.offAfterMin;
    if (s.offAfterMin < 1 || s.offAfterMin > 720) return TXT("rele: apagar tras volver la red: entre 1 min y 12 h");
    tmp[cfg.nRelays] = buildRelay(s);
    if (const char* e = validate(tmp[cfg.nRelays])) return e;
    cfg.nRelays++;
  }

  out = cfg;
  for (uint8_t i = 0; i < cfg.nRelays; i++) built[i] = tmp[i];
  return nullptr;
}

size_t encodeConfig(const AppConfig& cfg, char* buf, size_t size) {
  JsonDocument doc;
  doc["schema"] = CONFIG_SCHEMA;
  doc["dryRun"] = cfg.dryRun;
  doc["solar"] = cfg.solar;
  doc["batteryAh"] = cfg.batteryAh;
  doc["batteryCells"] = cfg.batteryCells;
  doc["socSource"] = cfg.socFromInverter ? "inverter" : "estimator";
  JsonObject sf = doc["safety"].to<JsonObject>();
  sf["criticalSoc"] = cfg.safety.criticalSocPct;
  sf["criticalHyst"] = cfg.safety.criticalHystPct;
  sf["staggerS"] = cfg.safety.staggerS;
  sf["maxTotalW"] = cfg.safety.maxTotalW;
  JsonArray relays = doc["relays"].to<JsonArray>();
  for (uint8_t i = 0; i < cfg.nRelays; i++) {
    const RelaySpec& s = cfg.relays[i];
    JsonObject r = relays.add<JsonObject>();
    r["name"] = s.name;
    r["host"] = s.host;
    if (s.open) r["open"] = true;
    r["template"] = toString(s.tpl);
    r["nominalW"] = s.nominalW;
    switch (s.tpl) {
      case Template::Fixed:
        writeAction(r["fixed"].to<JsonObject>(), s.fixed);
        r["essential"] = s.essential;
        break;
      case Template::Essential:
        writeAction(r["normal"].to<JsonObject>(), s.normal);
        writeAction(r["austere"].to<JsonObject>(), s.austere);
        r["socLow"] = s.socLow;
        r["hyst"] = s.hyst;
        r["offFirst"] = s.offFirst;
        if (s.socOff > 0) r["socOff"] = s.socOff;
        if (s.sched != templates::SchedMode::None) {
          r["sched"] = s.sched == templates::SchedMode::On ? "on" : "off";
          r["startMin"] = s.startMin;
          r["endMin"] = s.endMin;
          r["socMin"] = s.socMin;
        }
        break;
      case Template::Solar:
        r["surplusW"] = s.surplusW;
        r["socMin"] = s.socMin;
        r["minOnS"] = s.minOnS;
        break;
      case Template::GridOnly: break;
      case Template::Schedule:
        r["startMin"] = s.startMin;
        r["endMin"] = s.endMin;
        r["socMin"] = s.socMin;
        break;
      case Template::Outage:
        r["offAfterMin"] = s.offAfterMin;
        if (s.sched != templates::SchedMode::None) {  // solo dentro de una franja
          r["sched"] = "on";
          r["startMin"] = s.startMin;
          r["endMin"] = s.endMin;
        }
        break;
    }
  }
  size_t n = serializeJson(doc, buf, size);
  return n < size ? n : 0;  // serializeJson trunca si no cabe
}
