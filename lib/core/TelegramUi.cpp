#include "TelegramUi.h"

#include "Text.h"

// Los formatos son TXT("…") (en flash en el ESP8266): no son literales para el compilador, pero sí fijos.
#pragma GCC diagnostic ignored "-Wformat-security"
#pragma GCC diagnostic ignored "-Wformat-nonliteral"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace {

// Escritor de texto que nunca se pasa del búfer (trunca).
struct Out {
  char* b;
  size_t size, n = 0;
  Out(char* buf, size_t s) : b(buf), size(s) {
    if (size) b[0] = 0;
  }
  template <typename... A>
  void f(const char* fmt, A... args) {
    if (n + 1 >= size) return;
    int k = snprintf(b + n, size - n, fmt, args...);
    if (k > 0) n += size_t(k) < size - n ? size_t(k) : size - n - 1;
  }
  void s(const char* t) { f("%s", t); }
};

bool energized(const RelayView& r) { return r.phaseKnown ? r.phaseOn : r.energized; }

const char* actionWord(const Action& a, char* buf, size_t size) {
  switch (a.type) {
    case ActionType::Off: return "apagado";
    case ActionType::On: return "encendido";
    case ActionType::Cycle:
      snprintf(buf, size, "rutina %lu/%lu min", (unsigned long)(a.onS / 60), (unsigned long)(a.offS / 60));
      return buf;
    case ActionType::OnFor: {
      char d[24];
      tgDuration(a.onS, d, sizeof d);
      snprintf(buf, size, "encendido %s", d);
      return buf;
    }
  }
  return "?";
}

void reasonText(Out& o, const RelayView& r) {
  o.s(toString(r.cmd.reason));
  if (r.cmd.rule >= 0 && r.cmd.reason == Reason::Rule) o.f(TXT(" %d"), r.cmd.rule + 1);
  if (r.step == RuleStep::BatteryCut) o.f(TXT(" (corte por batería)"));
  if (r.step == RuleStep::Schedule) o.f(TXT(" (horario)"));
}

TgRole roleFromWord(const char* w, size_t n, bool& ok) {
  ok = true;
  auto is = [&](const char* s) { return strlen(s) == n && !strncmp(w, s, n); };
  if (is("admin") || is("a")) return TgRole::Admin;
  if (is("control") || is("c")) return TgRole::Control;
  if (is("ver") || is("v")) return TgRole::View;
  ok = false;
  return TgRole::View;
}

}  // namespace

const char* toString(TgRole r) {
  switch (r) {
    case TgRole::Admin: return "admin";
    case TgRole::Control: return "control";
    default: return "ver";
  }
}

uint8_t parseChats(const char* csv, TgChat* out, uint8_t max, const char** err) {
  const char* e = nullptr;
  uint8_t n = 0;
  const char* p = csv ? csv : "";
  while (*p) {
    while (*p == ' ') p++;
    if (!*p) break;
    char* end;
    long long id = strtoll(p, &end, 10);
    if (end == p || id == 0) {
      e = "chats: números separados por comas, cada uno con :admin, :control o :ver si quieres";
      break;
    }
    p = end;
    TgRole role = TgRole::Admin;
    if (*p == ':') {
      const char* w = ++p;
      while (*p && *p != ',' && *p != ' ') p++;
      bool ok;
      char low[12] = "";
      size_t len = size_t(p - w) < sizeof low ? size_t(p - w) : sizeof low - 1;
      for (size_t i = 0; i < len; i++) low[i] = char(tolower((unsigned char)w[i]));
      role = roleFromWord(low, size_t(p - w), ok);
      if (!ok) {
        e = "rol desconocido: usa admin, control o ver";
        break;
      }
    }
    if (n >= max) {
      e = "chats: máximo 4";
      break;
    }
    out[n].id = id;
    out[n].role = role;
    n++;
    while (*p == ' ') p++;
    if (*p == ',') p++;
    else if (*p) {
      e = "chats: separa los ids con comas";
      break;
    }
  }
  if (err) *err = e;
  return e ? 0 : n;
}

// ---------------------------------------------------------------- teclado

void TgKeyboard::clear() {
  n_ = 0;
  buttons_ = inRow_ = 0;
  overflow_ = closed_ = false;
  buf_[0] = 0;
}

