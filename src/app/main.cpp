// LoadPilot · firmware del maestro. Ciclo de control completo en el D1 Mini:
//   inversor -> SOC combinado -> reglas -> seguridad -> reconciliador -> SmartRele (o modo observación)
// Relés por ESP-NOW sin depender de ningún router, con respaldo HTTP para relés con firmware antiguo (ADR 0019).
// Wi-Fi propia + router de casa solo para internet (ADR 0008), hora NTP, configuración y SOC en LittleFS,
// OTA y modo seguro (ADR 0016), historial y API web (history_web.cpp). docs/PLAN.md §10.
#include <Arduino.h>
#include <ArduinoOTA.h>
#include <time.h>

#include "Board.h"
#include "BootGuard.h"
#include "ConfigCodec.h"
#include "Controller.h"
#include "DigestAuth.h"
#include "EspNowMaster.h"
#include "EspNowRadio.h"
#include "LogBuffer.h"
#include "NetSettings.h"
#include "Persist.h"
#include "RelayRouter.h"
#include "SimDriver.h"
#include "SimRelay.h"
#include "SmartReleHttp.h"
#include "SocEstimator.h"
#include "StaPolicy.h"
#include "SrneDriver.h"
#include "SrneMap.h"
#include "SumryDriver.h"
#include "app.h"
#include "fw_update.h"
#include "modbus_ro.h"

#if __has_include("secrets.h")
#include "secrets.h"
#else
#include "secrets.example.h"
#endif

// Dos maestros con el mismo bot se quitan los mensajes (getUpdates) y con el mismo nombre se pisan en mDNS/OTA:
// el ESP32-S3 usa su propio bot (LP_TG_TOKEN_S3) y su propio nombre (platformio.ini).
#if defined(ARDUINO_ARCH_ESP32)
#ifndef LP_TG_TOKEN_S3
#define LP_TG_TOKEN_S3 ""
#endif
#define TG_TOKEN LP_TG_TOKEN_S3
#else
#define TG_TOKEN LP_TG_TOKEN
#endif
#ifndef LP_HOSTNAME
#define LP_HOSTNAME "loadpilot"
#endif

constexpr uint32_t READ_PERIOD_MS = 5000;
constexpr uint32_t STALE_MS = 30000;          // sin datos del inversor: no se toman decisiones nuevas
constexpr uint32_t SOC_SAVE_MS = 5 * 60000UL;
constexpr uint32_t HEALTHY_MS = 2 * 60000UL;  // tras esto el arranque cuenta como bueno (modo seguro)
constexpr uint32_t SUMMARY_MS = 60000;
constexpr char SOC_PATH[] = "/soc.txt";

// Inversor por la UART hardware intercambiada (Serial.swap): RX = D7 (GPIO13), TX = D8 (GPIO15). Frente a
// SoftwareSerial ahorra ~10,5 KB de RAM y no depende de interrupciones por flanco con el Wi-Fi activo (ADR 0017).
// Los mensajes salen por Serial1 = D4, por la web (/log) y por el USB: tras el intercambio, el pin TX del USB
// (GPIO1) queda libre y se usa con un puerto por software solo de transmisión (sin interrupciones de recepción).
// Con el simulado, por el USB normal.
// ESP32-S3 (ADR 0023): el log siempre por el USB de la placa (UART0). El inversor, por el host USB (CH340 del
// SPI-10K-UP) o, con LP_INVERTER_UART, por esa misma UART0 hacia el simulador de la PC (tools/srne_sim), que separa
// las tramas Modbus del texto del log.
#ifdef USE_SIM
SimDriver sim;
InverterDriver& inverter = sim;
LogBuffer<LOG_SIZE> LOG(Serial);
#elif defined(ARDUINO_ARCH_ESP32)
#if defined(LP_INVERTER_UART)
SrneDriver spi(Serial);
#else
#include "UsbSerialHost.h"
UsbSerialHost usbSerial;
SrneDriver spi(usbSerial);
#endif
InverterDriver& inverter = spi;
LogBuffer<LOG_SIZE> LOG(Serial);
#else
#include <SoftwareSerial.h>
SumryDriver sumry(Serial);
InverterDriver& inverter = sumry;
EspSoftwareSerial::UART usbLog;
struct Tee : Print {  // escribe en dos salidas a la vez
  size_t write(uint8_t c) override {
    Serial1.write(c);
    usbLog.write(c);
    return 1;
  }
} logOut;
LogBuffer<LOG_SIZE> LOG(logOut);
#endif
LpWebServer web(80);  // rutas en history_web.cpp

AppConfig cfg;
NetSettings net;
RelayConfig relayCfg[MAX_RELAYS];
const char* hosts[MAX_RELAYS];
SmartReleHttp* httpLink = nullptr;
const char* names[MAX_RELAYS];
EspNowRadio radio;
EspNowMaster espnow(radio);
RelayRouter* router = nullptr;
StaPolicy sta;  // reconexión al router sin romper ESP-NOW (ADR 0019)
uint8_t staBssid[6] = {};
bool staBssidKnown = false;
SimRelay dryLink;  // modo observación: "recibe" las órdenes sin tocar ningún relé
Controller* ctl = nullptr;
SocEstimator* soc = nullptr;
bool safeMode = false;
SystemState lastState;
bool inverterFresh = false;
uint32_t statReads = 0, statFails = 0;
uint32_t restartAtMs = 0;
const char* bootFwReport = "";

