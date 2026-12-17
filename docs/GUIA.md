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
   desde la web (**Ajustes → Wi-Fi y Telegram**) sin recompilar; lo guardado allí manda sobre `secrets.h`.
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
| Batería | Una pila que se llena con el nivel (el SOC **combinado**), verde con red y roja en un corte; dice si carga o gasta, y el consumo |
| Relés | Una tarjeta por relé: encendido o apagado y lo próximo que va a pasar. Al tocarla: **Encender**, **Apagar** (2 h) y **Cambiar qué hace** |
| Últimas 24 h · Qué ha pasado | Gráficas y avisos (cortes de red, cambios de cada relé) |
| ⚙ Ajustes (arriba a la derecha) | Solo observar, batería, protección; **Añadir relé**, Wi-Fi y Telegram, actualizar, hora del móvil, registro técnico |

### Añadir un relé
1. Enchufa el SmartRele (1.4 o más nuevo) a pocos metros del maestro.
2. En la web, toca **⚙ Ajustes → Añadir relé**. En menos de un minuto aparece ("SmartRele CC0005").
3. Tócalo, ponle un nombre, elige **qué hace** y **Guardar**. El maestro se reinicia y el relé queda emparejado.

No hace falta escribir direcciones ni configurar la Wi-Fi del relé. Un relé recién comprado (sin contraseña) se
empareja tal cual. Si el relé tiene **otra contraseña**, aparece en gris: quítasela en su propia web o pon la misma
que en **Ajustes → Wi-Fi y Telegram → Contraseña de los relés**. Para un relé antiguo (sin ESP-NOW), abre
**¿No aparece?** y escribe su IP.

---

## 6. Plantillas de los relés

| Plantilla | Para | Comportamiento |
|---|---|---|
| **Esencial con racionamiento** | Nevera, router | Con red: encendido. Sin red: rutina normal; con SOC bajo, rutina austera. Opción **empezar por la fase apagada** (p. ej. 3 h apagado, 1 h encendido…). **Corte sin red**: por debajo de ese SOC se apaga hasta que vuelva la red (o suba 5 % más). **Horario sin red**: en una franja se enciende mientras el SOC no baje del mínimo (o se apaga); el corte manda sobre el horario |
| **Excedente solar** | Bomba, calentador | Solo si sobra FV y el SOC es alto; tiempo mínimo encendido |
| **Solo con red** | Horno, lavadora | Encendido solo cuando hay red |
| **Solo en corte de red** | Luz de emergencia, bomba de respaldo | Se enciende cuando se va la red (confirmado 30 s) y se apaga **X min** después de que vuelva. Si la red vuelve y se va antes, sigue encendido. Opción **Solo a ciertas horas** (p. ej. de 19:00 a 7:00): fuera de esa franja, apagado; sin hora (sin internet) no se enciende. La protección de batería sí lo apaga |
| **Horario** | Luces de patio | En una franja horaria si el SOC lo permite |
| **Fijo** | Pruebas | Siempre encendido o apagado |

Siempre activas, por encima de las reglas:
- **Protección de batería**: con el SOC por debajo del crítico se apaga todo lo que no sea esencial.
- **Tiempos mínimos** (compresores), **arranque escalonado** y **límite de potencia**.

**Si el maestro se reinicia** (Telegram, actualización, vigilante de internet…), los relés no notan nada: el maestro
pregunta a cada uno qué hace antes de ordenar nada y, si ya es lo que toca, lo deja seguir. Una rutina 60/180 que
llevaba 100 min apagada sigue por el minuto 100, no vuelve a empezar. Lo que hayas puesto a mano (Encender/Apagar,
automático desactivado) también se mantiene, salvo tras un corte de luz del propio maestro: entonces manda lo
automático.
- **Al volver o irse la red** se anulan los forzados y los cambios manuales: mandan las reglas.
- Si alguien cambia un relé a mano desde su propia web, el maestro lo respeta **2 h** y luego retoma.

**Modo observación**: el maestro decide y lo registra, pero no ordena nada a los relés. Úsalo al estrenar
una configuración.

---

## 7. Telegram

1. En Telegram, habla con **@BotFather**, envía `/newbot` y guarda el token en `LP_TG_TOKEN`.
   **Cada maestro necesita su propio bot.** Si dos maestros usan el mismo token, se quitan los mensajes y ninguno
   contesta bien. El maestro ESP32-S3 (sección 8b) lee el token de `LP_TG_TOKEN_S3`, no de `LP_TG_TOKEN`.
2. Flashea, escribe cualquier cosa a tu bot y busca tu número de chat en el registro de la web
   ("chat no autorizado: …"). Ponlo en **Ajustes → Wi-Fi y Telegram → chats autorizados** (o en `LP_TG_CHATS` y vuelve a
   flashear).
