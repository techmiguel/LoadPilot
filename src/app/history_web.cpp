// Historial en LittleFS y rutas web del maestro (F4/F5). Los formatos están en lib/core (WebApi, History)
// y se prueban en PC; aquí solo se conectan con LittleFS y con el servidor web.
#include <time.h>

#include <memory>

#include "Board.h"
#include "ConfigCodec.h"
#include "DaySummary.h"
#include "LittleFsBlockFile.h"
#include "WebApi.h"
#include <ArduinoJson.h>
#include <sys/time.h>

#include "Persist.h"
#include "app.h"
#include "fw_update.h"
#include "web_ui.h"

#if __has_include("secrets.h")
#include "secrets.h"
#else
#include "secrets.example.h"
#endif

namespace {
constexpr uint32_t SAMPLE_CAPACITY = 7 * 1440;  // 7 días a 1 por minuto (ADR 0014)
constexpr uint32_t EVENT_CAPACITY = 2000;
constexpr uint32_t FLUSH_MS = 10 * 60000UL;     // escritura agrupada: se aceptan ≤ 10 min de pérdida
constexpr uint8_t PENDING_SAMPLES = 12;
constexpr uint8_t PENDING_EVENTS = 16;

LittleFsBlockFile sampleFile("/hist_samples.bin"), eventFile("/hist_events.bin");
RecordRing samples(sampleFile, sizeof(Sample), SAMPLE_CAPACITY);
RecordRing events(eventFile, sizeof(Event), EVENT_CAPACITY);
MinuteAggregator aggregator;
Sample pendS[PENDING_SAMPLES];
Event pendE[PENDING_EVENTS];
uint8_t nPendS = 0, nPendE = 0;
uint32_t lastFlushMs = 0;
bool ready = false;

// Pasa a `use` los registros desde `from` hasta el más reciente. De 12 en 12 (≤ 240 B de pila): cada lectura abre
// el fichero, y abrirlo por registro tardaba tanto que la web cortaba la descarga ("Load failed").
template <typename Rec, typename Fn>
void eachRecord(RecordRing& ring, uint32_t from, Fn use) {
  Rec recs[12];
  while (uint32_t got = ring.readMany(from, 12, recs)) {
    for (uint32_t k = 0; k < got; k++) use(recs[k]);
    from += got;
    yield();
  }
}
}  // namespace

uint32_t recordTime(bool* hasWallTime) {
  time_t now = time(nullptr);
  bool wall = now > 1700000000;
  if (hasWallTime) *hasWallTime = wall;
  return wall ? uint32_t(now) : (TIME_UPTIME_FLAG | (millis() / 1000));
}

void historyBegin() {
  ready = samples.open() && events.open();
  LOG.printf_P(PSTR("# historial: %s (%u muestras, %u eventos)\n"), ready ? "OK" : "NO DISPONIBLE", samples.count(),
             events.count());
}

void historyFlush() {
  if (!ready) return;
  if (nPendS && !samples.append(pendS, nPendS)) LOG.println(F("# historial: fallo al guardar muestras"));
  if (nPendE && !events.append(pendE, nPendE)) LOG.println(F("# historial: fallo al guardar eventos"));
  nPendS = nPendE = 0;
  lastFlushMs = millis();
}

void historyTick(const SystemState& s, bool inverterOk, uint8_t relaysOn) {
  bool wall;
  uint32_t t = recordTime(&wall);
  if (wall) {  // lo apuntado antes de tener hora (p. ej. el arranque) y aún sin guardar pasa a hora real
    uint32_t up = millis() / 1000;
    for (uint8_t i = 0; i < nPendE; i++) pendE[i].t = toWallTime(pendE[i].t, t, up);
    for (uint8_t i = 0; i < nPendS; i++) pendS[i].t = toWallTime(pendS[i].t, t, up);
  }
  Sample out;
  if (aggregator.add(s, inverterOk, relaysOn, t & ~TIME_UPTIME_FLAG, wall, out)) {
    if (nPendS == PENDING_SAMPLES) historyFlush();
    pendS[nPendS++] = out;
  }
  if (millis() - lastFlushMs >= FLUSH_MS) historyFlush();
}

