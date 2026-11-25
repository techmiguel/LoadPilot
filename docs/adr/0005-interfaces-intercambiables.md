# 0005 · Interfaces intercambiables

Estado: aceptada · 2026-11-25

**Contexto:** el cliente tiene otro inversor (SPI) y quizá otro transporte de relés.

**Decisión:** `InverterDriver`, `RelayLink`, `SocEstimator`, `Clock` y `Storage` son interfaces con varias implementaciones (real, simulada).

**Consecuencias:** cambiar de inversor es escribir un driver; la lógica no cambia.