uint32_t minHeap = UINT32_MAX;
char webUri[20];  // petición web atendida en esta vuelta, para el resumen (el servidor borra la suya al terminar)

// ---------------------------------------------------------------- utilidades

// Dónde se quedó el programa si el último reinicio fue un fallo (excepción o watchdog): con el firmware.elf de esa
// compilación, `xtensa-lx106-elf-addr2line -e firmware.elf <epc>` dice la línea.
String resetDetail() {
#if defined(ARDUINO_ARCH_ESP8266)
  const rst_info* r = ESP.getResetInfoPtr();
  if (!board::resetWasFault()) return String();
  char b[48];
  snprintf_P(b, sizeof b, PSTR(" (exc %u, epc 0x%08x)"), unsigned(r->exccause), unsigned(r->epc1));
  return b;
#else
  return String();  // shortcut: el ESP32 guarda el volcado del fallo en su partición coredump; leerlo si hace falta
#endif
}

String describe(const Action& a) {
  switch (a.type) {
    case ActionType::Off: return "APAGADO";
    case ActionType::On: return "ENCENDIDO";
    case ActionType::Cycle: return "RUTINA " + String(a.onS / 60) + "/" + String(a.offS / 60) + " min";
    case ActionType::OnFor: return "ENCENDIDO " + String(a.onS / 60) + " min";
  }
  return "?";
}

String inverterInfo() {
  String out;
#if defined(ARDUINO_ARCH_ESP32) && !defined(USE_SIM)
  const srne::Identity& id = spi.identity();
  if (id.valid) {
    char b[64];
    snprintf(b, sizeof b, "n.º %s · v%u.%02u", id.serial, id.versions[0] / 100, id.versions[0] % 100);
    out = b;
  }
#if !defined(LP_INVERTER_UART)
  out += String(out.length() ? " · " : "") + "USB: " + usbSerial.stateText();
  if (usbSerial.state() == UsbSerialHost::State::Unsupported) {  // prueba del puerto con un ratón: se ve qué enumeró
    char id[16];
    snprintf(id, sizeof id, " (%04X:%04X)", usbSerial.vid(), usbSerial.pid());
    out += id;
  }
#endif
#endif
  return out;
}

int16_t minuteOfDay() {
  time_t now = time(nullptr);
  if (now < 1700000000) return -1;  // sin hora válida todavía (ADR 0010)
  struct tm t;
  localtime_r(&now, &t);
  return t.tm_hour * 60 + t.tm_min;
}

void setupWifi() {
  WiFi.persistent(false);  // las credenciales vienen de secrets.h, no se guardan en flash
  WiFi.hostname(LP_HOSTNAME);
  bool ownAp = strlen(LP_AP_PASS) >= 8;
  WiFi.mode(ownAp ? WIFI_AP_STA : WIFI_STA);
  if (ownAp) {
    String ssid = "LoadPilot-" + String(board::chipId(), HEX);
    WiFi.softAP(ssid, LP_AP_PASS);
    LOG.printf_P(PSTR("# Wi-Fi propia: %s -> %s\n"), ssid.c_str(), WiFi.softAPIP().toString().c_str());
  }
  WiFi.setAutoReconnect(true);
  board::wifiNoSleep();
  if (net.ssid[0]) WiFi.begin(net.ssid, net.wifiPass);
  uint32_t before = ESP.getFreeHeap();
  if (!radio.begin(espnow)) LOG.println(F("# ESP-NOW: no se pudo iniciar (solo HTTP)"));
  LOG.printf_P(PSTR("# ESP-NOW: %d B de RAM · heap %u\n"), int(before) - int(ESP.getFreeHeap()), ESP.getFreeHeap());
#if defined(ARDUINO_ARCH_ESP32)
  // Por IP (Google y Cloudflare): con nombres, el DNS de SNTP puede quedar pendiente, y WiFi.hostByName() de
  // Arduino 3.2 vacía la caché DNS sin el candado de lwIP: llama a SNTP desde loop() -> assert y reinicio (visto en placa).
  configTzTime(board::TZ_HAVANA, "216.239.35.0", "162.159.200.1");
#else
  configTzTime(board::TZ_HAVANA, "pool.ntp.org", "time.google.com");
#endif
  MDNS.begin(LP_HOSTNAME);  // <nombre>.local para OTA, y para buscar relés por nombre (.local)
}