void TgKeyboard::put(const char* s) {
  size_t k = strlen(s);
  if (n_ + k + 4 >= sizeof buf_) {  // deja sitio para cerrar "]]}"
    overflow_ = true;
    return;
  }
  memcpy(buf_ + n_, s, k + 1);
  n_ += k;
}

void TgKeyboard::button(const char* text, const char* data) {
  if (closed_ || overflow_) return;
  size_t mark = n_;
  put(buttons_ == 0 ? "{\"inline_keyboard\":[[" : inRow_ == 0 ? ",[" : ",");
  put("{\"text\":\"");
  for (const char* c = text; *c; c++) {  // los nombres de relés los pone el usuario: escapar comillas
    char e[3] = {*c, 0, 0};
    if (*c == '"' || *c == '\\') e[0] = '\\', e[1] = *c;
    put(e);
  }
  put("\",\"callback_data\":\"");
  put(data);
  put("\"}");
  if (overflow_) {  // no cabe entero: se quita lo que se escribió
    n_ = mark;
    buf_[n_] = 0;
    return;
  }
  buttons_++;
  inRow_++;
}

void TgKeyboard::buttonF(const char* textTxt, const char* data) {
  char t[48];
  snprintf(t, sizeof t, textTxt);  // TXT(): se copia a RAM con la única función que la lee de la flash
  button(t, data);
}

void TgKeyboard::row() {
  if (inRow_ && !closed_ && !overflow_) {
    put("]");
    inRow_ = 0;
  }
}

const char* TgKeyboard::json() {
  if (!buttons_) return "";
  if (!closed_) {
    if (inRow_) {
      memcpy(buf_ + n_, "]", 2);
      n_ += 1;
      inRow_ = 0;
    }
    memcpy(buf_ + n_, "]}", 3);
    n_ += 2;
    closed_ = true;
  }
  return buf_;
}

// ---------------------------------------------------------------- botones

TgCallback parseCallback(const char* d, uint8_t nRelays) {
  TgCallback c;
  if (!d || !*d) return c;
  auto relayAt = [&](const char* p) -> int8_t {
    char* end;
    long v = strtol(p, &end, 10);
    return (end != p && v >= 0 && v < nRelays) ? int8_t(v) : -1;
  };
  switch (d[0]) {
    case 'h':
      c.act = TgAct::Home;
      break;
    case 'r':
    case 'n':
    case 'f':
    case 'a':
      if ((c.relay = relayAt(d + 1)) < 0) return TgCallback();
      c.act = d[0] == 'r' ? TgAct::Relay : d[0] == 'n' ? TgAct::AskOn : d[0] == 'f' ? TgAct::AskOff : TgAct::Auto;
      c.fromHome = strstr(d, ",h") != nullptr;
      break;
    case 'F': {  // F<relé>,<1|0>,<minutos>
      int r, on, m;
      if (sscanf(d + 1, "%d,%d,%d", &r, &on, &m) != 3 || r < 0 || r >= nRelays || (on != 0 && on != 1) || m < 1 ||
          m > TG_UNTIL_GRID_MIN)
        return TgCallback();
      c.act = TgAct::Force;
      c.relay = int8_t(r);
      c.on = on == 1;
      c.minutes = uint16_t(m);
      c.fromHome = strstr(d, ",h") != nullptr;
      break;
    }
    case 'u':
      if (d[1] == 'm' && !d[2]) c.act = TgAct::FwMaster;
      else if (d[1] == 'a' && !d[2]) c.act = TgAct::FwAll;
      else if (d[1] == 'x' && !d[2]) c.act = TgAct::FwCancel;
      else if (d[1] == 'r' && (c.relay = relayAt(d + 2)) >= 0) c.act = TgAct::FwRelay;
      else return TgCallback();
      break;
    default:
      break;
  }
  return c;
}

bool tgAllowed(TgRole role, TgAct act) {
  switch (act) {
    case TgAct::Home:
    case TgAct::Relay:
      return true;
    case TgAct::AskOn:
    case TgAct::AskOff:
    case TgAct::Force:
    case TgAct::Auto:
      return role != TgRole::View;
    case TgAct::FwMaster:
    case TgAct::FwRelay:
    case TgAct::FwAll:
    case TgAct::FwCancel:
      return role == TgRole::Admin;
    default:
      return false;
  }
}

// ---------------------------------------------------------------- pantallas

