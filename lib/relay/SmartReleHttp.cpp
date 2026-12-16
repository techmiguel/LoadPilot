#include "SmartReleHttp.h"

#include <ArduinoJson.h>
#include "Board.h"
#if defined(ARDUINO_ARCH_ESP8266)
#include <ESP8266HTTPClient.h>
#else
#include <HTTPClient.h>
#endif

namespace {
constexpr uint16_t TIMEOUT_MS = 4000;  // bloquea como mucho esto por petición (por la red del móvil se han visto ~2 s)
constexpr uint32_t RESOLVE_EVERY_MS = 15000;  // como mucho una búsqueda mDNS (~1 s) cada 15 s por relé

bool endsWith(const char* s, const char* suffix) {
  size_t a = strlen(s), b = strlen(suffix);
  return a >= b && strcmp(s + a - b, suffix) == 0;
}
}  // namespace

// Nombres "xxx.local": la DNS del móvil no los conoce, así que se buscan por mDNS entre los servicios http
// (SmartRele anuncia el suyo). Así el relé se encuentra aunque el móvil cambie de red y de IP.
String SmartReleHttp::address(uint8_t i) {
  const char* host = hosts_[i];
  if (!endsWith(host, ".local")) return host;
  if (uint32_t(ip_[i]) != 0) return ip_[i].toString();
  if (resolvedMs_[i] && millis() - resolvedMs_[i] < RESOLVE_EVERY_MS) return "";
  resolvedMs_[i] = millis() ? millis() : 1;  // 0 = nunca buscado (no usar | 1: puede pasarse de millis())
  String name(host);
  name.remove(name.length() - 6);  // sin ".local"
  int n = MDNS.queryService("http", "tcp");
  for (int k = 0; k < n; k++)
    if (MDNS.hostname(k).startsWith(name)) {
#if defined(ARDUINO_ARCH_ESP8266)
      ip_[i] = MDNS.IP(k);
#else
      ip_[i] = MDNS.address(k);
#endif
      return ip_[i].toString();
    }
  return "";
}

int SmartReleHttp::request(uint8_t i, const char* method, const char* path, const String& body, String* resp) {
  if (i >= n_ || i >= MAX_RELAYS || !hosts_[i] || !hosts_[i][0]) return lastCode_ = -100;
  if (WiFi.status() != WL_CONNECTED) return lastCode_ = -101;
  String addr = address(i);
  if (!addr.length()) return lastCode_ = -103;  // nombre .local aún no encontrado
  const char* keys[] = {"WWW-Authenticate"};
  int code = 0;
  // Segundo intento solo si el relé pide (otra vez) autenticación: su nonce cambia si otro cliente se autentica.
  for (int attempt = 0; attempt < 2; attempt++) {
    WiFiClient client;
    HTTPClient http;
    http.setTimeout(TIMEOUT_MS);
    if (!http.begin(client, String("http://") + addr + path)) return lastCode_ = -102;
    http.collectHeaders(keys, 1);
    if (body.length()) http.addHeader("Content-Type", "application/json");
    if (pass_[0] && auth_[i].valid()) http.addHeader("Authorization", auth_[i].header(user_, pass_, method, path));
    code = http.sendRequest(method, body);
    if (code == 401 && pass_[0] && attempt == 0 && auth_[i].parse(http.header("WWW-Authenticate"))) {
      http.end();
      continue;
    }
    if (code == 200 && resp) *resp = http.getString();
    http.end();
    break;
  }
  if (code < 0) ip_[i] = IPAddress();  // sin conexión: quizá cambió de IP; se vuelve a buscar
  return lastCode_ = code;
}

bool SmartReleHttp::apply(uint8_t i, const Action& a) {
  switch (a.type) {
    case ActionType::Off:
      return post(i, "/api/relay", "{\"action\":\"off\"}") && request(i, "DELETE", "/api/timer", "") == 200;
    case ActionType::On:
      return post(i, "/api/relay", "{\"action\":\"on\"}") && request(i, "DELETE", "/api/timer", "") == 200;
    case ActionType::Cycle:
      return post(i, "/api/cycle", String("{\"on\":") + a.onS + ",\"off\":" + a.offS + "}");
    case ActionType::OnFor:
      return post(i, "/api/relay", "{\"action\":\"on\"}") &&
             post(i, "/api/timer", String("{\"seconds\":") + a.onS + ",\"action\":\"off\"}");
  }
  return false;
}

bool SmartReleHttp::status(uint8_t i, RelayStatus& out) {
  String body;
  if (request(i, "GET", "/api/status", "", &body) != 200) return false;
  JsonDocument filter;  // solo lo necesario: la respuesta incluye horarios, Wi-Fi, sistema…
  filter["relay"]["on"] = true;
  filter["timer"]["active"] = true;
  filter["timer"]["action"] = true;
  filter["timer"]["remaining"] = true;
  filter["cycle"]["active"] = true;
  filter["cycle"]["on"] = true;
  filter["cycle"]["off"] = true;
  filter["cycle"]["remaining"] = true;
  filter["sys"]["uptime"] = true;
  JsonDocument doc;
  if (deserializeJson(doc, body, DeserializationOption::Filter(filter))) return false;

  bool on = doc["relay"]["on"] | false;
  out.on = on;
  uint32_t up = doc["sys"]["uptime"] | 0UL;
  out.rebooted = uptime_[i] && up < uptime_[i];
  uptime_[i] = up ? up : 1;
  if (doc["cycle"]["active"] | false) {
    out.leftS = doc["cycle"]["remaining"] | 0UL;  // hasta el próximo cambio de fase
    out.running = Action::cycle(doc["cycle"]["on"] | 0UL, doc["cycle"]["off"] | 0UL);
  } else if (on && (doc["timer"]["active"] | false) && strcmp(doc["timer"]["action"] | "", "off") == 0) {
    out.running = Action::onFor(doc["timer"]["remaining"] | 0UL);  // duración restante, no la original
    out.leftS = out.running.onS;
  } else {
    out.running = on ? Action::on() : Action::off();
  }
  return true;
}
