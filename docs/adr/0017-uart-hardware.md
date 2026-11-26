# 0017 · Inversor por UART hardware y registro por web

Estado: aceptada · 2026-11-26

**Contexto:** con SoftwareSerial en D5/D6 el puerto del inversor ocupaba ~10,5 KB de RAM (de ~34 KB libres
con Wi-Fi) y depende de interrupciones por flanco que compiten con el Wi-Fi. Durante F3 la placa se colgaba al
leer; la causa real resultó ser un desbordamiento de pila (ver abajo), pero el cambio de puerto ya estaba
justificado por memoria y robustez.

**Decisión:** el inversor va por la UART0 intercambiada con `Serial.swap()`: RX = D7 (GPIO13) ← R1OUT,
TX = D8 (GPIO15) → T1IN. Los mensajes salen por `Serial1` (D4, solo TX) y se guardan los últimos 2 KB para
servirlos en `http://<maestro>/`. Las herramientas de diagnóstico usan los mismos pines.

**Consecuencias:** el USB ya no muestra mensajes del maestro (sigue sirviendo para flashear); para verlos hace
falta la web, la OTA o un adaptador en D4. D8 debe estar a nivel bajo al arrancar: lo garantiza la resistencia
de la placa (la entrada T1IN del MAX3232 no lo impide).

**Lección (desbordamiento de pila):** la pila principal del ESP8266 es de 4 KB. `decodeConfig()` reservaba
~4,5 KB en ella (una `AppConfig` y 8 `RelayConfig`), corrompía la memoria del sistema y `yield()` dejaba de
volver. En el PC la pila es enorme y las pruebas no lo detectaban. Regla: nada de estructuras grandes en la
pila; el resumen periódico muestra la pila libre (`pila libre`).
