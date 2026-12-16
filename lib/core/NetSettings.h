// Ajustes de conexión editables desde la web: Wi-Fi, Telegram y contraseña de los SmartRele.
// Se guardan en /net.json (aparte de /config.json, que la web lee entera) y nunca se devuelven: la web solo sabe
// si cada secreto está puesto. Sin fichero, valen los de secrets.h. C++ puro (ArduinoJson es portable).
#pragma once
#include <stddef.h>

struct NetSettings {
  char ssid[33] = "";
  char wifiPass[64] = "";
  char tgToken[64] = "";
  char tgChats[96] = "";   // ids separados por comas, cada uno con su rol: "123:admin, 456:ver" (TelegramUi)
  char relayPass[33] = "";
};

// Rellena `io` con los valores de compilación (secrets.h); recorta lo que no quepa.
void netDefaults(NetSettings& io, const char* ssid, const char* wifiPass, const char* tgToken, const char* tgChats,
                 const char* relayPass);

// Aplica los campos de texto presentes en el JSON sobre `io` (los ausentes no cambian) y valida el resultado.
// Devuelve nullptr si es válido; con error, `io` no se toca.
const char* applyNetJson(const char* json, size_t len, NetSettings& io);

// JSON completo, con secretos, para el fichero. Devuelve bytes escritos (0 si no cabe).
size_t encodeNetFile(const NetSettings& s, char* buf, size_t size);

// JSON para la web: ssid y chats en claro; de los secretos, solo si están puestos. ap = Wi-Fi propia ("" si no hay).
size_t encodeNetPublic(const NetSettings& s, const char* ap, char* buf, size_t size);
