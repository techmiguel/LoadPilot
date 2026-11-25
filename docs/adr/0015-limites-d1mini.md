# 0015 · Límites del D1 Mini

Estado: aceptada · 2026-11-25

**Contexto:** ~40 KB de RAM libre, un núcleo, sin UART hardware libre ni BLE.

**Decisión:** máximo 8 relés, 7 días de historial, Telegram solo para alertas, órdenes simples y OTA.

**Consecuencias:** presupuesto de memoria por servicio medido en placa; lo que no quepa espera al ESP32-S3.
