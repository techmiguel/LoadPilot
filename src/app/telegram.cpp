// Bot de Telegram del maestro (ADR 0011, 0021): menús con botones, roles por chat, avisos y firmware.
//   - Cualquier mensaje (o /estado, /start) abre el Inicio: estado + un botón por relé. Los botones editan el mismo
//     mensaje. Siguen valiendo las órdenes de texto /forzar, /liberar, /actualizar y /ayuda.
//   - Roles (Ajustes → Wi-Fi y Telegram, "id:rol"): ver, control (encender/apagar/automático) y admin (+ firmware).
//   - Firmware: un admin envía el .bin; se guarda en LittleFS (/fw.bin) comprobando qué es (marca LOADPILOT-FW o
//     SMARTRELE-FW, ADR 0020) y su SHA-256, y el bot ofrece dónde instalarlo: en el maestro o en los relés que
//     hablan ESP-NOW (de uno en uno, con progreso).
// Los textos y teclados están en lib/core/TelegramUi (probados en PC); el cliente TLS en lib/platform/TelegramBot.
// Funciona también en modo seguro (ctl == nullptr): estado y firmware del maestro, para recuperarlo a distancia.
#include "Board.h"
#include <LittleFS.h>

#include <memory>

#include "DaySummary.h"
#include "FwInfo.h"
#include "Sha256.h"
#include "TelegramBot.h"
#include "TelegramText.h"
#include "TelegramUi.h"
#include "app.h"
#include "fw_update.h"

// Marca que identifica un firmware de LoadPilot para esta placa: solo se instalan imágenes que la contienen (así no
// se instala por error el de un SmartRele o el de otra placa). Se usa en el arranque para que el enlazador no la quite.
const char LP_FW_MARKER[] = "LOADPILOT-FW:" LOADPILOT_BOARD ":" LOADPILOT_VERSION;