// Ajustes de conexión: los de /net.json (guardados desde la web) o, sin fichero, los de secrets.h.
void loadNet() {
  netDefaults(net, LP_WIFI_SSID, LP_WIFI_PASS, TG_TOKEN, LP_TG_CHATS, LP_SMARTRELE_PASS);
  String json;
  if (!persist::read(NET_PATH, json)) return;
  if (const char* err = applyNetJson(json.c_str(), json.length(), net)) LOG.printf_P(PSTR("# /net.json RECHAZADO: %s\n"), String(FPSTR(err)).c_str());
  else LOG.println(F("# conexión: ajustes de la web (/net.json)"));
  // Al guardar la Wi-Fi también se guarda la contraseña de relés vacía: no debe tapar la compilada.
  if (!net.relayPass[0]) strlcpy(net.relayPass, LP_SMARTRELE_PASS, sizeof net.relayPass);
}

void setupOta() {
  if (!LP_OTA_PASS[0]) {
    LOG.println(F("# OTA desactivada (LP_OTA_PASS vacía)"));
    return;
  }
  ArduinoOTA.setHostname(LP_HOSTNAME);
  ArduinoOTA.setPassword(LP_OTA_PASS);
  ArduinoOTA.onStart([] { LOG.println(F("# OTA: actualizando; los relés siguen con su última intención")); });
  ArduinoOTA.onError([](ota_error_t e) { LOG.printf_P(PSTR("# OTA: error %u\n"), e); });
#if defined(ARDUINO_ARCH_ESP8266)
  ArduinoOTA.begin(false);  // mDNS ya iniciado en setupWifi()
#else
  ArduinoOTA.setMdnsEnabled(false);
  ArduinoOTA.begin();
#endif
}

void loadConfig() {
  String json;
  if (!persist::read(CONFIG_PATH, json)) {
    LOG.println(F("# sin /config.json: modo observación y sin relés (sube data/ con uploadfs)"));
    return;
  }
  if (const char* err = decodeConfig(json.c_str(), json.length(), cfg, relayCfg))
    LOG.printf_P(PSTR("# /config.json RECHAZADA: %s -> modo observación y sin relés\n"), String(FPSTR(err)).c_str());
  else
    LOG.printf_P(PSTR("# configuración: %u relés, %s\n"), cfg.nRelays, cfg.dryRun ? "MODO OBSERVACIÓN" : "CONTROL ACTIVO");
}

void restoreSoc() {
  String s;
  float v = persist::read(SOC_PATH, s) ? s.toFloat() : NAN;
  if (v >= 0 && v <= 100) {
    soc->restore(v);
    LOG.printf_P(PSTR("# SOC restaurado: %.1f %%\n"), v);
  }
}

// ---------------------------------------------------------------- arranque

void setup() {
#if defined(USE_SIM) || defined(ARDUINO_ARCH_ESP32)
  Serial.begin(115200);  // en ESP32 con LP_INVERTER_UART, también el Modbus del simulador (va al ritmo de 9600)
#if defined(ARDUINO_ARCH_ESP32)
  // El log del IDF sale directo por UART0, sin pasar por LOG: la Wi-Fi repite "Set status to INIT" cada ~20 ms
  // mientras busca un router que no está. Con el simulador por la misma UART, cualquier línea suelta puede partir
  // una trama Modbus: ahí se calla todo.
#if defined(LP_INVERTER_UART)
  esp_log_level_set("*", ESP_LOG_NONE);
#else
  esp_log_level_set("wifi", ESP_LOG_NONE);
#endif
#endif
#if defined(ARDUINO_ARCH_ESP32) && !defined(LP_INVERTER_UART) && !defined(USE_SIM)
  usbSerial.begin(srne::BAUD);
#endif
#if !defined(USE_SIM)
  spi.setIdle([] { web.handleClient(); });  // un ciclo registro a registro dura segundos: la web no espera
#endif
#else
  Serial.begin(2400);  // 8N1
  Serial.swap();       // a partir de aquí Serial habla con el inversor, no con el USB
  Serial1.begin(115200);
  usbLog.begin(115200, SWSERIAL_8N1, -1, 1);  // solo TX, en GPIO1 = TX del USB
#endif
  delay(500);
  uint32_t boots = bootguard::begin();
  LOG.printf_P(PSTR("\n%s · %s · reinicio: %s%s · arranques seguidos: %u\n"), LP_FW_MARKER, inverter.name(),
                board::resetReason().c_str(), resetDetail().c_str(), boots);
  LOG.printf_P(PSTR("# heap al arrancar: %u\n"), ESP.getFreeHeap());
  bootFwReport = fwtrace::takeReport();
  if (*bootFwReport) LOG.printf_P(PSTR("# %s\n"), bootFwReport);
  bool fsOk = persist::begin();  // antes de la Wi-Fi: sus ajustes pueden estar en /net.json
  loadNet();
  telegramBegin();
  setupWifi();
  setupOta();
  webRoutesBegin();
#if defined(ARDUINO_ARCH_ESP8266)
  web.addHook([](const String&, const String& url, WiFiClient*, LpWebServer::ContentTypeFunction) {
    snprintf(webUri, sizeof webUri, "%s", url.c_str());
    return LpWebServer::CLIENT_REQUEST_CAN_CONTINUE;
  });
#endif

  if (boots > bootguard::SAFE_MODE_AFTER) {
    safeMode = true;
    bootguard::markHealthy();  // el próximo reinicio vuelve a intentar el firmware normal
    LOG.println(F("# MODO SEGURO: sin reglas ni relés; solo Wi-Fi y OTA para instalar otro firmware"));
    return;
  }
  if (!modbusSelfTest() || !SumryDriver::selfTest() || !srne::selfTest() || !SimDriver::selfTest() ||
      !DigestAuth::selfTest()) {
    LOG.println(F("# FALLO autoprueba: detenido (solo OTA)"));
    safeMode = true;
    return;
  }
  if (!fsOk) LOG.println(F("# LittleFS no disponible: sin configuración ni SOC guardado"));
  loadConfig();

  SocConfig sc;
  sc.capacityAh = cfg.batteryAh;
  sc.cells = cfg.batteryCells;
  sc.source = cfg.socFromInverter ? SocSource::Inverter : SocSource::Estimator;
  soc = new SocEstimator(sc);
  restoreSoc();
  historyBegin();
  historyEvent(EventType::Boot, 0, nullptr, uint16_t(boots));

  uint8_t openMask = 0;  // relés de fábrica, sin contraseña (emparejados desde la web)
  for (uint8_t i = 0; i < cfg.nRelays; i++) {
    hosts[i] = cfg.relays[i].host;
    names[i] = cfg.relays[i].name;
    if (cfg.relays[i].open) openMask |= 1 << i;
  }
  httpLink = new SmartReleHttp(hosts, cfg.nRelays, net.relayPass);
  // Cada relé por ESP-NOW en cuanto se anuncia (SmartRele 1.4+), y por HTTP mientras tanto (ADR 0019).
  espnow.begin(net.relayPass, hosts, names, cfg.nRelays, openMask);
  router = new RelayRouter(&espnow, httpLink);
  ctl = new Controller(cfg.dryRun ? static_cast<RelayLink&>(dryLink) : *router, cfg.safety);
  ctl->setRelays(relayCfg, cfg.nRelays);

  LOG.printf_P(PSTR("# en marcha · heap %u (bloque %u)\n"), ESP.getFreeHeap(), board::maxFreeBlock());
}

