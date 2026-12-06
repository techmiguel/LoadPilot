// Utilidades Modbus RTU de SOLO LECTURA. Aquí solo pueden construirse peticiones 0x03 / 0x04.
#pragma once
#include <Arduino.h>

constexpr uint16_t MODBUS_MAX_QTY = 64;  // registros por petición (respuesta de 133 bytes como mucho)

inline uint16_t crc16(const uint8_t* p, size_t n) {
  uint16_t crc = 0xFFFF;
  while (n--) {
    crc ^= *p++;
    for (int i = 0; i < 8; i++) crc = (crc & 1) ? (crc >> 1) ^ 0xA001 : crc >> 1;
  }
  return crc;
}

// Rellena req[8]. Devuelve false sin construir nada si fc no es de lectura (regla obligatoria).
inline bool buildRead(uint8_t* req, uint8_t slave, uint8_t fc, uint16_t reg, uint16_t qty) {
  if (fc != 0x03 && fc != 0x04) return false;
  req[0] = slave; req[1] = fc;
  req[2] = reg >> 8; req[3] = reg;
  req[4] = qty >> 8; req[5] = qty;
  uint16_t c = crc16(req, 6);
  req[6] = c & 0xFF; req[7] = c >> 8;
  return true;
}

// Lee hasta gapMs de silencio. Devuelve los bytes recibidos en total (puede superar cap; los sobrantes se descartan).
inline size_t readFrame(Stream& s, uint8_t* buf, size_t cap, uint32_t firstByteMs,
                        uint32_t gapMs = 20, uint32_t maxFrameMs = 1000) {
  uint32_t t0 = millis(), last = 0;
  size_t n = 0;
  for (;;) {
    // Como mucho 32 bytes por vuelta: si la línea trae basura sin fin, se sigue cediendo la CPU y
    // comprobando los tiempos (sin esto, el watchdog reinicia la placa).
    for (uint8_t k = 0; k < 32 && s.available() > 0; k++) {
      int c = s.read();
      if (c < 0) break;
      uint8_t b = uint8_t(c);
      if (n < cap) buf[n] = b;
      n++;
      last = millis();
    }
    uint32_t now = millis();
    if (n == 0 && now - t0 > firstByteMs) break;
    if (n > 0 && now - last > gapMs) break;
    if (now - t0 > firstByteMs + maxFrameMs) break;
    yield();
  }
  return n;
}

// Respuesta a una lectura de qty registros: 0 = OK (out[] en orden Modbus estándar), 1..255 = código de excepción,
// -1 = nada/CRC malo/formato inesperado.
// El inversor Sumry manda excepciones no estándar: "05 03 82 .." (sin bit 0x80 en la función) y "05 84 81 ..".
// n==5 con bit alto en el byte 2 no puede ser una respuesta de datos (sería byte count >= 0x80 en 5 bytes).
// slave 255: se acepta cualquier dirección en la respuesta. El SPI-10K-UP (SRNE) solo contesta al 255 y responde
// con su dirección real (0x02); en un bus punto a punto no hay otro que pueda contestar.
inline int parseRead(const uint8_t* rx, size_t n, uint8_t slave, uint8_t fc, uint16_t qty, uint16_t* out) {
  if (n < 5 || crc16(rx, n) != 0 || (rx[0] != slave && slave != 255)) return -1;  // CRC de trama+CRC = 0 si vale
  if (rx[1] == (fc | 0x80) || (n == 5 && rx[1] == fc && (rx[2] & 0x80))) return rx[2];
  if (rx[1] != fc || rx[2] != 2 * qty || n != 5u + 2 * qty) return -1;
  for (uint16_t i = 0; i < qty; i++) out[i] = (rx[3 + 2 * i] << 8) | rx[4 + 2 * i];
  return 0;
}

