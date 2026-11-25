# 0003 · D1 Mini en casa, ESP32-S3 en producto

Estado: aceptada · 2026-11-25

**Contexto:** hay un D1 Mini funcionando con el inversor; el cliente necesitará más memoria, UART hardware y quizá BLE.

**Decisión:** desarrollar y validar en casa con el D1 Mini; el producto usará ESP32-S3. El código compila para todas las placas en la CI desde el primer día.

**Consecuencias:** lo específico de cada placa va detrás de interfaces; límites del D1 Mini en [0015](0015-limites-d1mini.md).