void historyEvent(EventType type, uint8_t relay, const Command* cmd, uint16_t value) {
  Event e{};
  e.t = recordTime();
  e.type = type;
  e.relay = relay;
  e.rule = -1;
  e.value = value;
  if (cmd) {
    e.reason = uint8_t(cmd->reason);
    e.rule = cmd->rule;
    e.actionType = uint8_t(cmd->action.type);
    e.onMin = uint16_t(cmd->action.onS / 60);
    e.offMin = uint16_t(cmd->action.offS / 60);
  }
  if (nPendE == PENDING_EVENTS) historyFlush();
  pendE[nPendE++] = e;
  telegramNotify(e);
}

// ---------------------------------------------------------------- Telegram (ADR 0021)

// CSV en `out`, como los de la web: kind 1 = muestras de las últimas 24 h, 7 = todas (7 días), 0 = eventos.
void historyCsv(Print& out, uint8_t kind) {
  historyFlush();
  RecordRing& ring = kind ? samples : events;
  uint32_t count = ring.count(), last = kind == 1 ? 1440 : count;
  uint32_t from = last < count ? count - last : 0;
  char buf[192];
  size_t n = kind ? sampleCsvHeader(buf, sizeof buf) : eventCsvHeader(buf, sizeof buf);
  out.write(reinterpret_cast<const uint8_t*>(buf), n);
  if (kind) {
    eachRecord<Sample>(ring, from, [&](const Sample& s) {
      out.write(reinterpret_cast<const uint8_t*>(buf), sampleCsv(s, buf, sizeof buf));
    });
  } else {
    eachRecord<Event>(ring, from, [&](const Event& e) {
      out.write(reinterpret_cast<const uint8_t*>(buf), eventCsv(e, buf, sizeof buf));
    });
  }
}

// Resumen de las últimas 24 h. false si aún no hay hora real.
bool historyDay(DaySummary& d, uint8_t& firstLocalHour) {
  bool wall;
  uint32_t now = recordTime(&wall);
  if (!wall) return false;
  historyFlush();
  d.begin(now);
  time_t first = time_t(d.from);
  struct tm t;
  localtime_r(&first, &t);
  firstLocalHour = uint8_t(t.tm_hour);
  uint32_t count = samples.count(), from = count > 1440 ? count - 1440 : 0;
  eachRecord<Sample>(samples, from, [&](const Sample& s) { d.add(s); });
  return true;
}

// ---------------------------------------------------------------- web

namespace {

// Envía un anillo como CSV por trozos (no cabe entero en RAM). ?last=N pide solo los N más recientes.
template <typename Rec>
void streamCsv(RecordRing& ring, size_t (*header)(char*, size_t), size_t (*line)(const Rec&, char*, size_t)) {
  historyFlush();  // que lo pendiente también salga
  uint32_t count = ring.count();
  uint32_t last = web.hasArg("last") ? web.arg("last").toInt() : count;  // ?last=N: solo las N más recientes
  uint32_t from = last < count ? count - last : 0;
  web.setContentLength(CONTENT_LENGTH_UNKNOWN);
  web.send(200, "text/csv; charset=utf-8", "");
  char buf[512];
  size_t used = header(buf, sizeof buf);
  eachRecord<Rec>(ring, from, [&](const Rec& r) {
    if (sizeof buf - used < 160) {
      web.sendContent(buf, used);
      used = 0;
    }
    used += line(r, buf + used, sizeof buf - used);
  });
  if (used) web.sendContent(buf, used);
  web.sendContent("");  // fin de la respuesta por trozos
}

}  // namespace

