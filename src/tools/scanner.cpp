// Escáner Modbus RTU de SOLO LECTURA (fase 1): busca velocidad y esclavo del inversor.
#include <Arduino.h>
#include <SoftwareSerial.h>
#include "modbus_ro.h"

constexpr uint8_t PIN_RX = 14;  // D5 <- R1OUT del MAX3232
constexpr uint8_t PIN_TX = 12;  // D6 -> T1IN del MAX3232

constexpr uint32_t BAUDS[]  = {9600, 2400, 19200, 4800};
constexpr uint8_t  SLAVES[] = {1, 2, 4, 5, 10, 247, 3, 6, 7, 8, 9};  // prioritarios y luego el resto de 1-10
constexpr uint8_t  FCS[]    = {0x03, 0x04};
constexpr uint16_t REGS[]   = {0, 100, 0x100, 200, 4501};

constexpr uint32_t FIRST_BYTE_MS = 300;   // espera máxima al primer byte de respuesta
constexpr uint32_t LISTEN_MS     = 2000;  // escucha pasiva por velocidad antes de preguntar

SoftwareSerial link;

struct Hit { uint32_t baud; uint8_t slave, fc; uint16_t reg; bool exception; };
Hit hits[64];
size_t nHits = 0;

void printHex(const uint8_t* p, size_t n) {
  for (size_t i = 0; i < n; i++) Serial.printf("%02X ", p[i]);
}

void query(uint32_t baud, uint8_t slave, uint8_t fc, uint16_t reg) {
  uint8_t req[8];
  if (!buildRead(req, slave, fc, reg, 1)) return;  // regla obligatoria: solo lectura

  while (link.available()) link.read();
  link.write(req, sizeof req);

  uint8_t rx[64];
  size_t n = readFrame(link, rx, sizeof rx, FIRST_BYTE_MS);
  size_t shown = min(n, sizeof rx);

  Serial.printf("[%5u bd | esc %3u | fc %02X | reg %5u] TX: ", unsigned(baud), slave, fc, reg);
  printHex(req, sizeof req);
  Serial.print(" RX: ");
  if (n == 0) { Serial.println("(nada)"); return; }
  printHex(rx, shown);
  if (n > shown) Serial.printf("(+%u bytes) ", unsigned(n - shown));

  uint16_t val;
  int r = n <= sizeof rx ? parseRead(rx, n, rx[0], fc, 1, &val) : -1;
  if (n == sizeof req && memcmp(rx, req, n) == 0) {
    Serial.println(" -> ECO de mi propia trama (¿TX y RX puenteados?)");
  } else if (r >= 0) {
    Serial.printf(" -> *** CRC VALIDO *** esclavo=%u", rx[0]);
    if (r) Serial.printf(" EXCEPCION 0x%02X (%s)", r,
                         (r & 0x7F) == 1 ? "funcion no soportada" :
                         (r & 0x7F) == 2 ? "registro inexistente" : "otro");
    else Serial.printf(" valor=0x%04X (%u), con bytes invertidos %u", val, val, swapBytes(val));
    Serial.println();
    if (nHits < 64) hits[nHits++] = {baud, slave, fc, reg, r != 0};
  } else if (n >= 5 && n <= sizeof rx && crc16(rx, n) == 0) {
    Serial.println(" -> CRC valido pero formato desconocido");
  } else {
    Serial.println(" -> bytes sin CRC valido (¿velocidad incorrecta o otro protocolo?)");
  }
}

void scan() {
  nHits = 0;
  for (uint32_t baud : BAUDS) {
    link.end();
    link.begin(baud, SWSERIAL_8N1, PIN_RX, PIN_TX);
    Serial.printf("\n===== %u baudios: escucha pasiva %u ms =====\n", unsigned(baud), unsigned(LISTEN_MS));
    uint8_t rx[64];
    size_t n = readFrame(link, rx, sizeof rx, LISTEN_MS);
    if (n) { Serial.printf("Trafico espontaneo (%u bytes): ", unsigned(n)); printHex(rx, min(n, sizeof rx)); Serial.println(); }
    else Serial.println("Silencio (normal en Modbus).");

    for (uint8_t slave : SLAVES)
      for (uint8_t fc : FCS)
        for (uint16_t reg : REGS) {
          query(baud, slave, fc, reg);
          delay(30);  // pausa entre peticiones
        }
  }

  Serial.printf("\n===== RESUMEN: %u respuestas con CRC valido =====\n", unsigned(nHits));
  for (size_t i = 0; i < nHits; i++)
    Serial.printf("  %5u bd  esclavo %3u  fc %02X  reg %5u  %s\n", unsigned(hits[i].baud), hits[i].slave, hits[i].fc,
                  hits[i].reg, hits[i].exception ? "EXCEPCION" : "DATOS");
  Serial.println("Envia cualquier caracter para repetir el escaneo.");
}

void setup() {
  Serial.begin(115200);
  delay(3000);  // tiempo para abrir el monitor serie
  Serial.println("\nEscaner Modbus RTU - SOLO LECTURA (0x03/0x04)");
  if (!modbusSelfTest()) {
    Serial.println("FALLO autoprueba Modbus, detenido.");
    for (;;) delay(1000);
  }
  scan();
}

void loop() {
  if (Serial.available()) {
    while (Serial.available()) Serial.read();
    scan();
  }
}
