// Puente USB <-> RS485 de SOLO LECTURA para sondear inversores nuevos con scripts/probe_inverter.py.
// La lógica (barrido, volcado, vigilancia) vive en el script; la placa solo transmite tramas de lectura.
// Protocolo por el USB (115200, una orden por línea):
//   B<baudios>   cambia la velocidad del inversor            -> "OK B<baudios>"
//   T<hex>       envía una trama 0x03/0x04 y espera respuesta -> "R<hex>" (vacío = nada) o "E<motivo>"
//   L<ms>        solo escucha (para husmear)                   -> "R<hex>"
// Módulo RS485: RO -> D7, DI -> D8, DE+RE -> D5 (los módulos de dirección automática dejan D5 sin conectar).
#include <Arduino.h>
#include <ESP8266WiFi.h>
#include <SoftwareSerial.h>
#include "modbus_ro.h"

constexpr uint8_t PIN_RX = 13;  // D7 <- RO
constexpr uint8_t PIN_TX = 15;  // D8 -> DI
constexpr uint8_t PIN_DE = 14;  // D5 -> DE y /RE puenteados (alto = transmitir)

SoftwareSerial link;
uint8_t rx[300];

void reply(char tag, const uint8_t* p, size_t n) {
  Serial.print(tag);
  for (size_t i = 0; i < n; i++) Serial.printf("%02X", p[i]);
  Serial.println();
}

void beginLink(uint32_t baud) {
  link.end();
  link.begin(baud, SWSERIAL_8N1, PIN_RX, PIN_TX);
  Serial.printf("OK B%u\n", unsigned(baud));
}

void transmit(const String& hex) {
  uint8_t req[8];
  if (hex.length() != 16) { Serial.println("Elongitud (solo tramas de lectura de 8 bytes)"); return; }
  for (int i = 0; i < 8; i++) req[i] = strtoul(hex.substring(2 * i, 2 * i + 2).c_str(), nullptr, 16);
  // Regla obligatoria (ADR 0002): aunque el PC mande otra cosa, aquí solo salen lecturas 0x03/0x04.
  if ((req[1] != 0x03 && req[1] != 0x04) || crc16(req, 8) != 0) { Serial.println("Erechazada: no es lectura"); return; }
  for (int k = 0; k < 512 && link.available(); k++) link.read();
  digitalWrite(PIN_DE, HIGH);
  link.write(req, sizeof req);  // SoftwareSerial escribe bloqueando: al volver ya salió el último bit
  digitalWrite(PIN_DE, LOW);
  size_t n = readFrame(link, rx, sizeof rx, 500);
  reply('R', rx, min(n, sizeof rx));
}

void setup() {
  WiFi.mode(WIFI_OFF);  // SoftwareSerial sin interrupciones del Wi-Fi
  pinMode(PIN_DE, OUTPUT);
  digitalWrite(PIN_DE, LOW);
  Serial.begin(115200);
  Serial.setTimeout(50);
  if (!modbusSelfTest()) { for (;;) { Serial.println("EFALLO autoprueba"); delay(1000); } }
  beginLink(9600);
  Serial.println("READY rs485_bridge");
}

void loop() {
  if (!Serial.available()) return;
  String line = Serial.readStringUntil('\n');
  line.trim();
  if (line.isEmpty()) return;
  char cmd = line[0];
  String arg = line.substring(1);
  if (cmd == 'B') beginLink(arg.toInt());
  else if (cmd == 'T') transmit(arg);
  else if (cmd == 'L') {  // devuelve una trama por orden (corta en 50 ms de silencio)
    size_t n = readFrame(link, rx, sizeof rx, arg.toInt(), 50);
    reply('R', rx, min(n, sizeof rx));
  }
  else Serial.println("Eorden desconocida");
}
