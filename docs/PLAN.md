# LoadPilot · Plan del proyecto

> Gestor de cargas para inversores híbridos solares. Un maestro lee el inversor y decide qué hace cada
> SmartRele según reglas configurables, para estirar la batería durante los apagones y aprovechar la FV.

Estado: **v1** · 25/11/2026 · Alcance: **instalación de casa (referencia)** · Fase actual: **F7 (piloto en casa)** · estado al 26/11/2026.

---

## 1. Objetivo y alcance

**Objetivo de esta etapa:** un producto funcional en casa que sirva de **arquitectura de referencia**.
Lo que se construya aquí (núcleo, interfaces, pruebas, infraestructura) se reutiliza tal cual para el
primer cliente; allí solo cambian la plataforma (ESP32-S3), el driver del inversor (SPI) y el transporte
de relés (ESP-NOW, si procede).

### Dentro del alcance (v1, casa)
- Lectura continua del inversor Sumry/PowMr (ECO-LV 3.6KW PLUS) por RS232, solo lectura.
- Estimación de SOC propia (el SOC del inversor no sirve con LiFePO4).
- Motor de reglas con plantillas y valores configurables, histéresis y protecciones.
- Control de SmartRele por HTTP con su API actual (1 relé en casa, diseño para N).
- Web local de estado, configuración e historial.
- Bot de Telegram: alertas, estado y forzado temporal de relés.
- Historial de 7 días (sistema y relés, con motivo de cada cambio).
- Actualización de firmware sin cables (OTA): en la red local y a distancia por Telegram, con modo seguro.
- Infraestructura: Git/GitHub, CI, pruebas en PC, documentación de decisiones, versiones.

### Fuera del alcance (etapa cliente)
- ESP32-S3 como maestro de producción, driver SPI, MQTT/panel remoto, varios clientes, RTC físico, medidor de
  corriente externo. (ESP-NOW, el emparejamiento por nombre y los cambios de firmware en SmartRele se adelantaron
  a casa: ver F7b.)

---

## 2. Decisiones tomadas

| # | Decisión | Motivo |
|---|---|---|
| D1 | Nombre **LoadPilot** | Corto, en inglés, explica la función |
| D2 | **Solo lectura** en el inversor: únicamente Modbus 0x03/0x04 | Inversor en uso con LiFePO4; ningún riesgo de reconfigurarlo |
| D3 | Maestro de casa: **D1 Mini (ESP8266)**; producto: **ESP32-S3**. El código compila para ambos siempre | Probar ya con lo que hay sin hipotecar el producto |
| D4 | **Núcleo en C++ puro** (sin `Arduino.h`), probado en PC | Es lo reutilizable y lo que más fallos puede tener |
| D5 | Interfaces intercambiables: `InverterDriver`, `RelayLink`, `SocEstimator`, `Clock`, `Storage` | Cambiar de inversor/transporte/plataforma sin tocar la lógica |
| D6 | El maestro envía **intenciones** (encender / apagar / rutina X/Y) y **el relé las ejecuta** con sus temporizadores | Si el maestro se cae, el relé sigue con la última orden |
| D7 | Relés por **HTTP con la API actual de SmartRele**; ESP-NOW más adelante | Funciona hoy sin tocar el firmware del relé |
| D7b | Relés por **ESP-NOW** con respaldo HTTP (0.3.0, ADR 0019) | El control no depende de ningún router ni punto de acceso |
| D8 | Red: el maestro crea **su propia Wi-Fi** para los relés y se conecta **al punto de acceso del móvil** para internet | El control local no depende del móvil; internet es un extra |
| D9 | **Todo funciona sin internet.** Internet solo añade Telegram y hora NTP | Internet en Cuba es intermitente |
| D10 | Hora: NTP → navegador al abrir la web → reloj del inversor si existe. Sin hora válida, las reglas horarias no se cumplen | No hay RTC de momento |
| D11 | Acceso remoto por **Telegram**, solo usuarios autorizados | No hay IP pública; el maestro sale hacia fuera; pocos datos |
| D12 | **Anulación manual temporal**: si alguien cambia un relé a mano, el maestro lo respeta un tiempo configurable y luego retoma | Convivencia con la web del propio relé |
| D13 | SOC = **tensión + conteo de carga**, recalibrado al llenarse la batería; reglas con histéresis amplia | La batería no tiene BMS comunicable; el SOC del inversor es falso |
| D14 | Historial: 1 muestra/min del sistema + cada cambio de relé con su motivo, 7 días | Fácil de leer y cabe en el D1 Mini |
| D15 | Límites aceptados del D1 Mini: ≤ 8 relés, 7 días de historial, Telegram solo alertas/órdenes simples | Memoria (~40 KB libres) |
| D16 | **OTA** local (PlatformIO y web) y remota (fichero enviado al bot de Telegram), con contraseña, verificación y **modo seguro** si el firmware nuevo no arranca bien | Actualizar sin abrir la caja ni ir a la casa; el ESP8266 no tiene vuelta atrás automática |

