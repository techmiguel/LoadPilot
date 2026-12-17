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
    case ActionType::Cycle: {  // "a ratos: 1 h sí, 3 h no"
      char on[16], off[16];
      tgDuration(a.onS, on, sizeof on);
      tgDuration(a.offS, off, sizeof off);
      snprintf(buf, size, "a ratos: %s sí, %s no", on, off);
      return buf;
    }
    case ActionType::OnFor: {
      char d[24];
      tgDuration(a.onS, d, sizeof d);
      snprintf(buf, size, "encendido %s", d);
      return buf;
    }
  }
  return "?";
}

// Por qué está así, en palabras (sin números de regla).
void reasonText(Out& o, const RelayView& r) {
  if (r.step == RuleStep::BatteryCut) return o.f(TXT("batería baja: se ahorra"));
  if (r.step == RuleStep::Schedule) return o.f(TXT("por su horario"));
  switch (r.cmd.reason) {
    case Reason::Rule:
    case Reason::Default: return o.f(TXT("es lo que elegiste que haga en este momento"));
    case Reason::BatteryProtection: return o.f(TXT("batería muy baja: se apaga para cuidarla"));
    case Reason::MinOnTime: return o.f(TXT("debe estar encendido un tiempo mínimo"));
    case Reason::MinOffTime: return o.f(TXT("debe descansar apagado un tiempo mínimo (cuida el motor)"));
    case Reason::Stagger: return o.f(TXT("espera su turno para no arrancar todo a la vez"));
    case Reason::PowerLimit: return o.f(TXT("encenderlo pasaría del consumo máximo"));
    case Reason::Forced: return o.f(TXT("lo has cambiado tú"));
  }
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
      e = TXT("chats: números separados por comas, cada uno con :admin, :control o :ver si quieres");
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
        e = TXT("rol desconocido: usa admin, control o ver");
        break;
      }
    }
    if (n >= max) {
      e = TXT("chats: máximo 4");
      break;
    }
    out[n].id = id;
    out[n].role = role;
    n++;
    while (*p == ' ') p++;
    if (*p == ',') p++;
    else if (*p) {
      e = TXT("chats: separa los ids con comas");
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
    case 's':
    case 'h':  // "h": el Inicio de la 0.3.0–0.3.2, ahora el Estado
      if (!d[1]) c.act = TgAct::Status;
      break;
    case 'g':
      if (!d[1]) c.act = TgAct::Summary;
      break;
    case 'c':
      if (!strcmp(d, "c1") || !strcmp(d, "c7") || !strcmp(d, "ce")) {
        c.act = TgAct::Csv;
        c.days = d[1] == '1' ? 1 : d[1] == '7' ? 7 : 0;
      }
      break;
    case 'r':
    case 'i':
    case 'm':
    case 'o':
    case 'a':
      if ((c.relay = relayAt(d + 1)) < 0) return TgCallback();
      c.act = d[0] == 'r' ? TgAct::Relay : d[0] == 'i' ? TgAct::RelayInfo : d[0] == 'm' ? TgAct::Manual
            : d[0] == 'o' ? TgAct::AutoMenu : TgAct::Release;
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
      break;
    }
    case 'A': {  // A<relé>,<1|0>
      int r, on;
      if (sscanf(d + 1, "%d,%d", &r, &on) != 2 || r < 0 || r >= nRelays || (on != 0 && on != 1)) return TgCallback();
      c.act = TgAct::SetAuto;
      c.relay = int8_t(r);
      c.on = on == 1;
      break;
    }
    case 'x':  // "x" preguntar · "xy" reiniciar
      if (!d[1]) c.act = TgAct::RestartAsk;
      else if (d[1] == 'y' && !d[2]) c.act = TgAct::Restart;
      break;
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
    case TgAct::Status:
    case TgAct::Summary:
    case TgAct::Csv:
    case TgAct::Relay:
    case TgAct::RelayInfo:
      return true;
    case TgAct::Manual:
    case TgAct::AutoMenu:
    case TgAct::Force:
    case TgAct::Release:
    case TgAct::SetAuto:
      return role != TgRole::View;
    case TgAct::FwMaster:
    case TgAct::FwRelay:
    case TgAct::FwAll:
    case TgAct::FwCancel:
    case TgAct::RestartAsk:
    case TgAct::Restart:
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

