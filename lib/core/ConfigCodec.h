// JSON <-> AppConfig con versión de esquema (plan §8). Una configuración inválida se rechaza ENTERA:
// si decodeConfig devuelve error, `out` y `built` no se tocan. C++ puro (ArduinoJson es portable).
#pragma once
#include <stddef.h>

#include "AppConfig.h"

// Devuelve nullptr si todo es válido. built[i] recibe las reglas expandidas y validadas de cada relé.
const char* decodeConfig(const char* json, size_t len, AppConfig& out, RelayConfig* built);
// Escribe el JSON en buf; devuelve los bytes escritos (0 si no cabe).
size_t encodeConfig(const AppConfig& cfg, char* buf, size_t size);
