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
| `SocEstimator` | `lib/core/` | SOC combinado: conteo de carga + tensión en reposo + 100 % al llenarse (ADR 0013) |
| `RelayRules`, `Rule`, `Condition`, `Action` | `lib/core/Rules.*` | Motor de reglas: primera regla que se cumple, histéresis y confirmación por condición |
| `templates::` | `lib/core/Templates.h` | Plantillas: esencial con racionamiento, excedente solar, solo con red, horario condicionado |
| `Safety` | `lib/core/Safety.*` | Protección de batería, tiempos mínimos, arranque escalonado, límite de potencia; motivo de cada decisión |
| `RelayLink` | `lib/core/RelayLink.h` | Interfaz de transporte a relés: `apply(intención)`, `status()` |
| `Reconciler` | `lib/core/Reconciler.*` | Envía solo cambios, reintenta con espera creciente, detecta y respeta anulaciones manuales |
| `Controller` | `lib/core/Controller.h` | Une reglas → seguridad → reconciliador en cada ciclo |
| `validate()` | `lib/core/ConfigValidate.*` | Rechaza configuraciones inválidas enteras (fases < 5 min, SOC imposible…) |
| `SimDriver` | `lib/sim/` | Inversor simulado con mandos (`pvW`, `loadW`, `gridOn`…) y `step(dt)` |
| `SimRelay` | `lib/sim/` | Relés simulados: cortes de comunicación y cambios manuales |
| `SumryDriver` | `lib/inverter/` | Lee 4501–4561 en dos bloques y traduce al modelo común |
| `modbus_ro.h` | `lib/inverter/` | Modbus RTU de solo lectura: CRC, tramas, lectura con reintentos |

## Ciclo de control (núcleo, ya probado en PC)

```
SystemState ──► RelayRules (por relé) ──► Decision ──► Safety ──► Command (acción + motivo)
                                                                        │
                                              Reconciler ◄──────────────┘ ──► RelayLink.apply()
```

El firmware aún no ejecuta este ciclo: lo conecta F3, con `SmartReleHttp` (F2) como `RelayLink`.

## Pruebas en PC (`pio test -e native`)

| Suite | Qué cubre |
|---|---|
| `test_core` | SOC por tensión, inversor simulado |
| `test_soc_estimator` | Conteo, huecos, detección de llena, convergencia en reposo |
| `test_rules` | Escenario de la nevera, parpadeos de red, excedente solar sin oscilar, franjas horarias |
| `test_control` | Seguridad, reconciliador, anulación manual, apagón nocturno de 8 h completo |
| `test_config` | Validación de plantillas y configuraciones erróneas |

## Autopruebas
Cada firmware ejecuta al arrancar `modbusSelfTest()`, `SumryDriver::selfTest()` (con una captura real),
`SimDriver::selfTest()` y `batterySocSelfTest()`. Si alguna falla, se detiene sin enviar nada al inversor.