// Quién manda: el automático, el usuario (hasta que cambie la red) o el manual.
void modeLine(Out& o, const RelayView& r) {
  char d[24], a[40];
  if (!r.autoMode) {
    o.f(TXT("✋ Manual: %s hasta que lo cambies (automático desactivado)\n"), r.forcedOn ? "encendido" : "apagado");
  } else if (r.forcedLeftS > 8 * 3600UL + 60) {
    o.f(TXT("✋ %s por ti hasta que cambie la red; luego, automático\n"), r.forcedOn ? "Encendido" : "Apagado");
  } else if (r.forcedLeftS) {
    tgDuration(r.forcedLeftS, d, sizeof d);
    o.f(TXT("✋ %s por ti %s más; luego, automático\n"), r.forcedOn ? "Encendido" : "Apagado", d);
  } else if (r.manualLeftS) {
    tgDuration(r.manualLeftS, d, sizeof d);
    o.f(TXT("✋ Cambiado en el propio relé: se respeta %s más\n"), d);
  } else {
    o.f(TXT("🤖 Automático: %s\n"), actionWord(r.cmd.action, a, sizeof a));
  }
}

void header(Out& o, const RelayView& r) {
  bool on = energized(r);
  o.f(TXT("%s %s · %s\n"), !r.reachable ? "⚠️" : on ? "🟢" : "⚫", r.name, on ? "ENCENDIDO" : "APAGADO");
  modeLine(o, r);
  holdLine(o, r);
  if (!r.reachable) o.f(TXT("⚠️ No responde: no puede recibir órdenes\n"));
}

bool badRelay(const StatusView& v, uint8_t i, Out& o, TgKeyboard& kb) {
  if (i < v.nRelays) return false;
  o.f(TXT("Ese relé ya no existe."));
  kb.buttonF(TXT("📊 Estado"), "s");
  return true;
}

void back(TgKeyboard& kb, uint8_t i) {
  char data[8];
  snprintf(data, sizeof data, "r%u", unsigned(i));
  kb.buttonF(TXT("⬅️ Volver"), data);
}
}  // namespace

const char TG_STATUS_BUTTON[] = "📊 Estado";

size_t tgPanel(const char* const* names, uint8_t n, char* buf, size_t size) {
  Out o(buf, size);
  o.f(TXT("{\"keyboard\":[[{\"text\":\"%s\"}]"), TG_STATUS_BUTTON);
  for (uint8_t i = 0; i < n; i++) {
    o.f(TXT("%s{\"text\":\""), i == 0 ? ",[" : ",");
    for (const char* c = names[i]; c && *c; c++) {  // nombre puesto por el usuario: escapar comillas
      char e[3] = {*c, 0, 0};
      if (*c == '"' || *c == '\\') e[0] = '\\', e[1] = *c;
      o.s(e);
    }
    o.f(TXT("\"}"));
  }
  if (n) o.f(TXT("]"));
  o.f(TXT("],\"resize_keyboard\":true,\"is_persistent\":true}"));
  return o.n;
}

int8_t tgPanelPick(const char* text, const char* const* names, uint8_t n) {
  if (!text) return TG_PICK_NONE;
  while (*text == ' ') text++;
  size_t len = strlen(text);
  while (len && text[len - 1] == ' ') len--;
  auto same = [&](const char* name) {
    if (!name || strlen(name) != len) return false;
    for (size_t k = 0; k < len; k++)
      if (tolower((unsigned char)name[k]) != tolower((unsigned char)text[k])) return false;
    return true;
  };
  if (same(TG_STATUS_BUTTON)) return TG_PICK_STATUS;
  for (uint8_t i = 0; i < n; i++)
    if (same(names[i])) return int8_t(i);
  return TG_PICK_NONE;
}

