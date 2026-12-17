#include "DigestAuth.h"

#include <MD5Builder.h>

#include "Board.h"

namespace {

String md5(const String& s) {
  MD5Builder m;
  m.begin();
  m.add(s);
  m.calculate();
  return m.toString();  // hexadecimal en minúsculas
}

// Valor de key="..." (o key=valor sin comillas) dentro de la cabecera.
String param(const String& h, const char* key) {
  String k = String(key) + "=";
  int i = 0;
  for (;;) {
    i = h.indexOf(k, i);
    if (i < 0) return "";
    // que sea el nombre completo, no el final de otro (p. ej. "cnonce" al buscar "nonce")
    if (i == 0 || h[i - 1] == ' ' || h[i - 1] == ',') break;
    i += k.length();
  }
  i += k.length();
  if (i < (int)h.length() && h[i] == '"') {
    int end = h.indexOf('"', i + 1);
    return end < 0 ? "" : h.substring(i + 1, end);
  }
  int end = h.indexOf(',', i);
  return h.substring(i, end < 0 ? h.length() : end);
}

}  // namespace

bool DigestAuth::parse(const String& h) {
  valid_ = h.startsWith("Digest ");
  if (!valid_) return false;
  realm_ = param(h, "realm");
  nonce_ = param(h, "nonce");
  opaque_ = param(h, "opaque");
  qop_ = param(h, "qop").indexOf("auth") >= 0;
  nc_ = 0;
  valid_ = nonce_.length() > 0;
  return valid_;
}

String DigestAuth::header(const char* user, const char* pass, const char* method, const char* uri, String cnonce) {
  if (!cnonce.length()) cnonce = String(RANDOM_REG32, HEX) + String(RANDOM_REG32, HEX);
  char nc[9];
  snprintf(nc, sizeof nc, "%08x", (unsigned)++nc_);
  String ha1 = md5(String(user) + ":" + realm_ + ":" + pass);
  String ha2 = md5(String(method) + ":" + uri);
  String resp = qop_ ? md5(ha1 + ":" + nonce_ + ":" + nc + ":" + cnonce + ":auth:" + ha2)
                     : md5(ha1 + ":" + nonce_ + ":" + ha2);
  String out = "Digest username=\"" + String(user) + "\", realm=\"" + realm_ + "\", nonce=\"" + nonce_ +
               "\", uri=\"" + uri + "\", algorithm=\"MD5\", response=\"" + resp + "\"";
  if (opaque_.length()) out += ", opaque=\"" + opaque_ + "\"";
  // ESP8266WebServer lee nc hasta la coma siguiente: nc va seguido de cnonce.
  if (qop_) out += ", qop=auth, nc=" + String(nc) + ", cnonce=\"" + cnonce + "\"";
  return out;
}

bool DigestAuth::selfTest() {
  DigestAuth d;
  if (!d.parse(F("Digest realm=\"testrealm@host.com\", qop=\"auth,auth-int\", "
               "nonce=\"dcd98b7102dd2f0e8b11d0f600bfb0c093\", opaque=\"5ccc069c403ebaf9f0171e9517f40e41\"")))
    return false;
  String h = d.header("Mufasa", "Circle Of Life", "GET", "/dir/index.html", "0a4f113b");
  return h.indexOf(String(F("response=\"6629fae49393a05397450978507c4ef1\""))) >= 0 && h.indexOf(String(F("nc=00000001,"))) >= 0 &&
         h.indexOf(String(F("opaque=\"5ccc069c403ebaf9f0171e9517f40e41\""))) >= 0;
}
