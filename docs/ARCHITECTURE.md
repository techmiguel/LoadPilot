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
| `RelayLink` | `lib/core/RelayLink.h` | Interfaz de transporte a relés: `apply(intención)`, `status()` (incluido "se reinició") |
| `RelayProto`, `Sha256` | `lib/core/` | Protocolo ESP-NOW v1 con HMAC-SHA256 y nonces (ADR 0019); compartido con SmartRele |
| `EspNowMaster` | `lib/core/EspNowMaster.*` | Lado maestro: descubre relés por nombre, consulta y ordena, OTA de relés por trozos |
| `RelayEndpoint` | `lib/core/RelayEndpoint.*` | Lado relé (lo usa SmartRele): responde, busca al maestro por canales, recibe y verifica firmware |
| `RelayRouter` | `lib/core/RelayRouter.h` | Cada relé por ESP-NOW si se anuncia, por HTTP si no (transición sin cortes) |
| `StaPolicy` | `lib/core/StaPolicy.*` | Reconexión al router sin romper ESP-NOW: sondeo de su canal cada minuto |
| `FwInfo` | `lib/core/FwInfo.*` | Reconoce un `.bin` por su marca LOADPILOT-FW / SMARTRELE-FW |
| `TelegramUi` | `lib/core/TelegramUi.*` | Menús con botones, roles por chat, ofertas de firmware (ADR 0021) |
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

El firmware (`src/app/main.cpp`) ya ejecuta este ciclo cada 5 s, con `SmartReleHttp` como `RelayLink`, o con
un `SimRelay` en **modo observación** (`dryRun`, por defecto): decide y lo registra sin tocar los relés.

## Firmware del maestro (F3)

| Pieza | Dónde | Qué hace |
|---|---|---|
| Configuración | `lib/core/AppConfig.h`, `ConfigCodec.*` | JSON versionado (`schema`), plantilla + valores por relé; se rechaza entera si algo es inválido |
| `persist` | `lib/platform/Persist.*` | LittleFS con escritura atómica (`.tmp` + renombrar) |
| `bootguard` | `lib/platform/BootGuard.*` | Arranques seguidos en memoria RTC; > 3 → modo seguro (solo Wi-Fi y OTA) |
| `LogBuffer` | `lib/platform/LogBuffer.h` | Mensajes a `Serial1` (D4) y últimos 2 KB en `http://<maestro>/` |
| Red | `main.cpp` | Wi-Fi propia (AP) + punto de acceso del móvil (STA), NTP con hora de Cuba, ArduinoOTA |

Ficheros en LittleFS: `/config.json` (se sube desde `data/` con `pio run -e d1mini -t uploadfs`) y `/soc.txt`
(SOC guardado cada 5 min). Credenciales en `include/secrets.h` (ignorado por Git).

**Regla de memoria:** la pila principal del ESP8266 es de 4 KB: nada grande en la pila (ADR 0017).

## Historial y API web (F4/F5)

| Pieza | Dónde | Qué hace |
|---|---|---|
| `MinuteAggregator`, `Sample` | `lib/core/History.*` | Media por minuto (20 bytes por muestra); sin hora real, marca `TIME_UPTIME_FLAG` |
| `Event` | `lib/core/History.*` | Cambio de relé con motivo y regla, red, inversor, anulación manual, batería crítica, arranque |
| `RecordRing` | `lib/core/History.*` | Anillo de registros con cabecera en un fichero (`BlockFile`); se reinicia si la cabecera no cuadra |
| `LittleFsBlockFile` | `lib/platform/` | `BlockFile` sobre LittleFS |
| `encodeStatus`, CSV | `lib/core/WebApi.*` | JSON de estado (NaN → null) y CSV de muestras y eventos |
| Rutas | `src/app/history_web.cpp` | Ver tabla de la API |

Capacidad: 10 080 muestras (7 días, ~197 KB) y 2000 eventos (~31 KB) en `/hist_samples.bin` y
`/hist_events.bin`. Se escriben por lotes cada 10 min o al llenarse el búfer (≤ 10 min de pérdida, ADR 0014).

