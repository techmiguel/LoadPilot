#include "TelegramBot.h"

#include <ArduinoJson.h>
#include <ESP8266WiFi.h>
#include <time.h>

#include "TelegramCa.h"

namespace {
constexpr char HOST[] = "api.telegram.org";
constexpr uint32_t POLL_MS = 15000;
constexpr uint32_t IO_TIMEOUT_MS = 5000;
constexpr size_t MAX_BODY = 3000;  // respuestas de getUpdates con limit=3; más grande = se descarta

// Entero de 64 bits a texto (los ids de chat de grupos no caben en 32 bits; printf %lld no es fiable aquí).
String i64(long long v) {
  char buf[24], *p = buf + sizeof buf - 1;
  *p = 0;
  bool neg = v < 0;
  unsigned long long u = neg ? 0ULL - (unsigned long long)v : (unsigned long long)v;
  do {
    *--p = char('0' + u % 10);
    u /= 10;
  } while (u);
  if (neg) *--p = '-';
  return String(p);
}

String jsonEscape(const String& s) {
  String o;
  o.reserve(s.length() + 8);
  for (char c : s) {
    if (c == '"' || c == '\\') o += '\\', o += c;
    else if (c == '\n') o += "\\n";
    else if ((uint8_t)c >= 0x20) o += c;
  }
  return o;
}
}  // namespace

TelegramBot::TelegramBot(const char* token, const char* csv) : token_(token ? token : "") {
  const char* p = csv ? csv : "";
  while (*p && nChats_ < MAX_CHATS) {
    char* end;
    long long id = strtoll(p, &end, 10);
    if (end == p) break;
    if (id) chats_[nChats_++] = id;
    p = *end == ',' ? end + 1 : end;
  }
}

bool TelegramBot::ensureConnected() {
  if (tls_ && tls_->connected()) return true;
  if (WiFi.status() != WL_CONNECTED || int32_t(millis() - nextConnectMs_) < 0) return false;
  time_t now = time(nullptr);
  if (now < 1700000000) return false;  // sin hora no se puede validar el certificado
  if (!ca_) ca_ = new BearSSL::X509List(TELEGRAM_ROOT_CA);
  if (!tls_) tls_ = new BearSSL::WiFiClientSecure();
  tls_->setTrustAnchors(ca_);
  tls_->setX509Time(now);
  tls_->setBufferSizes(4096, 512);  // medido en tools_net: ~15 KB de RAM durante TLS
  tls_->setTimeout(IO_TIMEOUT_MS);
  if (tls_->connect(HOST, 443)) {
    backoffS_ = 0;
    return true;
  }
  char err[96];
  tls_->getLastSSLError(err, sizeof err);
  lastError_ = String("TLS: ") + err;
  backoffS_ = backoffS_ ? min<uint32_t>(backoffS_ * 2, 600) : 30;  // de 30 s a 10 min
  nextConnectMs_ = millis() + backoffS_ * 1000UL;
  return false;
}

