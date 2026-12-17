#include "WebApi.h"
#include "Text.h"

#include <ArduinoJson.h>
#include <stdio.h>

namespace {

// JSON no admite NaN: los datos desconocidos van como null.
void num(JsonObject o, const char* key, float v, int decimals) {
  if (isnan(v)) {
    o[key] = nullptr;
    return;
  }
  float p = decimals == 0 ? 1 : decimals == 1 ? 10 : 100;
  o[key] = roundf(v * p) / p;
}

const char* actionName(ActionType t) {
  switch (t) {
    case ActionType::Off: return "off";
    case ActionType::On: return "on";
    case ActionType::Cycle: return "cycle";
    case ActionType::OnFor: return "onfor";
  }
  return "?";
}

size_t done(int n, size_t size) { return n < 0 || size_t(n) >= size ? 0 : size_t(n); }

}  // namespace

size_t encodeStatus(const StatusView& v, char* buf, size_t size) {
  JsonDocument doc;
  doc["version"] = v.version;
  doc["uptime"] = v.uptimeS;
  if (v.epoch) doc["time"] = v.epoch;
  else doc["time"] = nullptr;
  doc["dryRun"] = v.dryRun;
  doc["solar"] = v.solar;
  doc["inverterOk"] = v.inverterOk;
  doc["batteryCritical"] = v.batteryCritical;
  doc["reads"] = v.reads;
  doc["fails"] = v.fails;
  doc["heap"] = v.freeHeap;
  if (v.inverterInfo && *v.inverterInfo) doc["inverterInfo"] = v.inverterInfo;

  JsonObject inv = doc["inverter"].to<JsonObject>();
  if (v.state) {
    const InverterState& s = v.state->inv;
    inv["mode"] = toString(s.mode);
    inv["grid"] = v.state->gridPresent();
    num(inv, "gridV", s.gridVoltageV, 1);
    num(inv, "pvW", s.pvPowerW, 0);
    num(inv, "loadW", s.loadPowerW, 0);
    num(inv, "loadVA", s.loadApparentVA, 0);
    num(inv, "batV", s.batteryVoltageV, 1);
    num(inv, "batA", s.batteryCurrentA, 1);
    num(inv, "outV", s.outputVoltageV, 1);
    num(inv, "tempC", s.temperatureC, 0);
    inv["alarms"] = s.alarms;
    inv["fault"] = s.vendorFault;
    JsonObject soc = doc["soc"].to<JsonObject>();
    num(soc, "combined", v.state->socPct, 1);
    num(soc, "voltage", v.socVoltage, 0);
    num(soc, "inverter", s.batterySocPct, 0);
  }

  JsonArray relays = doc["relays"].to<JsonArray>();
  for (uint8_t i = 0; i < v.nRelays && i < MAX_RELAYS; i++) {
    const RelayView& r = v.relays[i];
    JsonObject o = relays.add<JsonObject>();
    o["name"] = r.name;
    o["action"] = actionName(r.cmd.action.type);
    if (r.cmd.action.type == ActionType::Cycle || r.cmd.action.type == ActionType::OnFor) o["onS"] = r.cmd.action.onS;
    if (r.cmd.action.type == ActionType::Cycle) o["offS"] = r.cmd.action.offS;
    o["reason"] = toString(r.cmd.reason);
    if (r.cmd.rule >= 0) o["rule"] = r.cmd.rule + 1;  // numeradas desde 1 para las personas
    if (r.step == RuleStep::BatteryCut) o["step"] = "bateria";
    if (r.step == RuleStep::Schedule) o["step"] = "horario";
    o["manual"] = r.manual;
    o["reachable"] = r.reachable;
    o["energized"] = r.energized;
    if (r.phaseKnown) {
      JsonObject ph = o["phase"].to<JsonObject>();
      ph["on"] = r.phaseOn;
      ph["left"] = r.phaseLeftS;
    }
    if (r.nextRule >= 0) {
      JsonObject nx = o["next"].to<JsonObject>();
      nx["rule"] = r.nextRule + 1;
      nx["action"] = actionName(r.nextAction.type);
      if (r.nextAction.type == ActionType::Cycle || r.nextAction.type == ActionType::OnFor) nx["onS"] = r.nextAction.onS;
      if (r.nextAction.type == ActionType::Cycle) nx["offS"] = r.nextAction.offS;
      nx["in"] = r.nextInS;
    }
    if (r.forcedLeftS) o["forcedLeft"] = r.forcedLeftS;
    if (r.manualLeftS) o["manualLeft"] = r.manualLeftS;
    if (r.holdLeftS) o["holdLeft"] = r.holdLeftS;
    if (!r.autoMode) o["auto"] = false;
    if (r.link && *r.link) o["link"] = r.link;
    if (r.fw && *r.fw) o["fw"] = r.fw;
  }
  if (v.espnowBadKey) doc["espnowBadKey"] = true;
  doc["maxRelays"] = MAX_RELAYS;  // la web no deja añadir más de los que caben en esta placa
  size_t n = serializeJson(doc, buf, size);
  return n < size ? n : 0;
}

size_t sampleCsvHeader(char* buf, size_t size) {
  return done(snprintf(buf, size, TXT("t,sin_hora,fv_w,carga_w,bat_v,bat_a,red_v,soc,red,bateria,alarma,sin_inversor,reles,red_hz\n")),
              size);
}

size_t sampleCsv(const Sample& s, char* buf, size_t size) {
  bool noClock = s.t & TIME_UPTIME_FLAG;
  char soc[8] = "";
  if (s.socHalf != 255) snprintf(soc, sizeof soc, "%.1f", s.socHalf / 2.0);
  return done(snprintf(buf, size, TXT("%lu,%d,%d,%d,%.2f,%.1f,%.1f,%s,%d,%d,%d,%d,%u,%.1f\n"),
                       (unsigned long)(s.t & ~TIME_UPTIME_FLAG), noClock, s.pvW, s.loadW, s.batCv / 100.0,
                       s.batDa / 10.0, s.gridDv / 10.0, soc, s.flags & 1, (s.flags >> 1) & 1, (s.flags >> 2) & 1,
                       (s.flags >> 3) & 1, unsigned(s.relaysOn), s.gridDHz / 10.0),
              size);
}

size_t eventCsvHeader(char* buf, size_t size) {
  return done(snprintf(buf, size, TXT("t,sin_hora,evento,rele,motivo,regla,accion,on_min,off_min,valor\n")), size);
}

size_t eventCsv(const Event& e, char* buf, size_t size) {
  const char* reason = e.type == EventType::RelayChange ? toString(Reason(e.reason)) : "";
  return done(snprintf(buf, size, TXT("%lu,%d,%s,%u,%s,%d,%s,%u,%u,%u\n"), (unsigned long)(e.t & ~TIME_UPTIME_FLAG),
                       (e.t & TIME_UPTIME_FLAG) ? 1 : 0, toString(e.type), unsigned(e.relay), reason, e.rule + 1,
                       actionName(ActionType(e.actionType)), unsigned(e.onMin), unsigned(e.offMin), unsigned(e.value)),
              size);
}
