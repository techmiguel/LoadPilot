# 0015 · Límites del D1 Mini

Estado: aceptada · 2026-11-25

**Contexto:** ~40 KB de RAM libre, un núcleo, sin UART hardware libre ni BLE.

**Decisión:** máximo 8 relés, 7 días de historial, Telegram solo para alertas, órdenes simples y OTA.

**Actualización (2026-11-26):** medido en placa, con Telegram conectado solo quedaban ~5 KB libres y la web y los
relés se quedaban sin memoria. En el D1 Mini: máximo **4 relés** (`LP_MAX_RELAYS=4`), registro web de 1 KB y TLS con
2 KB de recepción (MFLN). Resultado: ~12 KB libres con Telegram conectado. Reconectar en cada consulta se probó y se
descartó (4–14 s con el bucle parado y reinicios del watchdog por el cálculo del saludo TLS).

**Consecuencias:** presupuesto de memoria por servicio medido en placa; lo que no quepa espera al ESP32-S3.

**Actualización (2026-11-29, 0.3.1):** con ESP-NOW (ADR 0019) la 0.3.0 no cabía: tras abrir la conexión con Telegram
quedaban ~4,5 KB libres incluso en modo seguro, y en modo normal el maestro se reiniciaba por el watchdog. Medido en
placa: el primer saludo TLS gasta ~19,5 KB y una reconexión con la sesión reanudada ~6,5 KB. Desde la 0.3.1:
máximo **2 relés** en el D1 Mini (`LP_MAX_RELAYS=2`, la casa tiene 1–2), textos fijos y tablas en flash (`TXT`,
`F`, `FLASH_TABLE`), cola ESP-NOW de 2 huecos, respuestas de Telegram leídas sin copiarlas y, sobre todo, **Telegram
no conecta si no hay 23 KB libres (10 KB al reconectar)**: sin memoria se queda sin Telegram, no sin control.

**Actualización (2026-12-17):** con la web abierta quedaban 18,4–19,8 KB libres (medido en placa), por debajo de los
23 KB: Telegram no llegaba a conectar. Se recuperan 6,6 KB de RAM fija pasando a flash los textos del registro, la web
y los errores. Se probó también `PIO_FRAMEWORK_ARDUINO_MMU_CACHE16_IRAM48_SECHEAP_SHARED` (búferes TLS en la RAM de
instrucciones, ~3 KB menos): no hace falta, y deja la caché de flash a la mitad y cada acceso a esos búferes pasa por
una excepción. Descartado. Los teclados de Telegram (~730 B) van en el montón: en la pila de 4 KB, "Últimas 24 h"
reiniciaba el maestro. Con eso solo quedaban 64 B de pila (medido en placa), así que además cada mensaje se atiende
cuando `poll()` ya ha devuelto la suya (~600 B).

