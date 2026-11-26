// Bot de Telegram del maestro (F6, ADR 0011): órdenes /estado, /forzar, /liberar, /ayuda y avisos de eventos.
// Los textos y el análisis de órdenes están en lib/core/TelegramText (probados en PC); el cliente TLS en
// lib/platform/TelegramBot. Sin LP_TG_TOKEN o sin LP_TG_CHATS el bot queda desactivado.
#include <memory>

#include "TelegramBot.h"
#include "TelegramText.h"
#include "app.h"

#if __has_include("secrets.h")
#include "secrets.h"
#else
#include "secrets.example.h"
#endif

namespace {

TelegramBot bot(LP_TG_TOKEN, LP_TG_CHATS);

String handle(const String& text) {
  const char* names[MAX_RELAYS];
  uint8_t n = ctl->size();
  for (uint8_t i = 0; i < n; i++) names[i] = relayCfg[i].name;
  TgRequest r = parseTelegram(text.c_str(), names, n);
  if (r.error) return String("No entendi: ") + r.error;
  switch (r.cmd) {
    case TgCmd::Status: {
      StatusView v;  // ~300 B en la pila: cabe
      buildStatusView(v);
      std::unique_ptr<char[]> buf(new char[700]);
      if (!buf || !formatStatusText(v, buf.get(), 700)) return "Sin memoria para el estado";
      return buf.get();
    }
    case TgCmd::Force: {
      ctl->force(r.relay, r.action, r.durationS, millis());
      historyEvent(EventType::ConfigChange, r.relay);  // queda en el historial quién cambió qué
      return String(names[r.relay]) + (r.action.type == ActionType::On ? " forzado a ENCENDIDO" : " forzado a APAGADO") +
             " durante " + String(r.durationS / 60) + " min." +
             (cfg.dryRun ? " Modo observacion: no se ordena al rele." : "");
    }
    case TgCmd::Release:
      ctl->force(r.relay, Action::off(), 0, millis());
      return String(names[r.relay]) + " vuelve a sus reglas.";
    case TgCmd::Help:
    case TgCmd::Unknown:
      break;
  }
  return telegramHelp();
}

}  // namespace

void telegramLoop() {
  if (!ctl || !bot.enabled()) return;
  bot.loop(handle);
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
  if (formatEventText(e, name, buf, sizeof buf)) bot.notify(buf);
}