size_t tgStatus(const StatusView& v, char* text, size_t size, TgKeyboard& kb, TgRole role) {
  Out o(text, size);
  kb.clear();
  if (v.state) {
    const InverterState& s = v.state->inv;
    float a = s.batteryCurrentA;
    const char* doing = a > 1 ? "cargando" : a < -1 ? "gastándose" : "en reposo";
    if (!isnan(v.state->socPct)) o.f(TXT("🔋 Batería %.0f %% · %s\n"), v.state->socPct, doing);
    else o.f(TXT("🔋 Batería %s\n"), doing);
    o.f(v.state->gridPresent() ? TXT("⚡ Hay red\n") : TXT("🔌 Corte de red: la casa usa la batería\n"));
    o.f(TXT("🏠 Consumo %.0f W"), isnan(s.loadPowerW) ? 0.0f : s.loadPowerW);
    if (v.solar && !isnan(s.pvPowerW)) o.f(TXT(" · ☀️ Sol %.0f W"), s.pvPowerW);
    o.f(TXT("\n"));
  }
  if (!v.inverterOk) o.f(TXT("⚠️ No llegan datos del inversor: los relés siguen como estaban\n"));
  if (v.batteryCritical) o.f(TXT("🪫 Batería muy baja: apagados los aparatos no esenciales\n"));
  if (v.dryRun) o.f(TXT("👀 Modo observación: no se ordena nada a los relés\n"));
  if (v.espnowBadKey) o.f(TXT("⚠️ Un relé usa otra contraseña: revisa Ajustes → Wi-Fi y Telegram\n"));
  for (uint8_t i = 0; i < v.nRelays && i < MAX_RELAYS; i++) {
    o.f(TXT("\n"));
    header(o, v.relays[i]);
  }
  char d[24];
  tgDuration(v.uptimeS, d, sizeof d);
  o.f(TXT("\nLoadPilot %s · en marcha hace %s"), v.version, d);
  kb.buttonF(TXT("📈 Últimas 24 h"), "g");
  kb.buttonF(TXT("🔄 Actualizar"), "s");
  if (role == TgRole::Admin) {
    kb.row();
    kb.buttonF(TXT("🔁 Reiniciar LoadPilot"), "x");
  }
  return o.n;
}

size_t tgRestartAsk(char* text, size_t size, TgKeyboard& kb) {
  Out o(text, size);
  kb.clear();
  o.f(TXT("🔁 ¿Reiniciar LoadPilot?\nTarda unos 10 segundos. Los relés siguen como están y lo que hayas puesto a mano "
          "se mantiene. Te aviso al volver."));
  kb.buttonF(TXT("🔁 Sí, reiniciar"), "xy");
  kb.buttonF(TXT("✖️ No"), "s");
  return o.n;
}

size_t tgRelayMenu(const StatusView& v, uint8_t i, TgRole role, char* text, size_t size, TgKeyboard& kb) {
  Out o(text, size);
  kb.clear();
  if (badRelay(v, i, o, kb)) return o.n;
  header(o, v.relays[i]);
  char data[8];
  snprintf(data, sizeof data, "i%u", unsigned(i));
  kb.buttonF(TXT("ℹ️ Estado"), data);
  if (role != TgRole::View) {
    snprintf(data, sizeof data, "m%u", unsigned(i));
    kb.buttonF(TXT("✋ Manual"), data);
    kb.row();
    snprintf(data, sizeof data, "o%u", unsigned(i));
    kb.buttonF(TXT("🤖 Automático"), data);
  }
  snprintf(data, sizeof data, "r%u", unsigned(i));
  kb.buttonF(TXT("🔄 Actualizar"), data);
  return o.n;
}