size_t tgDuration(uint32_t s, char* buf, size_t size) {
  int k;
  if (s < 60) k = snprintf(buf, size, "%lu s", (unsigned long)s);
  else if (s < 3600) k = snprintf(buf, size, "%lu min", (unsigned long)((s + 30) / 60));
  else if ((s + 30) / 60 % 60 == 0) k = snprintf(buf, size, "%lu h", (unsigned long)((s + 30) / 3600));
  else k = snprintf(buf, size, "%lu h %lu min", (unsigned long)(s / 3600), (unsigned long)((s % 3600 + 30) / 60 % 60));
  return k < 0 ? 0 : size_t(k) < size ? size_t(k) : size - 1;
}

namespace {
// Lo que el usuario ve como "está encendido": lo forzado manda (aunque espere su tiempo mínimo), si no, el relé.
bool lookOn(const RelayView& r) { return r.forcedLeftS ? r.forcedOn : energized(r); }

// Línea de espera por el tiempo mínimo: "⏳ Se enciende en 2 min 40 s (…)".
void holdLine(Out& o, const RelayView& r) {
  if (!r.holdLeftS) return;
  char d[24];
  tgDuration(r.holdLeftS, d, sizeof d);
  if (r.cmd.reason == Reason::MinOffTime)
    o.f(TXT("⏳ Se enciende en %s: debe estar apagado un tiempo mínimo (protege el motor)\n"), d);
  else
    o.f(TXT("⏳ Se apaga en %s: debe estar encendido un tiempo mínimo\n"), d);
}

void forcedLine(Out& o, const RelayView& r) {
  char d[24];
  if (r.forcedLeftS > 8 * 3600UL + 60) {  // el directo: "hasta que cambie la red" (máx. 24 h)
    o.f(TXT("✋ %s por ti hasta que cambie la red\n"), r.forcedOn ? "Encendido" : "Apagado");
  } else if (r.forcedLeftS) {
    tgDuration(r.forcedLeftS, d, sizeof d);
    o.f(TXT("✋ %s por ti: %s más\n"), r.forcedOn ? "Encendido" : "Apagado", d);
  }
  if (r.manualLeftS) {
    tgDuration(r.manualLeftS, d, sizeof d);
    o.f(TXT("✋ Cambiado en el propio relé: se respeta %s más\n"), d);
  }
}

// Botón de un toque: lo contrario de lo que se ve, hasta que cambie la red.
void toggleButton(TgKeyboard& kb, const RelayView& r, uint8_t i, bool withName) {
  bool on = lookOn(r);
  char label[48], data[16];
  if (withName) snprintf(label, sizeof label, on ? "⚫ Apagar %s" : "🟢 Encender %s", r.name);
  else snprintf(label, sizeof label, "%s", on ? "⚫ Apagar ya" : "🟢 Encender ya");
  snprintf(data, sizeof data, "F%u,%u,%u,h", unsigned(i), on ? 0u : 1u, unsigned(TG_UNTIL_GRID_MIN));
  kb.button(label, data);
}
}  // namespace

size_t tgHome(const StatusView& v, TgRole role, char* text, size_t size, TgKeyboard& kb) {
  Out o(text, size);
  kb.clear();
  if (v.state) {
    const InverterState& s = v.state->inv;
    o.f(TXT("%s · %s\n"), v.state->gridPresent() ? "⚡ Hay red" : "🔌 SIN RED", toString(s.mode));
    if (!isnan(v.state->socPct)) o.f(TXT("🔋 %.0f %% · %.1f V · %+.0f A\n"), v.state->socPct, s.batteryVoltageV, s.batteryCurrentA);
    else o.f(TXT("🔋 %.1f V · %+.0f A\n"), s.batteryVoltageV, s.batteryCurrentA);
    o.f(TXT("🏠 %.0f W"), isnan(s.loadPowerW) ? 0.0f : s.loadPowerW);
    if (v.solar && !isnan(s.pvPowerW)) o.f(TXT(" · ☀️ %.0f W"), s.pvPowerW);
    o.f(TXT("\n"));
  }
  if (!v.inverterOk) o.f(TXT("⚠️ El inversor no responde: los relés siguen con su última orden\n"));
  if (v.batteryCritical) o.f(TXT("🪫 BATERÍA CRÍTICA: cargas no esenciales apagadas\n"));
  if (v.dryRun) o.f(TXT("👀 Modo observación: no se ordena nada a los relés\n"));
  if (v.espnowBadKey) o.f(TXT("⚠️ Un relé usa otra contraseña: revisa Ajustes → Conexión\n"));
  char a[40], label[40], data[8];
  for (uint8_t i = 0; i < v.nRelays && i < MAX_RELAYS; i++) {
    const RelayView& r = v.relays[i];
    const char* icon = !r.reachable ? "⚠️" : energized(r) ? "🟢" : "⚫";
    o.f(TXT("\n%s %s · %s\n"), icon, r.name, energized(r) ? "ENCENDIDO" : "APAGADO");
    if (r.forcedLeftS || r.manualLeftS) forcedLine(o, r);
    else o.f(TXT("🤖 Automático: %s\n"), actionWord(r.cmd.action, a, sizeof a));
    holdLine(o, r);
    if (!r.reachable) o.f(TXT("⚠️ No responde\n"));
    if (role == TgRole::View) {
      snprintf(label, sizeof label, "%s %s", icon, r.name);
      snprintf(data, sizeof data, "r%u", unsigned(i));
      kb.button(label, data);
    } else {
      toggleButton(kb, r, i, true);
      if (r.forcedLeftS || r.manual) {
        snprintf(data, sizeof data, "a%u,h", unsigned(i));
        kb.buttonF(TXT("🤖 Auto"), data);
      }
      snprintf(data, sizeof data, "r%u", unsigned(i));
      kb.buttonF(TXT("⋯ Más"), data);
    }
    kb.row();
  }
  kb.buttonF(TXT("🔄 Actualizar"), "h");
  return o.n;
}