namespace {

TelegramBot bot(net.tgToken, "");  // el token se lee de `net` al conectar; los chats, en telegramBegin()
constexpr char FW_PATH[] = "/fw.bin";
constexpr size_t TEXT = 720;  // texto de un menú (en el montón, solo mientras se envía)

// ---------------------------------------------------------------- firmware recibido

struct Pending {
  bool valid = false;
  FwKind kind = FwKind::Unknown;
  uint32_t size = 0;
  uint8_t sha[32] = {};
  char version[16] = "";
} fw;

struct Download {
  File file;
  FwInfo info;
  Sha256 hash;
  uint32_t got = 0, size = 0;
  bool headOk = true;
};

bool toFile(const uint8_t* d, size_t n, void* ctx) {
  Download& dl = *static_cast<Download*>(ctx);
  if (!dl.got && n && d[0] != 0xE9) dl.headOk = false;  // cabecera de imagen de ESP (8266 y 32)
  dl.info.feed(d, n);
  dl.hash.update(d, n);
  dl.got += n;
  fwtrace::mark(fwtrace::Download, dl.got, dl.size);
  return dl.file.write(d, n) == n;
}

void dropFw() {
  fw = Pending();
  LittleFS.remove(FW_PATH);
}

// OTA de relés: cola de relés pendientes y mensaje de progreso
struct RelayJob {
  uint8_t queue = 0;  // bit i = relé i pendiente
  long long chat = 0;
  int32_t msgId = 0;
  uint8_t lastPct = 255;
  File file;
} job;

String otaErrorText(EspNowMaster::OtaError e) {
  using E = EspNowMaster::OtaError;
  switch (e) {
    case E::NoReturn: return F("el relé no volvió a anunciarse tras instalar");
    case E::Silent: return F("el relé dejó de responder durante la actualización");
    case E::NotReady: return F("el relé no pudo preparar la actualización");
    case E::ReadFailed: return F("no se pudo leer la imagen guardada");
    case E::WrongBoard: return F("el relé rechazó la imagen (no es para su placa)");
    case E::Interrupted: return F("el relé interrumpió la actualización");
    case E::Incoherent: return F("respuesta incoherente del relé");
    case E::Rejected: return F("el relé rechazó la imagen: SHA-256 o marca SMARTRELE-FW no válidos");
    case E::InstallFailed: return F("el relé no pudo instalar la imagen");
    default: return F("error desconocido");
  }
}

bool readFw(uint32_t offset, uint8_t* buf, size_t n, void*) {
  return job.file && job.file.seek(offset) && size_t(job.file.read(buf, n)) == n;
}

// ---------------------------------------------------------------- pantallas

enum class Screen : uint8_t { Status, Relay, Info, Manual, Auto };

// Último menú enviado a cada chat: al abrir otro desde el panel se borra, y el chat queda con uno solo.
struct LastMenu {
  long long chat = 0;
  int32_t msg = 0;
} lastMenu[TG_MAX_CHATS];

int32_t& lastMenuOf(long long chat) {
  for (LastMenu& m : lastMenu)
    if (m.chat == chat) return m.msg;
  for (LastMenu& m : lastMenu)
    if (!m.chat) return m.chat = chat, m.msg = 0, m.msg;
  return lastMenu[0].chat = chat, lastMenu[0].msg = 0, lastMenu[0].msg;
}

// Muestra una pantalla: editando el menú del botón pulsado o, si vino del panel o de un texto, como menú nuevo
// (borrando el mensaje del usuario y el menú anterior).
void view(const TgUpdate& u, Screen screen, int8_t relay = -1, const String& note = String()) {
  std::unique_ptr<StatusView> v(new StatusView());  // ~400 B fuera de la pila
  std::unique_ptr<char[]> text(new char[TEXT]);
  std::unique_ptr<TgKeyboard> kb(new TgKeyboard());
  if (!v || !text || !kb) return;
  buildStatusView(*v);
  uint8_t i = relay < 0 ? 0 : uint8_t(relay);
  if (!ctl) {
    snprintf_P(text.get(), TEXT, PSTR("MODO SEGURO: el firmware falló al arrancar. Envíame otro .bin para instalarlo."));
    kb->clear();
  } else if (screen == Screen::Status) {
    tgStatus(*v, text.get(), TEXT, *kb, u.role);
  } else if (screen == Screen::Relay) {
    tgRelayMenu(*v, i, u.role, text.get(), TEXT, *kb);
  } else if (screen == Screen::Info) {
    tgRelayInfo(*v, i, text.get(), TEXT, *kb);
  } else if (screen == Screen::Manual) {
    tgManual(*v, i, text.get(), TEXT, *kb);
  } else {
    tgAutoMenu(*v, i, text.get(), TEXT, *kb);
  }
  v.reset();
  String t = note.length() ? note + "\n\n" + text.get() : String(text.get());
  text.reset();
  int32_t& last = lastMenuOf(u.chat);
  if (u.msgId) {
    bot.edit(u.chat, u.msgId, t, kb->json());
    last = u.msgId;
    return;
  }
  bot.deleteMessage(u.chat, u.userMsgId);  // lo que tocó en el panel (no hace falta verlo dos veces)
  bot.deleteMessage(u.chat, last);         // el menú anterior
  last = 0;
  bot.sendTo(u.chat, t, kb->json(), &last);
}

// Resumen de 24 h: horas con y sin luz, consumo, batería y horas de cada relé.
void summary(const TgUpdate& u) {
  std::unique_ptr<DaySummary> d(new DaySummary());
  std::unique_ptr<char[]> text(new char[900]);
  if (!d || !text) return;
  uint8_t first = 0;
  const char* names[MAX_RELAYS];
  uint8_t n = ctl ? ctl->size() : 0;
  for (uint8_t k = 0; k < n; k++) names[k] = relayCfg[k].name;
  if (historyDay(*d, first)) formatDaySummary(*d, names, n, first, text.get(), 900);
  else snprintf_P(text.get(), 900, PSTR("Aún no hay hora: sin internet no se puede situar el historial."));
  d.reset();
  std::unique_ptr<TgKeyboard> kb(new TgKeyboard());  // ~730 B: en la pila (4 KB) no cabían junto a la lectura de la flash
  if (!kb) return;
  kb->buttonF(PSTR("⬅️ Volver"), "s");
  kb->buttonF(PSTR("🔄 Actualizar"), "g");
  bot.edit(u.chat, u.msgId, text.get(), kb->json());
}

void csvTo(Print& out, void* ctx) { historyCsv(out, *static_cast<uint8_t*>(ctx)); }

void sendCsv(const TgUpdate& u, uint8_t kind) {
  bot.answer(u.cbId, kind == 7 ? F("Preparando 7 días (~550 KB): puede tardar hasta un minuto") : F("Preparando el fichero…"));
  const char* file = kind == 1 ? "loadpilot-24h.csv" : kind == 7 ? "loadpilot-7dias.csv" : "loadpilot-eventos.csv";
  String caption = kind == 1 ? F("Muestras por minuto, últimas 24 h (como en la web)")
                 : kind == 7 ? F("Muestras por minuto, 7 días") : F("Eventos con su motivo");
  uint32_t t0 = millis();
  bool ok = bot.sendDocument(u.chat, file, caption, csvTo, &kind);
  LOG.printf_P(PSTR("# telegram: %s %s en %lu ms\n"), file, ok ? "enviado" : "NO enviado", (unsigned long)(millis() - t0));
  if (!ok) bot.sendTo(u.chat, F("No se pudo enviar el fichero (conexión lenta o caída); prueba otra vez."));
}

void offerFw(long long chat, const FwInfo& info) {
  std::unique_ptr<char[]> text(new char[TEXT]);
  std::unique_ptr<TgKeyboard> kb(new TgKeyboard());
  if (!text || !kb) return;
  TgRelayFw relays[MAX_RELAYS];
  uint8_t n = ctl ? ctl->size() : 0;
  for (uint8_t i = 0; i < n; i++) {
    relays[i].name = relayCfg[i].name;
    relays[i].espnow = espnow.known(i);
    relays[i].fw = espnow.peer(i).fw;
  }
  bool ok;
  tgFwOffer(info, fw.size, LOADPILOT_BOARD, LOADPILOT_VERSION, relays, n, text.get(), TEXT, *kb, ok);
  if (!ok) dropFw();
  bot.sendTo(chat, text.get(), kb->json());
}

// ---------------------------------------------------------------- firmware: recibir e instalar

void onDocument(const TgUpdate& u) {
  if (u.role != TgRole::Admin) return void(bot.sendTo(u.chat, F("Solo un administrador puede instalar firmware.")));
  if (!u.docName.endsWith(".bin")) return void(bot.sendTo(u.chat, F("Solo acepto firmware .bin.")));
  if (job.queue || espnow.otaState() == EspNowMaster::Ota::Running || espnow.otaState() == EspNowMaster::Ota::Rebooting)
    return void(bot.sendTo(u.chat, F("Hay una actualización de relés en curso: espera a que termine.")));
  dropFw();
#if defined(ARDUINO_ARCH_ESP8266)
  FSInfo fs;
  LittleFS.info(fs);
  const uint32_t total = fs.totalBytes, used = fs.usedBytes;
#else
  const uint32_t total = LittleFS.totalBytes(), used = LittleFS.usedBytes();
#endif
  uint32_t room = total > used + 16384 ? total - used - 16384 : 0;
  if (!u.docSize || u.docSize > 1024 * 1024UL || u.docSize > room)
    return void(bot.sendTo(u.chat, String(F("No cabe: ")) + String(u.docSize / 1024) + F(" KB (hay ") + String(room / 1024) + F(" KB libres).")));
  bot.sendTo(u.chat, String(F("📥 Descargando ")) + u.docName + " (" + String(u.docSize / 1024) +
                         F(" KB)… unos segundos; los relés siguen con su última orden."));
  historyFlush();
  std::unique_ptr<Download> dl(new Download());
  if (!dl || !(dl->file = LittleFS.open(FW_PATH, "w"))) return void(bot.sendTo(u.chat, F("No se pudo guardar el fichero.")));
  dl->size = u.docSize;
  int code = bot.download(u.docId, toFile, dl.get());
  dl->file.close();
  fwtrace::mark(fwtrace::None, 0);  // descargado (o fallido, y ya se dice): el rastro sigue al instalar
  if (code != 200 || dl->got != u.docSize) {
    dropFw();
    LOG.printf_P(PSTR("# firmware por Telegram: descarga fallida (HTTP %d, %u de %u bytes)\n"), code, dl->got, u.docSize);
    return void(bot.sendTo(u.chat, F("La descarga falló. Vuelve a enviarlo.")));
  }
  if (!dl->headOk) {
    dropFw();
    return void(bot.sendTo(u.chat, F("No es un firmware de " LOADPILOT_BOARD ".")));
  }
  fw.valid = true;
  fw.kind = dl->info.kind();
  fw.size = dl->got;
  dl->hash.finish(fw.sha);
  snprintf(fw.version, sizeof fw.version, "%s", dl->info.version());
  LOG.printf_P(PSTR("# firmware por Telegram: %s %s (%s), %u bytes\n"), dl->info.name(), dl->info.version(), dl->info.board(), fw.size);
  offerFw(u.chat, dl->info);
}

String installMaster() {
  if (!fw.valid || fw.kind != FwKind::LoadPilot) return F("Primero envíame el .bin de LoadPilot.");
  File f = LittleFS.open(FW_PATH, "r");
  if (!f) return F("No encuentro el fichero: vuelve a enviarlo.");
  telegramDisconnect();  // memoria para la escritura en flash; Telegram se reconecta después
  constexpr size_t CHUNK = 512;
  std::unique_ptr<uint8_t[]> buf(new uint8_t[CHUNK]);  // fuera de la pila
  if (!buf) return F("Falta memoria: inténtalo otra vez.");
  FwWriter w(fw.size);
  size_t n;
  while ((n = f.read(buf.get(), CHUNK)) > 0 && w.write(buf.get(), n)) {
    fwtrace::mark(fwtrace::FlashFromFile, w.written(), fw.size);
    yield();
  }
  f.close();
  bool ok = w.finish(w.written() == fw.size);
  if (!ok) {
    LOG.printf_P(PSTR("# OTA Telegram fallida: %s\n"), String(FPSTR(w.error())).c_str());
    dropFw();
    return String(F("No se instaló: ")) + FPSTR(w.error()) + F(". Sigue el firmware actual.");
  }
  LOG.printf_P(PSTR("# OTA Telegram: %u bytes instalados, reiniciando\n"), w.written());
  dropFw();
  restartAtMs = millis() + 2000;
  return F("✅ Instalado. LoadPilot se reinicia; te aviso al arrancar.");
}

// Empieza la siguiente OTA de relé de la cola (o termina).
void nextRelay() {
  while (job.queue) {
    uint8_t i = 0;
    while (!(job.queue & (1 << i))) i++;
    job.queue &= ~(1 << i);
    if (!job.file) job.file = LittleFS.open(FW_PATH, "r");
    if (job.file && espnow.otaStart(i, fw.size, fw.sha, readFw, nullptr)) {
      job.lastPct = 255;
      LOG.printf_P(PSTR("# OTA de %s: SmartRele %s por ESP-NOW\n"), relayCfg[i].name, fw.version);
      bot.sendTo(job.chat, String(F("⬆️ ")) + relayCfg[i].name + F(": enviando SmartRele ") + fw.version + "…", "", &job.msgId);
      return;
    }
    bot.sendTo(job.chat, String(F("❌ ")) + relayCfg[i].name + ": no se pudo empezar (¿se oye por ESP-NOW?).");
  }
  if (job.file) job.file.close();
  dropFw();  // todas hechas: se libera la flash
}

void startRelays(const TgUpdate& u, uint8_t mask) {
  if (!fw.valid || fw.kind != FwKind::SmartRele) return void(bot.answer(u.cbId, F("Primero envíame el .bin de SmartRele")));
  uint8_t usable = 0;
  for (uint8_t i = 0; ctl && i < ctl->size(); i++)
    if ((mask & (1 << i)) && espnow.known(i)) usable |= 1 << i;
  if (!usable) return void(bot.answer(u.cbId, F("Ningún relé disponible por ESP-NOW")));
  bot.answer(u.cbId, F("Empezando"));
  bot.edit(u.chat, u.msgId, String(F("📦 SmartRele ")) + fw.version + ": instalando…");
  job.queue = usable;
  job.chat = u.chat;
  nextRelay();
}

// Progreso y resultado de la OTA de relés (desde telegramLoop).
void watchRelayOta() {
  EspNowMaster::Ota st = espnow.otaState();
  if (st == EspNowMaster::Ota::Idle) return;
  uint8_t i = espnow.otaRelay();
  String name = relayCfg[i].name;
  if (st == EspNowMaster::Ota::Running && espnow.otaSize()) {
    uint8_t pct = uint8_t(uint64_t(espnow.otaOffset()) * 100 / espnow.otaSize());
    if (job.lastPct == 255 || pct >= job.lastPct + 20) {  // cada 20 %: pocas ediciones, pocos datos
      job.lastPct = pct;
      if (job.msgId) bot.edit(job.chat, job.msgId, "⬆️ " + name + F(": enviando SmartRele ") + fw.version + "… " + String(pct) + " %");
    }
    return;
  }
  if (st == EspNowMaster::Ota::Rebooting) {
    if (job.lastPct != 100) {
      job.lastPct = 100;
      if (job.msgId) bot.edit(job.chat, job.msgId, "🔁 " + name + F(": imagen verificada; reiniciando con la versión nueva…"));
    }
    return;
  }
  String msg = st == EspNowMaster::Ota::Done
                   ? "✅ " + name + ": " + espnow.otaOldFw() + " → " + espnow.peer(i).fw + F(". Vuelve con su orden.")
                   : "❌ " + name + ": " + otaErrorText(espnow.otaError()) + F(". Sigue con la versión anterior.");
  LOG.printf_P(PSTR("# OTA de %s: %s\n"), name.c_str(), st == EspNowMaster::Ota::Done ? "instalada" : otaErrorText(espnow.otaError()).c_str());
  if (job.msgId) bot.edit(job.chat, job.msgId, msg);
  else bot.sendTo(job.chat, msg);
  historyEvent(EventType::ConfigChange, i);
  espnow.otaClear();
  job.msgId = 0;
  nextRelay();
}

// ---------------------------------------------------------------- botones y texto

// Fuerza un relé y devuelve el texto para el usuario: qué pasa ya, o cuándo (si lo retiene su tiempo mínimo).
String forceRelay(uint8_t i, bool on, uint32_t seconds) {
  ctl->force(i, on ? Action::on() : Action::off(), seconds, millis());
  historyEvent(EventType::ConfigChange, i);  // queda en el historial quién cambió qué
  String name = relayCfg[i].name;
  char d[24];
  tgDuration(seconds, d, sizeof d);
  String until = !ctl->isAuto(i) ? String(F("hasta que lo cambies"))
               : seconds >= TG_UNTIL_GRID_S ? String(F("hasta que cambie la red")) : String(F("durante ")) + d;
  if (cfg.dryRun) return "👀 " + name + (on ? ": encender " : ": apagar ") + until + F(" (modo observación: no llega al relé)");
  uint32_t wait = ctl->delayToS(i, on, millis());
  if (wait) {
    tgDuration(wait, d, sizeof d);
    return "⏳ " + name + (on ? F(" se encenderá en ") : F(" se apagará en ")) + d +
           F(" (tiempo mínimo para proteger el motor); luego sigue así ") + until;
  }
  return "✅ " + name + (on ? " encendido " : " apagado ") + until;
}

void onButton(const TgUpdate& u) {
  uint8_t n = ctl ? ctl->size() : 0;
  TgCallback c = parseCallback(u.cbData.c_str(), n);
  if (c.act == TgAct::None) return void(bot.answer(u.cbId, F("Botón de una versión anterior: usa el panel de abajo")));
  if (!tgAllowed(u.role, c.act))
    return void(bot.answer(u.cbId, u.role == TgRole::View ? F("Tu usuario solo puede ver") : F("Solo un administrador")));
  bool safe = !ctl;
  switch (c.act) {
    case TgAct::Status:
      bot.answer(u.cbId);
      return view(u, Screen::Status);
    case TgAct::Summary:
      bot.answer(u.cbId);
      return summary(u);
    case TgAct::Csv:
      return sendCsv(u, c.days);
    case TgAct::Relay:
    case TgAct::RelayInfo:
    case TgAct::Manual:
    case TgAct::AutoMenu:
      if (safe) break;
      bot.answer(u.cbId);
      return view(u, c.act == TgAct::Relay ? Screen::Relay : c.act == TgAct::RelayInfo ? Screen::Info
                   : c.act == TgAct::Manual ? Screen::Manual : Screen::Auto, c.relay);
    case TgAct::Force: {
      if (safe) break;
      String what = forceRelay(c.relay, c.on, uint32_t(c.minutes) * 60);
      bot.answer(u.cbId, what);
      return view(u, Screen::Relay, c.relay, what);
    }
    case TgAct::Release:
      if (safe) break;
      ctl->force(c.relay, Action::off(), 0, millis());  // libera lo forzado y el cambio manual
      bot.answer(u.cbId, F("Vuelve a sus reglas"));
      return view(u, Screen::Relay, c.relay, String(F("🤖 ")) + relayCfg[c.relay].name + F(" vuelve a sus reglas"));
    case TgAct::SetAuto: {
      if (safe) break;
      ctl->setAuto(c.relay, c.on, millis());
      historyEvent(EventType::ConfigChange, c.relay);
      String what = c.on ? String(F("✅ Automático activado: ")) + relayCfg[c.relay].name + F(" vuelve a sus reglas")
                         : String(F("⛔ Automático desactivado: ")) + relayCfg[c.relay].name +
                               F(" se queda como está y solo obedece a Manual");
      bot.answer(u.cbId, c.on ? F("Automático activado") : F("Automático desactivado"));
      return view(u, Screen::Relay, c.relay, what);
    }
    case TgAct::FwMaster:
      bot.answer(u.cbId, F("Instalando"));
      bot.edit(u.chat, u.msgId, String(F("⬆️ Instalando LoadPilot ")) + String(fw.version) + "…");
      return void(bot.sendTo(u.chat, installMaster()));
    case TgAct::FwRelay:
      return startRelays(u, uint8_t(1 << c.relay));
    case TgAct::FwAll:
      return startRelays(u, 0xFF);
    case TgAct::RestartAsk: {
      std::unique_ptr<char[]> text(new char[200]);  // fuera de la pila: la reservaban todos los botones, no solo este
      std::unique_ptr<TgKeyboard> kb(new TgKeyboard());
      if (!text || !kb) break;
      tgRestartAsk(text.get(), 200, *kb);
      bot.answer(u.cbId);
      return void(bot.edit(u.chat, u.msgId, text.get(), kb->json()));
    }
    case TgAct::Restart:
      bot.answer(u.cbId, F("Reiniciando"));
      bot.edit(u.chat, u.msgId, F("🔁 Reiniciando LoadPilot… te aviso al volver."));
      bot.confirmUpdates();  // si no, al volver Telegram entregaría otra vez este botón y reiniciaría en bucle
      LOG.println(F("# reinicio pedido por Telegram"));
      restartAtMs = millis() + 1000;
      return;
    case TgAct::FwCancel:
      if (!job.queue) dropFw();
      bot.answer(u.cbId, F("Cancelado"));
      return void(bot.edit(u.chat, u.msgId, F("Cancelado: no se instaló nada.")));
    default:
      break;
  }
  bot.answer(u.cbId);
}

String onText(const TgUpdate& u) {
  const char* names[MAX_RELAYS];
  uint8_t n = ctl ? ctl->size() : 0;
  for (uint8_t i = 0; i < n; i++) names[i] = relayCfg[i].name;
  // Botones del panel fijo: "📊 Estado" o el nombre de un relé.
  int8_t pick = tgPanelPick(u.text.c_str(), names, n);
  if (pick == TG_PICK_STATUS) return view(u, Screen::Status), "";
  if (pick >= 0) return view(u, Screen::Relay, pick), "";
  TgRequest r = parseTelegram(u.text.c_str(), names, n);
  if (r.error) return String(F("No entendí: ")) + FPSTR(r.error);
  switch (r.cmd) {
    case TgCmd::Update:
      if (u.role != TgRole::Admin) return F("Solo un administrador puede instalar firmware.");
      return installMaster();
    case TgCmd::Force:
    case TgCmd::Release:
      if (u.role == TgRole::View) return F("Tu usuario solo puede ver.");
      if (!ctl) break;
      if (r.cmd == TgCmd::Release) {  // "auto": vuelve a sus reglas (y si estaba en manual, activa el automático)
        ctl->setAuto(r.relay, true, millis());
        ctl->force(r.relay, Action::off(), 0, millis());
        view(u, Screen::Relay, r.relay, String(F("🤖 ")) + names[r.relay] + F(" vuelve a sus reglas"));
        return "";
      }
      view(u, Screen::Relay, r.relay, forceRelay(r.relay, r.action.type != ActionType::Off, r.durationS));
      return "";
    case TgCmd::Help:
      return String(FPSTR(telegramHelp())) + F("\nTu rol: ") + toString(u.role) + ".";
    case TgCmd::Status:
      if (u.text.startsWith("/start")) bot.sendTo(u.chat, F("👇 Panel listo: Estado y tus relés, abajo."), bot.panel().c_str());
      break;
    case TgCmd::Unknown:
      break;
  }
  view(u, Screen::Status);  // cualquier otra cosa: el Estado
  return "";
}

void onUpdate(const TgUpdate& u) {
  if (u.docId.length()) return onDocument(u);
  if (u.cbId.length()) return onButton(u);
  String reply = onText(u);
  if (reply.length()) bot.sendTo(u.chat, reply);
}

// Dirección de la web en la red actual (vacía sin Wi-Fi).
String webLink() { return WiFi.status() == WL_CONNECTED ? "Web: http://" + WiFi.localIP().toString() : String(); }

}  // namespace

