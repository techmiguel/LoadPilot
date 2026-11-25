# LoadPilot

**Gestor de cargas para inversores híbridos solares.** Un maestro lee el inversor y decide qué hace cada
[SmartRele](https://github.com/techmiguel/smartRele) según reglas configurables, para estirar la batería
durante los apagones y aprovechar la energía solar.

> Estado: **v0.1.0 · fase F0 (cimientos)**. Lee el inversor Sumry/PowMr real; el motor de reglas, los relés,
> la web, el historial, Telegram y la OTA llegan en las fases siguientes. Ver [docs/PLAN.md](docs/PLAN.md).

## Seguridad: solo lectura
LoadPilot **nunca escribe en el inversor**: solo envía lecturas Modbus `0x03`/`0x04`. Cualquier otra función
se rechaza en `buildRead()` ([lib/inverter/modbus_ro.h](lib/inverter/modbus_ro.h)) y una autoprueba lo
comprueba en cada arranque.

## Hardware (instalación de referencia)
| Pieza | Modelo |
|---|---|
| Inversor | ECO-LV 3.6KW PLUS (familia Sumry/PowMr), 24 V, salida 120 V, puerto RJ45 "RS232" |
| Batería | WattCycle LiFePO4 24 V 100 Ah (sin BMS comunicable) |
| Maestro | Wemos D1 Mini (ESP8266); producto: ESP32-S3 |
| Interfaz | Módulo MAX3232 a 3,3 V |
| Relés | SmartRele (ESP-12F, API REST) |

Cableado en [docs/hardware.md](docs/hardware.md); protocolo y registros en
[docs/inverters/sumry.md](docs/inverters/sumry.md).

## Estructura
```
lib/core/       C++ puro: modelo común (InverterState), interfaz InverterDriver, SOC por tensión
lib/sim/        inversor simulado (C++ puro), para probar la lógica sin hardware
lib/inverter/   drivers con Arduino: SumryDriver + Modbus RTU de solo lectura
src/app/        firmware del maestro
src/tools/      herramientas: escáner Modbus, volcado CSV, panel web
test/           pruebas del núcleo en PC
docs/           plan, arquitectura, decisiones (adr/), inversores, hardware
```

## Entornos de PlatformIO
| Entorno | Para qué |
|---|---|
| `d1mini` | Maestro con el inversor real (por defecto) |
| `d1mini_sim` | Maestro con el inversor simulado |
| `tools_scanner` | Busca velocidad y esclavo Modbus |
| `tools_dump` | Vuelca registros a CSV (sesión guardada en `logs/`) |
| `tools_panel` / `tools_panel_sim` | Panel web: Wi-Fi `Inversor-Panel` → `http://192.168.4.1` |
| `native` | Pruebas del núcleo en PC |

```powershell
pio run -e d1mini -t upload; pio device monitor -e d1mini
```

Pruebas del núcleo (necesitan `gcc`; en Windows, [MSYS2](https://www.msys2.org/)). La CI de GitHub las
ejecuta en cada cambio:
```powershell
pio test -e native
```

## Documentación
- [Plan del proyecto](docs/PLAN.md) · [Arquitectura](docs/ARCHITECTURE.md) · [Decisiones](docs/adr/)
- [Inversor Sumry/PowMr](docs/inverters/sumry.md) · [Cableado](docs/hardware.md) · [Cambios](CHANGELOG.md)