// ---------------------------------------------------------------- bucle

// Router de casa: si falta más de un minuto, se deja de buscarlo en bucle (la radio saltaría de canal y no oiría a
// los relés); se escucha su canal una vez por minuto y se reconecta en cuanto aparece (StaPolicy, ADR 0019).
void runStation() {
  bool connected = WiFi.status() == WL_CONNECTED;
  if (connected) {
    memcpy(staBssid, WiFi.BSSID(), 6);
    staBssidKnown = true;
  }
  bool busy = espnow.otaState() == EspNowMaster::Ota::Running;
  switch (sta.tick(millis(), net.ssid[0] != 0, connected, WiFi.channel(), busy)) {
    case StaPolicy::Do::Disconnect:
      LOG.println(F("# Wi-Fi: router no disponible; se vigila su canal cada minuto (los relés siguen por ESP-NOW)"));
      WiFi.setAutoReconnect(false);
      WiFi.disconnect();
      break;
    case StaPolicy::Do::ProbeChannel:
      WiFi.scanDelete();
#if defined(ARDUINO_ARCH_ESP8266)
      WiFi.scanNetworks(true, false, sta.knownChannel());
#else
      WiFi.scanNetworks(true, false, false, 300, sta.knownChannel());  // solo el canal del router
#endif
      break;
    case StaPolicy::Do::ConnectFast:
      LOG.printf_P(PSTR("# Wi-Fi: el router vuelve a estar (canal %u)\n"), sta.knownChannel());
      WiFi.begin(net.ssid, net.wifiPass, sta.knownChannel(), staBssidKnown ? staBssid : nullptr);
      break;
    case StaPolicy::Do::Connect:
      WiFi.begin(net.ssid, net.wifiPass);
      break;
    case StaPolicy::Do::Restore:
      WiFi.setAutoReconnect(true);
      break;
    case StaPolicy::Do::Nothing:
      break;
  }
  int8_t n = WiFi.scanComplete();
  if (n >= 0) {
    bool found = false;
    for (int8_t i = 0; i < n; i++) found |= WiFi.SSID(i) == net.ssid;
    WiFi.scanDelete();
    sta.probeResult(found);
  }
}