Cada decisión tendrá una nota corta en `docs/adr/` (contexto, decisión, consecuencias).

---

## 3. Arquitectura

### 3.1 Capas

```
┌──────────────────────────────────────────────────────────────────┐
│ App           main: crea las piezas, las conecta y reparte el tiempo │
├──────────────────────────────────────────────────────────────────┤
│ Servicios     web local + API · Telegram · historial · configuración │
├──────────────────────────────────────────────────────────────────┤
│ Núcleo        modelo · SOC · motor de reglas · seguridad · decisiones │  C++ puro,
│               formato de historial · validación de configuración      │  probado en PC
├──────────────────────────────────────────────────────────────────┤
│ Drivers       InverterDriver (Sumry, Sim, SPI*) · RelayLink (SmartRele │
│               HTTP, Sim, ESP-NOW*) · Clock · Storage                  │
├──────────────────────────────────────────────────────────────────┤
│ Plataforma    ESP8266 (casa) │ ESP32-S3 (cliente*)                     │
└──────────────────────────────────────────────────────────────────┘
                                                    * etapa cliente
```

Regla de dependencias: cada capa solo usa las de abajo. **El núcleo no conoce Arduino, Wi-Fi ni HTTP**:
recibe datos y devuelve decisiones.

### 3.2 Ciclo de control (cada ~5 s)

```
InverterDriver.read() ──► InverterState
                              │
SocEstimator.update() ◄───────┤
                              ▼
                        SystemState  (inversor + SOC + hora + estado de relés)
                              │
                   RuleEngine.evaluate()  ──► intención deseada por relé + motivo
                              │
                   SafetyLayer.apply()    ──► protección global, mínimos, escalonado
                              │
                   Reconciler: deseado vs real ──► RelayLink.apply(intención)  (solo si cambia)
                              │
                   History.record() · Notifier (Telegram) · Web
```

Puntos clave:
- **Solo se envía una orden cuando la intención cambia.** Reenviar una rutina la reinicia en fase ON.
- **El reconciliador** consulta el estado real del relé y reintenta. Si el relé cambió y el maestro no lo
  ordenó, es una anulación manual (D12).
- **Cada decisión lleva su motivo** ("regla 2: sin red y SOC < 40 %"), que se guarda y se muestra.

### 3.3 Estructura del repositorio

```
LoadPilot/
├── platformio.ini            entornos: d1mini, d1mini_sim, esp32s3*, native, tools_scanner, tools_dump, tools_panel
├── lib/
│   ├── core/                 C++ puro: InverterDriver (modelo + interfaz), soc, rules, safety, reconciler…
│   ├── sim/                  C++ puro: SimDriver (y en F1 el simulador de escenarios, SimRelay)
│   ├── inverter/             drivers con Arduino: SumryDriver, modbus_ro
│   ├── relay/                RelayLink, SmartReleHttp, SimRelay
│   ├── platform/             Clock, Storage, red (implementaciones ESP8266 / ESP32)
│   └── services/             web, telegram, history_store, config_store
├── src/
│   ├── app/main.cpp          firmware del maestro
│   └── tools/                scanner.cpp, dump.cpp, panel.cpp (diagnóstico, ya existen)
├── test/                     pruebas del núcleo en PC (Unity, entorno native)
├── docs/
│   ├── PLAN.md               este documento
│   ├── ARCHITECTURE.md       capas, interfaces, ciclo de control
│   ├── adr/                  decisiones (D1…D15 y siguientes)
│   ├── inverters/sumry.md    mapa de registros validado / pendiente
│   └── hardware.md           cableado RJ45 ↔ MAX3232 ↔ placa
├── .github/workflows/ci.yml  compila todos los entornos + pruebas native
├── CHANGELOG.md
└── README.md
```

---

## 4. Motor de reglas

### 4.1 Modelo
Cada relé tiene una **lista ordenada de reglas**; **manda la primera cuya condición se cumple**. Si
ninguna se cumple, se aplica la acción por defecto del relé.