3. **Roles** (opcional): detrás de cada id, `:admin`, `:control` o `:ver`, separados por comas. Por ejemplo
   `123456789, 987654321:ver`. Sin rol es admin. Máximo 4 chats.

| Rol | Puede |
|---|---|
| `ver` | Ver el estado, las gráficas y los CSV, y recibir los avisos |
| `control` | Lo anterior + Manual y Automático |
| `admin` | Lo anterior + instalar firmware en LoadPilot y en los relés, y **🔁 Reiniciar LoadPilot** (en Estado; pregunta antes) |

**Panel fijo.** Donde va el teclado aparecen **📊 Estado** y un botón con el nombre de cada relé (llega con el
aviso de arranque; si no lo ves, envía `/start`). Al tocar uno, el bot borra tu mensaje y el menú anterior, así en el
chat queda un solo menú:

- **📊 Estado:** batería (si carga o se gasta), si hay red, consumo y cada relé, en palabras. Debajo, **📈 Últimas 24 h**: horas con red y sin red (con los
  cortes), consumo promedio y máximo, batería mínima y actual, y horas encendido y apagado de cada relé. Los CSV
  completos siguen en la web (Ajustes → Eventos / Historial).
- **Nombre del relé:** cómo está, con **Estado** (todo el detalle), **Manual**, **Automático** y **Actualizar**.
  - **Manual → Encender / Apagar.** Con el automático activo, dura hasta que cambie la red (máx. 24 h).
  - **Automático → Desactivar / Activar.** Desactivado, el relé se queda como está y solo obedece a Manual, también
    al cambiar la red. Se mantiene si el maestro se reinicia; tras un corte de luz del maestro vuelve el automático.

Si lo apagas y lo vuelves a encender enseguida, verás **"⏳ Se enciende en 2 min 50 s"**: la plantilla esencial lo
deja apagado un mínimo de 3 min para proteger el compresor, y se enciende solo al cumplirse. La protección de batería
también sigue activa aunque fuerces un relé.

También puedes escribir (sin barra):

| Orden | Qué hace |
|---|---|
| `encender` / `apagar` / `auto` | Lo mismo que los botones (con varios relés: `encender 1`, `apagar nevera 30m`) |
| `/forzar 1 on 2h` | Fuerza el relé 1 (o por nombre: `/forzar nevera off 30m`); máximo 24 h |
| `/liberar 1` | Devuelve el relé a sus reglas |
| `/ayuda` | Lista de órdenes y tu rol |
| Enviar un `.bin` | Firmware: el bot dice qué es y ofrece dónde instalarlo (sección 8) |

Avisos automáticos, en palabras sencillas: corte de red / volvió la red, sin datos del inversor, batería muy baja,
cambios hechos en el propio relé y cada arranque con la versión. Si el maestro se reinició por un fallo, el aviso lo
dice y añade el detalle técnico. Cómo se detectó la red y los cambios de modo del inversor quedan en `/log` y en el
historial.

---

## 8. Actualizar el firmware

### Por Telegram (LoadPilot y relés)
Envía el `.bin` al bot desde un chat **admin**. El maestro lo descarga, comprueba qué es y ofrece:

- **Firmware de LoadPilot** para su placa → **[Instalar en LoadPilot]**. El maestro se reinicia (~10 s); los relés
  siguen con su última orden.
- **Firmware de SmartRele** → un botón por relé que habla ESP-NOW (con su versión) y **[Todos]**. Se envía por
  ESP-NOW, sin router, de uno en uno, con el progreso en el mensaje. El relé comprueba la imagen (tamaño, SHA-256,
  que sea de SmartRele para su placa) antes de instalarla; luego se reinicia (su carga se corta unos segundos) y
  LoadPilot le devuelve su orden. El bot termina con "Nevera: 1.3.0 → 1.4.0" o con el motivo del fallo (sigue la
  versión anterior).

Los relés con SmartRele anterior a 1.4 no hablan ESP-NOW: la primera vez se actualizan desde su propia web
(Ajustes → Actualizar firmware). Desde ahí, ya por Telegram.

### Otras formas

| Desde | Cómo |
|---|---|
| Telegram | Envía el `.bin` al bot (arriba); `/actualizar` instala el último de LoadPilot recibido |
| Navegador | Web → Mantenimiento → **Actualizar firmware** (usuario `admin`) |
| PC en la misma red | `pio run -e d1mini_ota -t upload` con `LOADPILOT_OTA_PASS` en el entorno |
| PC por USB | `pio run -e d1mini -t upload` |

Solo se instalan firmwares de LoadPilot para esa placa. Si uno nuevo falla al arrancar tres veces seguidas,
el maestro entra en **modo seguro** (sin reglas ni relés; web, OTA y Telegram activos) para poder instalar otro.

