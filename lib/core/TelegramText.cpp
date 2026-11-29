#include "TelegramText.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace {

// Siguiente palabra de `p` (separada por espacios) copiada en `out`; avanza `p`.
bool nextWord(const char*& p, char* out, size_t size) {
  while (*p == ' ') p++;
  if (!*p) return false;
  size_t n = 0;
  while (*p && *p != ' ') {
    if (n + 1 < size) out[n++] = char(tolower((unsigned char)*p));
    p++;
  }
  out[n] = 0;
  return true;
}

bool startsWithNoCase(const char* name, const char* prefix) {
  for (; *prefix; name++, prefix++)
    if (tolower((unsigned char)*name) != *prefix) return false;
  return true;
}

int8_t findRelay(const char* word, const char* const* names, uint8_t n) {
  char* end;
  long num = strtol(word, &end, 10);
  if (*word && !*end) return num >= 1 && num <= n ? int8_t(num - 1) : -1;
  for (uint8_t i = 0; i < n; i++)
    if (names[i] && startsWithNoCase(names[i], word)) return int8_t(i);
  return -1;
}

// "30m", "2h", "90" (minutos). 0 si no se entiende.
uint32_t parseDuration(const char* w) {
  char* end;
  long v = strtol(w, &end, 10);
  if (v <= 0 || end == w) return 0;
  if (!*end || strcmp(end, "m") == 0 || strcmp(end, "min") == 0) return uint32_t(v) * 60;
  if (strcmp(end, "h") == 0) return uint32_t(v) * 3600;
  return 0;
}

const char* actionText(const Action& a, char* buf, size_t size) {
  switch (a.type) {
    case ActionType::Off: return "apagado";
    case ActionType::On: return "encendido";
    case ActionType::Cycle:
      snprintf(buf, size, "rutina %lu/%lu min", (unsigned long)(a.onS / 60), (unsigned long)(a.offS / 60));
      return buf;
    case ActionType::OnFor:
      snprintf(buf, size, "encendido %lu min", (unsigned long)(a.onS / 60));
      return buf;
  }
  return "?";
}

}  // namespace

TgRequest parseTelegram(const char* text, const char* const* names, uint8_t n) {
  TgRequest r;
  const char* p = text ? text : "";
  char w[24];
  if (!nextWord(p, w, sizeof w)) return r;
  char* at = strchr(w, '@');  // "/estado@MiBot" en grupos
  if (at) *at = 0;

  auto is = [&](const char* a, const char* b = nullptr, const char* c = nullptr, const char* d = nullptr) {
    return !strcmp(w, a) || (b && !strcmp(w, b)) || (c && !strcmp(w, c)) || (d && !strcmp(w, d));
  };
  // Órdenes en palabras, sin barra: "encender", "apagar nevera", "encender 2h", "auto". Con un solo relé no hace
  // falta nombrarlo. Sin tiempo: hasta que cambie la red (máx. 24 h), como el botón directo.
  bool on = is("encender", "/encender", "prender", "on"), off = is("apagar", "/apagar", "off");
  if (on || off || is("auto", "/auto", "automatico", "automático")) {
    r.cmd = on || off ? TgCmd::Force : TgCmd::Release;
    r.action = on ? Action::on() : Action::off();
    r.durationS = TG_UNTIL_GRID_S;
    r.relay = n == 1 ? 0 : -1;
    while (nextWord(p, w, sizeof w)) {
      uint32_t d = parseDuration(w);
      int8_t k = findRelay(w, names, n);
      if (d && k < 0) r.durationS = d > 24 * 3600UL ? 24 * 3600UL : d;  // "2" es un relé si existe; "2h", un tiempo
      else if (k >= 0) r.relay = k;
      else {
        r.error = "no entiendo esa palabra: di el rele (numero o nombre) y, si quieres, un tiempo (30m, 2h)";
        return r;
      }
    }
    if (r.relay < 0) r.error = "¿que rele? p. ej. \"encender 1\" o \"apagar nevera\"";
    return r;
  }
  if (is("/estado", "/status", "/start", "/menu") || is("estado", "menu")) {
    r.cmd = TgCmd::Status;  // el menú con botones
  } else if (!strcmp(w, "/actualizar")) {
    r.cmd = TgCmd::Update;
  } else if (is("/ayuda", "/help", "ayuda")) {
    r.cmd = TgCmd::Help;
  } else if (!strcmp(w, "/forzar") || !strcmp(w, "/liberar")) {
    bool force = w[1] == 'f';
    r.cmd = force ? TgCmd::Force : TgCmd::Release;
    if (!nextWord(p, w, sizeof w) || (r.relay = findRelay(w, names, n)) < 0) {
      r.error = "rele no encontrado: usa su numero o el principio de su nombre";
      return r;
    }
    if (!force) return r;
    if (!nextWord(p, w, sizeof w) || (strcmp(w, "on") && strcmp(w, "off"))) {
      r.error = "indica on u off, p. ej. /forzar 1 on 2h";
      return r;
    }
    r.action = w[1] == 'n' ? Action::on() : Action::off();
    r.durationS = TG_DEFAULT_FORCE_S;
    if (nextWord(p, w, sizeof w) && !(r.durationS = parseDuration(w))) {
      r.error = "tiempo no valido: usa 30m, 2h o minutos";
      return r;
    }
    if (r.durationS > 24 * 3600UL) r.durationS = 24 * 3600UL;
  }
  return r;
}

