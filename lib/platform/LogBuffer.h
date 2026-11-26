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
  String text() const {  // del más antiguo al más reciente
    String s;
    s.reserve(N);
    if (full_)
      for (size_t i = head_; i < N; i++) s += buf_[i];
    for (size_t i = 0; i < head_; i++) s += buf_[i];
    return s;
  }

 private:
  Print& out_;
  char buf_[N];
  size_t head_ = 0;
  bool full_ = false;
};
