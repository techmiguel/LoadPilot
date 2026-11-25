# 0014 · Historial de 7 días

Estado: aceptada · 2026-11-25

**Contexto:** se quiere un historial fácil de leer del sistema y de cada relé.

**Decisión:** 1 muestra/min del sistema y cada evento con su motivo; ficheros diarios en LittleFS con escritura agrupada.

**Consecuencias:** ~160–240 KB para 7 días; se pueden perder ≤ 10 min si hay un reinicio.
