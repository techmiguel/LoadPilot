#include "TelegramBot.h"

#include <ArduinoJson.h>
#include "Board.h"
#include <time.h>

#include "TelegramCa.h"

namespace {
constexpr char HOST[] = "api.telegram.org";
constexpr uint32_t POLL_MS = 30000, POLL_FAST_MS = 5000;
// Conexión persistente: reconectar en cada consulta tardaba 4–14 s con el bucle parado y acababa en reinicios del
// watchdog (medido en placa). Para que quepa en el D1 Mini se reducen búferes (2 KB de TLS, ver ensureConnected).
constexpr uint32_t IO_TIMEOUT_MS = 5000;
// getUpdates de uno en uno: la pulsación de un botón trae el mensaje entero con su teclado (~2 KB). Si aun así no
// cabe, se salta esa actualización (ver poll) en vez de quedarse atascado en ella.
constexpr size_t MAX_BODY = 3000;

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

// Añade `s` a `o` como texto JSON (sin crear otra copia: los menús ocupan casi 1 KB).
void appendEscaped(String& o, const String& s) {
  for (char c : s) {
    if (c == '"' || c == '\\') o += '\\', o += c;
    else if (c == '\n') o += "\\n";
    else if ((uint8_t)c >= 0x20) o += c;
  }
}

// Cuerpo de una respuesta leído directamente de la conexión por ArduinoJson (sin guardarlo entero en un String),
// hasta Content-Length.
class BodyStream : public Stream {
 public:
  BodyStream(Client& c, size_t n) : c_(c), left_(n) {}
  int available() override { return left_ ? c_.available() : 0; }
  int read() override {
    if (!wait()) return -1;
    int b = c_.read();
    if (b >= 0) left_--;
    return b;
  }
  int peek() override { return wait() ? c_.peek() : -1; }
  size_t write(uint8_t) override { return 0; }
  void drain() {
    while (left_ && read() >= 0) {
    }
  }

 private:
  bool wait() {
    if (!left_) return false;
    uint32_t t = millis();
    while (!c_.available()) {
      if (!c_.connected() || millis() - t > IO_TIMEOUT_MS) return false;
      yield();
    }
    return true;
  }
  Client& c_;
  size_t left_;
};
}  // namespace

TelegramBot::TelegramBot(const char* token, const char* csv) : token_(token ? token : "") { setChats(csv); }

// Ids con su rol ("123:admin, 456:ver"). Una lista mal escrita deja el bot sin chats (no se adivina nada).
void TelegramBot::setChats(const char* csv) { nChats_ = parseChats(csv, chats_, MAX_CHATS); }

bool TelegramBot::ensureConnected() {
  if (tls_ && tls_->connected()) return true;
  release();  // conexión caída: se descarta el cliente entero (su destructor libera la memoria TLS)
  if (WiFi.status() != WL_CONNECTED || int32_t(millis() - nextConnectMs_) < 0) return false;
  time_t now = time(nullptr);
  if (now < 1700000000) return false;  // sin hora no se puede validar el certificado
  // Sin memoria suficiente, el saludo TLS deja el montón a cero y el maestro acaba reiniciándose por el watchdog
  // (medido en placa: el primero gasta ~19,5 KB; los siguientes, con la sesión reanudada, ~6,5 KB). Mejor no
  // conectar y reintentar: el control de los relés sigue funcionando sin Telegram.
  uint32_t need = connectedOnce_ ? RECONNECT_HEAP : FIRST_CONNECT_HEAP;
  if (ESP.getFreeHeap() < need || board::maxFreeBlock() < MIN_BLOCK) {
    lastError_ = F("poca memoria para conectar con Telegram: se reintenta en 1 min (ver resumen en /log)");
    lowMemory_++;
    nextConnectMs_ = millis() + 60000;
    return false;
  }
#if defined(ARDUINO_ARCH_ESP8266)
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
#else
  tls_ = new WiFiClientSecure();
  tls_->setCACert(TELEGRAM_ROOT_CA);
  tls_->setTimeout(IO_TIMEOUT_MS);
#endif
  bool ok = tls_->connect(HOST, 443);
  connectLow_ = board::heapLowPeek();  // el saludo TLS solo, sin los mensajes que vienen después
  if (ok) {
    tls_->setNoDelay(true);  // sin Nagle: la cabecera y el cuerpo de cada petición salen sin esperar confirmaciones
    backoffS_ = 0;
    connectedOnce_ = true;
    return true;
  }
  char err[96];
#if defined(ARDUINO_ARCH_ESP8266)
  // Solo si el servidor no admite fragmentos de 2 KB; un corte de internet no debe costar 2 KB hasta el reinicio.
  if (tls_->getLastSSLError(err, sizeof err) == BR_ERR_TOO_LARGE && rxBuffer_ < 4096) rxBuffer_ = 4096;
#else
  tls_->lastError(err, sizeof err);
#endif
  lastError_ = String("TLS: ") + err;
  release();
  backoffS_ = backoffS_ ? min<uint32_t>(backoffS_ * 2, 600) : 30;  // de 30 s a 10 min
  nextConnectMs_ = millis() + backoffS_ * 1000UL;
  return false;
}

