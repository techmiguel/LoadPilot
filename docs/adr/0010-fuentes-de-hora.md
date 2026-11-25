# 0010 · Fuentes de hora en cascada

Estado: aceptada · 2026-11-25

**Contexto:** no hay RTC todavía.

**Decisión:** NTP → hora del navegador al abrir la web → reloj del inversor (si existe). Sin hora válida, las condiciones horarias son falsas.

**Consecuencias:** las reglas horarias fallan de forma segura; el resto funciona con tiempo monotónico.