// Petición + respuesta con reintentos. Mismos códigos de retorno que parseRead.
// rxBytes (opcional): bytes recibidos en el último intento (0 = silencio total; >0 sin respuesta válida = basura).
inline int readRegs(Stream& s, uint8_t slave, uint8_t fc, uint16_t reg, uint16_t qty, uint16_t* out,
                    uint8_t tries = 2, size_t* rxBytes = nullptr) {
  uint8_t req[8], rx[5 + 2 * MODBUS_MAX_QTY];
  if (qty == 0 || qty > MODBUS_MAX_QTY || !buildRead(req, slave, fc, reg, qty)) return -1;
  int r = -1;
  for (uint8_t t = 0; t < tries && r == -1; t++) {
    if (t) delay(50);
    for (int k = 0; k < 512 && s.available() > 0; k++) s.read();  // vaciar restos, con límite
    s.write(req, sizeof req);
    size_t n = readFrame(s, rx, sizeof rx, 300);
    if (rxBytes) *rxBytes = n;
    r = n <= sizeof rx ? parseRead(rx, n, slave, fc, qty, out) : -1;
  }
  return r;
}

// Este inversor (familia PowMr/Sumry) manda las palabras del bloque 45xx con el byte bajo primero.
// parseRead devuelve el orden estándar; aplicar esto encima para obtener el valor real.
inline uint16_t swapBytes(uint16_t v) { return uint16_t((v >> 8) | (v << 8)); }

// Autoprueba con el vector clásico y tramas reales capturadas del inversor. false = no fiarse del código.
inline bool modbusSelfTest() {
  const uint8_t v[] = {0x01, 0x03, 0x00, 0x00, 0x00, 0x01};
  const uint8_t ok[] = {0x05, 0x03, 0x02, 0x03, 0x00, 0x49, 0x74};
  const uint8_t e82[] = {0x05, 0x03, 0x82, 0xE1, 0x50};
  const uint8_t e81[] = {0x05, 0x84, 0x81, 0xC2, 0xA1};
  uint8_t two[9] = {0x05, 0x03, 0x04, 0x03, 0x00, 0x09, 0x01};  // 2 registros, CRC calculado abajo
  uint16_t c = crc16(two, 7);
  two[7] = c & 0xFF; two[8] = c >> 8;
  // SPI-10K-UP (27/11/2026): petición al 255 de 0x0100, contesta la dirección 0x02 con SOC 99.
  const uint8_t srneReq[] = {0xFF, 0x03, 0x01, 0x00, 0x00, 0x01, 0x90, 0x28};
  const uint8_t srneRx[] = {0x02, 0x03, 0x02, 0x00, 0x63, 0xBC, 0x6D};
  uint8_t req[8];
  uint16_t val = 0, pair[2] = {};
  bool srneOk = buildRead(req, 0xFF, 0x03, 0x0100, 1) && memcmp(req, srneReq, 8) == 0 &&
                parseRead(srneRx, sizeof srneRx, 0xFF, 0x03, 1, &val) == 0 && val == 99 &&
                parseRead(srneRx, sizeof srneRx, 0x01, 0x03, 1, &val) == -1;
  return srneOk && crc16(v, sizeof v) == 0x0A84 &&
         !buildRead(req, 1, 0x06, 0, 1) && !buildRead(req, 1, 0x10, 0, 1) &&
         parseRead(ok, sizeof ok, 5, 0x03, 1, &val) == 0 && val == 0x0300 && swapBytes(val) == 3 &&
         parseRead(e82, sizeof e82, 5, 0x03, 1, &val) == 0x82 &&
         parseRead(e81, sizeof e81, 5, 0x04, 1, &val) == 0x81 &&
         parseRead(ok, sizeof ok, 1, 0x03, 1, &val) == -1 &&
         parseRead(ok, sizeof ok, 5, 0x03, 2, pair) == -1 &&
         parseRead(two, sizeof two, 5, 0x03, 2, pair) == 0 && pair[0] == 0x0300 && pair[1] == 0x0901;
}
