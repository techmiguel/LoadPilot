#include "SmartReleHttp.h"

#include <ArduinoJson.h>
#include <ESP8266HTTPClient.h>
#include <ESP8266WiFi.h>

namespace {
constexpr uint16_t TIMEOUT_MS = 2500;  // bloquea como mucho esto por petición (F3 lo tendrá en cuenta)
}

int SmartReleHttp::request(uint8_t i, const char* method, const char* path, const String& body, String* resp) {
  if (i >= n_ || i >= MAX_RELAYS || !hosts_[i] || !hosts_[i][0]) return lastCode_ = -100;
  if (WiFi.status() != WL_CONNECTED) return lastCode_ = -101;
  const char* keys[] = {"WWW-Authenticate"};
  int code = 0;
  // Segundo intento solo si el relé pide (otra vez) autenticación: su nonce cambia si otro cliente se autentica.
  for (int attempt = 0; attempt < 2; attempt++) {
    WiFiClient client;
    HTTPClient http;
    http.setTimeout(TIMEOUT_MS);
    if (!http.begin(client, String("http://") + hosts_[i] + path)) return lastCode_ = -102;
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
  JsonDocument doc;
  if (deserializeJson(doc, body, DeserializationOption::Filter(filter))) return false;

  bool on = doc["relay"]["on"] | false;
  if (doc["cycle"]["active"] | false) {
    out.running = Action::cycle(doc["cycle"]["on"] | 0UL, doc["cycle"]["off"] | 0UL);
  } else if (on && (doc["timer"]["active"] | false) && strcmp(doc["timer"]["action"] | "", "off") == 0) {
    out.running = Action::onFor(doc["timer"]["remaining"] | 0UL);  // duración restante, no la original
  } else {
    out.running = on ? Action::on() : Action::off();
  }
  return true;
}
