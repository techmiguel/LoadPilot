#include "DaySummary.h"

#include <stdio.h>
#include <string.h>

#include "Text.h"

#pragma GCC diagnostic ignored "-Wformat-security"
#pragma GCC diagnostic ignored "-Wformat-nonliteral"

namespace {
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
};

// "21 h 10 min", "45 min", "0 min"
void dur(char* out, size_t size, uint32_t minutes) {
  if (minutes < 60) snprintf(out, size, "%lu min", (unsigned long)minutes);
  else if (minutes % 60 == 0) snprintf(out, size, "%lu h", (unsigned long)(minutes / 60));
  else snprintf(out, size, "%lu h %lu min", (unsigned long)(minutes / 60), (unsigned long)(minutes % 60));
}
}  // namespace

void DaySummary::begin(uint32_t now) { *this = DaySummary(), from = now - now % 3600 - 23 * 3600UL; }

void DaySummary::add(const Sample& s) {
  if (s.t & TIME_UPTIME_FLAG || s.t < from) return;
  uint32_t h = (s.t - from) / 3600;
  if (h >= H) return;
  if (s.flags & 8) {  // inversor sin datos en ese minuto: ni luz ni corte
    unknown++;
    return;
  }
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
  o.f(TXT("📈 Últimas 24 h (de %u h a %u h)\n"), unsigned(first), unsigned((first + 23) % 24));
  if (!total) {
    o.f(TXT("Aún no hay datos del inversor en estas 24 h."));
    return o.n;
  }
  char a[24], b[24];
  dur(a, sizeof a, gridMin);
  o.f(TXT("⚡ Con luz: %s\n"), a);
  dur(a, sizeof a, total - gridMin);
  o.f(TXT("🔌 Sin luz (afectación): %s · %u %s\n"), a, unsigned(d.outages), d.outages == 1 ? "corte" : "cortes");
  o.f(TXT("🏠 Consumo: promedio %u W · máximo %u W\n"), unsigned(loadSum / total), unsigned(d.loadMax));
  if (d.socMinHalf != 255)
    o.f(TXT("🔋 Batería: mínimo %u %% · ahora %u %%\n"), unsigned(d.socMinHalf / 2), unsigned(d.socLastHalf / 2));
  for (uint8_t r = 0; r < nRelays && r < MAX_RELAYS; r++) {
    uint32_t on = 0;
    for (uint8_t h = 0; h < DaySummary::H; h++) on += d.relayOn[r][h];
    dur(a, sizeof a, on);
    dur(b, sizeof b, total - on);
    o.f(TXT("%s: encendido %s · apagado %s\n"), names[r] ? names[r] : "?", a, b);
  }
  if (d.unknown) {
    dur(a, sizeof a, d.unknown);
    o.f(TXT("❔ Sin datos del inversor: %s\n"), a);
  }
  uint32_t covered = total + d.unknown;
  if (covered + 60 < 24 * 60UL) {  // el maestro estuvo apagado o sin hora parte del tiempo
    dur(a, sizeof a, covered);
    o.f(TXT("(datos de %s de las últimas 24 h)\n"), a);
  }
  return o.n;
}
