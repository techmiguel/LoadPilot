// Registro de mensajes: escribe en un puerto (Serial1 = D4) y guarda los últimos N bytes en RAM para servirlos
// por la web. Con el inversor en la UART hardware, el USB ya no muestra mensajes (plan §11).
#pragma once
#include <Arduino.h>

template <size_t N>
class LogBuffer : public Print {
 public:
  explicit LogBuffer(Print& out) : out_(out) {}
  size_t write(uint8_t c) override {
    out_.write(c);
    buf_[head_] = char(c);
    head_ = (head_ + 1) % N;
    if (head_ == 0) full_ = true;
    return 1;
  }
  size_t size() const { return full_ ? N : head_; }
  // Del más antiguo al más reciente, en uno o dos trozos del propio búfer (sin copiarlo: en el D1 Mini 1 KB cuenta).
  template <class F>
  void parts(F f) const {
    if (full_) f(buf_ + head_, N - head_);
    if (head_) f(buf_, head_);
  }

 private:
  Print& out_;
  char buf_[N];
  size_t head_ = 0;
  bool full_ = false;
};
