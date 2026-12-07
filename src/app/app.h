// Estado compartido del firmware del maestro entre main.cpp y history_web.cpp.
#pragma once
#include "Board.h"

#include "AppConfig.h"
#include "Controller.h"
#include "EspNowMaster.h"
#include "RelayRouter.h"
#include "History.h"
#include "NetSettings.h"
#include "LogBuffer.h"
#include "SocEstimator.h"
#include "WebApi.h"

constexpr size_t LOG_SIZE = 1024;  // últimos mensajes servidos en /log (RAM del D1 Mini)
extern LogBuffer<LOG_SIZE> LOG;
extern LpWebServer web;
extern AppConfig cfg;
extern NetSettings net;  // Wi-Fi, Telegram y contraseña de relés (main.cpp, /net.json)
extern RelayConfig relayCfg[MAX_RELAYS];
extern Controller* ctl;
extern EspNowMaster espnow;   // relés por ESP-NOW (ADR 0019)
extern RelayRouter* router;   // ESP-NOW o HTTP por relé (nullptr en modo seguro)
extern SocEstimator* soc;
extern SystemState lastState;   // última foto del sistema (para /api/status)
extern bool inverterFresh;      // hay datos recientes del inversor
extern uint32_t statReads, statFails;
extern uint32_t restartAtMs;  // != 0: reiniciar en ese instante (p. ej. tras guardar la configuración)

constexpr char CONFIG_PATH[] = "/config.json";
constexpr char NET_PATH[] = "/net.json";

// Hora para registros: segundos Unix si hay hora válida; si no, segundos desde el arranque con la marca
// TIME_UPTIME_FLAG (History.h).
uint32_t recordTime(bool* hasWallTime = nullptr);

// Historial (plan §7): muestras por minuto y eventos, escritos por lotes en LittleFS.
void historyBegin();
void historyTick(const SystemState& s, bool inverterOk, uint8_t relaysOn);
void historyEvent(EventType type, uint8_t relay = 0, const Command* cmd = nullptr, uint16_t value = 0);
void historyFlush();
void historyCsv(Print& out, uint8_t kind);  // 1 = muestras 24 h, 7 = todas, 0 = eventos (para Telegram)
struct DaySummary;
bool historyDay(DaySummary& d, uint8_t& firstLocalHour);  // últimas 24 h; false sin hora real

// Foto del estado para la web y Telegram.
void buildStatusView(StatusView& v);

// Telegram (F6): llamar en cada vuelta; los avisos salen de historyEvent().
void telegramBegin();  // tras cargar `net`: chats autorizados
void telegramLoop();
void telegramDisconnect();  // libera los ~15 KB de TLS (p. ej. para recibir un firmware por la web)
bool telegramOpen();
void telegramText(const String& text);  // aviso libre a los chats autorizados (en cola)
extern const char LP_FW_MARKER[];  // "LOADPILOT-FW:<placa>:<versión>" (telegram.cpp)
void telegramNotify(const Event& e);
extern const char* bootFwReport;  // si el arranque anterior cortó una actualización: dónde (fw_update.h)
String resetDetail();
String inverterInfo();  // "n.º SR-… · v8.20 · USB: inversor conectado" (vacío si el driver no da nada)  // " (exc N, epc 0x…)" si el último reinicio fue un fallo (main.cpp)

// Rutas web: / registro, /api/status, /api/history, /api/events, /api/config (solo lectura por ahora).
void webRoutesBegin();