// Envía la petición y lee la línea de estado y las cabeceras. Devuelve el código HTTP (<0 = error de conexión).
bool TelegramBot::writeHead(const char* method, const String& fullPath, const char* type, size_t length) {
  String req;
  req.reserve(240);
  req = String(method) + " " + fullPath + F(" HTTP/1.1\r\nHost: ") + HOST + F("\r\nConnection: keep-alive\r\n");
  if (length) req += String(F("Content-Type: ")) + type + F("\r\nContent-Length: ") + String(length) + "\r\n";
  req += "\r\n";
  return tls_->write(reinterpret_cast<const uint8_t*>(req.c_str()), req.length()) == req.length();
}

int TelegramBot::begin(const char* method, const String& fullPath, const String& body, Response& r) {
  if (!ensureConnected()) return -1;
  // La cabecera y el cuerpo (hasta ~2 KB con un teclado) por separado, sin copiar el cuerpo.
  if (!writeHead(method, fullPath, "application/json", body.length()) ||
      (body.length() && tls_->write(reinterpret_cast<const uint8_t*>(body.c_str()), body.length()) != body.length())) {
    tls_->stop();
    return -2;
  }
  return readHead(r);
}

int TelegramBot::readHead(Response& r) {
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
      // Con datos llegando sin pausa (un .bin de 670 KB por una buena conexión) el bucle no cedía nunca y el
      // watchdog reiniciaba el maestro a media descarga (visto en placa: 0.3.4, epc en system_get_time).
      yield();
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

// Petición cuya respuesta JSON se lee directamente de la conexión con un filtro (sin copiarla a un String).
int TelegramBot::requestJson(const String& path, JsonDocument& doc, JsonDocument& filter) {
  Response r;
  int code = begin("GET", String("/bot") + token_ + path, "", r);
  if (code <= 0) return code;
  if (r.chunked || !r.length) {  // no pasa con Telegram, pero por si acaso: como antes, por un String
    String s;
    bool ok = readBody(r, [](const uint8_t* d, size_t n, void* ctx) {
      String& o = *static_cast<String*>(ctx);
      for (size_t i = 0; i < n && o.length() < MAX_BODY; i++) o += char(d[i]);
      return true;
    }, &s);
    if (!ok) return -3;
    return deserializeJson(doc, s, DeserializationOption::Filter(filter)) ? -5 : code;
  }
  BodyStream body(*tls_, r.length);
  DeserializationError e = deserializeJson(doc, body, DeserializationOption::Filter(filter));
  body.drain();  // lo que quede de la respuesta (la conexión se reutiliza)
  if (r.close) tls_->stop();
  return e ? -5 : code;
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

bool TelegramBot::sendTo(long long chat, const String& text, const char* keyboard, int32_t* msgId, bool html) {
  String resp;
  String body;
  body.reserve(text.length() + (keyboard ? strlen(keyboard) : 0) + 64);
  body = "{\"chat_id\":" + i64(chat) + ",\"text\":\"";
  appendEscaped(body, text);
  body += '"';
  if (html) body += ",\"parse_mode\":\"HTML\"";
  if (keyboard && *keyboard) body += ",\"reply_markup\":", body += keyboard;
  body += "}";
  if (request("POST", "/sendMessage", body, resp) != 200) return false;
  if (msgId) {
    int k = resp.indexOf("\"message_id\":");
    *msgId = k >= 0 ? resp.substring(k + 13).toInt() : 0;
  }
  return true;
}

bool TelegramBot::edit(long long chat, int32_t msgId, const String& text, const char* keyboard, bool html) {
  String resp;
  String body;
  body.reserve(text.length() + (keyboard ? strlen(keyboard) : 0) + 80);
  body = "{\"chat_id\":" + i64(chat) + F(",\"message_id\":") + String(msgId) + ",\"text\":\"";
  appendEscaped(body, text);
  body += '"';
  if (html) body += ",\"parse_mode\":\"HTML\"";
  if (keyboard && *keyboard) body += ",\"reply_markup\":", body += keyboard;
  body += "}";
  int code = request("POST", "/editMessageText", body, resp);
  // 400 "message is not modified" (mismo texto y teclado) no es un fallo
  return code == 200 || (code == 400 && resp.indexOf("not modified") >= 0);
}

bool TelegramBot::answer(const String& callbackId, const String& toast) {
  String resp;
  String body = "{\"callback_query_id\":\"";
  appendEscaped(body, callbackId);
  body += '"';
  if (toast.length()) {
    body += ",\"text\":\"";
    appendEscaped(body, toast);
    body += '"';
  }
  body += "}";
  return request("POST", "/answerCallbackQuery", body, resp) == 200;
}

void TelegramBot::notify(const String& text, bool withPanel) {
  if (!enabled()) return;
  if (qCount_ == QUEUE) {  // llena: se pierde el aviso más antiguo
    qHead_ = (qHead_ + 1) % QUEUE;
    qCount_--;
  }
  uint8_t k = (qHead_ + qCount_) % QUEUE;
  queue_[k] = text;
  qPanel_[k] = withPanel;
  qCount_++;
}

bool TelegramBot::deleteMessage(long long chat, int32_t msgId) {
  if (!msgId) return true;
  String resp;
  String body = "{\"chat_id\":" + i64(chat) + F(",\"message_id\":") + String(msgId) + "}";
  int code = request("POST", "/deleteMessage", body, resp);
  return code == 200 || code == 400;  // 400: ya no existe o es de hace más de 48 h
}

namespace {
struct Counter : Print {  // cuenta bytes sin enviarlos (primera pasada de sendDocument)
  size_t n = 0;
  size_t write(uint8_t) override { return ++n, 1; }
  size_t write(const uint8_t*, size_t k) override { return n += k, k; }
};

// Envía por bloques de 1 KB: escribir línea a línea (~80 bytes) en TLS hacía un paquete por línea, cada uno
// esperando la confirmación del anterior, y un CSV de 24 h tardaba minutos con el bucle parado (medido en placa:
// "Datos 24 h" dejó el maestro sin web). A la primera escritura fallida, o pasado el plazo, se deja de enviar.
struct TlsSink : Print {
  Client& c;
  uint32_t deadline;
  uint8_t* buf;
  size_t n = 0;
  bool failed = false;
  static constexpr size_t SIZE = 1024;
  TlsSink(Client& client, uint32_t ms) : c(client), deadline(millis() + ms), buf(new uint8_t[SIZE]) { failed = !buf; }
  ~TlsSink() { delete[] buf; }
  size_t write(uint8_t b) override { return write(&b, 1); }
  size_t write(const uint8_t* d, size_t k) override {
    size_t total = k;
    while (k && !failed) {
      size_t t = SIZE - n < k ? SIZE - n : k;
      memcpy(buf + n, d, t);
      n += t, d += t, k -= t;
      if (n == SIZE) flush();
    }
    return total;  // tras un fallo se descarta el resto sin esperar
  }
  void flush() override {
    if (!failed && n && (c.write(buf, n) != n || int32_t(millis() - deadline) > 0)) failed = true;
    n = 0;
    yield();
  }
};
}  // namespace

bool TelegramBot::sendDocument(long long chat, const char* fileName, const String& caption, Producer produce, void* ctx) {
  Counter count;
  produce(count, ctx);  // tamaño exacto: el fichero se genera dos veces, pero nunca entero en memoria
  static const char B[] = "LoadPilotB0undary";
  String head = String("--") + B + F("\r\nContent-Disposition: form-data; name=\"chat_id\"\r\n\r\n") + i64(chat) +
                "\r\n--" + B + F("\r\nContent-Disposition: form-data; name=\"caption\"\r\n\r\n") + caption + "\r\n--" + B +
                "\r\nContent-Disposition: form-data; name=\"document\"; filename=\"" + fileName +
                "\"\r\nContent-Type: text/csv\r\n\r\n";
  String tail = String("\r\n--") + B + "--\r\n";
  if (!ensureConnected()) return false;
  String type = String(F("multipart/form-data; boundary=")) + B;
  if (!writeHead("POST", String("/bot") + token_ + F("/sendDocument"), type.c_str(), head.length() + count.n + tail.length()) ||
      tls_->write(reinterpret_cast<const uint8_t*>(head.c_str()), head.length()) != head.length()) {
    tls_->stop();
    return false;
  }
  head = String();
  {
    TlsSink sink(*tls_, DOCUMENT_MS);
    if (!sink.failed) produce(sink, ctx);
    sink.flush();
    if (sink.failed || tls_->write(reinterpret_cast<const uint8_t*>(tail.c_str()), tail.length()) != tail.length()) {
      lastError_ = F("envío de fichero cortado (conexión lenta o caída): se cancela");
      tls_->stop();
      return false;
    }
  }
  Response r;
  int code = readHead(r);
  if (code > 0) readBody(r, [](const uint8_t*, size_t, void*) { return true; }, nullptr);
  return code == 200;
}

// stop() no devuelve los búferes de BearSSL en este núcleo (medido: la memoria libre caía a <1 KB al reconectar):
// hay que destruir el cliente.
void TelegramBot::release() {
  if (!tls_) return;
  tls_->stop();
  delete tls_;
  tls_ = nullptr;
}

bool TelegramBot::send(const String& text, const char* keyboard) {
  bool ok = true;
  for (uint8_t i = 0; i < nChats_; i++) ok = sendTo(chats_[i].id, text, keyboard) && ok;
  return ok;
}

bool TelegramBot::confirmUpdates() {
  JsonDocument filter, doc;
  filter["ok"] = true;  // no se lee nada más: lo que llegue después se entregará de nuevo
  return requestJson("/getUpdates?offset=" + i64(offset_) + F("&timeout=0&limit=1"), doc, filter) == 200;
}

// noinline: sus ~600 B de pila se devuelven antes de atender el mensaje (la pila del D1 Mini son 4 KB).
__attribute__((noinline)) bool TelegramBot::poll(TgUpdate& up) {
  JsonDocument filter;
  JsonObject f = filter["result"][0].to<JsonObject>();
  f["update_id"] = true;
  f["message"]["chat"]["id"] = true;
  f["message"]["message_id"] = true;
  f["message"]["text"] = true;
  f["message"]["document"]["file_id"] = true;
  f["message"]["document"]["file_name"] = true;
  f["message"]["document"]["file_size"] = true;
  f["callback_query"]["id"] = true;
  f["callback_query"]["data"] = true;
  f["callback_query"]["message"]["message_id"] = true;
  f["callback_query"]["message"]["chat"]["id"] = true;
  JsonDocument doc;
  // Solo mensajes y botones (allowed_updates=["message","callback_query"]), de uno en uno. Si una actualización
  // no se pudo leer dos veces seguidas, offset=-1 la salta (Telegram da solo la última y confirma las anteriores).
  long long off = badReads_ >= 2 ? -1 : offset_;
  int code = requestJson("/getUpdates?offset=" + i64(off) +
                             "&timeout=0&limit=1&allowed_updates=%5B%22message%22%2C%22callback_query%22%5D",
                         doc, filter);
  if (code == -5) {
    badReads_++;
    lastError_ = F("respuesta de Telegram ilegible: se salta");
  }
  if (code != 200) return false;
  badReads_ = 0;
  for (JsonObject u : doc["result"].as<JsonArray>()) {
    offset_ = (u["update_id"] | 0LL) + 1;  // confirmado: Telegram no lo vuelve a entregar
    JsonObject cb = u["callback_query"];
    up.chat = cb.isNull() ? (u["message"]["chat"]["id"] | 0LL) : (cb["message"]["chat"]["id"] | 0LL);
    int8_t who = -1;
    for (uint8_t i = 0; i < nChats_; i++)
      if (chats_[i].id == up.chat) who = int8_t(i);
    if (who < 0) {
      lastError_ = "mensaje de un chat no autorizado: " + i64(up.chat) + F(" (añádelo en Ajustes si es tuyo)");
      continue;
    }
    up.role = chats_[who].role;
    if (!cb.isNull()) {
      up.cbId = cb["id"] | "";
      up.cbData = cb["data"] | "";
      up.msgId = cb["message"]["message_id"] | 0;
    } else {
      JsonObject d = u["message"]["document"];
      if (!d.isNull()) {
        up.docId = d["file_id"] | "";
        up.docName = d["file_name"] | "";
        up.docSize = d["file_size"] | 0UL;
      } else {
        up.text = u["message"]["text"] | "";
      }
      up.userMsgId = u["message"]["message_id"] | 0;
    }
    active();
    return true;  // limit=1
  }
  return false;
}

void TelegramBot::loop(Handler handler) {
  if (!enabled()) return;
  while (qCount_ && ensureConnected()) {  // avisos pendientes primero
    if (!send(queue_[qHead_], qPanel_[qHead_] ? panel_.c_str() : "")) break;  // se reintenta en la próxima vuelta
    queue_[qHead_] = String();
    qHead_ = (qHead_ + 1) % QUEUE;
    qCount_--;
  }
  if (int32_t(millis() - nextPollMs_) < 0) return;
  nextPollMs_ = millis() + (int32_t(millis() - fastUntilMs_) < 0 ? POLL_FAST_MS : POLL_MS);
  TgUpdate up;
  if (poll(up)) handler(up);
}