**Condiciones** (combinables con Y):

| Variable | Ejemplo |
|---|---|
| Hay red | `red = sí` |
| SOC estimado | `SOC < 40 %` |
| Tensión de batería | `Vbat < 25,0 V` |
| Potencia FV | `FV > 500 W` |
| Excedente FV (FV − consumo) | `excedente > 800 W` |
| Consumo total | `consumo > 2500 W` |
| Franja horaria | `19:00–23:00` (falsa si no hay hora válida) |
| Modo / alarmas del inversor | `alarma de sobrecarga` |

Cada condición numérica lleva **histéresis** (por ejemplo, entra con `< 40 %` y sale con `> 45 %`) y
**tiempo de confirmación** (debe cumplirse durante N segundos), para que una oscilación no haga
saltar las reglas.

**Acciones:** `ENCENDER`, `APAGAR`, `RUTINA(on, off)`, `ENCENDER durante máx. T y luego apagar`.

### 4.2 Plantillas (valores configurables)

| Plantilla | Ejemplo | Comportamiento |
|---|---|---|
| Esencial con racionamiento | Nevera | Con red: encendido. Sin red: rutina A (1 h/3 h); si SOC < S1: rutina B (1 h/5 h) |
| Excedente solar | Bomba, calentador | Encendido si excedente > X W y SOC > Y %, mínimo Z min |
| Solo con red | Horno, lavadora | Encendido solo con red |
| Horario condicionado | Luces de patio | Encendido en la franja si SOC > X % |
| Siempre / nunca | Pruebas | Fijo |

Una plantilla genera una lista de reglas normal. El **modo avanzado** permite editar esa lista
directamente.

### 4.3 Capa de seguridad (por encima de las reglas)
- **Protección de batería:** SOC < crítico → apaga todo lo marcado como no esencial.
- **Tiempos mínimos** de encendido y apagado por relé (compresores ≥ 3–5 min apagados).
- **Arranque escalonado:** al volver la red o al arrancar el maestro, un relé cada N segundos.
- **Límite de potencia:** con potencia nominal configurada por relé, no encender si se supera el máximo.
- **Pérdida del inversor** (sin lectura durante T): mantener las intenciones actuales, alertar y no
  tomar decisiones nuevas basadas en datos viejos.
- **Pérdida de un relé:** reintentos con espera creciente, alerta y marcado en la web.
- **Desgaste del relé:** fases de rutina de 5 min como mínimo (el relé Omron aguanta 50–100 mil maniobras).

---

## 5. SOC sin BMS
- `SocEstimator` es una interfaz con implementaciones `InverterSoc` (descartada aquí), `VoltageSoc`
  (ya existe en `BatterySoc.h`) y `CoulombSoc`.
- **Combinada (casa):** contar la carga con la corriente del inversor (resolución de 1 A) y corregir hacia
  la estimación por tensión solo en reposo (corriente baja durante minutos). Al llegar a llena (tensión
  de absorción y corriente baja), forzar 100 %.
- Se guarda en flash cada pocos minutos para sobrevivir a reinicios.
- La web muestra SOC del inversor, SOC por tensión y SOC combinado, para calibrar.
- Pendiente: corregir el comentario de `BatterySoc.h` (la WattCycle **no** tiene Bluetooth).

---

## 6. Red, relés y remoto
- **Wi-Fi del maestro (AP+STA):** red propia con contraseña para los relés + cliente del punto de acceso
  del móvil. Las dos comparten canal: si el móvil cambia de canal, los relés se reconectan solos.
- **SmartRele por HTTP:** `GET /api/status`, `POST /api/relay`, `POST /api/cycle`, `DELETE /api/cycle`, con
  autenticación digest (el cliente HTTP del ESP8266 no la trae: implementarla con `MD5Builder`).
- **Telegram:** lista blanca de usuarios; comandos `/estado`, `/forzar <relé> on|off <tiempo>`,
  `/reglas`; alertas de apagón, vuelta de la red, SOC bajo, inversor o relé sin respuesta y fallo del
  inversor. Una sola conexión TLS a la vez, con su consumo de memoria medido.
- **Hora:** NTP; si falla, el navegador la envía al abrir la web; si el inversor tiene reloj, como respaldo.

---

## 6b. Actualizaciones de firmware (OTA)

**Vías de actualización:**

