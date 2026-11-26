#include "Persist.h"

#include <LittleFS.h>

bool persist::begin() {
  if (LittleFS.begin()) return true;
  return LittleFS.format() && LittleFS.begin();
}

bool persist::read(const char* path, String& out) {
  File f = LittleFS.open(path, "r");
  if (!f) f = LittleFS.open(String(path) + ".tmp", "r");  // corte entre borrar y renombrar en write()
  if (!f) return false;
  out = f.readString();
  f.close();
  return true;
}

bool persist::write(const char* path, const String& data) {
  String tmp = String(path) + ".tmp";
  File f = LittleFS.open(tmp, "w");
  if (!f) return false;
  bool ok = f.print(data) == data.length();
  f.close();
  if (!ok) {
    LittleFS.remove(tmp);
    return false;
  }
  LittleFS.remove(path);  // LittleFS.rename no sobrescribe
  return LittleFS.rename(tmp, path);
}
