# 0004 · Núcleo en C++ puro

Estado: aceptada · 2026-11-25

**Contexto:** la lógica (reglas, SOC, seguridad) es lo más valioso y lo más propenso a fallos sutiles.

**Decisión:** `lib/core` y `lib/sim` no incluyen `Arduino.h` y se prueban en PC con `pio test -e native`.

**Consecuencias:** el núcleo recibe el tiempo y los datos como parámetros; la CI ejecuta las pruebas en Linux.
