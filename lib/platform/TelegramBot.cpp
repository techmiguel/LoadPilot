#include "TelegramBot.h"

#include <ArduinoJson.h>
#include <ESP8266WiFi.h>
#include <time.h>

#include "TelegramCa.h"

namespace {
constexpr char HOST[] = "api.telegram.org";
constexpr uint32_t POLL_MS = 30000;
// Conexión persistente: reconectar en cada consulta tardaba 4–14 s con el bucle parado y acababa en reinicios del
// watchdog (medido en placa). Para que quepa en el D1 Mini se reducen búferes (2 KB de TLS, ver ensureConnected).
constexpr uint32_t KEEP_OPEN_MS = 60000;  // solo para close(), que hoy no se usa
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

TelegramBot::TelegramBot(const char* token, const char* csv) : token_(token ? token : "") { setChats(csv); }

void TelegramBot::setChats(const char* csv) {
  nChats_ = 0;
  const char* p = csv ? csv : "";
  while (*p && nChats_ < MAX_CHATS) {
    char* end;
    long long id = strtoll(p, &end, 10);
    if (end == p) break;
    if (id) chats_[nChats_++] = id;
    p = end;
    while (*p == ' ' || *p == ',') p++;
  }
}

bool TelegramBot::ensureConnected() {
  if (tls_ && tls_->connected()) return true;
  release();  // conexión caída: se descarta el cliente entero (su destructor libera la memoria TLS)
  if (WiFi.status() != WL_CONNECTED || int32_t(millis() - nextConnectMs_) < 0) return false;
  time_t now = time(nullptr);
  if (now < 1700000000) return false;  // sin hora no se puede validar el certificado
  if (!ca_) ca_ = new BearSSL::X509List(TELEGRAM_ROOT_CA);
  tls_ = new BearSSL::WiFiClientSecure();
  tls_->setTrustAnchors(ca_);
  tls_->setX509Time(now);
  // 2 KB de recepción (MFLN) ahorran RAM frente a 4 KB; si Telegram no lo aceptara, se vuelve a 4 KB.
  tls_->setBufferSizes(rxBuffer_, 512);
  tls_->setTimeout(IO_TIMEOUT_MS);
  // Reanudación de sesión: tras el primer saludo completo, los siguientes evitan el cálculo criptográfico pesado
  // (~1,5 s sin ceder la CPU, que con reconexiones frecuentes acababa disparando el watchdog).
  tls_->setSession(&session_);
  if (tls_->connect(HOST, 443)) {
    backoffS_ = 0;
    return true;
  }
  char err[96];
  tls_->getLastSSLError(err, sizeof err);
  lastError_ = String("TLS: ") + err;
  release();
  if (rxBuffer_ < 4096) rxBuffer_ = 4096;  // por si el servidor no admite fragmentos de 2 KB
  backoffS_ = backoffS_ ? min<uint32_t>(backoffS_ * 2, 600) : 30;  // de 30 s a 10 min
  nextConnectMs_ = millis() + backoffS_ * 1000UL;
  return false;
}

// Envía la petición y lee la línea de estado y las cabeceras. Devuelve el código HTTP (<0 = error de conexión).
int TelegramBot::begin(const char* method, const String& fullPath, const String& body, Response& r) {
  if (!ensureConnected()) return -1;
  String req;
  req.reserve(220 + body.length());
  req = String(method) + " " + fullPath + " HTTP/1.1\r\nHost: " + HOST + "\r\nConnection: keep-alive\r\n";
  if (body.length()) req += "Content-Type: application/json\r\nContent-Length: " + String(body.length()) + "\r\n";
  req += "\r\n";
  req += body;
  if (tls_->write(reinterpret_cast<const uint8_t*>(req.c_str()), req.length()) != req.length()) {
    tls_->stop();
    return -2;
  }
  String status = tls_->readStringUntil('\n');  // "HTTP/1.1 200 OK"
  int code = status.substring(9, 12).toInt();
  r = Response();
  for (;;) {  // cabeceras
    String h = tls_->readStringUntil('\n');
    h.trim();
    if (!h.length()) break;
    h.toLowerCase();
    if (h.startsWith("content-length:")) r.length = h.substring(15).toInt();
    if (h.startsWith("transfer-encoding:") && h.indexOf("chunked") > 0) r.chunked = true;
    if (h.startsWith("connection:") && h.indexOf("close") > 0) r.close = true;
  }
  if (code <= 0) tls_->stop();
  return code > 0 ? code : -4;
}

// Lee n bytes exactos (o hasta que se corte), con espera máxima entre trozos.
size_t TelegramBot::readExact(uint8_t* buf, size_t n) {
  size_t got = 0;
  uint32_t last = millis();
  while (got < n && millis() - last < IO_TIMEOUT_MS) {
    int k = tls_->read(buf + got, n - got);
    if (k > 0) {
      got += k;
      last = millis();
    } else {
      if (!tls_->connected() && !tls_->available()) break;
      yield();
    }
  }
  return got;
}

// Cuerpo de la respuesta en trozos hacia `sink` (false = abortar). Admite Content-Length y chunked.
bool TelegramBot::readBody(const Response& r, Sink sink, void* ctx) {
  uint8_t buf[256];
  auto pump = [&](size_t n) {
    while (n) {
      size_t k = readExact(buf, n < sizeof buf ? n : sizeof buf);
      if (!k || !sink(buf, k, ctx)) return false;
      n -= k;
    }
    return true;
  };
  bool ok = true;
  if (r.chunked) {
    for (;;) {
      size_t n = strtoul(tls_->readStringUntil('\n').c_str(), nullptr, 16);
      if (!n) {
        tls_->readStringUntil('\n');
        break;
      }
      if (!(ok = pump(n))) break;
      tls_->readStringUntil('\n');
    }
  } else {
    ok = pump(r.length);
  }
  if (!ok || r.close) tls_->stop();  // a medio leer, la conexión ya no sirve
  return ok;
}

int TelegramBot::request(const char* method, const String& path, const String& body, String& resp) {
  Response r;
  int code = begin(method, String("/bot") + token_ + path, body, r);
  if (code <= 0) return code;
  resp = "";
  bool ok = readBody(r, [](const uint8_t* d, size_t n, void* ctx) {
    String& s = *static_cast<String*>(ctx);
    for (size_t i = 0; i < n && s.length() < MAX_BODY; i++) s += char(d[i]);  // lo que no cabe se consume y descarta
    return true;
  }, &resp);
  return ok ? code : -3;
}

int TelegramBot::download(const String& fileId, Sink sink, void* ctx) {
  String resp;
  if (request("GET", "/getFile?file_id=" + fileId, "", resp) != 200) return -10;
  JsonDocument doc;
  if (deserializeJson(doc, resp)) return -11;
  const char* path = doc["result"]["file_path"] | "";
  if (!*path) return -12;
  Response r;
  int code = begin("GET", String("/file/bot") + token_ + "/" + path, "", r);
  if (code != 200) {
    if (code > 0) readBody(r, [](const uint8_t*, size_t, void*) { return true; }, nullptr);
    return code;
  }
  return readBody(r, sink, ctx) ? 200 : -13;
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

void TelegramBot::close() {
  if (tls_ && millis() - lastActivityMs_ > KEEP_OPEN_MS) release();
}

// stop() no devuelve los búferes de BearSSL en este núcleo (medido: la memoria libre caía a <1 KB al reconectar):
// hay que destruir el cliente.
void TelegramBot::release() {
  if (!tls_) return;
  tls_->stop();
  delete tls_;
  tls_ = nullptr;
}

bool TelegramBot::send(const String& text) {
  bool ok = true;
  for (uint8_t i = 0; i < nChats_; i++) ok = sendTo(chats_[i], text) && ok;
  return ok;
}

void TelegramBot::poll(Handler handler, DocHandler docHandler) {
  String resp;
  if (request("GET", "/getUpdates?offset=" + i64(offset_) + "&timeout=0&limit=3", "", resp) != 200) return;
  JsonDocument filter;
  filter["result"][0]["update_id"] = true;
  filter["result"][0]["message"]["chat"]["id"] = true;
  filter["result"][0]["message"]["text"] = true;
  filter["result"][0]["message"]["document"]["file_id"] = true;
  filter["result"][0]["message"]["document"]["file_name"] = true;
  filter["result"][0]["message"]["document"]["file_size"] = true;
  JsonDocument doc;
  if (deserializeJson(doc, resp, DeserializationOption::Filter(filter))) return;
  for (JsonObject u : doc["result"].as<JsonArray>()) {
    offset_ = (u["update_id"] | 0LL) + 1;  // confirmado: Telegram no lo vuelve a entregar
    long long chat = u["message"]["chat"]["id"] | 0LL;
    bool allowed = false;
    for (uint8_t i = 0; i < nChats_; i++) allowed |= chats_[i] == chat;
    if (!allowed) {
      lastError_ = "mensaje de un chat no autorizado: " + i64(chat) + " (añádelo en Ajustes si es tuyo)";
      continue;
    }
    JsonObject d = u["message"]["document"];
    String reply;
    if (!d.isNull()) reply = docHandler ? docHandler(d["file_id"] | "", d["file_name"] | "", d["file_size"] | 0UL) : "";
    else reply = handler(u["message"]["text"] | "");
    lastActivityMs_ = millis();
    if (reply.length()) sendTo(chat, reply);
  }
}

void TelegramBot::loop(Handler handler, DocHandler docHandler) {
  if (!enabled()) return;
  while (qCount_ && ensureConnected()) {  // avisos pendientes primero
    if (!send(queue_[qHead_])) break;    // se reintenta en la próxima vuelta
    queue_[qHead_] = String();
    qHead_ = (qHead_ + 1) % QUEUE;
    qCount_--;
  }
  if (int32_t(millis() - nextPollMs_) < 0) return;
  nextPollMs_ = millis() + POLL_MS;
  poll(handler, docHandler);
}
