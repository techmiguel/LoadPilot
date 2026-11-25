# 0007 · Relés por HTTP con la API actual de SmartRele

Estado: aceptada · 2026-11-25

**Contexto:** SmartRele v1.3.0 solo habla Wi-Fi, con API REST y autenticación digest.

**Decisión:** driver `SmartReleHttp` sobre la API existente; ESP-NOW en la etapa cliente.

**Consecuencias:** hay que implementar digest en el cliente HTTP del ESP8266; los relés dependen de la Wi-Fi del maestro ([0008](0008-red-ap-sta.md)).
