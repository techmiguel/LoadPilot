# LoadPilot

[![CI](https://github.com/techmiguel/LoadPilot/actions/workflows/ci.yml/badge.svg)](https://github.com/techmiguel/LoadPilot/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue)](LICENSE)

**Load manager for hybrid solar inverters.** A master node reads the inverter over read-only Modbus, estimates
the battery state of charge and decides what each [SmartRele](https://github.com/techmiguel/smartRele) relay does
according to configurable rules, to stretch the battery through grid outages and make the most of solar energy.

| | |
|---|---|
| Status | v0.4 on the Wemos D1 Mini (home pilot, Sumry inverter over RS232); v0.5.0-dev on the ESP32-S3 (client, SRNE inverter over USB). See the [changelog](CHANGELOG.md) |
| Deployments | Home pilot (ECO-LV 3.6 kW, 24 V LiFePO4). Sold to a client: Bluesun SPI-10K-UP installation with four freezers |
| Masters | Wemos D1 Mini (ESP8266) for the Sumry/PowMr family; ESP32-S3 for the SRNE protocol (Bluesun SPI-10K-UP) |
| Tests | Core logic unit-tested on the host (`pio test -e native`); firmware and tools built in CI on every push |

<p align="center">
  <img src="docs/img/loadpilot_esquema.png" alt="LoadPilot overview: the master reads the inverter (read-only), decides by rules and switches SmartRele relays over ESP-NOW" width="100%">
</p>

## What it does

- **Reads the inverter, never writes to it.** Only Modbus functions `0x03`/`0x04` can be built; any other function
  is rejected in `buildRead()` ([lib/inverter/modbus_ro.h](lib/inverter/modbus_ro.h)) and a self-test checks it on
  every boot.
- **Estimates SOC without a communicating BMS.** The inverter reports 100 % at 26.2 V (~40 % real), so LoadPilot
  counts charge from the inverter current, corrects it with the resting voltage and resets to 100 % when full.
- **Rule engine per relay:** templates (e.g. essential load with rationing), on/off duty cycles for normal and
  austerity modes, SOC thresholds with hysteresis, battery cut-off and time windows without grid, a critical-SOC
  cut and a total power limit with staggered switching.
- **Grid-return guarantee:** grid presence is confirmed from two independent signals; when it changes, manual
  overrides are cleared and the rules take over again, so a load always comes back on with the grid.
- **Controls the relays over ESP-NOW**, with or without a router, every packet authenticated with the relay
  password; the SmartRele REST API stays as a fallback. The master can also update the relays' firmware over
  ESP-NOW.
- **Picks up where it left off after a restart:** it asks each relay what it is doing before giving an order, so a
  running duty cycle continues instead of starting over.
- **Works without internet.** Local web UI (status, relays, 7-day history charts, events, settings, firmware
  update) served by the master; internet only adds NTP time and a Telegram bot with remote status and OTA.
- **Fits an ESP8266:** history stored in flash blocks, TLS for Telegram with ~12 KB of free heap, boot guard
  and safe mode.

## Architecture

```
lib/core/       portable C++ (no Arduino): config, SOC estimator, rules, safety, reconciler, history, web API,
                ESP-NOW relay protocol (shared with SmartRele)
lib/sim/        simulated inverter and relays, to test the logic without hardware
lib/inverter/   Arduino drivers: SumryDriver, SrneDriver + read-only Modbus RTU
lib/relay/      SmartRele HTTP client with digest auth
lib/platform/   persistence (LittleFS), Telegram bot, boot guard, log buffer
src/app/        master firmware
src/tools/      bench tools: Modbus scanner, CSV register dump, web panel, relay tester
tools/srne_sim  SRNE inverter simulator for the PC
test/           host unit tests (Unity)
docs/           plan, architecture, decision records (adr/), inverter protocol, wiring
```

The control core is plain C++ behind swappable interfaces (`InverterDriver`, `RelayLink`), so the same logic runs
against the real inverter, the simulator and the unit tests. Design decisions are recorded as ADRs in
[docs/adr/](docs/adr/).

## Reference hardware

| Part | Model |
|---|---|
| Inverter | ECO-LV 3.6KW PLUS (Sumry/PowMr family), 24 V, 120 V output, RJ45 "RS232" port |
| Battery | WattCycle LiFePO4 24 V 100 Ah (no communicating BMS) |
| Master | Wemos D1 Mini (ESP8266) |
| Interface | MAX3232 module at 3.3 V |
| Relays | SmartRele 1.4+ (ESP-12F, ESP-NOW; REST API as fallback) |

Wiring in [docs/hardware.md](docs/hardware.md); protocol and register map in
[docs/inverters/sumry.md](docs/inverters/sumry.md).
A dedicated master board with RS232, RS485 and USB inputs (rev B, ready to order, **not built yet**) is in
[hardware/loadpilot-board/](hardware/loadpilot-board/).

<p align="center">
  <img src="docs/img/loadpilot_instalacion.png" alt="Illustration of the home pilot: hybrid inverter, LiFePO4 battery, LoadPilot master and a SmartRele switching the fridge" width="100%">
  <br><sub>Illustration of the home pilot (labels in Spanish).</sub>
</p>

The client installation uses an **ESP32-S3** master that reads a Bluesun SPI-10K-UP through the inverter's own USB
port (the ESP32-S3 acts as USB host for the CH340 inside it), SRNE Modbus at 9600 baud; see
[ADR 0023](docs/adr/0023-esp32s3-usb-host-y-simulador.md).

The two masters in service today are dev boards on perfboard:

| Home pilot: D1 Mini + MAX3232, on the ECO-LV since 26 Nov 2026 | Client: ESP32-S3 dev board + USB-A host port |
|---|---|
| ![D1 Mini master on perfboard](docs/img/home-d1mini-top.jpg) | ![ESP32-S3 master on perfboard](docs/img/client-esp32s3-top.jpg) |

## Build and flash

Copy `include/secrets.example.h` to `include/secrets.h`, fill it in and adjust `data/config.json`. Then:

```powershell
pio run -e d1mini -t uploadfs
pio run -e d1mini -t upload
```

| PlatformIO environment | Purpose |
|---|---|
| `d1mini` | Master with the real inverter (default) |
| `d1mini_ota` | Master over OTA (`LOADPILOT_OTA_PASS` in the environment) |
| `d1mini_sim` | Master with the simulated inverter |
| `tools_scanner` | Finds the Modbus baud rate and slave address |
| `tools_dump` | Dumps registers to CSV |
| `tools_panel` / `tools_panel_sim` | Stand-alone web panel (Wi-Fi `Inversor-Panel` → `http://192.168.4.1`) |
| `tools_relay` | Exercises one SmartRele from the serial console |
| `esp32s3` | ESP32-S3 master with the SRNE inverter over USB |
| `esp32s3_pcsim` / `esp32s3_sim` | ESP32-S3 master with the PC simulator, or with the simulated inverter on the board |
| `native` | Core unit tests on the host |

Web UI at `http://<master>/` (user `admin`, password `LP_ADMIN_PASS`). To try the UI without a board:
`python scripts/mock_api.py`, then open `http://localhost:8765`.

Telegram (optional): create a bot with @BotFather and set `LP_TG_TOKEN`. Message the bot; the master logs your
chat id at `http://<master>/log`; authorize it in **Settings → Connection**.

Host tests need `gcc` (on Windows, [MSYS2](https://www.msys2.org/)):

```powershell
pio test -e native
```

## Relay protocol

The ESP-NOW protocol (`lib/core/RelayProto`, `RelayEndpoint`, `Sha256`, `FwInfo`, `StaPolicy`) is edited **only
here** and copied to SmartRele with `python scripts/sync_lplink.py ../smartrele` (`--check` to compare).

## Documentation

The detailed documentation is written in Spanish, the language of the installations it was built for:
[installation and user guide](docs/GUIA.md) · [home pilot](docs/PILOTO.md) · [project plan](docs/PLAN.md) ·
[architecture](docs/ARCHITECTURE.md) · [decision records](docs/adr/) · [Sumry/PowMr protocol](docs/inverters/sumry.md) ·
[wiring](docs/hardware.md) · [changelog](CHANGELOG.md).

## License

[MIT](LICENSE).