bool telegramOpen() { return bot.isOpen(); }

void telegramBegin() {
  bot.setChats(net.tgChats);
  // Sin esta línea, "el bot no contesta" no se distingue de "no hay token" (p. ej. firmware anterior al token)
  LOG.printf_P(PSTR("# telegram: %s\n"), net.tgToken[0] ? "activado" : "sin token (desactivado)");
  LittleFS.remove(FW_PATH);  // un firmware a medias de antes del reinicio no se ofrece
}

void telegramDisconnect() { bot.disconnect(); }

void telegramText(const String& text) { bot.notify(text); }

// Panel fijo con los nombres de los relés. noinline: su búfer no debe ocupar la pila de telegramLoop().
static __attribute__((noinline)) void setPanel() {
  const char* names[MAX_RELAYS];
  uint8_t n = ctl ? ctl->size() : 0;
  for (uint8_t i = 0; i < n; i++) names[i] = relayCfg[i].name;
  char buf[200];
  tgPanel(names, n, buf, sizeof buf);
  bot.setPanel(buf);
}

void telegramLoop() {
  if (!bot.enabled()) return;
  static bool panel = false;  // una vez, tras cargar la configuración
  if (!panel) {
    panel = true;
    setPanel();
  }
  // Al conectarse a la Wi-Fi o cambiar de IP, se avisa de la dirección de la web.
  static uint32_t sentIp = 0;
  if (WiFi.status() == WL_CONNECTED && uint32_t(WiFi.localIP()) != sentIp) {
    sentIp = WiFi.localIP();
    bot.notify(webLink());
  }
  bool wasOpen = bot.isOpen();
  uint32_t before = ESP.getFreeHeap(), t0 = millis();
  bot.loop(onUpdate);
  if (wasOpen != bot.isOpen() || millis() - t0 > 2000) {  // memoria y tiempo al abrir/cerrar la conexión TLS
    LOG.printf_P(PSTR("# telegram: conexion %s · %lu ms · heap %u -> %u"), bot.isOpen() ? "abierta" : "cerrada",
                 (unsigned long)(millis() - t0), before, ESP.getFreeHeap());
    if (!wasOpen && bot.isOpen()) LOG.printf_P(PSTR(" · mín al conectar %u"), bot.connectLow());
    LOG.println();
  }
  watchRelayOta();
  static String shown;  // registrar cada error nuevo una sola vez
  if (bot.lastError() != shown) {
    shown = bot.lastError();
    if (shown.length()) LOG.printf_P(PSTR("# telegram: %s\n"), shown.c_str());
  }
}

