#include "NetSettings.h"
#include "Text.h"

#include "TelegramUi.h"

#include <ArduinoJson.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace {

template <size_t N>
void put(char (&dst)[N], const char* src) {
  snprintf(dst, N, "%s", src ? src : "");
}

bool printable(const char* s) {
  for (; *s; s++)
    if (static_cast<unsigned char>(*s) < 0x20 || *s == 0x7f) return false;
  return true;
}

// Token de Telegram: "<id numérico>:<35 caracteres [A-Za-z0-9_-]>" (se admite 30 o más por si cambia).
bool tokenOk(const char* t) {
  const char* c = strchr(t, ':');
  if (!c || c == t) return false;
  for (const char* p = t; p < c; p++)
    if (!isdigit(static_cast<unsigned char>(*p))) return false;
  size_t n = 0;
  for (const char* p = c + 1; *p; p++, n++)
    if (!isalnum(static_cast<unsigned char>(*p)) && *p != '_' && *p != '-') return false;
  return n >= 30;
}

// Lista de chats: ids (los de grupos son negativos) separados por comas, como mucho 4, cada uno con su rol
// opcional (":admin", ":control", ":ver"; sin rol = admin). Devuelve el error o nullptr.
const char* chatsError(const char* s) {
  TgChat tmp[TG_MAX_CHATS];
  const char* err = nullptr;
  parseChats(s, tmp, TG_MAX_CHATS, &err);
  return err;
}

const char* validate(const NetSettings& s) {
  if (!printable(s.ssid) || !printable(s.wifiPass) || !printable(s.relayPass)) return TXT("caracteres no válidos");
  if (s.wifiPass[0] && strlen(s.wifiPass) < 8) return TXT("la contraseña de la Wi-Fi necesita 8 caracteres o más");
  if (s.tgToken[0] && !tokenOk(s.tgToken)) return TXT("el token de Telegram no tiene el formato 123456:ABC…");
  if (const char* e = chatsError(s.tgChats)) return e;
  return nullptr;
}

}  // namespace

void netDefaults(NetSettings& io, const char* ssid, const char* wifiPass, const char* tgToken, const char* tgChats,
                 const char* relayPass) {
  put(io.ssid, ssid);
  put(io.wifiPass, wifiPass);
  put(io.tgToken, tgToken);
  put(io.tgChats, tgChats);
  put(io.relayPass, relayPass);
}

const char* applyNetJson(const char* json, size_t len, NetSettings& io) {
  JsonDocument doc;
  if (deserializeJson(doc, json, len) || !doc.is<JsonObject>()) return TXT("JSON no válido");
  NetSettings t = io;
  struct F {
    const char* key;
    char* dst;
    size_t size;
    const char* tooLong;
  } fields[] = {
      {"ssid", t.ssid, sizeof t.ssid, TXT("nombre de la Wi-Fi: máximo 32 caracteres")},
      {"wifiPass", t.wifiPass, sizeof t.wifiPass, TXT("contraseña de la Wi-Fi: máximo 63 caracteres")},
      {"tgToken", t.tgToken, sizeof t.tgToken, TXT("token de Telegram demasiado largo")},
      {"tgChats", t.tgChats, sizeof t.tgChats, TXT("lista de chats demasiado larga")},
      {"relayPass", t.relayPass, sizeof t.relayPass, TXT("contraseña de los relés: máximo 32 caracteres")},
  };
  for (const F& f : fields) {
    JsonVariant v = doc[f.key];
    if (v.isNull()) continue;
    if (!v.is<const char*>()) return TXT("cada ajuste debe ser texto");
    const char* s = v.as<const char*>();
    if (strlen(s) >= f.size) return f.tooLong;
    memcpy(f.dst, s, strlen(s) + 1);
  }
  if (const char* err = validate(t)) return err;
  io = t;
  return nullptr;
}

size_t encodeNetFile(const NetSettings& s, char* buf, size_t size) {
  JsonDocument doc;
  doc["ssid"] = s.ssid;
  doc["wifiPass"] = s.wifiPass;
  doc["tgToken"] = s.tgToken;
  doc["tgChats"] = s.tgChats;
  doc["relayPass"] = s.relayPass;
  size_t n = serializeJson(doc, buf, size);
  return n < size ? n : 0;
}

size_t encodeNetPublic(const NetSettings& s, const char* ap, char* buf, size_t size) {
  JsonDocument doc;
  doc["ssid"] = s.ssid;
  doc["wifiPass"] = s.wifiPass[0] != 0;
  doc["tgToken"] = s.tgToken[0] != 0;
  doc["tgChats"] = s.tgChats;
  doc["relayPass"] = s.relayPass[0] != 0;
  doc["ap"] = ap ? ap : "";
  size_t n = serializeJson(doc, buf, size);
  return n < size ? n : 0;
}