void buildStatusView(StatusView& v) {
  v.version = LOADPILOT_VERSION;
  v.uptimeS = millis() / 1000;
  bool wall;
  uint32_t t = recordTime(&wall);
  v.epoch = wall ? t : 0;
  v.dryRun = cfg.dryRun;
  v.solar = cfg.solar;
  v.inverterOk = inverterFresh;
  v.batteryCritical = ctl && ctl->safety().batteryCritical();
  v.state = &lastState;
  v.socVoltage = soc ? soc->voltageSoc() : NAN;
  v.reads = statReads;
  v.fails = statFails;
  v.freeHeap = ESP.getFreeHeap();
  static String info;  // vive mientras se codifica la respuesta
  info = inverterInfo();
  v.inverterInfo = info.c_str();
  v.nRelays = ctl ? ctl->size() : 0;
  for (uint8_t i = 0; i < v.nRelays; i++) {
    v.relays[i].name = relayCfg[i].name;
    v.relays[i].cmd = ctl->command(i);
    v.relays[i].manual = ctl->reconciler().isManual(i);
    v.relays[i].reachable = ctl->reconciler().isReachable(i);
    v.relays[i].energized = ctl->reconciler().isEnergized(i);
    uint32_t now = millis();
    RelayView& rv = v.relays[i];
    rv.phaseKnown = ctl->reconciler().phase(i, now, rv.phaseOn, rv.phaseLeftS);
    if (!ctl->nextChange(i, now, rv.nextRule, rv.nextAction, rv.nextInS)) rv.nextRule = -1;
    rv.forcedLeftS = ctl->forcedLeftS(i, now);
    rv.forcedOn = ctl->forcedOn(i);
    rv.autoMode = ctl->isAuto(i);
    rv.manualLeftS = ctl->reconciler().manualLeftS(i, now);
    if (rv.cmd.reason == Reason::MinOffTime || rv.cmd.reason == Reason::MinOnTime)
      rv.holdLeftS = ctl->safety().lockLeftS(i, relayCfg[i], now);
    if (rv.cmd.rule >= 0 && rv.cmd.rule < relayCfg[i].nRules) rv.step = relayCfg[i].rules[rv.cmd.rule].step;
    if (router && router->link(i) != RelayRouter::Link::None) rv.link = RelayRouter::toString(router->link(i));
    if (espnow.known(i)) rv.fw = espnow.peer(i).fw;
  }
  v.espnowBadKey = espnow.lastInvalidMs() && millis() - espnow.lastInvalidMs() < 10 * 60000UL;
}

