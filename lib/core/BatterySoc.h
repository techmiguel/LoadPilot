// SOC estimado a partir de la tensión de batería, para cuando el inversor no tiene comunicación con el BMS.
// El SOC que da el inversor Sumry (registro 4507) no sirve con LiFePO4: marca 100 % con 26,2–26,5 V.
// shortcut: la tensión de LiFePO4 es muy plana entre 20 y 90 %; esto es una estimación de ±10–15 %.
// Mejorar combinándolo con conteo de carga (plan §5); la WattCycle no tiene BMS comunicable.
#pragma once
#include <math.h>
#include <stddef.h>
#include <stdint.h>

struct SocPoint { float volts, pct; };  // tensión en reposo del banco -> SOC

// LiFePO4 24 V (8 celdas) en reposo, ajustada para que 26,2 V = 40 %, medido en la WattCycle 24 V 100 Ah.
// Ordenada de mayor a menor tensión. Recalibrar con el BMS de la batería cuando se pueda.
constexpr SocPoint LFP24_WATTCYCLE[] = {
    {27.2f, 100}, {26.8f, 90}, {26.6f, 80}, {26.5f, 70}, {26.4f, 60}, {26.3f, 50},
    {26.2f, 40},  {26.0f, 30}, {25.8f, 20}, {25.2f, 10}, {20.0f, 0}};

// currentA: + carga, - descarga. rOhm: resistencia interna aproximada del banco y cables; se usa para
// corregir la caída de tensión con carga y estimar la tensión en reposo.
inline float socFromVoltage(float volts, float currentA, const SocPoint* t, size_t n, float rOhm = 0.02f) {
  if (isnan(volts)) return NAN;
  float v = volts - (isnan(currentA) ? 0 : currentA) * rOhm;
  if (v >= t[0].volts) return t[0].pct;
  for (size_t i = 1; i < n; i++)
    if (v >= t[i].volts)
      return t[i].pct + (v - t[i].volts) * (t[i - 1].pct - t[i].pct) / (t[i - 1].volts - t[i].volts);
  return t[n - 1].pct;
}

inline float socLfp24(float volts, float currentA) {
  return socFromVoltage(volts, currentA, LFP24_WATTCYCLE, sizeof LFP24_WATTCYCLE / sizeof LFP24_WATTCYCLE[0]);
}

// Cualquier banco LiFePO4 de `cells` celdas en serie (8 = 24 V, 16 = 48 V): la misma curva por celda que la de 8S.
// La resistencia del banco crece con las celdas en serie, pero al pasar la tensión a "equivalente 8S" la caída se
// escala igual: la corrección por corriente queda en los mismos 0,02 ohm de la tabla de 8S.
inline float socLfp(float volts, float currentA, uint8_t cells) {
  if (cells == 0) return NAN;
  return socFromVoltage(volts * 8.0f / cells, currentA, LFP24_WATTCYCLE,
                        sizeof LFP24_WATTCYCLE / sizeof LFP24_WATTCYCLE[0]);
}

inline bool batterySocSelfTest() {
  auto near = [](float a, float b) { return fabsf(a - b) < 0.5f; };
  return near(socLfp24(26.2f, 0), 40) && near(socLfp24(27.5f, 0), 100) && near(socLfp24(19.0f, 0), 0) &&
         near(socLfp24(26.25f, 0), 45) &&
         near(socLfp24(26.12f, -4), 40) &&  // 4 A de descarga x 0,02 ohm = 0,08 V de caída
         isnan(socLfp24(NAN, 0)) &&
         near(socLfp(52.4f, 0, 16), 40) && near(socLfp(26.2f, 0, 8), 40) && near(socLfp(54.4f, 0, 16), 100);
}