| Vía | Desde dónde | Cómo |
|---|---|---|
| ArduinoOTA | PC en la misma red (punto de acceso del móvil o red del maestro) | `pio run -e d1mini_ota -t upload`, como ya hace SmartRele |
| Web local | Móvil o PC conectado al maestro | Página *Ajustes → Actualizar firmware*, subiendo el `.bin` |
| Telegram | Desde cualquier sitio | Enviar el `.bin` al bot y confirmar con `/actualizar` ; el maestro lo descarga por HTTPS y lo instala |

**Protecciones:**
- Todas las vías piden la contraseña de administrador (Telegram: lista blanca + confirmación explícita).
- El firmware se escribe en la mitad libre de la flash y solo se activa si su suma de comprobación es
  correcta; un corte a medias deja el firmware anterior intacto.
- Se rechaza una imagen que no sea de LoadPilot para esa placa (cabecera con nombre, placa y versión).
- **Modo seguro:** contador de arranques en flash. Si el firmware se reinicia 3 veces seguidas antes de
  pasar sus autopruebas y 2 min de funcionamiento normal, arranca en modo seguro: sin reglas, sin tocar
  los relés (siguen con su última intención, D6), solo web, OTA y Telegram, para poder instalar otro.
- Durante la actualización se pausa el control; los relés siguen ejecutando su intención.
- La configuración, el SOC y el historial viven en LittleFS y no se tocan al actualizar; si el esquema
  cambia, el firmware nuevo los migra (§8).

**Flash del D1 Mini (4 MB):** reparto `eagle.flash.4m2m.ld`: ~1 MB de firmware + ~1 MB para la imagen
nueva + 2 MB de LittleFS (historial y configuración). La CI falla si el firmware supera el tamaño que
permite OTA.

**Etapa cliente:** el ESP32-S3 sí tiene vuelta atrás automática si el firmware nuevo no se confirma, y
podrá buscar versiones nuevas en GitHub Releases. Más adelante, el maestro podría también actualizar los
SmartRele (ya tienen OTA).

---

## 7. Historial
- **Muestras** cada minuto: red, FV, consumo, Vbat, Ibat, SOC (los tres), estado de cada relé
  (~16–24 bytes cada una; 7 días ≈ 160–240 KB).
- **Eventos:** cambio de relé con motivo, apagón/vuelta, alarmas, reinicios, anulaciones manuales.
- Ficheros por día en LittleFS; escritura agrupada cada ~10 min para no desgastar la flash (se acepta
  perder ≤ 10 min si hay un reinicio).
- La web muestra gráficas de 24 h / 7 días y una línea de tiempo por relé; exportación a CSV.

---

## 8. Configuración
- Un JSON con **número de versión de esquema** y migraciones; validado por el núcleo antes de aplicarse
  (una configuración inválida se rechaza entera, nunca a medias).
- Se edita desde la web; copia de seguridad descargable y restaurable.
- Los secretos (contraseña Wi-Fi, token de Telegram, contraseña de SmartRele) van aparte y no se exportan.

---

## 9. Calidad y forma de trabajo
- **Git:** rama `main` siempre estable; una rama por fase o tarea; cambios por PR con CI en verde.
- **CI (GitHub Actions):** compila `d1mini`, `sim`, herramientas y (cuando exista) `esp32s3`; ejecuta las
  pruebas `native`. Así se prueban en Linux aunque no haya compilador local (opcional: MSYS2 en Windows).
- **Pruebas en tres niveles:**
  1. **Unitarias del núcleo** en PC: reglas, histéresis, SOC, seguridad, validación de configuración.
  2. **Escenarios simulados** en PC: días completos de apagones, nubes y consumo, comprobando qué hizo
     cada relé y por qué.
  3. **En hardware:** autopruebas al arrancar (ya existen) y pruebas de larga duración en casa.
- **Versionado:** SemVer y `CHANGELOG.md`; la versión se muestra en la web y en `/estado`.
- **Documentación:** README, ARCHITECTURE, ADR, mapa de registros y cableado al día con cada fase.
- **Estilo:** comentarios del porqué; código y mensajes en español como hasta ahora.

---

## 10. Fases

Cada fase termina con algo que funciona y un criterio de terminado comprobable.

### F0 · Cimientos
- Renombrar el proyecto a **LoadPilot** (código, `platformio.ini`, README; la carpeta al final).
- `git init`, repo en GitHub, primer commit con todo lo actual.
- Reorganizar según §3.3 (herramientas en `src/tools/`, `lib/core/` vacío preparado).
- Entorno `native` con una prueba de ejemplo y CI de GitHub Actions.
- Reparto de flash 4m2m fijado y comprobación de tamaño de firmware en la CI (requisito de OTA).
- README, ARCHITECTURE y ADR de D1–D15; `docs/inverters/sumry.md` con el mapa actual.