namespace {

void handleStatus() {
  StatusView v;  // ~300 B: cabe en la pila
  buildStatusView(v);
  // En el montón y solo durante la petición: ni en la pila de 4 KB (ADR 0017) ni fija en RAM.
  std::unique_ptr<char[]> buf(new char[1536]);
  size_t n = buf ? encodeStatus(v, buf.get(), 1536) : 0;
  web.sendHeader("Cache-Control", "no-store");
  if (n) web.send_P(200, "application/json", buf.get(), n);
  else web.send_P(500, PSTR("text/plain"), PSTR("estado demasiado grande"));
}

// Acceso por sesión: la contraseña (LP_ADMIN_PASS) se envía una vez a POST /api/login y el maestro responde con
// una cookie aleatoria. Sustituye a la autenticación digest del servidor del ESP8266, que solo recuerda un nonce:
// las peticiones en paralelo de la página se lo pisaban y el navegador volvía a pedir la contraseña sin fin.
// Sin LP_ADMIN_PASS la web es solo de lectura.
constexpr uint8_t MAX_SESSIONS = 4;
String sessions[MAX_SESSIONS];
uint8_t nextSession = 0, failedLogins = 0;
uint32_t lockedUntilMs = 0;

String newToken() {
  char t[33];
  for (int i = 0; i < 4; i++) snprintf(t + i * 8, 9, "%08x", (unsigned)RANDOM_REG32);  // generador hardware
  return t;
}

bool hasSession() {
  String c = web.header("Cookie");
  int i = c.indexOf("lp=");
  if (i < 0) return false;
  String tok = c.substring(i + 3, i + 3 + 32);
  if (tok.length() != 32) return false;
  for (const String& s : sessions)
    if (s.length() && s == tok) return true;
  return false;
}

void deny() { web.send_P(401, PSTR("application/json"), PSTR("{\"ok\":false,\"login\":true,\"msg\":\"inicia sesion\"}")); }

// Lecturas: con sesión (o libres si no hay contraseña configurada).
bool guard() {
  if (!LP_ADMIN_PASS[0] || hasSession()) return true;
  deny();
  return false;
}

// Escrituras: siempre con sesión; sin contraseña configurada, la web es solo de lectura.
bool authorized() {
  if (LP_ADMIN_PASS[0] && hasSession()) return true;
  if (!LP_ADMIN_PASS[0]) web.send_P(403, PSTR("application/json"), PSTR("{\"ok\":false,\"msg\":\"web de solo lectura (sin LP_ADMIN_PASS)\"}"));
  else deny();
  return false;
}

void handleLogin() {
  if (!LP_ADMIN_PASS[0]) return web.send_P(403, PSTR("application/json"), PSTR("{\"ok\":false,\"msg\":\"sin contraseña configurada\"}"));
  if (int32_t(millis() - lockedUntilMs) < 0)
    return web.send_P(429, PSTR("application/json"), PSTR("{\"ok\":false,\"msg\":\"demasiados intentos: espera un minuto\"}"));
  JsonDocument doc;
  const char* pass = deserializeJson(doc, web.arg("plain")) ? "" : (doc["pass"] | "");
  if (strcmp(pass, LP_ADMIN_PASS) != 0) {
    if (++failedLogins >= 5) {
      failedLogins = 0;
      lockedUntilMs = millis() + 60000;
    }
    return web.send_P(401, PSTR("application/json"), PSTR("{\"ok\":false,\"login\":true,\"msg\":\"contraseña incorrecta\"}"));
  }
  failedLogins = 0;
  String tok = newToken();
  sessions[nextSession] = tok;  // como mucho 4 sesiones; la más antigua se descarta
  nextSession = (nextSession + 1) % MAX_SESSIONS;
  web.sendHeader("Set-Cookie", "lp=" + tok + F("; Path=/; HttpOnly; SameSite=Strict; Max-Age=2592000"));
  web.send_P(200, PSTR("application/json"), PSTR("{\"ok\":true,\"msg\":\"sesion iniciada\"}"));
}

void reply(int code, const String& msg) {
  web.send(code, "application/json", "{\"ok\":" + String(code == 200 ? "true" : "false") + ",\"msg\":\"" + msg + "\"}");
}

void handleConfig() {
  if (!guard()) return;
  std::unique_ptr<char[]> buf(new char[2048]);
  size_t n = buf ? encodeConfig(cfg, buf.get(), 2048) : 0;
  if (n) web.send_P(200, "application/json", buf.get(), n);
  else web.send_P(500, PSTR("text/plain"), PSTR("configuracion demasiado grande"));
}

// POST /api/config: se valida entera (ConfigCodec) en objetos aparte; si es válida se guarda y el maestro se
// reinicia para aplicarla (los relés siguen con su última intención mientras tanto, ADR 0006).
void handleConfigSet() {
  if (!authorized()) return;
  const String& body = web.arg("plain");
  std::unique_ptr<AppConfig> tmp(new AppConfig());
  std::unique_ptr<RelayConfig[]> built(new RelayConfig[MAX_RELAYS]);
  if (!tmp || !built) return reply(500, F("sin memoria"));
  if (const char* err = decodeConfig(body.c_str(), body.length(), *tmp, built.get())) return reply(400, FPSTR(err));
  if (!persist::write(CONFIG_PATH, body)) return reply(500, F("no se pudo guardar"));
  historyEvent(EventType::ConfigChange);
  historyFlush();
  if (web.arg("restart") == "0") return reply(200, F("guardada; se aplica en el próximo reinicio"));  // «Guardar todo»
  restartAtMs = millis() + 1500;
  reply(200, F("guardada; el maestro se reinicia para aplicarla"));
}

// GET /api/net: ajustes de conexión sin los secretos (solo si están puestos).
void handleNet() {
  if (!guard()) return;
  char buf[256];
  String ap = WiFi.getMode() & WIFI_AP ? WiFi.softAPSSID() : String();
  size_t n = encodeNetPublic(net, ap.c_str(), buf, sizeof buf);
  if (n) web.send_P(200, "application/json", buf, n);
  else web.send_P(500, PSTR("text/plain"), PSTR("ajustes demasiado grandes"));
}

// POST /api/net {"ssid":…, "wifiPass":…, …}: solo los campos que cambian; se valida, se guarda y el maestro se
// reinicia para conectarse con ellos.
void handleNetSet() {
  if (!authorized()) return;
  const String& body = web.arg("plain");
  NetSettings tmp = net;
  if (const char* err = applyNetJson(body.c_str(), body.length(), tmp)) return reply(400, FPSTR(err));
  char buf[320];
  size_t n = encodeNetFile(tmp, buf, sizeof buf);
  if (!n || !persist::write(NET_PATH, String(buf))) return reply(500, F("no se pudo guardar"));
  historyEvent(EventType::ConfigChange);
  historyFlush();
  if (web.arg("restart") == "0") return reply(200, F("guardado; se aplica en el próximo reinicio"));  // «Guardar todo»
  restartAtMs = millis() + 1500;
  reply(200, F("guardado; el maestro se reinicia para conectarse"));
}

// POST /api/force {"relay":0,"action":"on|off|release","minutes":120}
void handleForce() {
  if (!authorized()) return;
  JsonDocument doc;
  if (deserializeJson(doc, web.arg("plain"))) return reply(400, F("JSON no valido"));
  int relay = doc["relay"] | -1;
  const char* action = doc["action"] | "";
  uint32_t minutes = doc["minutes"] | 120UL;
  if (!ctl || relay < 0 || relay >= ctl->size()) return reply(400, F("rele no valido"));
  if (!strcmp(action, "release")) {
    ctl->force(relay, Action::off(), 0, millis());
    return reply(200, F("vuelve a sus reglas"));
  }
  if (strcmp(action, "on") && strcmp(action, "off")) return reply(400, F("accion: on, off o release"));
  if (minutes < 1 || minutes > 24 * 60) return reply(400, F("minutos entre 1 y 1440"));
  ctl->force(relay, action[1] == 'n' ? Action::on() : Action::off(), minutes * 60, millis());
  historyEvent(EventType::ConfigChange, relay);
  reply(200, cfg.dryRun ? F("forzado (modo observacion: no se ordena al rele)") : F("forzado"));
}

// GET /api/nearby: relés que se oyen cerca y aún no están en la configuración, para añadirlos con un toque. Cada
// consulta (la web pregunta cada pocos segundos mientras busca) lanza un "¿quién está?" para no esperar a su anuncio.
// lock: "shared" misma contraseña · "open" sin contraseña (de fábrica) · "other" otra contraseña (no se puede usar).
void handleNearby() {
  if (!guard()) return;
  static uint32_t lastScanMs = 0;
  if (!lastScanMs || millis() - lastScanMs > 4000) {
    lastScanMs = millis() | 1;
    espnow.scan();
  }
  static const char* const LOCKS[] = {"shared", "open", "other"};
  JsonDocument doc;
  JsonArray a = doc.to<JsonArray>();
  for (uint8_t k = 0; const EspNowMaster::Found* f = espnow.found(k); k++) {
    JsonObject o = a.add<JsonObject>();
    o["host"] = f->host;
    o["name"] = f->name;
    o["fw"] = f->fw;
    o["lock"] = LOCKS[uint8_t(f->lock)];
  }
  String out;
  serializeJson(doc, out);
  web.sendHeader("Cache-Control", "no-store");
  web.send(200, "application/json", out);
}

// POST /api/time {"epoch":...}: hora del navegador, solo si no hay hora por NTP (ADR 0010).
void handleTime() {
  if (!authorized()) return;
  bool wall;
  recordTime(&wall);
  if (wall) return reply(200, F("ya hay hora por internet"));
  JsonDocument doc;
  uint32_t epoch = deserializeJson(doc, web.arg("plain")) ? 0 : (doc["epoch"] | 0UL);
  if (epoch < 1700000000UL) return reply(400, F("hora no valida"));
  timeval tv{time_t(epoch), 0};
  settimeofday(&tv, nullptr);
  reply(200, F("hora ajustada desde el navegador"));
}

}  // namespace

