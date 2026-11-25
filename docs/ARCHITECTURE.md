# Arquitectura de LoadPilot

Visión completa y razones en [PLAN.md §3](PLAN.md#3-arquitectura). Este documento describe **lo que existe
hoy** y se actualiza con cada fase.

## Capas y dependencias

```
src/app (firmware) ──► lib/inverter (Arduino) ──► lib/core (C++ puro)
        └────────────► lib/sim (C++ puro) ───────► lib/core
test/ (PC) ──────────► lib/sim, lib/core
```

Regla: **`lib/core` y `lib/sim` no incluyen `Arduino.h`**. Así compilan en PC (`pio test -e native`) y
en cualquier placa. La CI lo garantiza: el entorno `native` ignora `lib/inverter`.

## Piezas actuales

| Pieza | Dónde | Qué hace |
|---|---|---|
| `InverterState`, `WorkMode`, `Alarm` | `lib/core/InverterDriver.h` | Modelo común del inversor. `NAN` = dato desconocido |
| `InverterDriver` | `lib/core/InverterDriver.h` | Interfaz: `name()`, `read(state)`; si falla, `state` no se toca |
| `socLfp24()` | `lib/core/BatterySoc.h` | SOC estimado por tensión con corrección por corriente |
| `SimDriver` | `lib/sim/` | Inversor simulado con mandos (`pvW`, `loadW`, `gridOn`…) y `step(dt)` |
| `SumryDriver` | `lib/inverter/` | Lee 4501–4561 en dos bloques y traduce al modelo común |
| `modbus_ro.h` | `lib/inverter/` | Modbus RTU de solo lectura: CRC, tramas, lectura con reintentos |

## Autopruebas
Cada firmware ejecuta al arrancar `modbusSelfTest()`, `SumryDriver::selfTest()` (con una captura real),
`SimDriver::selfTest()` y `batterySocSelfTest()`. Si alguna falla, se detiene sin enviar nada al inversor.