**Terminado cuando:** el repo está en GitHub, la CI compila todos los entornos y pasa la prueba native.

### F1 · Núcleo
- `SystemState`, `Clock` inyectable (tiempo monotónico + hora real opcional).
- `SocEstimator` combinado (tensión + conteo) con pruebas.
- Motor de reglas: condiciones, histéresis, confirmación, acciones, plantillas.
- Capa de seguridad y reconciliador (con un `RelayLink` simulado).
- Validación de configuración. (El esquema JSON versionado pasa a F3, junto al almacén de configuración.)
- Simulador de escenarios de 24 h / 7 días.

> Estado F1: hecho (pruebas en PC en la CI). Los escenarios de 7 días con FV quedan para el cliente: en casa no
> hay paneles.

**Terminado cuando:** las pruebas native cubren cada plantilla y protección, y el escenario "apagón de
12 h con SOC bajando" produce exactamente las acciones esperadas.

### F2 · Relés
- Interfaz `RelayLink`; driver `SmartReleHttp` (estado, encender/apagar, rutina, autenticación digest).
- Detección de anulación manual y reintentos.
- Prueba en casa: el maestro controla tu SmartRele real, sin reglas todavía.

**Terminado cuando:** ante cada intención el relé real responde, y un cambio manual se detecta y respeta.

> Estado F2 (rama `f2-relays`): driver y digest hechos. En hardware: el D1 Mini llega al relé por el punto
> de acceso del móvil (no aísla clientes), `/api/status` responde en 40–80 ms y quedan 48 KB de RAM libre.
> Órdenes probadas: el maestro controla el relé real con las reglas (apagado al irse la red, encendido al volver).
> Pendiente: autenticación digest con contraseña real (V10 del piloto; ya se configura en Ajustes → Conexión).

### F3 · Firmware del maestro en el D1 Mini
- App con reparto de tiempo cooperativo (sin bloqueos largos), Wi-Fi AP+STA, hora NTP.
- Configuración y estado de SOC persistentes en LittleFS.
- OTA local con ArduinoOTA (entorno `d1mini_ota`) y modo seguro con contador de arranques. A partir de
  aquí, el D1 Mini se actualiza sin desconectarlo del inversor.
- Medición de memoria libre y de errores CRC con el Wi-Fi activo (riesgo de la línea serie por software).
- Prueba en casa de **48 h** con las reglas reales y configuración fija.

**Terminado cuando:** 48 h sin reinicios inesperados, decisiones correctas y menos del 1 % de lecturas
fallidas; una OTA local funciona, y un firmware que se reinicia a propósito acaba en modo seguro.

> Estado F3: hecho. Control activo (`dryRun: false`) desde el 25/11; lectura por UART hardware sin fallos, modo
> seguro verificado, OTA real por Telegram y por USB. La prueba larga sin reinicios sigue en el piloto (F7).

### F4 · Web local

> Estado: hecha y en uso en la placa. Página de una columna (estilo SmartRele): batería, red, consumo y relés;
> hojas de Historial (4 gráficas), Eventos y Ajustes (configuración por plantillas, conexión Wi-Fi/Telegram/relés,
> actualizar firmware). Acceso con sesión (cookie). Telegram envía su dirección al conectarse.

- API REST del maestro y una interfaz ligera: estado, relés, plantillas y valores, ajustes.
- Autenticación; envío de hora desde el navegador.
- Página *Actualizar firmware* (subida del `.bin`, versión actual y anterior).

**Terminado cuando:** toda la configuración y una actualización se hacen desde el móvil sin recompilar
ni cables.

### F5 · Historial

> Estado: hecho, con 4 gráficas de 24 h (red y frecuencia, solar, batería, salida) y eventos. Falta ver 7 días en la
> placa (piloto).

- Almacén de muestras y eventos; gráficas y línea de tiempo en la web; exportación CSV.

**Terminado cuando:** se ven 7 días de datos y el motivo de cada cambio de relé.

### F6 · Telegram

