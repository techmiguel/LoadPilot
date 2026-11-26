// Historial en LittleFS y rutas web del maestro (F4/F5). Los formatos están en lib/core (WebApi, History)
// y se prueban en PC; aquí solo se conectan con LittleFS y con el servidor web.
#include <time.h>

#include <memory>

#include "ConfigCodec.h"
#include "LittleFsBlockFile.h"
#include "WebApi.h"
#include "app.h"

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
}  // namespace

uint32_t recordTime(bool* hasWallTime) {
  time_t now = time(nullptr);
  bool wall = now > 1700000000;
  if (hasWallTime) *hasWallTime = wall;
  return wall ? uint32_t(now) : (TIME_UPTIME_FLAG | (millis() / 1000));
}

void historyBegin() {
  ready = samples.open() && events.open();
  LOG.printf("# historial: %s (%u muestras, %u eventos)\n", ready ? "OK" : "NO DISPONIBLE", samples.count(),
             events.count());
}

void historyFlush() {
  if (!ready) return;
  if (nPendS && !samples.append(pendS, nPendS)) LOG.println("# historial: fallo al guardar muestras");
  if (nPendE && !events.append(pendE, nPendE)) LOG.println("# historial: fallo al guardar eventos");
  nPendS = nPendE = 0;
  lastFlushMs = millis();
}

void historyTick(const SystemState& s, bool inverterOk, uint8_t relaysOn) {
  bool wall;
  uint32_t t = recordTime(&wall);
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
  Rec r;
  for (uint32_t i = from; i < count; i++) {
    if (!ring.read(i, &r)) break;
    if (sizeof buf - used < 160) {
      web.sendContent(buf, used);
      used = 0;
    }
    used += line(r, buf + used, sizeof buf - used);
    if ((i & 63) == 0) yield();
  }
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
  v.inverterOk = inverterFresh;
  v.batteryCritical = ctl && ctl->safety().batteryCritical();
  v.state = &lastState;
  v.socVoltage = soc ? soc->voltageSoc() : NAN;
  v.reads = statReads;
  v.fails = statFails;
  v.freeHeap = ESP.getFreeHeap();
  v.nRelays = ctl ? ctl->size() : 0;
  for (uint8_t i = 0; i < v.nRelays; i++) {
    v.relays[i].name = relayCfg[i].name;
    v.relays[i].cmd = ctl->command(i);
    v.relays[i].manual = ctl->reconciler().isManual(i);
    v.relays[i].reachable = ctl->reconciler().isReachable(i);
    v.relays[i].energized = ctl->reconciler().isEnergized(i);
  }
}

namespace {

void handleStatus() {
  StatusView v;  // ~300 B: cabe en la pila
  buildStatusView(v);
  // En el montón y solo durante la petición: ni en la pila de 4 KB (ADR 0017) ni fija en RAM.
  std::unique_ptr<char[]> buf(new char[1536]);
  size_t n = buf ? encodeStatus(v, buf.get(), 1536) : 0;
  web.sendHeader("Cache-Control", "no-store");
  if (n) web.send(200, "application/json", buf.get(), n);
  else web.send(500, "text/plain", "estado demasiado grande");
}

void handleConfig() {
  std::unique_ptr<char[]> buf(new char[2048]);
  size_t n = buf ? encodeConfig(cfg, buf.get(), 2048) : 0;
  if (n) web.send(200, "application/json", buf.get(), n);
  else web.send(500, "text/plain", "configuracion demasiado grande");
}

}  // namespace

void webRoutesBegin() {
  web.on("/", [] {
    web.sendHeader("Cache-Control", "no-store");
    web.send(200, "text/plain; charset=utf-8", LOG.text());
  });
  web.on("/api/status", handleStatus);
  web.on("/api/config", HTTP_GET, handleConfig);
  web.on("/api/history", [] { streamCsv<Sample>(samples, sampleCsvHeader, sampleCsv); });
  web.on("/api/events", [] { streamCsv<Event>(events, eventCsvHeader, eventCsv); });
  web.begin();
}
