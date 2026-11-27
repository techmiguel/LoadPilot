# LoadPilot · Guía de instalación y uso

Esta guía sirve para montar LoadPilot en una casa y usarlo sin leer código. La referencia técnica está en
[ARCHITECTURE.md](ARCHITECTURE.md) y las decisiones en [adr/](adr/).

---

## 1. Qué hace

LoadPilot es un **maestro** que lee el inversor y decide qué hace cada **SmartRele** según reglas sencillas:
racionar la nevera durante un apagón, encender la bomba solo con sol, no gastar batería en cargas que pueden
esperar a que vuelva la luz… Todo funciona **sin internet**; con internet se añaden los avisos y órdenes por
Telegram y la hora exacta.

**Nunca escribe en el inversor**: solo lee. No puede cambiar sus tensiones ni sus prioridades.

---

## 2. Material

| Pieza | Notas |
|---|---|
| Wemos D1 Mini (ESP8266) | Producto final: ESP32-S3 |
| Módulo MAX3232 (3,3 V) | Convierte el RS232 del inversor |
| Cable de red (RJ45) | Uno de sus extremos se corta para soldar |
| Alimentación USB 5 V | Cargador de móvil o puerto USB del inversor si lo tiene |
| SmartRele | Uno por cada carga a controlar (máximo 4 con el D1 Mini) |

---

## 3. Cableado

Puerto RJ45 "RS232" del inversor, cable T568B:

| Pin RJ45 | Color | Va a |
|---|---|---|
| 1 | Blanco-naranja | MAX3232 **R1IN** |
| 2 | Naranja | MAX3232 **T1OUT** |
| 8 | Marrón | MAX3232 **GND** |
| 4 | Azul | **Nada** (lleva +12 V) |

MAX3232 ↔ D1 Mini:

| MAX3232 | D1 Mini |
|---|---|
| VCC | 3V3 |
| GND | G |
| R1OUT | **D7** |
| T1IN | **D8** |

Detalle y medidas en [hardware.md](hardware.md).

---

## 4. Primera instalación (desde el PC)

