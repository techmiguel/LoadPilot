#include "NetSettings.h"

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

// Lista de ids de chat: enteros (los de grupos son negativos) separados por comas, como mucho 4.
bool chatsOk(const char* s) {
  int n = 0;
  while (*s) {
    while (*s == ' ') s++;
    char* end;
    long long id = strtoll(s, &end, 10);
    if (end == s || id == 0) return false;
    if (++n > 4) return false;
    s = end;
    while (*s == ' ') s++;
    if (*s == ',') s++;
    else if (*s) return false;
  }
  return true;
}

const char* validate(const NetSettings& s) {
  if (!printable(s.ssid) || !printable(s.wifiPass) || !printable(s.relayPass)) return "caracteres no válidos";
  if (s.wifiPass[0] && strlen(s.wifiPass) < 8) return "la contraseña de la Wi-Fi necesita 8 caracteres o más";
  if (s.tgToken[0] && !tokenOk(s.tgToken)) return "el token de Telegram no tiene el formato 123456:ABC…";
  if (!chatsOk(s.tgChats)) return "chats: números separados por comas (máximo 4)";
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
  if (deserializeJson(doc, json, len) || !doc.is<JsonObject>()) return "JSON no válido";
  NetSettings t = io;
  struct F {
    const char* key;
    char* dst;
    size_t size;
    const char* tooLong;
  } fields[] = {
      {"ssid", t.ssid, sizeof t.ssid, "nombre de la Wi-Fi: máximo 32 caracteres"},
      {"wifiPass", t.wifiPass, sizeof t.wifiPass, "contraseña de la Wi-Fi: máximo 63 caracteres"},
      {"tgToken", t.tgToken, sizeof t.tgToken, "token de Telegram demasiado largo"},
      {"tgChats", t.tgChats, sizeof t.tgChats, "lista de chats demasiado larga"},
      {"relayPass", t.relayPass, sizeof t.relayPass, "contraseña de los relés: máximo 32 caracteres"},
  };
  for (const F& f : fields) {
    JsonVariant v = doc[f.key];
    if (v.isNull()) continue;
    if (!v.is<const char*>()) return "cada ajuste debe ser texto";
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
