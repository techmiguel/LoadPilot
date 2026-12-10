// Driver SRNE (SPI-10K-UP del cliente): Modbus RTU 9600 8N1 por el USB del inversor (CH340) o por una UART.
// SOLO LECTURA (ADR 0002). Mapa y rarezas en lib/core/SrneMap.h y docs/inverters/spi_10k_up.md.
#pragma once
#include <Arduino.h>

#include "InverterDriver.h"
#include "SrneMap.h"

class SrneDriver : public InverterDriver {
 public:
  // link: UsbSerialHost (producción) o una UART (pruebas con el simulador de la PC). Ya abierto a 9600 8N1.
  explicit SrneDriver(Stream& link, uint8_t slave = srne::SLAVE) : link_(link), slave_(slave) {}
  const char* name() const override { return "SRNE Modbus (SPI-10K-UP)"; }
  bool read(InverterState& state) override;

  // N.º de serie y versiones; se leen una vez (se reintenta cada minuto mientras falten).
  const srne::Identity& identity() const { return id_; }
  // Bytes recibidos en la última petición fallida (0 = silencio; >0 = basura).
  size_t lastRxBytes() const { return lastRx_; }
  // Bloques que el inversor acepta enteros (bit i = LIVE[i]); el resto se lee registro a registro.
  uint8_t blockMask() const { return blockOk_; }
  // Último ciclo leído, en crudo (para el log de validación en campo).
  const srne::Regs& lastRegs() const { return last_; }
  // Se llama durante las pausas entre peticiones: el ciclo completo dura segundos (registro a registro) y la web
  // tiene que seguir contestando mientras tanto.
  void setIdle(void (*idle)()) { idle_ = idle; }
  // Pausa entre peticiones (los proyectos SRNE dejan ~50 ms de silencio).
  static constexpr uint32_t GAP_MS = 50;

 private:
  int request(uint16_t reg, uint16_t qty, uint16_t* out);
  bool readBlock(const srne::Block& b, uint8_t index, srne::Regs& regs);
  bool readRange(const srne::Block& b, uint16_t* out);
  void readIdentity();

  Stream& link_;
  uint8_t slave_;
  size_t lastRx_ = 0;
  uint8_t blockOk_ = 0xFF;  // se intenta en bloque hasta que falle
  uint32_t lastIdTryMs_ = 0;
  bool idTried_ = false;
  void (*idle_)() = nullptr;
  srne::Identity id_;
  srne::Regs last_;
};
