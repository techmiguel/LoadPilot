// Volcado de registros del inversor a CSV por el serie (fase 3). SOLO LECTURA: únicamente función 0x03.
//  1) Barrido: lee de uno en uno los rangos de SWEEP y lista los que existen       -> líneas "R,..."
//     Los valores ya salen con los bytes intercambiados (el inversor manda el byte bajo primero).
//  2) Serie temporal: relee los registros encontrados cada ROW_PERIOD_MS          -> líneas "H,..." y "T,..."
// Las líneas que empiezan por "#" son comentarios/diagnóstico.
#include <Arduino.h>
#include <SoftwareSerial.h>
#include <vector>
#include "modbus_ro.h"

constexpr uint8_t  PIN_RX = 14;  // D5 <- R1OUT del MAX3232
constexpr uint8_t  PIN_TX = 12;  // D6 -> T1IN del MAX3232
constexpr uint32_t BAUD   = 2400;
constexpr uint8_t  SLAVE  = 5;
constexpr uint8_t  FC     = 0x03;  // 0x04 no está soportado por este inversor

// Rangos documentados para PowMr: 45xx = medidas y estado, 50xx = ajustes (aquí solo se LEEN).
struct Range { uint16_t first, last; };
constexpr Range SWEEP[] = {{4500, 4620}, {5000, 5040}};
constexpr uint32_t ROW_PERIOD_MS = 5000;
constexpr uint32_t MAX_SILENT_IN_A_ROW = 20;  // corta el barrido si el inversor deja de contestar

// Tras el primer barrido pega aquí la lista que imprime para saltarte el barrido en los siguientes arranques.
// Vacía = barrer. Ahora: el bloque 45xx encontrado (los 50xx son copias de ajustes y no cambian solos).
std::vector<uint16_t> regs = {4501, 4502, 4503, 4504, 4505, 4506, 4507, 4508, 4509, 4510, 4511, 4512, 4513, 4514,
                              4515, 4516, 4517, 4518, 4519, 4520, 4521, 4522, 4523, 4524, 4525, 4526, 4527, 4528,
                              4529, 4530, 4531, 4532, 4533, 4534, 4535, 4536, 4537, 4538, 4539, 4540, 4541, 4542,
                              4543, 4544, 4545, 4546, 4547, 4548, 4549, 4550, 4551, 4552, 4553, 4554, 4555, 4556,
                              4557, 4558, 4559, 4560, 4561, 4562, 4563, 4564};

SoftwareSerial link;

// 0 = OK (val ya con los bytes en su orden real), >0 = código de excepción, -1 = sin respuesta válida (tras un reintento).
int read1(uint16_t reg, uint16_t& val) {
  int r = readRegs(link, SLAVE, FC, reg, 1, &val);
  // Solo el bloque 45xx viene con el byte bajo primero; 50xx usa el orden Modbus estándar
  // (comprobado: 5022 = 0x0050 = 80 A, igual que 4541).
  if (r == 0 && reg < 5000) val = swapBytes(val);
  return r;
}

void printRegList() {
  Serial.print("# regs = {");
  for (size_t i = 0; i < regs.size(); i++) Serial.printf("%s%u", i ? ", " : "", regs[i]);
  Serial.println("};");
}

void sweep() {
  Serial.printf("# Barrido esclavo %u, fc %02X, %u bd\n", SLAVE, FC, unsigned(BAUD));
  Serial.println("R,reg,hex,u16,s16");
  uint32_t silent = 0;
  for (const Range& range : SWEEP) {
    Serial.printf("# rango %u..%u\n", range.first, range.last);
    for (uint32_t reg = range.first; reg <= range.last; reg++) {
      uint16_t v;
      int r = read1(reg, v);
      if (r == 0) {
        Serial.printf("R,%u,0x%04X,%u,%d\n", unsigned(reg), v, v, int16_t(v));
        regs.push_back(reg);
      } else if (r == -1) {
        Serial.printf("# reg %u sin respuesta\n", unsigned(reg));
      } else if (r != 0x82) {  // 0x82 = registro inexistente, lo normal
        Serial.printf("# reg %u excepcion 0x%02X\n", unsigned(reg), r);
      }
      silent = r == -1 ? silent + 1 : 0;
      if (silent >= MAX_SILENT_IN_A_ROW) {
        Serial.println("# ABORTADO: el inversor dejo de contestar. Revisa el cable y pulsa reset.");
        return;
      }
    }
  }
  Serial.printf("# Fin del barrido: %u registros. Para saltarlo la proxima vez, pega en dump.cpp:\n", unsigned(regs.size()));
  printRegList();
}

void setup() {
  Serial.begin(115200);
  delay(3000);  // tiempo para abrir el monitor serie
  Serial.println("\n# Volcado de registros - SOLO LECTURA (0x03)");
  if (!modbusSelfTest()) {
    Serial.println("# FALLO autoprueba Modbus, detenido.");
    for (;;) delay(1000);
  }
  link.begin(BAUD, SWSERIAL_8N1, PIN_RX, PIN_TX);
  if (regs.empty()) sweep();
  if (regs.empty()) {
    Serial.println("# Ningun registro encontrado, detenido.");
    for (;;) delay(1000);
  }
  Serial.print("H,t_s");
  for (uint16_t r : regs) Serial.printf(",%u", r);
  Serial.println();
}

void loop() {
  static uint32_t lastRow = 0;
  if (lastRow && millis() - lastRow < ROW_PERIOD_MS) return;
  lastRow = millis();
  Serial.printf("T,%u", unsigned(millis() / 1000));
  for (uint16_t reg : regs) {
    uint16_t v;
    if (read1(reg, v) == 0) Serial.printf(",%u", v);
    else Serial.print(",");  // celda vacía = lectura fallida
  }
  Serial.println();
}
