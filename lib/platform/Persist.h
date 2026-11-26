// Ficheros en LittleFS con escritura atómica: se escribe en .tmp y se renombra, para que un corte a mitad
// de escritura deje el fichero anterior intacto (plan §8).
#pragma once
#include <Arduino.h>

namespace persist {
bool begin();  // monta LittleFS (lo formatea si no hay sistema de ficheros)
bool read(const char* path, String& out);
bool write(const char* path, const String& data);
}  // namespace persist
