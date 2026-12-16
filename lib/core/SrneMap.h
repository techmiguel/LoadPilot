// Mapa de registros SRNE del SPI-10K-UP (Modbus RTU 9600 8N1, función 0x03). Validado en la visita del 27/11/2026:
// docs/inverters/spi_10k_up.md. C++ puro: el driver (lib/inverter/SrneDriver) lee los bloques y esto los traduce a
// InverterState, así se prueba en PC.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "InverterDriver.h"

namespace srne {

// Solo contesta preguntando al esclavo 255 (responde con la dirección 0x02: ver parseRead).
constexpr uint8_t SLAVE = 255;
constexpr uint32_t BAUD = 9600;

struct Block {
  uint16_t first, count;
};

// Lo que se lee en cada ciclo. En bloque son 4 peticiones; si el inversor no acepta un bloque, el driver lee sus
// registros de uno en uno (la visita solo probó lecturas sueltas).
constexpr Block LIVE[] = {
    {0x0100, 12},  // 0x0100 SOC · 0x0101 V bat · 0x0102 A bat · 0x0107..0x0109 FV · 0x010B estado de carga
    {0x0204, 1},   // código de fallo
    {0x0210, 1},   // estado de la máquina
    {0x0213, 16},  // red 0x0213/0x0215 · salida 0x0216/0x0218 · carga 0x021B/0x021C/0x021F · temp. 0x0220..0x0222
};
constexpr size_t N_LIVE_BLOCKS = sizeof LIVE / sizeof LIVE[0];
constexpr size_t N_SLOTS = 12 + 1 + 1 + 16;

// Registros de cada bloque que de verdad se usan (al leer de uno en uno, el resto se salta).
bool isUsed(uint16_t reg);

// Valores leídos en un ciclo. Un registro sin leer queda sin marcar y su dato sale NAN.
struct Regs {
  uint16_t v[N_SLOTS] = {};
  uint32_t ok = 0;  // bit i = v[i] es válido
  static int slot(uint16_t reg);  // -1 si no está en LIVE
  void set(uint16_t reg, uint16_t value);
  bool get(uint16_t reg, uint16_t& value) const;
};

// Registros usados en crudo para el log ("0100=99 0102=-3 … 0222=402"; "?" si no se leyó): valida en campo lo que
// falta (signo de 0x0102, temperaturas, estado 0x0210) contra la pantalla. 0x0102 y temperaturas con signo.
size_t rawText(const Regs& r, char* buf, size_t size);

// Traduce un ciclo de lectura. Devuelve false si falta lo mínimo para decidir (tensión de batería).
bool decode(const Regs& r, InverterState& s);

// Identidad: versiones 0x0014..0x0017 (÷100) y n.º de serie ASCII en el byte bajo de 0x0035..0x0048.
constexpr Block VERSIONS = {0x0014, 4};
constexpr Block SERIAL_NO = {0x0035, 20};

struct Identity {
  bool valid = false;
  uint16_t versions[4] = {};  // 820 = 8.20 (CPU1, CPU2, control, potencia)
  char serial[SERIAL_NO.count + 1] = {};
};

// vers[4] y serial[20] tal cual llegan. false si el n.º de serie no es ASCII imprimible.
bool decodeIdentity(const uint16_t* vers, const uint16_t* serial, Identity& id);

// Fila real de la visita (27/11/2026 11:08, con red y FV) para autopruebas en placa y en PC.
bool selfTest();

}  // namespace srne