> Los `.bin` de [GitHub Releases](https://github.com/techmiguel/LoadPilot/releases) no llevan claves: la web queda en
> solo lectura, sin OTA por red ni Wi-Fi propia, y la placa solo se conecta si la Wi-Fi ya se guardó desde su web. Si
> tu maestro está compilado con `include/secrets.h`, compila tú la versión nueva en vez de instalar ese `.bin`.

### Publicar una versión
1. En una rama, pon la versión en `platformio.ini` (`LOADPILOT_VERSION` de la placa) y la fecha en su sección del
   `CHANGELOG.md`: `## 0.4.3 · 18/12/2026` en vez de `## [Sin publicar] · 0.4.3`. Fusiónala.
2. En `main` actualizado: `git tag v0.4.3` y `git push origin v0.4.3`.
3. GitHub compila las placas que tienen esa versión y deja un **borrador** con los `.bin` y las notas. Si la versión o
   el CHANGELOG no cuadran, falla y no crea nada.
4. Revisa el borrador, comprueba que la CI de la etiqueta está en verde y pulsa **Publish release**.

---

## 8b. Maestro ESP32-S3 con el inversor SPI-10K-UP

El maestro del cliente es un ESP32-S3 que lee el inversor por su USB (cableado en [hardware.md](hardware.md)). La web,
los relés y Telegram son los mismos. En **Ajustes** elige la batería de **48 V** y, si la batería tiene BMS conectado
al inversor, marca en "Más opciones" **Usar el % de batería del inversor**. En una placa nueva (sin ajustes
guardados) ya vienen así: 48 V y el % del inversor.

- En la red se llama `loadpilot-s3.local` (el D1 de casa es `loadpilot.local`).
- Telegram: crea otro bot con @BotFather (`/newbot`) y pon su token en `LP_TG_TOKEN_S3` de `include/secrets.h`
  (o en la web: Ajustes → Wi-Fi y Telegram). Los chats autorizados son los mismos (`LP_TG_CHATS`).
- En la web, **Inversor** (abajo) muestra todo lo que lee: batería (%, V, A), red, salida, consumo, solar,
  temperatura, modo y fallo.
- Grabar: `pio run -e esp32s3 -t upload`.
- Probar en casa sin inversor: `pio run -e esp32s3_pcsim -t upload` y abrir el simulador
  (`python tools/srne_sim/srne_sim.py`, [instrucciones](../tools/srne_sim/README.md)). En la ventana se cambian red,
  batería, sol y consumo, se ve el log del maestro y lo que debe mostrar la web. Para comprobarlo paso a paso:
  [prueba guiada](../tools/srne_sim/PRUEBA.md).
- La web dice abajo el n.º de serie del inversor y el estado del USB ("inversor conectado", "sin inversor"…).

## 9. Problemas frecuentes

| Síntoma | Causa probable | Qué hacer |
|---|---|---|
| La web no abre por la IP | El móvil cambió de red o de IP | Mira la IP de `loadpilot` en el punto de acceso, o entra por `LoadPilot-xxxxxx` → `192.168.4.1` |
| "Inversor sin datos" | Cable RJ45 o MAX3232 | Revisa D7/D8 y GND; los relés siguen con su última orden |
| Un relé "no responde" | Relé apagado, lejos, o con otra contraseña | Toca su tarjeta: dice si se le oye y si tiene otra contraseña. Con SmartRele 1.4 no necesita Wi-Fi (ESP-NOW): mira su LED azul (fijo = lo controla el maestro) |
| "Hay un relé cerca con otra contraseña" | La contraseña del relé no es la de Ajustes → Wi-Fi y Telegram | Pon la misma en los dos sitios, o quítasela al relé |
| Telegram no responde y `/log` dice "poca memoria para conectar con Telegram" | El D1 Mini no tiene RAM para la conexión cifrada | El control sigue funcionando; mira el `heap` en la línea "resumen" y avisa: hay que recortar algo más |
| El relé va por "Wi-Fi" y no por "ESP-NOW" | Firmware del relé anterior a 1.4, o no se le oye | Actualízalo desde su web; con 1.4 cambia solo a ESP-NOW en unos segundos |
| No responde Telegram | Sin internet o sin hora | Los avisos se guardan hasta que vuelva internet |
| El maestro se queda sin internet aunque el router lo tenga | Conexión atascada en el maestro | Se arregla solo: cada 2 min prueba internet; a los ~6 min sin él reconecta la Wi-Fi y a los ~16 min se reinicia (los relés siguen igual). Si el fallo es del proveedor, espera cada vez el doble (hasta ~4 h). En `/log`: "internet: …" |
| El SOC salta | Es el SOC por tensión | Usa el combinado: se corrige solo en reposo y al llenarse la batería |
| El relé no hace lo esperado | Modo observación, forzado o cambio manual | Mira el motivo en la web o en `/estado` |