// POST /update (multipart, campo "fw"): firmware nuevo desde la web, con sesión. Se escribe por trozos según llega
// (FwWriter comprueba que es de LoadPilot para esta placa) y, si todo va bien, el maestro se reinicia.
FwWriter* webFw = nullptr;
bool webFwAuth = false;

void handleUploadChunk() {
  HTTPUpload& u = web.upload();
  if (u.status == UPLOAD_FILE_START) {
    delete webFw;
    webFw = nullptr;
    webFwAuth = LP_ADMIN_PASS[0] && hasSession();
    if (!webFwAuth) return;
    historyFlush();
    // Con Telegram conectado quedan ~9 KB: la subida (búfer de 2 KB, sector de flash de 4 KB y los paquetes TCP
    // que van llegando) se quedaba sin memoria y se atascaba. Se suelta el TLS; Telegram se reconecta después.
    telegramDisconnect();
    webFw = new FwWriter();
    LOG.printf_P(PSTR("# OTA web: recibiendo %s · heap %u\n"), u.filename.c_str(), ESP.getFreeHeap());
  } else if (!webFw) {
    return;
  } else if (u.status == UPLOAD_FILE_WRITE) {
    fwtrace::mark(fwtrace::WebUpload, webFw->written() + u.currentSize);
    webFw->write(u.buf, u.currentSize);
  } else if (u.status == UPLOAD_FILE_END) {
    webFw->finish(true);
  } else if (u.status == UPLOAD_FILE_ABORTED) {
    webFw->finish(false);
  }
}