size_t tgRelay(const StatusView& v, uint8_t i, TgRole role, char* text, size_t size, TgKeyboard& kb) {
  Out o(text, size);
  kb.clear();
  if (i >= v.nRelays) {
    o.f(TXT("Ese relé ya no existe."));
    kb.buttonF(TXT("⬅️ Volver"), "h");
    return o.n;
  }
  const RelayView& r = v.relays[i];
  char a[40], d[24];
  bool on = energized(r);
  o.f(TXT("%s %s · %s\n"), !r.reachable ? "⚠️" : on ? "🟢" : "⚫", r.name, on ? "ENCENDIDO" : "APAGADO");
  forcedLine(o, r);
  holdLine(o, r);
  o.f(TXT("Orden: %s"), actionWord(r.cmd.action, a, sizeof a));
  if (r.phaseKnown && r.cmd.action.type == ActionType::Cycle) {
    tgDuration(r.phaseLeftS, d, sizeof d);
    o.f(TXT(" (fase %s, cambia en %s)"), r.phaseOn ? "encendida" : "apagada", d);
  } else if (r.phaseKnown && r.cmd.action.type == ActionType::OnFor) {
    tgDuration(r.phaseLeftS, d, sizeof d);
    o.f(TXT(" (se apaga en %s)"), d);
  }
  o.f(TXT("\nPor qué: "));
  reasonText(o, r);
  o.f(TXT("\n"));
  if (r.nextRule >= 0) {
    tgDuration(r.nextInS, d, sizeof d);
    o.f(TXT("Próximo: regla %d → %s en %s\n"), r.nextRule + 1, actionWord(r.nextAction, a, sizeof a), d);
  }
  if (!r.reachable) o.f(TXT("⚠️ No responde: no puede recibir órdenes\n"));
  if (r.link && *r.link) {
    o.f(TXT("Enlace: %s"), r.link);
    if (r.fw && *r.fw) o.f(TXT(" · SmartRele %s"), r.fw);
    o.f(TXT("\n"));
  }
  if (v.dryRun) o.f(TXT("👀 Modo observación: las órdenes no llegan al relé\n"));
  char data[16];
  if (role != TgRole::View) {
    snprintf(data, sizeof data, "F%u,1,%u", unsigned(i), unsigned(TG_UNTIL_GRID_MIN));
    kb.buttonF(TXT("🟢 Encender ya"), data);
    snprintf(data, sizeof data, "F%u,0,%u", unsigned(i), unsigned(TG_UNTIL_GRID_MIN));
    kb.buttonF(TXT("⚫ Apagar ya"), data);
    kb.row();
    snprintf(data, sizeof data, "n%u", unsigned(i));
    kb.buttonF(TXT("⏱ Encender un tiempo"), data);
    snprintf(data, sizeof data, "f%u", unsigned(i));
    kb.buttonF(TXT("⏱ Apagar un tiempo"), data);
    kb.row();
    if (r.forcedLeftS || r.manual) {
      snprintf(data, sizeof data, "a%u", unsigned(i));
      kb.buttonF(TXT("🤖 Volver a automático"), data);
      kb.row();
    }
  }
  kb.buttonF(TXT("⬅️ Volver"), "h");
  snprintf(data, sizeof data, "r%u", unsigned(i));
  kb.buttonF(TXT("🔄 Actualizar"), data);
  return o.n;
}

