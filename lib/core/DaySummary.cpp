#include "DaySummary.h"

#include <stdio.h>
#include <string.h>

#include "Text.h"

#pragma GCC diagnostic ignored "-Wformat-security"
#pragma GCC diagnostic ignored "-Wformat-nonliteral"

namespace {
const char* const LEVEL[8] = {"▁", "▂", "▃", "▄", "▅", "▆", "▇", "█"};

struct Out {
  char* b;
  size_t size, n = 0;
  Out(char* buf, size_t s) : b(buf), size(s) {
    if (size) b[0] = 0;
  }
  template <typename... A>
  void f(const char* fmt, A... args) {
    if (n + 1 >= size) return;
    int k = snprintf(b + n, size - n, fmt, args...);
    if (k > 0) n += size_t(k) < size - n ? size_t(k) : size - n - 1;
  }
  void s(const char* t) { f("%s", t); }  // t en RAM
};

// Nombre de 8 columnas (relleno con espacios), escapado para HTML.
void label(Out& o, const char* name) {
  uint8_t cols = 0;
  for (const char* p = name; *p && cols < 8; p++) {
    unsigned char c = (unsigned char)*p;
    if ((c & 0xC0) == 0x80) {  // continuación UTF-8: no ocupa columna
      char t[2] = {char(c), 0};
      o.s(t);
      continue;
    }
    cols++;
    if (c == '<') o.s("&lt;");
    else if (c == '>') o.s("&gt;");
    else if (c == '&') o.s("&amp;");
    else {
      char t[2] = {char(c), 0};
      o.s(t);
    }
  }
  while (cols++ < 9) o.s(" ");
}
}  // namespace

void DaySummary::begin(uint32_t now) { *this = DaySummary(), from = now - now % 3600 - 23 * 3600UL; }

void DaySummary::add(const Sample& s) {
  if (s.t & TIME_UPTIME_FLAG || s.t < from) return;
  uint32_t h = (s.t - from) / 3600;
  if (h >= H) return;
  n[h]++;
  bool g = s.flags & 1;
  if (g) grid[h]++;
  if (lastGrid == 1 && !g) outages++;
  lastGrid = g ? 1 : 0;
  if (s.socHalf != 255) {
    socN[h]++;
    socSum[h] += s.socHalf;
    if (s.socHalf < socMinHalf) socMinHalf = s.socHalf;
    socLastHalf = s.socHalf;
  }
  uint16_t w = s.loadW > 0 ? uint16_t(s.loadW) : 0;
  loadSum[h] += w;
  if (w > loadMax) loadMax = w;
  for (uint8_t r = 0; r < MAX_RELAYS; r++)
    if (s.relaysOn & (1 << r)) relayOn[r][h]++;
}

size_t formatDaySummary(const DaySummary& d, const char* const* names, uint8_t nRelays, uint8_t first, char* buf,
                        size_t size) {
  Out o(buf, size);
  uint32_t total = 0, gridMin = 0, loadSum = 0;
  for (uint8_t h = 0; h < DaySummary::H; h++) total += d.n[h], gridMin += d.grid[h], loadSum += d.loadSum[h];
  o.f(TXT("Últimas 24 h · de %u h a %u h · 1 carácter = 1 hora\n"), unsigned(first), unsigned((first + 23) % 24));
  if (!total) {
    o.f(TXT("Aún no hay datos con hora (hace falta internet o la hora del navegador)."));
    return o.n;
  }
  label(o, "Red");
  for (uint8_t h = 0; h < DaySummary::H; h++) o.s(!d.n[h] ? "·" : d.grid[h] * 2 >= d.n[h] ? "█" : "▁");
  o.f(TXT(" %u h con red · %u %s\n"), unsigned((gridMin + 30) / 60), unsigned(d.outages), d.outages == 1 ? "corte" : "cortes");

  label(o, "SOC");
  for (uint8_t h = 0; h < DaySummary::H; h++) {
    if (!d.socN[h]) {
      o.s("·");
      continue;
    }
    uint32_t pct = d.socSum[h] / d.socN[h] / 2;  // 0..100
    o.s(LEVEL[pct >= 100 ? 7 : pct * 8 / 100]);
  }
  if (d.socMinHalf != 255) o.f(TXT(" mín %u %% · ahora %u %%"), unsigned(d.socMinHalf / 2), unsigned(d.socLastHalf / 2));
  o.s("\n");

  label(o, "Consumo");
  for (uint8_t h = 0; h < DaySummary::H; h++) {
    if (!d.n[h] || !d.loadMax) {
      o.s(d.n[h] ? "▁" : "·");
      continue;
    }
    uint32_t avg = d.loadSum[h] / d.n[h];
    uint32_t lv = avg * 8 / (uint32_t(d.loadMax) + 1);
    o.s(LEVEL[lv > 7 ? 7 : lv]);
  }
  o.f(TXT(" máx %u W · media %u W\n"), unsigned(d.loadMax), unsigned(loadSum / total));

  for (uint8_t r = 0; r < nRelays && r < MAX_RELAYS; r++) {
    label(o, names[r] ? names[r] : "?");
    uint32_t on = 0;
    for (uint8_t h = 0; h < DaySummary::H; h++) {
      on += d.relayOn[r][h];
      if (!d.n[h]) {
        o.s("·");
        continue;
      }
      uint32_t pct = d.relayOn[r][h] * 100U / d.n[h];
      o.s(pct >= 75 ? "█" : pct >= 25 ? "▄" : pct > 0 ? "▂" : "░");
    }
    o.f(TXT(" encendido %u h\n"), unsigned((on + 30) / 60));
  }
  return o.n;
}