const char* telegramHelp() {
  return "LoadPilot\n"
         "Usa el panel de abajo: Estado y un boton por rele (si no lo ves, envia /start).\n"
         "O escribe:\n"
         "encender / apagar - el rele (si hay varios: encender 1, apagar nevera), hasta que cambie la red\n"
         "encender 2h / apagar 30m - durante un tiempo\n"
         "auto - vuelve a sus reglas\n"
         "Firmware (admin): enviame el .bin y elige donde instalarlo (LoadPilot o reles)\n"
         "La proteccion de bateria sigue activa aunque fuerces un rele.";
}

size_t formatStatusText(const StatusView& v, char* buf, size_t size) {
  size_t used = 0;
  auto add = [&](const char* fmt, auto... args) {
    if (used >= size) return;
    int k = snprintf(buf + used, size - used, fmt, args...);
    if (k > 0) used += size_t(k) < size - used ? size_t(k) : size - used - 1;
  };
  auto put = [&](const char* text) { add("%s", text); };  // textos fijos, sin formato
  if (v.state) {
    const InverterState& s = v.state->inv;
    add("%s · %s\n", v.state->gridPresent() ? "Hay red" : "SIN RED", toString(s.mode));
    if (!isnan(v.state->socPct)) add("Bateria: %.0f %% · %.1f V · %+.0f A\n", v.state->socPct, s.batteryVoltageV, s.batteryCurrentA);
    else add("Bateria: %.1f V · %+.0f A\n", s.batteryVoltageV, s.batteryCurrentA);
    add("Consumo: %.0f W", isnan(s.loadPowerW) ? 0.0f : s.loadPowerW);
    if (!isnan(s.pvPowerW) && s.pvPowerW > 1) add(" · FV: %.0f W", s.pvPowerW);
    put("\n");
  }
  if (!v.inverterOk) put("Inversor SIN DATOS\n");
  if (v.batteryCritical) put("BATERIA CRITICA: cargas no esenciales apagadas\n");
  for (uint8_t i = 0; i < v.nRelays && i < MAX_RELAYS; i++) {
    const RelayView& r = v.relays[i];
    char a[32];
    add("%u. %s: %s (%s)%s%s\n", unsigned(i + 1), r.name, actionText(r.cmd.action, a, sizeof a), toString(r.cmd.reason),
        r.manual ? " · manual" : "", r.reachable ? "" : " · NO RESPONDE");
  }
  if (v.dryRun) put("Modo observacion: no se ordena nada a los reles\n");
  return used;
}

bool isAlert(EventType t) {
  switch (t) {
    case EventType::GridLost:
    case EventType::GridBack:
    case EventType::InverterLost:
    case EventType::InverterBack:
    case EventType::BatteryCritical:
    case EventType::ManualOverride:
    case EventType::Boot:
      return true;
    default:
      return false;
  }
}

size_t formatEventText(const Event& e, const char* relayName, char* buf, size_t size) {
  int k = 0;
  switch (e.type) {
    case EventType::GridLost: k = snprintf(buf, size, "Se fue la red. Funcionando con bateria."); break;
    case EventType::GridBack:  // value: 1 = por la tensión, 2 = por los bits del inversor (ver SystemState)
      k = snprintf(buf, size, "Volvio la red%s. Los reles pasan a sus reglas con red.",
                   e.value == 3 ? " (tension y bits del inversor)" : e.value == 2 ? " (bits del inversor; la tension marca 0)"
                                                    : e.value == 1 ? " (por la tension)" : "");
      break;
    case EventType::InverterLost: k = snprintf(buf, size, "No hay datos del inversor: los reles siguen con su ultima orden."); break;
    case EventType::InverterBack: k = snprintf(buf, size, "El inversor vuelve a responder."); break;
    case EventType::BatteryCritical:
      k = snprintf(buf, size, "BATERIA CRITICA (%.0f %%): apagadas las cargas no esenciales.", e.value / 2.0);
      break;
    case EventType::ManualOverride:
      k = snprintf(buf, size, "%s se cambio a mano: se respeta un tiempo y luego vuelve a sus reglas.",
                   relayName ? relayName : "Un rele");
      break;
    case EventType::Boot: k = snprintf(buf, size, "LoadPilot arranco (arranques seguidos: %u).", unsigned(e.value)); break;
    default: k = 0; if (size) buf[0] = 0; break;
  }
  return k < 0 || size_t(k) >= size ? 0 : size_t(k);
}
