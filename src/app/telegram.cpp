// Bot de Telegram del maestro (F6, ADR 0011): órdenes /estado, /forzar, /liberar, /actualizar, /ayuda y avisos.
// Los textos y el análisis de órdenes están en lib/core/TelegramText (probados en PC); el cliente TLS en
// lib/platform/TelegramBot. Sin token o sin chats autorizados (Ajustes de la web o secrets.h) el bot queda desactivado.
// Funciona también en modo seguro (ctl == nullptr): solo /estado, /actualizar y /ayuda, para poder instalar
// otro firmware a distancia si uno nuevo falla (ADR 0016).
#include <ESP8266WiFi.h>
#include <Updater.h>

#include <memory>

#include "TelegramBot.h"
#include "TelegramText.h"
#include "fw_update.h"
#include "app.h"

#if __has_include("secrets.h")
#include "secrets.h"
#else
#include "secrets.example.h"
#endif

// Marca que identifica un firmware de LoadPilot para esta placa: la OTA por Telegram solo instala imágenes que
// la contienen (así no se instala por error el de un SmartRele o el de otra placa). Se usa en el arranque para
// que el enlazador no la elimine.
const char LP_FW_MARKER[] = "LOADPILOT-FW:" LOADPILOT_BOARD ":" LOADPILOT_VERSION;

namespace {

TelegramBot bot(net.tgToken, "");  // el token se lee de `net` al conectar; los chats, en telegramBegin()


struct PendingFw {
  String id, name;
  uint32_t size = 0;
} pending;

// ---------------------------------------------------------------- OTA

bool otaSink(const uint8_t* d, size_t n, void* ctx) { return static_cast<FwWriter*>(ctx)->write(d, n); }

String installPending() {
  if (!pending.id.length()) return "Primero enviame el fichero .bin del firmware.";
  bot.send("Descargando e instalando " + pending.name + "... (1-2 min; los reles siguen con su ultima orden)");
  historyFlush();
  FwWriter fw(pending.size);
  int code = bot.download(pending.id, otaSink, &fw);
  bool ok = fw.finish(code == 200);
  pending = PendingFw();
  if (!ok) {
    LOG.printf("# OTA Telegram fallida: %s (HTTP %d, %u bytes)\n", fw.error(), code, fw.written());
    return String("No se instalo: ") + fw.error() + ". Sigue el firmware actual.";
  }
  LOG.printf("# OTA Telegram: %u bytes instalados, reiniciando\n", fw.written());
  restartAtMs = millis() + 2000;
  return "Firmware instalado. Reinicio en 2 s; te avisare al arrancar.";
}

String onDocument(const String& id, const String& name, uint32_t size) {
  if (!name.endsWith(".bin")) return "Solo acepto firmware .bin.";
  uint32_t space = ESP.getFreeSketchSpace();
  if (!size || size > space) return "No cabe: " + String(size / 1024) + " KB (hay " + String(space / 1024) + " KB libres).";
  pending.id = id;
  pending.name = name;
  pending.size = size;
  return "Recibido " + name + " (" + String(size / 1024) + " KB). Envia /actualizar para instalarlo.";
}

// ---------------------------------------------------------------- órdenes

// Dirección de la web en la red actual (vacía sin Wi-Fi).
static String webLink() {
  return WiFi.status() == WL_CONNECTED ? "\nWeb: http://" + WiFi.localIP().toString() : String();
}

String handle(const String& text) {
  const char* names[MAX_RELAYS];
  uint8_t n = ctl ? ctl->size() : 0;
  for (uint8_t i = 0; i < n; i++) names[i] = relayCfg[i].name;
  TgRequest r = parseTelegram(text.c_str(), names, n);
  if (r.error) return String("No entendi: ") + r.error;
  switch (r.cmd) {
    case TgCmd::Status: {
      if (!ctl) return "MODO SEGURO: el firmware fallo al arrancar. Envia otro .bin y /actualizar.";
      StatusView v;  // ~300 B en la pila: cabe
      buildStatusView(v);
      std::unique_ptr<char[]> buf(new char[700]);
      if (!buf || !formatStatusText(v, buf.get(), 700)) return "Sin memoria para el estado";
      return String(buf.get()) + webLink();
    }
    case TgCmd::Update:
      return installPending();
    case TgCmd::Force: {
      if (!ctl) break;
      ctl->force(r.relay, r.action, r.durationS, millis());
      historyEvent(EventType::ConfigChange, r.relay);  // queda en el historial quién cambió qué
      return String(names[r.relay]) + (r.action.type == ActionType::On ? " forzado a ENCENDIDO" : " forzado a APAGADO") +
             " durante " + String(r.durationS / 60) + " min." +
             (cfg.dryRun ? " Modo observacion: no se ordena al rele." : "");
    }
    case TgCmd::Release:
      if (!ctl) break;
      ctl->force(r.relay, Action::off(), 0, millis());
      return String(names[r.relay]) + " vuelve a sus reglas.";
    case TgCmd::Help:
    case TgCmd::Unknown:
      break;
  }
  return telegramHelp();
}

}  // namespace

bool telegramOpen() { return bot.isOpen(); }

void telegramBegin() { bot.setChats(net.tgChats); }

void telegramDisconnect() { bot.disconnect(); }

void telegramText(const String& text) { bot.notify(text); }

void telegramLoop() {
  if (!bot.enabled()) return;
  // Al conectarse a la Wi-Fi o cambiar de IP (el hotspot del móvil la reasigna), se avisa de la dirección de la web.
  static uint32_t sentIp = 0;
  if (WiFi.status() == WL_CONNECTED && uint32_t(WiFi.localIP()) != sentIp) {
    sentIp = WiFi.localIP();
    bot.notify(webLink().substring(1));
  }
  bool wasOpen = bot.isOpen();
  uint32_t before = ESP.getFreeHeap(), t0 = millis();
  bot.loop(handle, onDocument);
  if (wasOpen != bot.isOpen() || millis() - t0 > 2000)  // memoria y tiempo al abrir/cerrar la conexión TLS
    LOG.printf("# telegram: conexion %s · %lu ms · heap %u -> %u\n", bot.isOpen() ? "abierta" : "cerrada",
               (unsigned long)(millis() - t0), before, ESP.getFreeHeap());
  static String shown;  // registrar cada error nuevo una sola vez
  if (bot.lastError() != shown) {
    shown = bot.lastError();
    if (shown.length()) LOG.printf("# telegram: %s\n", shown.c_str());
  }
}

void telegramNotify(const Event& e) {
  if (!bot.enabled() || !isAlert(e.type)) return;
  const char* name = (e.type == EventType::ManualOverride && e.relay < MAX_RELAYS) ? relayCfg[e.relay].name : nullptr;
  char buf[160];
  if (!formatEventText(e, name, buf, sizeof buf)) return;
  // Al arrancar, la versión: confirma qué firmware quedó instalado tras una OTA.
  bot.notify(e.type == EventType::Boot ? String(buf) + " Version " LOADPILOT_VERSION "." : String(buf));
}