// Internet. A veces el maestro sigue conectado a la Wi-Fi pero se queda sin internet (Telegram y la hora dejan de
// llegar) aunque el router sí lo tenga. Cada 2 min se prueba DNS + TCP con api.telegram.org: tras 3 fallos seguidos
// (~6 min) se reconecta la Wi-Fi; tras 8 (~16 min), se reinicia el maestro (los relés siguen con su última orden,
// ADR 0006). Si tras reiniciar sigue sin internet (el fallo es del proveedor), cada reinicio espera el doble, hasta
// ~4 h: la cuenta vive en la memoria RTC, que sobrevive al reinicio. Sin Wi-Fi no se cuenta: eso es cosa de StaPolicy.
namespace netwatch {
constexpr uint32_t PROBE_MS = 120000, SLOT = 40, MAGIC = 0x4C504E57;  // "LPNW"; BootGuard usa el bloque 32
constexpr uint8_t RECONNECT_AT = 3, RESTART_AT = 8, MAX_DOUBLINGS = 4;
struct Rec {
  uint32_t magic, restarts;
};
uint32_t restarts() {
  Rec r{};
  board::rtcRead(SLOT, &r, sizeof r);
  return r.magic == MAGIC ? r.restarts : 0;  // tras un corte de luz la memoria trae basura
}
void setRestarts(uint32_t n) {
  Rec r{MAGIC, n};
  board::rtcWrite(SLOT, &r, sizeof r);
}
bool probe() {
  IPAddress ip;
  if (!board::hostByName("api.telegram.org", ip, 4000)) return false;
  WiFiClient c;
  c.setTimeout(3000);
  bool ok = c.connect(ip, 443);
  c.stop();
  return ok;
}
}  // namespace netwatch

void watchInternet(uint32_t now) {
  static uint32_t nextMs = netwatch::PROBE_MS, fails = 0, restarts = UINT32_MAX;
  if (restarts == UINT32_MAX && (restarts = netwatch::restarts()))
    LOG.printf_P(PSTR("# reiniciado por falta de internet (%u veces seguidas)\n"), restarts);
  if (int32_t(now - nextMs) < 0) return;
  nextMs = now + netwatch::PROBE_MS;
  if (WiFi.status() != WL_CONNECTED || espnow.otaState() == EspNowMaster::Ota::Running) return;
  if (netwatch::probe()) {
    if (fails >= netwatch::RECONNECT_AT || restarts) LOG.println(F("# internet: de vuelta"));
    if (restarts) netwatch::setRestarts(restarts = 0);
    fails = 0;
    return;
  }
  fails++;
  uint32_t limit = uint32_t(netwatch::RESTART_AT)
                   << (restarts < netwatch::MAX_DOUBLINGS ? restarts : netwatch::MAX_DOUBLINGS);
  LOG.printf_P(PSTR("# internet: no responde (%u de %u antes de reiniciar)\n"), fails, limit);
  if (fails == netwatch::RECONNECT_AT) {
    LOG.println(F("# internet: se reconecta la Wi-Fi"));
    WiFi.disconnect();
    WiFi.begin(net.ssid, net.wifiPass);
  } else if (fails >= limit && !restartAtMs) {
    LOG.println(F("# internet: se reinicia el maestro; los relés siguen con su última orden"));
    netwatch::setRestarts(restarts + 1);
    restartAtMs = now + 1000;
  }
}

// Lo forzado a mano (Encender/Apagar un rato, automático desactivado) sobrevive a un reinicio del maestro (Telegram,
// vigilante de internet, watchdog) en la memoria RTC; tras un corte de luz se pierde y mandan las reglas (lo seguro).
// Cada relé lleva una huella de su nombre y host: si la configuración cambió, no se aplica a otro relé.
namespace held {
constexpr uint32_t SLOT = 44, MAGIC = 0x4C50484C;  // "LPHL"; netwatch usa 40-41
struct Rec {
  uint32_t magic, id[MAX_RELAYS];
  Controller::Held h[MAX_RELAYS];
};
static_assert(SLOT * 4 + sizeof(Rec) <= 512 && sizeof(Rec) % 4 == 0, "memoria RTC de usuario: 512 B");
uint32_t idOf(uint8_t i) {
  uint32_t x = 2166136261u;  // FNV-1a
  for (const char* p : {relayCfg[i].name, cfg.relays[i].host})
    for (; *p; p++) x = (x ^ uint8_t(*p)) * 16777619u;
  return x;
}
void save(uint32_t now) {
  Rec r{};
  r.magic = MAGIC;
  for (uint8_t i = 0; i < ctl->size(); i++) {
    r.id[i] = idOf(i);
    r.h[i] = ctl->held(i, now);
  }
  board::rtcWrite(SLOT, &r, sizeof r);
}
void restore(uint32_t now) {
  Rec r{};
  board::rtcRead(SLOT, &r, sizeof r);
  if (r.magic != MAGIC) return;
  for (uint8_t i = 0; i < ctl->size(); i++)
    if (r.id[i] == idOf(i) && r.h[i].mode) {
      ctl->restore(i, r.h[i], now);
      if (ctl->isForced(i)) LOG.printf_P(PSTR("# %s: sigue como lo dejaste a mano antes de reiniciar\n"), relayCfg[i].name);
    }
}
}  // namespace held