size_t tgAskDuration(const StatusView& v, uint8_t i, bool on, char* text, size_t size, TgKeyboard& kb) {
  Out o(text, size);
  kb.clear();
  if (i >= v.nRelays) return tgRelay(v, i, TgRole::View, text, size, kb);
  o.f(TXT("%s: ¿cuánto tiempo %s?\nLuego vuelve a sus reglas. La protección de batería sigue activa."), v.relays[i].name,
      on ? "ENCENDIDO" : "APAGADO");
  static const uint16_t MIN[] = {30, 60, 120, 240, 480};
  static const char* const LABEL[] = {"30 min", "1 h", "2 h", "4 h", "8 h"};
  char data[16];
  for (uint8_t k = 0; k < 5; k++) {
    snprintf(data, sizeof data, "F%u,%u,%u", unsigned(i), on ? 1u : 0u, unsigned(MIN[k]));
    kb.button(LABEL[k], data);
    if (k == 2) kb.row();
  }
  kb.row();
  snprintf(data, sizeof data, "F%u,%u,%u", unsigned(i), on ? 1u : 0u, unsigned(TG_UNTIL_GRID_MIN));
  kb.buttonF(TXT("Hasta que cambie la red"), data);
  kb.row();
  snprintf(data, sizeof data, "r%u", unsigned(i));
  kb.buttonF(TXT("⬅️ Volver"), data);
  return o.n;
}

size_t tgFwOffer(const FwInfo& info, uint32_t size, const char* myBoard, const char* myVersion, const TgRelayFw* relays,
                 uint8_t n, char* text, size_t textSize, TgKeyboard& kb, bool& ok) {
  Out o(text, textSize);
  kb.clear();
  ok = false;
  unsigned kb_ = unsigned((size + 1023) / 1024);
  switch (info.kind()) {
    case FwKind::LoadPilot:
      if (strcmp(info.board(), myBoard) != 0) {
        o.f(TXT("Es LoadPilot %s para otra placa (%s); este maestro es %s. No se instala."), info.version(), info.board(), myBoard);
        return o.n;
      }
      o.f(TXT("📦 LoadPilot %s · %u KB\nInstalada: %s\nEl maestro se reinicia (~10 s); los relés siguen con su última orden."),
          info.version(), kb_, myVersion);
      kb.buttonF(TXT("⬆️ Instalar en LoadPilot"), "um");
      kb.buttonF(TXT("✖️ Cancelar"), "ux");
      ok = true;
      return o.n;
    case FwKind::SmartRele: {
      o.f(TXT("📦 SmartRele %s (%s) · %u KB\n"), info.version(), info.board(), kb_);
      uint8_t usable = 0;
      char label[48], data[8];
      for (uint8_t i = 0; i < n; i++) {
        if (relays[i].espnow) {
          o.f(TXT("• %s: %s\n"), relays[i].name, relays[i].fw);
          snprintf(label, sizeof label, "%s (%s)", relays[i].name, relays[i].fw);
          snprintf(data, sizeof data, "ur%u", unsigned(i));
          kb.button(label, data);
          kb.row();
          usable++;
        } else {
          o.f(TXT("• %s: sin ESP-NOW (firmware antiguo): actualízalo una vez desde su web\n"), relays[i].name);
        }
      }
      if (!usable) {
        o.f(TXT("Ningún relé habla ESP-NOW todavía: no se puede instalar desde aquí."));
        kb.clear();
        return o.n;
      }
      o.f(TXT("Al instalar, el relé se reinicia: su carga se corta unos segundos y LoadPilot le devuelve su orden."));
      if (usable > 1) kb.buttonF(TXT("Todos"), "ua");
      kb.buttonF(TXT("✖️ Cancelar"), "ux");
      ok = true;
      return o.n;
    }
    case FwKind::Ambiguous:
      o.f(TXT("Este fichero lleva marcas de LoadPilot y de SmartRele a la vez: no se instala."));
      return o.n;
    default:
      o.f(TXT("No reconozco este fichero: no lleva la marca de un firmware de LoadPilot ni de SmartRele."));
      return o.n;
  }
}