Acceso por sesión: la página pide `LP_ADMIN_PASS` una vez (`POST /api/login`) y el maestro da una cookie aleatoria
(hasta 4 sesiones; 5 fallos seguidos bloquean 1 min). Se descartó digest: el servidor del ESP8266 solo recuerda un
nonce y las peticiones en paralelo de la página lo invalidaban. Sin contraseña configurada, solo lectura. `/update`
usa la misma sesión.

| Ruta | Respuesta |
|---|---|
| `GET /` | Página web (`src/app/web_ui.html`, incrustada al compilar por `scripts/embed_web.py`) |
| `GET /log` | Últimos 2 KB de mensajes (texto) |
| `POST /api/config` | Valida la configuración entera; si es válida la guarda y el maestro se reinicia para aplicarla |
| `POST /api/force` | `{"relay":0,"action":"on\|off\|release","minutes":120}` |
| `POST /api/time` | Hora del navegador si no hay NTP |
| `GET /api/net` | Ajustes de conexión: Wi-Fi y chats en claro; de los secretos, solo si están puestos |
| `POST /api/net` | Solo los campos que cambian; valida (`NetSettings`), guarda `/net.json` y reinicia |
| `POST /update` | Firmware desde el navegador (multipart); se rechaza si no lleva la marca de LoadPilot para la placa. `GET /update` lleva a la hoja de Ajustes |
| `GET /api/status` | Estado: inversor, SOC (combinado, tensión, inversor), relés con acción, motivo y regla |
| `GET /api/history[?last=N]` | CSV de muestras por minuto |
| `GET /api/events[?last=N]` | CSV de eventos |
| `GET /api/config` | Configuración actual (JSON, sin secretos) |

## Telegram (F6)

| Pieza | Dónde | Qué hace |
|---|---|---|
| `parseTelegram`, textos | `lib/core/TelegramText.*` | Órdenes `/estado`, `/forzar <relé> on\|off [tiempo]`, `/liberar <relé>`, `/ayuda`; textos de estado y avisos |
| `Controller::force` | `lib/core/Controller.h` | Fuerza un relé hasta 24 h por encima de las reglas; la protección de batería sigue mandando |
| `TelegramBot` | `lib/platform/TelegramBot.*` | TLS validado con la raíz Go Daddy G2 (`TelegramCa.h`), conexión persistente, consulta cada 30 s (5 s tras usarlo), botones y edición de mensajes, chats con rol, cola de 8 avisos |
| `TelegramUi` | `lib/core/TelegramUi.*` | Pantallas Inicio / Relé / Duración / Firmware y sus teclados; roles `ver`, `control`, `admin` |
| Integración | `src/app/telegram.cpp` | Menús, órdenes, firmware a LittleFS y su instalación (maestro o relés por ESP-NOW); avisos |
| `EspNowRadio` | `lib/relay/EspNowRadio.*` | Radio ESP-NOW del ESP8266 para `EspNowMaster` (cola de recepción fuera de la llamada del SDK) |

Requiere hora válida (NTP) para validar el certificado. Sin token o sin chats autorizados (Ajustes o `secrets.h`), desactivado.
Medido en placa: el saludo TLS tarda ~1,8 s y usa ~15 KB de RAM (`tools_net`).

## Pruebas en PC (`pio test -e native`)

| Suite | Qué cubre |
|---|---|
| `test_core` | SOC por tensión, inversor simulado |
| `test_soc_estimator` | Conteo, huecos, detección de llena, convergencia en reposo |
| `test_rules` | Escenario de la nevera, parpadeos de red, excedente solar sin oscilar, franjas horarias |
| `test_control` | Seguridad, reconciliador, anulación manual, apagón nocturno de 8 h completo |
| `test_config` | Validación de plantillas y configuraciones erróneas |
| `test_espnow` | SHA-256/HMAC (vectores oficiales), paquetes, marcas de firmware, descubrimiento, canales, pérdidas, repeticiones, reinicios, OTA (y sus rechazos), enrutador |
| `test_stapolicy` | Reconexión al router: sin búsqueda en bucle, sondeo del canal, intentos completos |
| `test_telegram` | Órdenes de texto, roles, botones, teclados JSON válidos, pantallas y ofertas de firmware |

## Autopruebas
Cada firmware ejecuta al arrancar `modbusSelfTest()`, `SumryDriver::selfTest()` (con una captura real),
`SimDriver::selfTest()` y `batterySocSelfTest()`. Si alguna falla, se detiene sin enviar nada al inversor.
