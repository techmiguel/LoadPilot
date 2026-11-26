// BlockFile (lib/core/History.h) sobre un fichero de LittleFS. Abre y cierra en cada operación: las escrituras
// van por lotes cada pocos minutos, así que pesa poco y nunca queda un fichero a medio cerrar.
#pragma once
#include <LittleFS.h>

#include "History.h"

class LittleFsBlockFile : public BlockFile {
 public:
  explicit LittleFsBlockFile(const char* path) : path_(path) {}

  bool readAt(uint32_t offset, void* buf, size_t n) override {
    File f = LittleFS.open(path_, "r");
    if (!f) return false;
    bool ok = f.seek(offset) && size_t(f.read(static_cast<uint8_t*>(buf), n)) == n;
    f.close();
    return ok;
  }

  bool writeAt(uint32_t offset, const void* buf, size_t n) override {
    File f = LittleFS.open(path_, "r+");
    if (!f) f = LittleFS.open(path_, "w+");  // primera vez
    if (!f) return false;
    bool ok = f.seek(offset) && f.write(static_cast<const uint8_t*>(buf), n) == n;
    f.close();
    return ok;
  }

 private:
  const char* path_;
};
