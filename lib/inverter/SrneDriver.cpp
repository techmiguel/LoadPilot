#include "SrneDriver.h"

#include "modbus_ro.h"

int SrneDriver::request(uint16_t reg, uint16_t qty, uint16_t* out) {
  uint32_t t0 = millis();
  do {
    if (idle_) idle_();
    delay(1);
  } while (millis() - t0 < GAP_MS);
  return readRegs(link_, slave_, 0x03, reg, qty, out, 2, &lastRx_);
}

bool SrneDriver::readBlock(const srne::Block& b, uint8_t index, srne::Regs& regs) {
  uint16_t buf[MODBUS_MAX_QTY];
  if (blockOk_ & (1 << index)) {
    if (request(b.first, b.count, buf) == 0) {
      for (uint16_t i = 0; i < b.count; i++) regs.set(b.first + i, buf[i]);
      return true;
    }
    // Excepción o silencio con el bloque: a partir de ahora, de uno en uno (si de uno en uno tampoco contesta,
    // el problema es otro y se vuelve a probar el bloque en el siguiente ciclo).
    blockOk_ &= ~(1 << index);
  }
  bool any = false;
  for (uint16_t reg = b.first; reg < b.first + b.count; reg++) {
    if (!srne::isUsed(reg)) continue;
    if (request(reg, 1, buf) == 0) {
      regs.set(reg, buf[0]);
      any = true;
    } else if (lastRx_ == 0) {
      break;  // silencio: no hay nadie al otro lado (a un registro que no existe contesta con una excepción)
    }
  }
  if (!any) blockOk_ |= 1 << index;
  return any;
}

// En bloque y, si no lo acepta, registro a registro.
bool SrneDriver::readRange(const srne::Block& b, uint16_t* out) {
  if (request(b.first, b.count, out) == 0) return true;
  for (uint16_t i = 0; i < b.count; i++)
    if (request(b.first + i, 1, out + i) != 0) return false;
  return true;
}

void SrneDriver::readIdentity() {
  uint16_t vers[srne::VERSIONS.count], serial[srne::SERIAL_NO.count];
  if (readRange(srne::VERSIONS, vers) && readRange(srne::SERIAL_NO, serial))
    srne::decodeIdentity(vers, serial, id_);
}

bool SrneDriver::read(InverterState& state) {
  if (!id_.valid && (!idTried_ || millis() - lastIdTryMs_ > 60000UL)) {
    idTried_ = true;
    lastIdTryMs_ = millis();
    readIdentity();
  }
  srne::Regs regs;
  bool any = false;
  for (uint8_t i = 0; i < srne::N_LIVE_BLOCKS; i++) {
    any |= readBlock(srne::LIVE[i], i, regs);
    if (!any && lastRx_ == 0) return false;  // sin inversor: no seguir esperando bloque tras bloque
  }
  if (!any) return false;
  last_ = regs;
  InverterState s;
  if (!srne::decode(regs, s)) return false;
  state = s;
  return true;
}
