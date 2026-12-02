# LoadPilot

[![CI](https://github.com/techmiguel/LoadPilot/actions/workflows/ci.yml/badge.svg)](https://github.com/techmiguel/LoadPilot/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue)](LICENSE)

*Load manager for hybrid solar inverters: an ESP8266/ESP32 master reads the inverter over read-only Modbus,
estimates battery state of charge and switches relays (ESP-NOW, Wi-Fi fallback) by configurable rules to stretch the battery
through grid outages. Documentation in Spanish.*

**Gestor de cargas para inversores híbridos solares.** Un maestro lee el inversor y decide qué hace cada
[SmartRele](https://github.com/techmiguel/smartRele) según reglas configurables, para estirar la batería
durante los apagones y aprovechar la energía solar.

> Estado: **v0.3.6 · fase F7 (piloto en casa)**. Lee el inversor, estima el SOC, decide con reglas y controla
> SmartRele por ESP-NOW (sin depender del router; HTTP de respaldo); web local, historial de 7 días, Telegram con
> panel fijo, roles y OTA del maestro y de los relés. Ver [docs/PLAN.md](docs/PLAN.md) y
> [docs/PILOTO.md](docs/PILOTO.md).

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
| Relés | SmartRele 1.4+ (ESP-12F, ESP-NOW; API REST de respaldo) |

Cableado en [docs/hardware.md](docs/hardware.md); protocolo y registros en
[docs/inverters/sumry.md](docs/inverters/sumry.md).

## Estructura
```
lib/core/       C++ puro: modelo, reglas, SOC, protocolo ESP-NOW (compartido con SmartRele), textos de Telegram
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
| `d1mini_ota` | Maestro por OTA (`LOADPILOT_OTA_PASS` en el entorno = `LP_OTA_PASS`) |
| `d1mini_sim` | Maestro con el inversor simulado |
| `tools_scanner` | Busca velocidad y esclavo Modbus |
| `tools_dump` | Vuelca registros a CSV (sesión guardada en `logs/`) |
| `tools_panel` / `tools_panel_sim` | Panel web: Wi-Fi `Inversor-Panel` → `http://192.168.4.1` |
| `tools_relay` | Prueba un SmartRele: estado cada 10 s; conmuta solo con órdenes por serie |
| `native` | Pruebas del núcleo en PC |

Primera vez: copia `include/secrets.example.h` a `include/secrets.h` y rellénalo; ajusta `data/config.json`.

Telegram (opcional): crea un bot con @BotFather y pon su token en `LP_TG_TOKEN`. Escribe al bot desde tu
cuenta: el maestro registra tu id de chat en `http://<maestro>/log` ("chat no autorizado: …"); ponlo en la web,
**Ajustes → Conexión** (o en `LP_TG_CHATS` y vuelve a flashear).
```powershell
pio run -e d1mini -t uploadfs
```
```powershell
pio run -e d1mini -t upload
```
Los mensajes del maestro se leen en `http://<maestro>/` (el USB ya no los muestra, ver [cableado](docs/hardware.md)).
Web del maestro en `http://<maestro>/` (usuario `admin`, contraseña `LP_ADMIN_PASS`): estado, relés, gráfica, eventos y
configuración. Para probar la web sin placa: `python scripts/mock_api.py` y abre `http://localhost:8765`.

Pruebas del núcleo (necesitan `gcc`; en Windows, [MSYS2](https://www.msys2.org/)). La CI de GitHub las
ejecuta en cada cambio:
```powershell
pio test -e native
```

## Protocolo con SmartRele
El protocolo ESP-NOW (`lib/core/RelayProto`, `RelayEndpoint`, `Sha256`, `FwInfo`, `StaPolicy`) se edita **solo aquí**
y se copia a SmartRele con `python scripts/sync_lplink.py ../smartrele` (`--check` para comparar). SmartRele comprueba
en sus pruebas que su copia no se tocó.

## Documentación
- [Guía de instalación y uso](docs/GUIA.md) · [Piloto en casa](docs/PILOTO.md)
- [Plan del proyecto](docs/PLAN.md) · [Arquitectura](docs/ARCHITECTURE.md) · [Decisiones](docs/adr/)
- [Inversor Sumry/PowMr](docs/inverters/sumry.md) · [Cableado](docs/hardware.md) · [Cambios](CHANGELOG.md)

## Licencia
[MIT](LICENSE).