> Estado: bot funcionando en la placa (@LoadPilotCu_bot): aviso de arranque, /start y /estado verificados con el
> chat real; 7 min de carga con TLS sin reinicios. OTA por Telegram verificada (0.2.0 -> 0.2.1-prueba-ota). Falta: probar
> /forzar con el control activo (piloto).
- Bot con lista blanca, alertas y comandos de §6; memoria TLS medida en el D1 Mini.
- OTA remota: recibir el `.bin`, confirmar con `/actualizar`, descargar por HTTPS e instalar (§6b).

**Terminado cuando:** las alertas llegan al móvil fuera de casa, `/forzar` funciona con su caducidad y
una actualización enviada por Telegram desde fuera de casa se instala y arranca.

### F7 · Piloto y v1.0
- **Dos semanas** de uso real en casa; ajuste de histéresis, SOC y tiempos con datos del historial.
- Validación de los registros pendientes (§12) con red y con sol.
- Guía de usuario e instalación; versión **v1.0**.

**Terminado cuando:** dos semanas sin intervención y la documentación permite replicar la instalación.

### F7b · Relés por ESP-NOW y Telegram con botones (0.3.0 + SmartRele 1.4.0)
- Protocolo ESP-NOW autenticado con la contraseña de los relés, descubrimiento por nombre, búsqueda de canal y
  reconexión al router sin romper ESP-NOW (ADR 0019). Respaldo HTTP para relés sin actualizar.
- Firmware de los relés desde Telegram, por ESP-NOW, verificado por el relé antes de instalarlo (ADR 0020).
- Telegram con menús de botones y roles por chat (ADR 0021).

**Terminado cuando:** V11–V16 de [PILOTO.md](PILOTO.md): los relés obedecen con el router apagado, un relé se
actualiza por Telegram y la memoria del D1 Mini aguanta con Telegram conectado.

### Después · Cliente
- Puerto a ESP32-S3 (host USB, dos núcleos), driver **SRNE Modbus por USB** del SPI-10K-UP (validado el 27/11/2026,
  [spi_10k_up.md](inverters/spi_10k_up.md); ADR 0023), radio ESP-NOW del ESP32, MQTT si hace falta, RTC.

---

## 11. Riesgos

| Riesgo | Impacto | Mitigación |
|---|---|---|
| ~~La línea serie por software pierde bits con el Wi-Fi activo~~ | — | **Resuelto en F3:** UART hardware con `Serial.swap()` (ADR 0017) |
| Desbordar la pila de 4 KB del ESP8266 (las pruebas en PC no lo ven) | Cuelgues | Nada grande en la pila; `pila libre` en el resumen; pasó en F3 con `decodeConfig()` (ADR 0017) |
| Memoria del D1 Mini con TLS + web | Reinicios | Presupuesto de memoria por servicio, medido en CI y en placa; Telegram reducido |
| SOC poco preciso | Reglas que saltan antes o después | Histéresis amplia, SOC combinado, calibración con el historial |
| Registros Sumry sin validar (red, FV, VA/W, modos) | Reglas de red/FV erróneas | Marcados en el código; validación en F7; reglas de red apoyadas también en el modo y la tensión de salida |
| Sin hora sin internet | Reglas horarias inactivas | Fuentes de hora en cascada; las reglas horarias fallan "seguro" |
| El móvil cambia de canal o se va | Relés se reconectan; sin Telegram | Control 100 % local; alertas acumuladas hasta recuperar internet |
| Reenviar una rutina la reinicia | Rutinas que nunca llegan a la fase OFF | Solo enviar cuando cambia la intención (reconciliador) |
| Desgaste del relé | Fallo prematuro | Fases mínimas de 5 min y tiempos mínimos |
| Una OTA deja el maestro inservible (sin vuelta atrás en ESP8266) | Hay que ir con el cable | Suma de comprobación, cabecera de imagen, modo seguro con contador de arranques, probar cada versión en el entorno `sim` antes |
| Descarga OTA por Telegram sin memoria suficiente (TLS) | Actualización remota fallida | Descarga en flujo directo a flash, sin otros servicios TLS activos; si falla, queda la OTA local |

---

## 12. Pendientes de validar (se asume lo actual y se ajusta después)
- Registros 4502/4503 (red) y 4504/4505 (FV) con red y con sol; 4505 = 1 parece un indicador, no potencia.
- 4512 = VA y 4513 = W (los datos lo apoyan; confirmar con la pantalla).
- Valores de 4501 en otros modos (bypass, cargando desde la red, fallo).
- Significado de 4553/4555 y de los bits de alarma.
- Si el inversor tiene fecha y hora legibles (respaldo de hora).
- Curva de tensión→SOC de la WattCycle 24 V (calibrar con el historial).
