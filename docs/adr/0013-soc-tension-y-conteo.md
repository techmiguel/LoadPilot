# 0013 · SOC por tensión + conteo de carga

Estado: aceptada · 2026-11-25

**Contexto:** el SOC del inversor marca 100 % con 26,2 V (~40 % real); la batería no tiene BMS comunicable.

**Decisión:** `SocEstimator` combinado: conteo de carga con la corriente del inversor, corregido por tensión en reposo y forzado a 100 % al llenarse. Reglas con histéresis amplia.

**Consecuencias:** precisión limitada (corriente en amperios enteros); se calibra con el historial.
