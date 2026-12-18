# Cambios

Formato basado en [Keep a Changelog](https://keepachangelog.com/es-ES/1.1.0/); versiones [SemVer](https://semver.org/lang/es/).

## [Sin publicar] · 0.5.0 (maestro ESP32-S3)
### Añadido
- **Maestro ESP32-S3 para el inversor SPI-10K-UP del cliente** (ADR 0023): lee el inversor por su USB (el ESP32-S3
  hace de host USB del CH340 que lleva dentro), Modbus SRNE a 9600 bd. Misma web, relés por ESP-NOW y Telegram que
  el D1 Mini. Entornos `esp32s3`, `esp32s3_pcsim` (con el simulador de la PC) y `esp32s3_sim`.
- **Simulador del inversor en la PC** (`tools/srne_sim`): ventana con red, batería, sol, consumo, escenarios y
  fallos de comunicación; contesta como el inversor real y muestra el log del maestro.
- **Batería de 48 V** y **SOC del inversor** (si la batería tiene BMS) en Ajustes.
- La web muestra el n.º de serie del inversor y el estado del USB.

## 0.4.3 · 18/12/2026
### Añadido
- `/log`: memoria mínima real de la web, Telegram y el resto, con la petición web que la causó.
- `/log`: memoria mínima durante la conexión cifrada con Telegram (línea "conexion abierta").

### Corregido
- **Telegram no conectaba en el D1 Mini con la web abierta**: faltaba memoria. Se liberan 6,6 KB de RAM fija (textos a
  flash, ADR 0015).
- **Reconectar con Telegram podía dejar al maestro sin memoria**: se intentaba con 10 KB libres y el saludo gasta
  ~19 KB. Ahora, primera conexión y reconexiones esperan a tener 24 KB.
- **"Últimas 24 h" en Telegram reiniciaba el maestro**: se agotaba la pila (unos 1,6 KB menos).
- Al abrir la web quedaba poca memoria en el D1 Mini: como mucho 2 conexiones en espera (antes 5); las demás reintentan.
- **Relé al que se le pone contraseña después de añadirlo**: el maestro seguía hablándole con la clave vacía y lo daba
  por perdido. Ahora, si se anuncia con la contraseña de los relés, pasa a usarla solo (nunca al revés).
- La contraseña de relés vacía de `/net.json` (se guardaba al cambiar la Wi-Fi) ya no tapa la de `secrets.h`.
- **Historial que no cargaba ("Load failed")**: la web, el CSV de Telegram y el resumen de 24 h leen la flash de 12 en
  12 registros; antes abrían el fichero una vez por registro.

## 0.4.1 · sin publicar por separado: incluida en la 0.4.3
### Añadido
- **Tras reiniciar el maestro, los relés siguen igual**: antes de ordenar nada pregunta a cada relé qué hace; si ya es
  lo que toca, lo deja seguir (una rutina 60/180 que llevaba 100 min apagada sigue por el minuto 100; antes volvía a
  empezar). La regla que mandaba sigue mandando (p. ej. "Solo en corte de red" espera sus 10 min aunque la red ya
  haya vuelto) y no hay arranque escalonado ni tiempos mínimos para lo que ya estaba encendido. Lo puesto a mano
  (Encender/Apagar, automático desactivado) sobrevive al reinicio en la memoria RTC (no a un corte de luz).
- **"Solo en corte de red" con horario** opcional ("Solo a ciertas horas", p. ej. luces de 19:00 a 7:00).
- **Telegram: 🔁 Reiniciar LoadPilot** (admin, en Estado, con confirmación).
- **Rastro de las actualizaciones**: si el maestro se reinicia a mitad de una actualización (web o Telegram), al
  arrancar dice en qué fase y por qué KB iba (memoria RTC). Para encontrar por qué la 0.4.0 aún se reinicia al
  actualizar (watchdog con epc 0x40003b4d, en `uart_tx_one_char` de la ROM).

### Cambiado
- **Batería como una pila** en la web: se llena con el nivel, verde con red y roja en un corte, y respira al cargar.
- **Añadir relé** pasa a Ajustes (⚙ arriba a la derecha). Sin relés, la página lo ofrece.
- "Apagón" pasa a **"Corte de red"** (y "luz" a "red") en la web, Telegram y la guía.
- **Telegram en palabras sencillas**: Estado sin voltios ni amperios ("Batería 62 % · cargando", "Corte de red: la
  casa usa la batería"), rutinas como "a ratos: 1 h sí, 3 h no", el porqué sin números de regla, avisos con icono y
  el arranque solo con la versión (el detalle técnico, solo si fue un fallo).

### Corregido
- **La batería se quedaba en 100 % durante un corte**: el inversor da la corriente en amperios enteros y con poco
  consumo marca 0 A; el estimador lo tomaba como reposo y volvía a leer la tensión de reposo tras cargar (alta). Ahora,
  sin red, descuenta al menos lo que se consume (consumo ÷ rendimiento del inversor ÷ tensión).

## 0.4.0 · 05/12/2026
### Añadido
- **Añadir relé con un toque** (ADR 0022): la web lista los SmartRele que se oyen cerca y se añaden eligiendo nombre
  y qué hace, sin escribir direcciones. Los relés de fábrica (sin contraseña) se emparejan tal cual; los que tienen
  otra contraseña se ven en gris con lo que hay que hacer. Antes un relé nuevo no se emparejaba nunca: firmaba con la
  contraseña vacía y el maestro lo descartaba (solo salía "otra contraseña").
- **Regla "Solo en apagón"**: se enciende cuando se va la red y se apaga X min después de que vuelva (luz de
  emergencia, bomba de respaldo). La web y Telegram dicen cuánto falta para apagarse.
- **Vigilante de internet**: si el maestro sigue en la Wi-Fi pero no llega a internet, reconecta la Wi-Fi (~6 min) y
  después se reinicia (~16 min), espaciando los reinicios si el fallo es del proveedor. Los relés siguen igual.
- Diagnóstico del enlace con el inversor: mientras no hay datos, cada minuto `/log` dice si la última lectura fue
  **silencio** (0 bytes: cable, MAX3232 sin alimentación o inversor callado) o **basura** (ruido o velocidad) y si la
  UART marca errores de trama o desbordamiento. Para el caso visto en placa: inversor sin responder y reinicios por
  el watchdog con la dirección del fallo en la ROM.

### Cambiado
- **Web más simple**: batería, luz y consumo arriba; una tarjeta por relé con lo que hace y lo próximo; qué hace cada
  relé en palabras ("Nevera o esencial", "Solo en apagón"…), con lo avanzado en "Más opciones". Ajustes con lo
  justo; Wi-Fi, Telegram y actualizar en hojas aparte.
- Telegram: "Próximo: apagado en 6 min" (sin el número de regla).
### Corregido
- **Actualizar por Telegram reiniciaba el maestro a media descarga** (watchdog, epc en `system_get_time`, visto en
  placa con la 0.3.4): con datos llegando sin pausa la lectura no cedía nunca. Ahora cede en cada trozo, y también al
  escribir la flash desde la web. Para pasar de 0.3.x a 0.4.0 usa la web o el PC, no Telegram.

## 0.3.5 · 29/11/2026
### Cambiado
- **Estado** deja solo **📈 Últimas 24 h** y Actualizar (fuera los CSV). El resumen da números claros: horas con
  luz, horas sin luz (afectación) y cortes, consumo promedio y máximo, batería mínima y actual, y horas encendido y
  apagado de cada relé. Los minutos sin datos del inversor van aparte (no cuentan como luz ni como corte).

## 0.3.4 · 29/11/2026
### Corregido
- **"Datos 24 h" colgaba el maestro** (sin web ni Telegram): el CSV se escribía línea a línea en la conexión
  cifrada, un paquete por línea esperando la confirmación del anterior (Nagle), y tardaba muchos minutos; si la
  conexión se caía, seguía esperando en cada línea. Ahora va por bloques de 1 KB, sin Nagle, se cancela a la primera
  escritura fallida y como mucho en 90 s. `/log` dice cuánto tardó cada fichero (24 h ≈ 79 KB, 7 días ≈ 550 KB).
- Todas las peticiones a Telegram salen sin la espera de Nagle (cabecera y cuerpo iban en dos paquetes).
- **Tras un reinicio sin datos del inversor, las reglas podían apagar un relé** (visto en placa: "Refrigerador:
  APAGADO · regla 7" con el inversor sin responder): durante los primeros 30 s se decidía con un estado vacío (sin
  red, batería nan). Ahora no se decide nada hasta la primera lectura buena; los relés siguen con su última orden.

## 0.3.3 · 29/11/2026
### Cambiado
- **Panel fijo de Telegram**, donde va el teclado: **📊 Estado** y un botón con el nombre de cada relé. Al tocarlo,
  el bot borra tu mensaje y el menú anterior: en el chat queda un solo menú.
- **Estado:** red, batería, consumo y cada relé, con **📈 Últimas 24 h** (minigráficas por hora de red, SOC,
  consumo y relés) y los **CSV** de la web por Telegram: muestras de 24 h, de 7 días y eventos.
- **Menú de cada relé:** Estado · Manual · Automático · Actualizar. **Manual:** Encender / Apagar (con la cuenta
  atrás del tiempo mínimo). **Automático:** activar o desactivar sus reglas de racionamiento; desactivado, el relé
  se queda como está y solo obedece a Manual, también al cambiar la red (tras un reinicio vuelve el automático).
- Fuera los tiempos de "encender durante…" de los botones (siguen por texto: `encender 2h`).
### Corregido
- **Avisos falsos "El inversor cambió de modo 4 → 0 → 4":** una lectura fallida suelta del inversor (pasa unas
  veces al día) dejaba ese ciclo un estado vacío (modo 0, red "nan"). Ahora se sigue con la última lectura buena, y
  los cambios de modo ya no van a Telegram (validados; los cortes reales se avisan con "Se fue / Volvió la red").

## 0.3.2 · 29/11/2026
### Cambiado
- **Telegram más simple:** el Inicio tiene un botón de un toque por relé, "🟢 Encender …" o "⚫ Apagar …" (lo
  contrario de lo que se ve), que queda así hasta que cambie la red (máx. 24 h); al lado, "🤖 Auto" si está forzado y
  "⋯ Más" para los tiempos. En "Más": Encender ya / Apagar ya y, aparte, por un tiempo.
- Órdenes en palabras, sin barra: `encender`, `apagar`, `auto` (con varios relés: `encender 1`, `apagar nevera`;
  con tiempo: `encender 2h`). `/start` abre el menú.
### Corregido
- Encender justo después de apagar "no hacía nada": lo retenía el tiempo mínimo apagado de la plantilla (3 min,
  protege el compresor) sin decirlo. Ahora el bot responde "⏳ Rele 1 se encenderá en 2 min 50 s…", el Inicio lo
  muestra con su cuenta atrás y la web también; se enciende solo al cumplirse.

## 0.3.1 · 29/11/2026
### Corregido
- **La 0.3.0 se reiniciaba por el watchdog en el D1 Mini y acababa en modo seguro** (medido en placa: tras abrir la
  conexión con Telegram quedaban ~4,5 KB libres incluso en modo seguro). Se recupera memoria: ~3,2 KB de RAM fija
  (máximo **2 relés** en el D1 Mini, textos y tablas en flash, cola ESP-NOW más corta) y los picos de Telegram (las
  respuestas se leen sin copiarlas enteras; los envíos no duplican el texto).
- Telegram **no abre la conexión cifrada si no hay memoria suficiente** (23 KB la primera vez, 10 KB al reconectar):
  lo dice en `/log` y reintenta cada minuto, en vez de colgar el maestro. El control de los relés sigue igual.
- En modo seguro la web decía "un relé usa otra contraseña" sin motivo.
- Una respuesta de Telegram ilegible dos veces seguidas se salta (antes podía quedarse atascado en ella).
### Añadido
- Diagnóstico de arranque: el registro y el mensaje de Telegram al arrancar dicen el motivo del reinicio (con
  `exc` y `epc` si fue un fallo, para localizar la línea con `addr2line`) y la memoria libre; `/log` dice cuánta RAM
  usa ESP-NOW.

## 0.3.0 · 29/11/2026 (retirada: no cabía en el D1 Mini)
Requiere SmartRele 1.4.0 para ESP-NOW (los relés anteriores siguen funcionando por HTTP).
### Añadido
- **Relés por ESP-NOW** (ADR 0019): el control ya no depende del router ni de ningún punto de acceso. Mensajes
  autenticados con la contraseña de los relés (HMAC-SHA256, sin repeticiones); cada relé se encuentra solo por su
  nombre; si el router cambia de canal, el relé busca al maestro. Mientras un relé no se actualice, sigue por HTTP.
- **Firmware de los relés desde Telegram** (ADR 0020): envía el `.bin` de SmartRele al bot y elige el relé (o
  "Todos"); viaja por ESP-NOW con progreso, y el relé lo verifica (SHA-256, marca SMARTRELE-FW de su placa) antes
  de instalarlo.
- **Telegram con botones y roles** (ADR 0021): menú con el estado y un botón por relé; encender, apagar o volver a
  automático con su duración (o "hasta que cambie la red"); roles `admin`, `control` y `ver` en la lista de chats.
- Web: cada relé dice por dónde responde (ESP-NOW o Wi-Fi) y su versión; aviso si un relé usa otra contraseña.
### Cambiado
- Sin router más de un minuto, el maestro deja de buscarlo en bucle (rompería ESP-NOW): vigila su canal cada minuto
  y se reconecta en cuanto vuelve.
- Un relé que se reinicia (corte de luz, OTA) ya no cuenta como cambio manual: recibe su orden en cuanto se anuncia.
- El `.bin` recibido por Telegram se guarda en LittleFS y se comprueba antes de ofrecerlo; el bot dice qué es.
- Textos de Telegram en flash: la RAM del D1 Mini no se llena con ellos.

## 0.2.7 · 02/12/2026
Publicada como release en GitHub (etiqueta `v0.2.7`); los mismos cambios van también en 0.3.0.

### Añadido
- Racionamiento: **corte sin red** (p. ej. 20 %: se apaga hasta que vuelva la red) y **horario sin red** (p. ej. de
  19:00 a 07:00 encendido mientras el SOC no baje del 30 %, o apagado en una franja). La pantalla principal dice
  cuál manda ("apagado por batería baja", "horario: encendido").
### Corregido
- Historial: si no se puede descargar o dibujar, la hoja lo dice (antes se quedaba en blanco sin explicación).
- Simulador (`scripts/mock_api.py`): usa la misma contraseña que el maestro (`LP_ADMIN_PASS` de `secrets.h`).

## 0.2.6 · 26/11/2026
### Añadido
- Web más simple con el estilo del SmartRele: una batería que se llena con el nivel (verde al cargar, rojo al
  descargar), relés en filas y hojas para Historial y Ajustes (Eventos dentro de Ajustes).
- Historial: cuánto tiempo hubo luz (franjas, apagones y tensión con su rizado) y cuánto estuvo encendido cada relé.
- Ajustes: "Hay paneles solares" muestra la producción en la pantalla principal y en el historial (si pasa de 60 W).
- Pantalla principal: cada relé dice qué está haciendo y cuánto falta para su próximo cambio ("Encendido · se
  apaga en 25 min"), con una barra de avance de la etapa y el protocolo que sigue ("Sin red · rutina 1 h / 3 h",
  "primero apagado, después rutina…", forzado o cambiado a mano con su tiempo restante).
- Eventos por día y en palabras ("Se fue la luz", "Rele 1: apagado").
### Corregido
- Eventos y muestras apuntados antes de tener hora (p. ej. el arranque) salían como "+0 min": al llegar la hora real
  se convierten antes de guardarse; la web también sitúa los de este arranque.
- Historial en cuatro gráficas: red (franjas con luz) y frecuencia, solar, batería y potencia de salida.
- La frecuencia de red se guarda en el historial (columna `red_hz` del CSV).
- Ajustes → Conexión: Wi-Fi, Telegram y contraseña de los relés sin recompilar (`/net.json`).
- Ajustes → Actualizar firmware: subida con progreso y la misma sesión; solo acepta firmware de LoadPilot para la
  placa (igual que Telegram).
- Telegram envía la dirección de la web al conectarse y en `/estado`.
### Corregido
- Actualizar desde la web se quedaba a medias: con Telegram conectado no quedaba memoria para la subida.
  Ahora se suelta Telegram al empezar (se reconecta solo) y la página dice "Instalando…" y espera la versión nueva.
- La gráfica de 24 h mostraba un número de horas inmenso al mezclar muestras con y sin hora real.

## 0.2.1 · 26/11/2026
### Añadido
- Plantilla esencial: "empezar por la fase apagada" al irse la red (casa: 3 h apagado, 1 h encendido).
- Mensajes del maestro también por el USB (TX por software en GPIO1, libre tras el intercambio de UART).
### Corregido
- Sin memoria con Telegram conectado (~5 KB libres): la web y Telegram dejaban de responder tras usar el relé.
  Ahora ~12 KB: 4 relés como máximo en el D1 Mini, registro de 1 KB, TLS de 2 KB con reanudación de sesión.
- Tras un reinicio, las esperas largas (> 5 min) se cumplen enteras en vez de darse por cumplidas.

## [Sin publicar] · F6 OTA por Telegram
### Añadido
- Enviar el .bin al bot + /actualizar: descarga por trozos (MFLN 4 KB), solo imágenes con la marca
  LOADPILOT-FW:<placa>:; si falla, sigue el firmware actual. También en modo seguro. Verificado en la placa.

## [Sin publicar] · F4 Web local
### Añadido
- Página web del maestro: estado, relés (forzar 2 h / liberar), gráfica de SOC y consumo de 24 h, eventos,
  editor de configuración por plantillas, hora del navegador y enlace a OTA. Sin librerías externas.
- Acceso con sesión (cookie) tras escribir `LP_ADMIN_PASS` en la página, con bloqueo tras 5 fallos; `/update` con usuario `admin`.
  (Digest se descartó: con peticiones en paralelo el navegador volvía a pedir la contraseña sin fin.)
- `scripts/embed_web.py` (incrusta la página al compilar) y `scripts/mock_api.py` (API simulada para probar la web).
- Guardar la configuración reinicia el maestro sin contar para el modo seguro.

## [Sin publicar] · F6 Telegram
### Añadido
- Bot de Telegram: `/estado`, `/forzar <relé> on|off [tiempo]`, `/liberar <relé>`, `/ayuda`; avisos de red,
  inversor, batería crítica, cambios manuales y arranques. Solo chats autorizados (`LP_TG_CHATS`).
- TLS con validación del certificado de `api.telegram.org` (raíz Go Daddy G2) y conexión persistente.
- `Controller::force`: forzar un relé hasta 24 h (la protección de batería sigue mandando).
- Relés por nombre `.local` (mDNS) y `tools_net` (diagnóstico de red e internet).

## [Sin publicar] · F4/F5 Historial y API web
### Añadido
- Historial: media por minuto (`Sample`, 20 bytes) y eventos con motivo (`Event`) en anillos de 7 días sobre
  LittleFS, escritos por lotes cada 10 min.
- API web de lectura: `/api/status` (JSON), `/api/history` y `/api/events` (CSV, `?last=N`), `/api/config`.
- Pruebas en PC del historial y de los formatos de la API.

## [Sin publicar] · F2 Relés y F3 Firmware del maestro
### Añadido
- F2: `SmartReleHttp` con autenticación digest; `tools_relay`; credenciales en `include/secrets.h`.
- F3: firmware completo: ciclo de control cada 5 s, modo observación (`dryRun`), configuración JSON versionada
  (`data/config.json`), SOC guardado en LittleFS, Wi-Fi propia + móvil, hora NTP (Cuba), ArduinoOTA
  (`d1mini_ota`), modo seguro tras 3 reinicios, registro en `http://<maestro>/`.
### Cambiado
- El inversor pasa a la UART hardware: **R1OUT → D7, T1IN → D8** (antes D5/D6); mensajes por D4 y web.
### Corregido
- Cuelgue por desbordamiento de la pila de 4 KB en `decodeConfig()` (ahora usa el montón).
- Lectura Modbus: los bucles de lectura ya no pueden quedarse sin ceder la CPU si llega basura sin fin.

## [Sin publicar] · F1 Núcleo
### Añadido
- `SocEstimator`: SOC combinado (conteo de carga + tensión en reposo + 100 % al llenarse). El firmware ya
  lo muestra junto al SOC del inversor y al de tensión.
- Motor de reglas con histéresis y confirmación por condición, y plantillas (esencial con racionamiento,
  excedente solar, solo con red, horario condicionado).
- Capa de seguridad: protección de batería, tiempos mínimos, arranque escalonado, límite de potencia.
- `RelayLink`, `Reconciler` (solo envía cambios, reintentos, anulación manual) y `Controller`.
- Validación de configuración.
- Relés simulados y escenario de apagón nocturno; 37 pruebas en PC.

## [0.1.0] · 2026-11-25 · F0 Cimientos
### Añadido
- Comunicación con el inversor Sumry/PowMr: Modbus RTU de solo lectura (2400 8N1, esclavo 5), lectura en
  bloque 4501–4561, excepciones no estándar y orden de bytes del bloque 45xx.
- Capa `InverterDriver` con modelo común, driver Sumry y driver simulado; autopruebas al arrancar.
- SOC estimado por tensión para LiFePO4 24 V (el SOC del inversor no es fiable).
- Herramientas: escáner Modbus, volcado de registros a CSV y panel web.
- Proyecto renombrado a **LoadPilot**; estructura `lib/core`, `lib/sim`, `lib/inverter`, `src/app`, `src/tools`.
- Pruebas del núcleo en PC (`native`) y CI de GitHub Actions.
- Reparto de flash 4m2m preparado para OTA.
- Documentación: plan, arquitectura, decisiones (ADR), mapa de registros y cableado.