1. Instala [PlatformIO](https://platformio.org/) y clona el repositorio.
2. Copia `include/secrets.example.h` a `include/secrets.h` y rellénalo:
   - `LP_WIFI_SSID` / `LP_WIFI_PASS`: la red con internet (por ejemplo, el punto de acceso del móvil).
   - `LP_AP_PASS`: clave de la Wi-Fi propia del maestro (8 caracteres o más).
   - `LP_ADMIN_PASS`: contraseña de la web del maestro.
   - `LP_OTA_PASS`: clave para actualizar por la red desde el PC.
   - `LP_SMARTRELE_PASS`: contraseña de administrador de los SmartRele (vacía si no tienen).
   - `LP_TG_TOKEN` y `LP_TG_CHATS`: Telegram (opcional, ver §7).
   Este fichero **nunca se sube a Git**. La Wi-Fi, Telegram y la contraseña de los relés se pueden cambiar después
   desde la web (**Ajustes → Conexión**) sin recompilar; lo guardado allí manda sobre `secrets.h`.
3. Ajusta `data/config.json` (o déjalo y configúralo luego desde la web).
4. Con la placa por USB:
   ```powershell
   pio run -e d1mini -t uploadfs
   ```
   ```powershell
   pio run -e d1mini -t upload
   ```
   `uploadfs` **borra el historial y el SOC guardado**: úsalo solo en la primera instalación.

Para ver los mensajes del maestro por USB:
```powershell
pio device monitor -e d1mini
```

---

## 5. La web del maestro

- Desde la red de casa: `http://<IP del maestro>/` (la IP aparece en el punto de acceso como `loadpilot`).
- Desde su Wi-Fi propia `LoadPilot-xxxxxx`: `http://192.168.4.1/`.
- Escribe la contraseña `LP_ADMIN_PASS` en el recuadro **Acceso**; la sesión dura 30 días.

Qué hay en la página:

| Parte | Para qué |
|---|---|
| Red, Batería, Consumo, Solar | Estado actual. El SOC principal es el **combinado** (el del inversor no sirve con LiFePO4) |
| Relés | Qué hace cada uno y por qué; botones **Encender 2 h**, **Apagar 2 h**, **Liberar** |
| Últimas 24 h | SOC y consumo; botón para descargar el CSV |
| Eventos | Apagones, vuelta de la red, cambios de cada relé con su motivo |
| Configuración | Modo observación, batería, SOC crítico y cada relé con su plantilla |
| Mantenimiento | Hora del móvil (si no hay internet), registro, actualizar firmware |

---

## 6. Plantillas de los relés

| Plantilla | Para | Comportamiento |
|---|---|---|
| **Esencial con racionamiento** | Nevera, router | Con red: encendido. Sin red: rutina normal; con SOC bajo, rutina austera. Opción **empezar por la fase apagada** (p. ej. 3 h apagado, 1 h encendido…). **Corte sin red**: por debajo de ese SOC se apaga hasta que vuelva la red (o suba 5 % más). **Horario sin red**: en una franja se enciende mientras el SOC no baje del mínimo (o se apaga); el corte manda sobre el horario |
| **Excedente solar** | Bomba, calentador | Solo si sobra FV y el SOC es alto; tiempo mínimo encendido |
| **Solo con red** | Horno, lavadora | Encendido solo cuando hay red |
| **Horario** | Luces de patio | En una franja horaria si el SOC lo permite |
| **Fijo** | Pruebas | Siempre encendido o apagado |

Siempre activas, por encima de las reglas:
- **Protección de batería**: con el SOC por debajo del crítico se apaga todo lo que no sea esencial.
- **Tiempos mínimos** (compresores), **arranque escalonado** y **límite de potencia**.
- **Al volver o irse la red** se anulan los forzados y los cambios manuales: mandan las reglas.
- Si alguien cambia un relé a mano desde su propia web, el maestro lo respeta **2 h** y luego retoma.

**Modo observación**: el maestro decide y lo registra, pero no ordena nada a los relés. Úsalo al estrenar
una configuración.

---

## 7. Telegram

1. En Telegram, habla con **@BotFather**, envía `/newbot` y guarda el token en `LP_TG_TOKEN`.
2. Flashea, escribe cualquier cosa a tu bot y busca tu número de chat en el registro de la web
   ("chat no autorizado: …"). Ponlo en **Ajustes → Conexión → chats autorizados** (o en `LP_TG_CHATS` y vuelve a
   flashear).

| Orden | Qué hace |
|---|---|
| `/estado` | Resumen: red, batería, consumo, cada relé |
| `/forzar 1 on 2h` | Fuerza el relé 1 (o por nombre: `/forzar nevera off 30m`); máximo 24 h |
| `/liberar 1` | Devuelve el relé a sus reglas |
| `/ayuda` | Lista de órdenes |
| Enviar un `.bin` + `/actualizar` | Actualiza el firmware a distancia |

Avisos automáticos: se fue / volvió la red (y cómo se detectó), inversor sin datos, batería crítica, cambios
manuales, relé sin respuesta, cambios de modo del inversor y cada arranque (con la versión).

---

## 8. Actualizar el firmware

| Desde | Cómo |
|---|---|
| Telegram | Envía el `.bin` al bot y escribe `/actualizar` |
| Navegador | Web → Mantenimiento → **Actualizar firmware** (usuario `admin`) |
| PC en la misma red | `pio run -e d1mini_ota -t upload` con `LOADPILOT_OTA_PASS` en el entorno |
| PC por USB | `pio run -e d1mini -t upload` |

Solo se instalan firmwares de LoadPilot para esa placa. Si uno nuevo falla al arrancar tres veces seguidas,
el maestro entra en **modo seguro** (sin reglas ni relés; web, OTA y Telegram activos) para poder instalar otro.

---

## 9. Problemas frecuentes

| Síntoma | Causa probable | Qué hacer |
|---|---|---|
| La web no abre por la IP | El móvil cambió de red o de IP | Mira la IP de `loadpilot` en el punto de acceso, o entra por `LoadPilot-xxxxxx` → `192.168.4.1` |
| "Inversor sin datos" | Cable RJ45 o MAX3232 | Revisa D7/D8 y GND; los relés siguen con su última orden |
| Un relé "no responde" | Relé sin Wi-Fi o apagado | Comprueba que está en la misma red; el maestro lo busca por su nombre `.local` |
| No responde Telegram | Sin internet o sin hora | Los avisos se guardan hasta que vuelva internet |
| El SOC salta | Es el SOC por tensión | Usa el combinado: se corrige solo en reposo y al llenarse la batería |
| El relé no hace lo esperado | Modo observación, forzado o cambio manual | Mira el motivo en la web o en `/estado` |