int TelegramBot::request(const char* method, const String& path, const String& body, String& resp) {
  if (!ensureConnected()) return -1;
  String req;
  req.reserve(220 + body.length());
  req = String(method) + " /bot" + token_ + path + " HTTP/1.1\r\nHost: " + HOST + "\r\nConnection: keep-alive\r\n";
  if (body.length()) req += "Content-Type: application/json\r\nContent-Length: " + String(body.length()) + "\r\n";
  req += "\r\n";
  req += body;
  if (tls_->write(reinterpret_cast<const uint8_t*>(req.c_str()), req.length()) != req.length()) {
    tls_->stop();
    return -2;
  }
  String status = tls_->readStringUntil('\n');  // "HTTP/1.1 200 OK"
  int code = status.substring(9, 12).toInt();
  size_t length = 0;
  bool chunked = false, close = false;
  for (;;) {  // cabeceras
    String h = tls_->readStringUntil('\n');
    h.trim();
    if (!h.length()) break;
    h.toLowerCase();
    if (h.startsWith("content-length:")) length = h.substring(15).toInt();
    if (h.startsWith("transfer-encoding:") && h.indexOf("chunked") > 0) chunked = true;
    if (h.startsWith("connection:") && h.indexOf("close") > 0) close = true;
  }
  resp = "";
  if (chunked) {
    for (;;) {
      size_t n = strtoul(tls_->readStringUntil('\n').c_str(), nullptr, 16);
      if (!n) {
        tls_->readStringUntil('\n');
        break;
      }
      for (size_t i = 0; i < n; i++) {
        int c = tls_->read();
        uint32_t t0 = millis();
        while (c < 0 && millis() - t0 < IO_TIMEOUT_MS && tls_->connected()) {
          yield();
          c = tls_->read();
        }
        if (c < 0) return -3;
        if (resp.length() < MAX_BODY) resp += char(c);
      }
      tls_->readStringUntil('\n');
    }
  } else {
    uint32_t t0 = millis();
    while (resp.length() < length && millis() - t0 < IO_TIMEOUT_MS) {
      int c = tls_->read();
      if (c < 0) {
        if (!tls_->connected()) break;
        yield();
        continue;
      }
      if (resp.length() < MAX_BODY) resp += char(c);
      else length--;  // se descarta lo que no cabe, pero se consume
    }
  }
  if (close || code <= 0) tls_->stop();
  return code > 0 ? code : -4;
}

bool TelegramBot::sendTo(long long chat, const String& text) {
  String resp;
  String body = "{\"chat_id\":" + i64(chat) + ",\"text\":\"" + jsonEscape(text) + "\"}";
  return request("POST", "/sendMessage", body, resp) == 200;
}

void TelegramBot::notify(const String& text) {
  if (!enabled()) return;
  if (qCount_ == QUEUE) {  // llena: se pierde el aviso más antiguo
    qHead_ = (qHead_ + 1) % QUEUE;
    qCount_--;
  }
  queue_[(qHead_ + qCount_) % QUEUE] = text;
  qCount_++;
}

void TelegramBot::poll(Handler handler) {
  String resp;
  if (request("GET", "/getUpdates?offset=" + i64(offset_) + "&timeout=0&limit=3", "", resp) != 200) return;
  JsonDocument filter;
  filter["result"][0]["update_id"] = true;
  filter["result"][0]["message"]["chat"]["id"] = true;
  filter["result"][0]["message"]["text"] = true;
  JsonDocument doc;
  if (deserializeJson(doc, resp, DeserializationOption::Filter(filter))) return;
  for (JsonObject u : doc["result"].as<JsonArray>()) {
    offset_ = (u["update_id"] | 0LL) + 1;  // confirmado: Telegram no lo vuelve a entregar
    long long chat = u["message"]["chat"]["id"] | 0LL;
    const char* text = u["message"]["text"] | "";
    bool allowed = false;
    for (uint8_t i = 0; i < nChats_; i++) allowed |= chats_[i] == chat;
    if (!allowed) {
      lastError_ = "mensaje de un chat no autorizado: " + i64(chat) + " (añádelo a LP_TG_CHATS si es tuyo)";
      continue;
    }
    String reply = handler(text);
    if (reply.length()) sendTo(chat, reply);
  }
}

void TelegramBot::loop(Handler handler) {
  if (!enabled()) return;
  while (qCount_ && ensureConnected()) {  // avisos pendientes primero
    bool ok = true;
    for (uint8_t i = 0; i < nChats_; i++) ok = sendTo(chats_[i], queue_[qHead_]) && ok;
    if (!ok) break;  // se reintenta en la próxima vuelta
    queue_[qHead_] = String();
    qHead_ = (qHead_ + 1) % QUEUE;
    qCount_--;
  }
  if (int32_t(millis() - nextPollMs_) < 0) return;
  nextPollMs_ = millis() + POLL_MS;
  poll(handler);
}
