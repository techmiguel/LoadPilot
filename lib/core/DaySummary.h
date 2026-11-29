// Resumen de las últimas 24 h para Telegram (ADR 0021): una minigráfica por hora de red, SOC, consumo y cada relé,
// a partir de las muestras por minuto del historial (History.h). C++ puro, probado en PC (test_history).
//
//   Últimas 24 h · de 14 h a 13 h · 1 carácter = 1 hora
//   Red      ████████▁▁██████████████ 22 h con red · 1 corte
//   SOC      ▆▆▅▅▄▃▃▃▄▅▆▇▇▇▇▇▇▇▇▇▇▇▇▇ mín 38 % · ahora 62 %
//   Consumo  ▂▂▂▃▅▃▂▂▂▂▃▄▅▃▂▂▂▂▃▃▄▅▃▂ máx 980 W · media 310 W
//   Rele 1   ██▄░░▄██████████████████ encendido 19 h
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "History.h"

struct DaySummary {
  static constexpr uint8_t H = 24;
  uint32_t from = 0;                 // inicio de la primera hora (segundos Unix)
  uint16_t n[H] = {}, grid[H] = {};  // muestras por hora y cuántas con red
  uint16_t socN[H] = {};
  uint32_t socSum[H] = {}, loadSum[H] = {};
  uint16_t relayOn[MAX_RELAYS][H] = {};
  uint16_t loadMax = 0, outages = 0;
  uint8_t socMinHalf = 255, socLastHalf = 255;
  int8_t lastGrid = -1;

  // nowEpoch: hora actual. Cuenta la hora en curso y las 23 anteriores.
  void begin(uint32_t nowEpoch);
  void add(const Sample& s);  // en orden de tiempo; las muestras sin hora real o fuera de las 24 h se ignoran
};

// Texto para un bloque <pre> de Telegram (HTML: los nombres se escapan). firstLocalHour: hora local (0–23) de la
// primera columna, para el rótulo. Devuelve los bytes escritos (trunca sin desbordar).
size_t formatDaySummary(const DaySummary& d, const char* const* names, uint8_t nRelays, uint8_t firstLocalHour,
                        char* buf, size_t size);
