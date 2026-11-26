# Inversor Sumry / PowMr (ECO-LV 3.6KW PLUS)

## Protocolo (confirmado con el escáner)
- **Modbus RTU sobre RS232**, 2400 baudios, 8N1, **esclavo 5**.
- Solo admite **0x03** (leer holding registers). 0x04 responde excepción `0x81` (función no soportada).
- **Excepciones no estándar:** `05 03 82 …` (sin el bit 0x80 en la función) para registro inexistente;
  `05 84 81 …` para función no soportada.
- **Orden de bytes:** el bloque **45xx** llega con el **byte bajo primero** (`03 00` = 3). El bloque
  **50xx** usa el orden Modbus estándar (5022 = `00 50` = 80 A, igual que 4541).
- Lectura en bloque verificada: 4501 × 45 y 4546 × 16 → ~810 ms las dos.

Fuentes: [leodesigner/powmr_comm](https://github.com/leodesigner/powmr_comm) y
[odya/esphome-powmr-hybrid-inverter](https://github.com/odya/esphome-powmr-hybrid-inverter/blob/main/docs/registers-map.md).

## Mapa de registros (bloque 45xx, solo lectura)

Estado: ✅ confirmado con la pantalla o por coherencia · ⚠️ sin validar · ❓ desconocido.

| Reg | Significado | Escala | Estado | Observado (en batería, apagón) |
|---|---|---|---|---|
| 4501 | Modo de trabajo (crudo) | — | ⚠️ | 3 en batería; faltan los demás modos |
| 4502 | Tensión de red | ÷10 V | ⚠️ | 0 (apagón) |
| 4503 | Frecuencia de red | ÷10 Hz | ⚠️ | 0 (apagón) |
| 4504 | Tensión FV | ÷10 V | ⚠️ | 0 de día (¿paneles conectados?) |
| 4505 | ¿Potencia FV? / ¿indicador de carga? | — | ⚠️ | Siempre 1: probablemente un indicador |
| 4506 | Tensión de batería | ÷10 V | ✅ | 264–265 = 26,4–26,5 V |
| 4507 | SOC del inversor | % | ✅ (no fiable) | 100 con 26,2 V: **no usar con LiFePO4** |
| 4508 | Corriente de carga | A (enteros) | ✅ | 0 |
| 4509 | Corriente de descarga | A (enteros) | ✅ | 3–6, coherente con el consumo |
| 4510 | Tensión de salida | ÷10 V | ✅ | 1198–1203 |
| 4511 | Frecuencia de salida | ÷10 Hz | ✅ | 599–600 |
| 4512 | Potencia aparente de salida | VA | ⚠️ | 107–168 (siempre > 4513) |
| 4513 | Potencia activa de salida | W | ⚠️ | 65–104 |
| 4514 | Carga | % | ✅ | 3 = 108 VA / 3600 |
| 4516 | Bits (0x100 ¿sobrecarga?) | — | ⚠️ | 0 |
| 4521, 4522 | Potencia nominal | W | ✅ | 3600 |
| 4523 | Tensión nominal de salida | V | ✅ | 120 |
| 4530 | Código de fallo | — | ⚠️ | 0 |
| 4535 | Bits de ajustes | — | ❓ | 0x0164 |
| 4536 | Prioridad de fuente del cargador | — | ⚠️ | 1 |
| 4537 | Prioridad de fuente de salida | — | ⚠️ | 1 |
| 4540 | Frecuencia de salida configurada | 0=50, 1=60 | ✅ | 1 |
| 4541 | Corriente máxima de carga | A | ✅ | 80 |
| 4542 | Tensión de salida configurada | V | ✅ | 120 |
| 4543 | Corriente máxima de carga desde red | A | ✅ | 30 |
| 4544 | Volver a red (SBU) | ÷10 V | ✅ | 230 = 23,0 V |
| 4545 | Volver a batería (SBU) | ÷10 V | ✅ | 270 = 27,0 V |
| 4546 | Tensión de carga máxima (bulk) | ÷10 V | ✅ | 292 = 29,2 V (8 × 3,65) |
| 4547 | Tensión de flotación | ÷10 V | ✅ | 286 = 28,6 V |
| 4548 | Corte por baja tensión | ÷10 V | ✅ | 200 = 20,0 V |
| 4549–4552 | Ecualización: tensión, tiempo, tiempo máx., intervalo | — | ⚠️ | 292, 60, 120, 30 |
| 4553 | Bits de estado (0x200/0x2000 ¿red activa?) | — | ❓ | 0x0441 (sin red) |
| 4554 | Bits de estado (0x1 = en batería; 0x100/0x8000 ¿red activa?) | — | ✅ bit 0 | 0x0007 (sin red) |
| 4555 | ¿Estado del cargador? | — | ❓ | 10 (la doc dice 0–2) |
| 4557 | Temperatura | °C | ⚠️ | 35–39 |

Registros 4517–4520, 4524–4529, 4531–4534, 4556, 4558–4564: existen, significado desconocido.

## Cómo detecta LoadPilot la red

`SystemState::gridPresent()` = tensión de red (4502) > 80 V **o** bit de "red activa" (4553 & 0x2200 o
4554 & 0x8100, según odya). El bit solo cuenta si la batería no se está descargando, para que un bit mal
interpretado no deje un relé encendido durante un apagón. Con apagón se han leído 4553 = 0x0441 y 4554 = 0x0007
(ningún bit de red). **Pendiente de validar con red** (ver [PILOTO.md](../PILOTO.md), V1–V3): el maestro registra
cada cambio de estas palabras y avisa por Telegram de los cambios de modo.

## Bloque 50xx (ajustes)
5001–5038 existen y reflejan los ajustes de 4535–4552 en orden estándar. **Son los registros que la
aplicación oficial escribe con la función 0x06: LoadPilot nunca los escribe.**

## Pendiente de validar
Ver [PLAN.md §12](../PLAN.md#12-pendientes-de-validar-se-asume-lo-actual-y-se-ajusta-después).