size_t tgRelayInfo(const StatusView& v, uint8_t i, char* text, size_t size, TgKeyboard& kb) {
  Out o(text, size);
  kb.clear();
  if (badRelay(v, i, o, kb)) return o.n;
  const RelayView& r = v.relays[i];
  char a[40], d[24];
  header(o, r);
  o.f(TXT("Ahora: %s"), actionWord(r.cmd.action, a, sizeof a));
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
  if (r.nextRule >= 0 && r.autoMode) {
    tgDuration(r.nextInS, d, sizeof d);
    o.f(TXT("Luego: %s dentro de %s\n"), actionWord(r.nextAction, a, sizeof a), d);
  }
  if (r.link && *r.link) {
    o.f(TXT("Conexión: %s"), r.link);
    if (r.fw && *r.fw) o.f(TXT(" · SmartRele %s"), r.fw);
    o.f(TXT("\n"));
  }
  if (v.dryRun) o.f(TXT("👀 Modo observación: las órdenes no llegan al relé\n"));
  back(kb, i);
  char data[8];
  snprintf(data, sizeof data, "i%u", unsigned(i));
  kb.buttonF(TXT("🔄 Actualizar"), data);
  return o.n;
}

size_t tgManual(const StatusView& v, uint8_t i, char* text, size_t size, TgKeyboard& kb) {
  Out o(text, size);
  kb.clear();
  if (badRelay(v, i, o, kb)) return o.n;
  const RelayView& r = v.relays[i];
  o.f(TXT("✋ Manual\n"));
  header(o, r);
  if (r.autoMode)
    o.f(TXT("\nLo que ordenes dura hasta que cambie la red (máx. 24 h); luego vuelve el automático. "
            "Para que dure siempre, desactiva el automático."));
  else
    o.f(TXT("\nAutomático desactivado: lo que ordenes se queda así hasta que lo cambies."));
  if (r.cmd.reason == Reason::BatteryProtection) o.f(TXT("\n🪫 Ahora lo apaga la protección de batería."));
  char data[16];
  snprintf(data, sizeof data, "F%u,1,%u", unsigned(i), unsigned(TG_UNTIL_GRID_MIN));
  kb.buttonF(TXT("🟢 Encender"), data);
  snprintf(data, sizeof data, "F%u,0,%u", unsigned(i), unsigned(TG_UNTIL_GRID_MIN));
  kb.buttonF(TXT("⚫ Apagar"), data);
  kb.row();
  back(kb, i);
  return o.n;
}

size_t tgAutoMenu(const StatusView& v, uint8_t i, char* text, size_t size, TgKeyboard& kb) {
  Out o(text, size);
  kb.clear();
  if (badRelay(v, i, o, kb)) return o.n;
  const RelayView& r = v.relays[i];
  char a[40], data[8];
  o.f(TXT("🤖 Automático · %s\n"), r.name);
  if (!r.autoMode) {
    o.f(TXT("⛔ DESACTIVADO: el relé solo obedece a Manual.\nAl activarlo vuelve ya a hacer lo que elegiste."));
    snprintf(data, sizeof data, "A%u,1", unsigned(i));
    kb.buttonF(TXT("✅ Activar"), data);
  } else {
    o.f(TXT("✅ ACTIVO: hace lo que elegiste (ahora: %s).\n"), actionWord(r.cmd.action, a, sizeof a));
    if (r.forcedLeftS || r.manual) {
      o.f(TXT("Ahora lo has cambiado tú: vuelve solo al automático cuando cambie la red, o ya con el botón."));
      snprintf(data, sizeof data, "a%u", unsigned(i));
      kb.buttonF(TXT("✅ Volver al automático ya"), data);
      kb.row();
    }
    o.f(TXT("\nDesactivarlo deja el relé como está y solo obedece a Manual (también al cambiar la red)."));
    snprintf(data, sizeof data, "A%u,0", unsigned(i));
    kb.buttonF(TXT("⛔ Desactivar"), data);
  }
  kb.row();
  back(kb, i);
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