void handleUploadDone() {
  if (!webFwAuth) return LP_ADMIN_PASS[0] ? deny() : reply(403, F("web de solo lectura"));
  std::unique_ptr<FwWriter> fw(webFw);
  webFw = nullptr;
  if (!fw || fw->error()) {
    const char* err = fw && fw->error() ? fw->error() : PSTR("no llegó ningún fichero");
    LOG.printf_P(PSTR("# OTA web fallida: %s\n"), String(FPSTR(err)).c_str());
    return reply(400, String(F("No se instaló: ")) + FPSTR(err) + F(". Sigue el firmware actual."));
  }
  LOG.printf_P(PSTR("# OTA web: %u bytes instalados, reiniciando\n"), fw->written());
  restartAtMs = millis() + 2000;
  reply(200, F("Instalado. El maestro se reinicia"));
}

void webRoutesBegin() {
  web.on("/", [] {
    web.sendHeader("Cache-Control", "no-store");
    web.send_P(200, "text/html; charset=utf-8", WEB_UI);
  });
  web.on("/log", [] {
    if (!guard()) return;
    web.sendHeader("Cache-Control", "no-store");
    web.setContentLength(LOG.size());
    web.send(200, "text/plain; charset=utf-8", "");
    LOG.parts([](const char* p, size_t n) { web.sendContent(p, n); });
  });
  web.on("/api/status", [] {
    if (guard()) handleStatus();
  });
  web.on("/api/config", HTTP_GET, handleConfig);
  web.on("/api/config", HTTP_POST, handleConfigSet);
  web.on("/api/net", HTTP_GET, handleNet);
  web.on("/api/net", HTTP_POST, handleNetSet);
  web.on("/api/force", HTTP_POST, handleForce);
  web.on("/api/nearby", HTTP_GET, handleNearby);
  web.on("/api/time", HTTP_POST, handleTime);
  web.on("/api/login", HTTP_POST, handleLogin);
  web.on("/api/history", [] {
    if (guard()) streamCsv<Sample>(samples, sampleCsvHeader, sampleCsv);
  });
  web.on("/api/events", [] {
    if (guard()) streamCsv<Event>(events, eventCsvHeader, eventCsv);
  });
  web.on("/update", HTTP_POST, handleUploadDone, handleUploadChunk);
  web.on("/update", HTTP_GET, [] {  // la página de actualización es una hoja de Ajustes
    web.sendHeader("Location", "/#update");
    web.send_P(302, PSTR("text/plain"), PSTR(""));
  });
#if defined(ARDUINO_ARCH_ESP8266)
  web.collectHeaders("Cookie");  // para la sesión
#else
  static const char* keys[] = {"Cookie"};
  web.collectHeaders(keys, 1);  // para la sesión
#endif
  web.begin();
}