// Avisos de enlace: cuándo un relé pasa a ESP-NOW (o deja de oírse) y si llegan mensajes con otra contraseña.
void watchEspNow() {
  static bool was[MAX_RELAYS] = {};
  for (uint8_t i = 0; i < espnow.size(); i++) {
    bool k = espnow.known(i);
    cfg.relays[i].open = espnow.markedOpen(i);  // la web lo muestra y lo guarda con el próximo cambio
    if (k != was[i])
      LOG.printf_P(PSTR("# %s: %s\n"), relayCfg[i].name,
                 k ? ("por ESP-NOW (SmartRele " + String(espnow.peer(i).fw) + ")").c_str() : "ya no se oye por ESP-NOW");
    // Se acaba de anunciar tras reiniciar (corte de luz, OTA), o es la primera vez que se le oye desde que arrancó el
    // maestro: consultarlo ya (devolverle su orden, o saber qué ejecuta para no reiniciar su rutina).
    if (ctl && !cfg.dryRun && (espnow.peer(i).rebootPending || (k && !was[i]))) ctl->pollNow(i);
    was[i] = k;
  }
  static uint32_t lastBad = 0;
  if (espnow.lastInvalidMs() != lastBad) {
    if (!lastBad) LOG.println(F("# ESP-NOW: llegan mensajes con otra clave: revisa la contraseña de los relés"));
    lastBad = espnow.lastInvalidMs();
  }
}

// "> relé: orden · motivo" cada vez que cambia lo que se le manda a un relé (también sin datos del inversor).
void logCommands() {
  static Action lastAction[MAX_RELAYS];
  static Reason lastReason[MAX_RELAYS];
  static bool printed[MAX_RELAYS] = {};
  for (uint8_t i = 0; i < ctl->size(); i++) {
    const Command& c = ctl->command(i);
    if (printed[i] && c.action == lastAction[i] && c.reason == lastReason[i]) continue;
    printed[i] = true;
    lastAction[i] = c.action;
    lastReason[i] = c.reason;
    LOG.printf_P(PSTR("> %s: %s · %s%s%s\n"), relayCfg[i].name, describe(c.action).c_str(), toString(c.reason),
                  c.rule >= 0 ? (" " + String(c.rule + 1)).c_str() : "", cfg.dryRun ? " [observación]" : "");
    historyEvent(EventType::RelayChange, i, &c);
  }
}

