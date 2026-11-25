# 0011 · Acceso remoto por Telegram

Estado: aceptada · 2026-11-25

**Contexto:** no hay IP pública (no se puede entrar a casa desde fuera); Telegram es habitual en Cuba y gasta pocos datos.

**Decisión:** bot de Telegram con lista blanca de usuarios: alertas, `/estado`, `/forzar` y OTA remota.

**Consecuencias:** el maestro sale hacia internet con TLS: hay que medir la memoria en el D1 Mini. MQTT queda para la etapa cliente.