void telegramNotify(const Event& e) {
  if (!bot.enabled() || !isAlert(e.type)) return;
  const char* name = (e.type == EventType::ManualOverride && e.relay < MAX_RELAYS) ? relayCfg[e.relay].name : nullptr;
  char buf[160];
  if (!formatEventText(e, name, buf, sizeof buf)) return;
  // Al arrancar, la versión: confirma qué firmware quedó instalado tras una OTA.
  // y el motivo del reinicio: si fue un fallo (watchdog, excepción), se ve sin entrar a la web.
  if (e.type != EventType::Boot) return bot.notify(String(buf));
  // Con el panel fijo: así aparece (o se actualiza con los nombres de los relés) en cada arranque.
  // Reinicio normal (encendido, pedido, actualización): solo la versión. Por un fallo, se dice y va el detalle técnico.
  bool fault = board::resetWasFault();
  String msg = String(buf) + F(" Versión " LOADPILOT_VERSION ".");
  if (*bootFwReport) msg += String(F("\n")) + bootFwReport;
  if (fault)
    msg += String(F("\nSe reinició por un fallo interno; ya funciona. Detalle: ")) + board::resetReason() + resetDetail() +
           F(" · memoria ") + String(ESP.getFreeHeap()) + F(" B");
  bot.notify(msg, true);
}
