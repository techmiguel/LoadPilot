# 0015 · Límites del D1 Mini

Estado: aceptada · 2026-11-25

**Contexto:** ~40 KB de RAM libre, un núcleo, sin UART hardware libre ni BLE.

**Decisión:** máximo 8 relés, 7 días de historial, Telegram solo para alertas, órdenes simples y OTA.

**Actualización (2026-11-26):** medido en placa, con Telegram conectado solo quedaban ~5 KB libres y la web y los
relés se quedaban sin memoria. En el D1 Mini: máximo **4 relés** (`LP_MAX_RELAYS=4`), registro web de 1 KB y TLS con
2 KB de recepción (MFLN). Resultado: ~12 KB libres con Telegram conectado. Reconectar en cada consulta se probó y se
descartó (4–14 s con el bucle parado y reinicios del watchdog por el cálculo del saludo TLS).

**Consecuencias:** presupuesto de memoria por servicio medido en placa; lo que no quepa espera al ESP32-S3.