void controlStep(uint32_t now) {
  static uint32_t lastOkMs = 0;
  static bool stale = true;

#ifdef USE_SIM
  sim.gridOn = (now / 600000UL) % 2 == 0;  // red 10 min sí, 10 min no
  sim.loadW = 400;
  sim.step(READ_PERIOD_MS / 1000.0f);
#endif
  SystemState s;
  statReads++;
  static InverterState lastInv;  // última lectura buena
  static bool haveInv = false;
#if defined(ARDUINO_ARCH_ESP32) && !defined(USE_SIM) && !defined(LP_INVERTER_UART)
  bool linkUp = usbSerial.state() == UsbSerialHost::State::Ready;  // sin CH340 en el USB no hay a quién preguntar
  static UsbSerialHost::State lastUsb = UsbSerialHost::State::Off;
  if (usbSerial.state() != lastUsb) {  // enchufar/desenchufar se ve al momento en el log (visita: docs/inverters/visita-2.md)
    lastUsb = usbSerial.state();
    LOG.printf_P(PSTR("# USB: %s (%04X:%04X)\n"), usbSerial.stateText(), usbSerial.vid(), usbSerial.pid());
  }
#else
  bool linkUp = true;
#endif
  if (linkUp && inverter.read(s.inv)) {
    soc->update(s.inv, now);
    lastOkMs = now;
    lastInv = s.inv;
    haveInv = true;
  } else {
    statFails++;
    // Una lectura fallida suelta (pasa unas veces al día) no es "modo 0, red nan": se sigue con la última buena
    // mientras no pasen STALE_MS. Antes las reglas y los avisos veían un estado vacío durante ese ciclo.
    if (haveInv) s.inv = lastInv;
  }
  s.socPct = soc->soc();
  s.minuteOfDay = minuteOfDay();

  // Sin ninguna lectura buena desde el arranque también es "sin datos": antes, durante los primeros 30 s tras un
  // reinicio las reglas decidían con un estado vacío (sin red, batería nan) y podían apagar un relé (visto en placa:
  // "Refrigerador: APAGADO · regla 7" con el inversor sin responder). Los relés siguen con su última orden (ADR 0006).
  bool nowStale = !haveInv || now - lastOkMs > STALE_MS;
  if (nowStale != stale) {
    LOG.println(nowStale ? F("# inversor sin datos: decisiones congeladas") : F("# inversor OK"));
    historyEvent(nowStale ? EventType::InverterLost : EventType::InverterBack);
  }
  stale = nowStale;
  inverterFresh = !stale;
  lastState = s;
  uint8_t relaysOn = 0;
  for (uint8_t i = 0; i < ctl->size(); i++)
    if (ctl->reconciler().isEnergized(i)) relaysOn |= 1 << i;
  if (stale) {  // los relés siguen ejecutando su última intención (ADR 0006); solo pasa lo pedido a mano
    ctl->tickFrozen(now);
    logCommands();
    historyTick(s, false, relaysOn);
    return;
  }

  // Estado crudo del inversor: se registra cada cambio, y los cambios de modo se avisan por Telegram, para validar
  // con datos reales cómo indica este modelo la red (docs/inverters/sumry.md).
  static uint16_t lastMode = 0xFFFF, lastSt0 = 0, lastSt1 = 0;
  if (s.inv.vendorMode != lastMode || s.inv.vendorStatus[0] != lastSt0 || s.inv.vendorStatus[1] != lastSt1) {
    LOG.printf_P(PSTR("# inversor: modo %u · estado 0x%04X 0x%04X · red %.0f V · bit red %d · bat %+.0f A\n"), s.inv.vendorMode,
               s.inv.vendorStatus[0], s.inv.vendorStatus[1], s.inv.gridVoltageV, s.inv.gridFlag, s.inv.batteryCurrentA);
    // Los cambios de modo ya no van a Telegram: se validaron (3 = batería, 4 = con red, docs/PILOTO.md V4). Los
    // cortes reales se avisan con "Se fue la red / Volvió la red", confirmados 30 s. Quedan en /log.
    lastMode = s.inv.vendorMode;
    lastSt0 = s.inv.vendorStatus[0];
    lastSt1 = s.inv.vendorStatus[1];
  }

  uint32_t clearedBefore = ctl->overridesCleared();
  static bool heldRestored = false;
  if (!heldRestored) {
    heldRestored = true;
    held::restore(now);
  }
  ctl->tick(s, now);
  static uint32_t heldAtMs = 0;
  if (now - heldAtMs >= 5000) {
    heldAtMs = now;
    held::save(now);
  }
  if (ctl->overridesCleared() != clearedBefore)
    LOG.println(F("# la red cambio de estado: anulados los forzados y cambios manuales, mandan las reglas"));
  // Aviso de red con el estado confirmado por el Controller (30 s): un parpadeo no genera avisos.
  // Valor del evento: qué fuente detectó la red (1 tensión, 2 bits del inversor).
  static int8_t lastGrid = -1;
  int8_t grid = ctl->grid();
  if (lastGrid >= 0 && grid >= 0 && grid != lastGrid)
    historyEvent(grid ? EventType::GridBack : EventType::GridLost, 0, nullptr,
                 uint16_t((s.gridByVoltage() ? 1 : 0) | (s.gridByFlag() ? 2 : 0)));
  if (grid >= 0) lastGrid = grid;

  // Relé sin respuesta 5 min seguidos: aviso (y otro cuando vuelva).
  static uint32_t unreachableSince[MAX_RELAYS] = {};
  static bool reported[MAX_RELAYS] = {};
  for (uint8_t i = 0; i < ctl->size(); i++) {
    if (ctl->reconciler().isReachable(i)) {
      if (reported[i]) telegramText(String(relayCfg[i].name) + " vuelve a responder.");
      unreachableSince[i] = 0;
      reported[i] = false;
    } else {
      if (!unreachableSince[i]) unreachableSince[i] = now ? now : 1;  // 0 significa "responde" (no usar now | 1: puede pasarse de now)
      if (!reported[i] && now - unreachableSince[i] > 300000UL) {
        reported[i] = true;
        LOG.printf_P(PSTR("# %s no responde desde hace 5 min\n"), relayCfg[i].name);
        telegramText(String(relayCfg[i].name) + " no responde desde hace 5 min: no puede recibir ordenes.");
      }
    }
  }
  static bool lastCritical = false, lastManual[MAX_RELAYS] = {};
  bool critical = ctl->safety().batteryCritical();
  if (critical && !lastCritical) historyEvent(EventType::BatteryCritical, 0, nullptr, uint16_t(s.socPct * 2));
  lastCritical = critical;
  for (uint8_t i = 0; i < ctl->size(); i++) {
    bool manual = ctl->reconciler().isManual(i);
    if (manual && !lastManual[i]) historyEvent(EventType::ManualOverride, i);
    lastManual[i] = manual;
  }
  LOG.printf_P(PSTR("SOC=%.1f%% (tensión %.0f%%) bat=%.1fV %+.0fA carga=%.0fW red=%.0fV %s hora=%s\n"), s.socPct,
                soc->voltageSoc(), s.inv.batteryVoltageV, s.inv.batteryCurrentA, s.inv.loadPowerW,
                s.inv.gridVoltageV, toString(s.inv.mode), s.minuteOfDay < 0 ? "?" : (String(s.minuteOfDay / 60) + ":" + (s.minuteOfDay % 60 < 10 ? "0" : "") + String(s.minuteOfDay % 60)).c_str());
  logCommands();
  historyTick(s, true, relaysOn);
}

// Quién deja menos memoria libre: el mínimo de cada parte del bucle, para el resumen de /log.
static struct {
  uint32_t web = UINT32_MAX, telegram = UINT32_MAX, rest = UINT32_MAX;
  char uri[20] = "";        // petición web del mínimo (vacía: solo conexiones en espera)
  bool webWithTls = false;  // y si Telegram estaba conectado
} heapLows;

static void noteHeap(uint32_t& low) {
  uint32_t h = board::heapLow();
  if (h >= low) return;
  low = h;
  if (&low != &heapLows.web) return;
  snprintf(heapLows.uri, sizeof heapLows.uri, "%s", webUri);
  heapLows.webWithTls = telegramOpen();
}

void loop() {
  board::mdnsUpdate();
  ArduinoOTA.handle();
  noteHeap(heapLows.rest);
  webUri[0] = 0;
  web.handleClient();
  noteHeap(heapLows.web);
  uint32_t now = millis();
  if (restartAtMs && int32_t(now - restartAtMs) >= 0) {
    historyFlush();
    bootguard::markHealthy();  // reinicio pedido: no cuenta para el modo seguro
    ESP.restart();
  }
  static bool healthy = false;
  if (!healthy && now > HEALTHY_MS) {
    healthy = true;
    bootguard::markHealthy();
  }
  radio.poll();
  runStation();
  watchInternet(now);
  noteHeap(heapLows.rest);
  telegramLoop();  // también en modo seguro: permite instalar otro firmware a distancia
  noteHeap(heapLows.telegram);
  if (safeMode) return;
  espnow.loop();  // Discover y OTA de relés (un trozo por vuelta)
  watchEspNow();

  static uint32_t lastRead = 0, lastSave = 0, lastSummary = 0;
  static float savedSoc = NAN;
  if (!lastRead || now - lastRead >= READ_PERIOD_MS) {
    lastRead = now;
    controlStep(now);
  }
  if (now - lastSave >= SOC_SAVE_MS && !isnan(soc->soc()) && !(fabsf(soc->soc() - savedSoc) < 0.1f)) {
    lastSave = now;
    if (persist::write(SOC_PATH, String(soc->soc(), 1))) savedSoc = soc->soc();
  }
  uint32_t heap = ESP.getFreeHeap();
  if (heap < minHeap) minHeap = heap;
  if (now - lastSummary >= SUMMARY_MS) {
    lastSummary = now;
#if !defined(USE_SIM) && defined(ARDUINO_ARCH_ESP8266)
    // Si el inversor no contesta: ¿silencio (cable, MAX3232 sin alimentación) o basura (ruido)? ¿errores de UART?
    if (!inverterFresh) {
      bool frame = Serial.hasRxError(), over = Serial.hasOverrun();  // leerlos los borra: una vez
      LOG.printf_P(PSTR("# inversor sin datos: última lectura %u bytes (%s) · UART: %s%s%s\n"), unsigned(sumry.lastRxBytes()),
                   sumry.lastRxBytes() ? "basura: ruido o velocidad" : "silencio: cable, MAX3232 o inversor",
                   frame ? "errores de trama " : "", over ? "desbordamiento" : "", !frame && !over ? "sin errores" : "");
    }
#elif !defined(USE_SIM)
    static bool idShown = false;  // con el n.º de serie leído, una vez: el log de la visita dice a qué equipo se habló
    if (!inverterFresh || !spi.identity().valid || !idShown) LOG.printf_P(PSTR("# inversor: %s\n"), inverterInfo().c_str());
    idShown |= spi.identity().valid;
    if (inverterFresh) {  // crudo, para validar en campo contra la pantalla (docs/inverters/visita-2.md)
      char raw[200];
      srne::rawText(spi.lastRegs(), raw, sizeof raw);
      const uint8_t bm = spi.blockMask();
      LOG.printf_P(PSTR("# srne: %s · bloques %c%c%c%c\n"), raw, bm & 1 ? 'B' : '1', bm & 2 ? 'B' : '1', bm & 4 ? 'B' : '1',
                 bm & 8 ? 'B' : '1');
    }
    if (!inverterFresh)
      LOG.printf_P(PSTR("# inversor sin datos: última lectura %u bytes (%s)\n"), unsigned(spi.lastRxBytes()),
                   spi.lastRxBytes() ? "basura: ruido o velocidad" : "silencio: cable USB o inversor");
#endif
    LOG.printf_P(PSTR("# resumen: lecturas %u, fallidas %u (%.1f%%), heap %u (mín %u, bloque %u), pila libre %u, Wi-Fi %s %s\n"),
                  statReads, statFails, statReads ? 100.0f * statFails / statReads : 0.0f, heap,
                  minHeap, board::maxFreeBlock(), board::freeStack(), WiFi.status() == WL_CONNECTED ? "OK" : "sin conexión",
                  WiFi.localIP().toString().c_str());
    LOG.printf_P(PSTR("# memoria mínima: web %u (%s%s), Telegram %u, resto %u\n"), heapLows.web,
                 heapLows.uri[0] ? heapLows.uri : "en espera",
                 heapLows.webWithTls ? ", con Telegram" : "", heapLows.telegram, heapLows.rest);
  }
}
