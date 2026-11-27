# Sondeo de un inversor nuevo (visita de campo)

Objetivo de la visita: **salir con el protocolo identificado y datos crudos** para escribir el driver en casa.
No se instala nada ni se escribe nada en el inversor: todo es **solo lectura** (0x03/0x04), igual que el
maestro ([ADR 0002](../adr/0002-solo-lectura-inversor.md)). Duración prevista: 45–60 min.

Herramientas:
- [`scripts/probe_inverter.py`](../../scripts/probe_inverter.py): toda la lógica (escuchar, barrer, volcar, vigilar). Guarda todo en `logs/`.
- Firmware `tools_bridge` ([`src/tools/rs485_bridge.cpp`](../../src/tools/rs485_bridge.cpp)): convierte el D1 Mini + módulo RS485 en un
  puente USB↔RS485 que **solo deja salir lecturas** aunque el PC mande otra cosa. Así se prueba en campo la
  misma cadena de hardware que llevará LoadPilot.

---

## Caso: PowMr POW-SunSmart 6.5KP

Lo que dice el manual (cap. 6):
- Es un equipo **SRNE** de marca blanca (el software de PC del puerto USB-B "se descarga de la web de SRNE").
- Puerto **WIFI** (3) y puerto **RS485/CAN** (4): mismo RJ45, **RS485**, no RS232.

| Pin RJ45 | T568B | Función |
|---|---|---|
| 1 | Blanco-naranja | **+5 V** (alimenta el dongle) |
| 2 | Naranja | GND |
| 3–6 | — | sin uso |
| 7 | Blanco-marrón | RS485-A |
| 8 | Marrón | RS485-B |

**Lo que ya se sabe por otros proyectos** (equipos SRNE probados en real; el 6.5KP no aparece en ninguno):
- [RAR/esphome-srne-inverter](https://github.com/RAR/esphome-srne-inverter) (Anenji 12 kW, mismo RJ45: 7 = A, 8 = B, 2 = GND),
  [GaryJS3/InverterMonitor](https://github.com/GaryJS3/InverterMonitor) (SunGold SPH8048) y
  [ha-solarman `srne_asf.yaml`](https://github.com/davidrapan/ha-solarman/blob/main/custom_components/solarman/inverter_definitions/srne_asf.yaml).
- **9600 8N1, esclavo 1, función 0x03, orden de bytes estándar** (no invertido como el Sumry).
- ~50 ms de silencio entre peticiones; bloques de **16 registros como mucho** (algunos firmwares se callan
  por encima de 20). `0x0200–0x0207` y `0x0211` pueden no contestar: no es un fallo del cable.
- SolarAssistant conecta los POW-SunSmart SP5K/10KP "como SRNE" por **RS485, USB-B (cable de impresora) o
  dongle**: el USB-B habla el mismo protocolo.

| Reg | Qué | Escala | Notas |
|---|---|---|---|
| 0x0100 | SOC batería | % | |
| 0x0101 | Tensión batería | ×0,1 V | |
| 0x0102 | Corriente batería | ×0,1 A, con signo | negativa = descarga |
| 0x0107 / 0x0108 / 0x0109 | FV: V / A / W | ×0,1 / ×0,1 / 1 | |
| 0x010B | Estado de carga | 0 nada, 1 rápida, 2 tensión cte., 4 flotación, 6 activar litio | |
| 0x0204 | Código de fallo activo | 0 = normal | |
| 0x0210 | **Estado** | 0 apagado, 1 espera, 2 init, 3 arranque suave, **4 red**, **5 inversor (batería)**, 6 inv→red, 7 red→inv, 8 activar batería, 9 apagado por usuario, 10 fallo | clave para detectar la red |
| 0x0213 / 0x0215 | Red: V / Hz | ×0,1 / ×0,01 | |
| 0x0216 / 0x0218 | Salida: V / Hz | ×0,1 / ×0,01 | |
| 0x021B / 0x021C / 0x021F | Carga: W / VA / % | 1 | ⚠️ GaryJS3 los lee como VA / VA / FP×0,01: **validar con una carga conocida** |
| 0x0014–0x0017 | Versiones | 100 = v1.00 | |
| 0x0035–0x0048 | N.º de serie | ASCII en el byte bajo | si sale legible, el mapa es el bueno |
| 0xE204 | Prioridad de salida | 0 SOL, 1 UTI, 2 SBU | solo lectura para nosotros |

Así que el barrido casi seguro acierta a la primera (9600, esclavo 1, 0x0100) y la visita se centra en
**validar** el mapa, no en descubrirlo.

> ⚠️ **No uses el cable del Sumry.** Allí el pin 8 es GND y el pin 1 es TX; aquí el pin 1 da 5 V y el 8 es
> RS485-B. El cable viejo cortocircuitaría B a masa. Haz un latiguillo nuevo y márcalo "RS485 SRNE".

> Usa el puerto **WIFI**, no el **RS485/CAN**: en ese el inversor es el maestro que pregunta al BMS.

---

## Sin módulo RS485: USB-B (plan A para mañana)

El MAX3232 del Sumry **no sirve** para RS485 (RS232 usa niveles de ±12 V respecto a masa; RS485 es un par
diferencial). No hay un apaño seguro con lo que tienes. Pero no hace falta para la visita: el **USB-B** del
inversor habla el mismo protocolo SRNE. Cable de impresora USB-A ↔ USB-B, del inversor al portátil, y el
script **sin `--bridge`**. Todos los pasos de abajo valen igual cambiando `--port COM7 --bridge` por el COM
que aparezca.

- Lleva descargados los drivers de los chips USB-serie habituales: **CH340** (WCH) y **CP210x** (Silicon
  Labs), desde sus webs oficiales. Si al enchufar aparece "Dispositivo desconocido" en el Administrador de
  dispositivos, instala el que corresponda (botón derecho → Propiedades → Detalles → Id. de hardware:
  `VID_1A86` = CH340, `VID_10C4` = CP210x, `VID_0403` = FTDI).
- Si aparece como "Dispositivo de interfaz humana (HID)" y no como COM, el USB no sirve con este script:
  queda el RS485 para otro día.
- **Anota siempre el VID/PID**, funcione o no: decide si el ESP32-S3 podrá leer este USB directamente (como
  anfitrión USB solo entiende CH34x, CP210x, FTDI y CDC-ACM estándar).

**Para la instalación definitiva sí hará falta RS485**: el D1 Mini no puede ser anfitrión USB. Compra un
módulo **MAX3485 a 3,3 V** (o uno TTL↔RS485 de dirección automática) y, si puedes, un adaptador USB-RS485
para probar desde el PC. Con el mapa validado mañana, en casa solo queda cambiar el transporte.

---

## 1. Esta noche (en casa)

- [ ] `pip install pyserial` y `python scripts/probe_inverter.py selftest` → `autoprueba OK`.
- [ ] Drivers CH340 y CP210x descargados en el portátil (por si no hay internet allí).
- [ ] Cable de impresora USB-A ↔ USB-B.

Lo siguiente, solo si consigues el módulo RS485:
- [ ] Flashear el puente en el D1 Mini de pruebas (no el maestro de casa):
  ```powershell
  pio run -e tools_bridge -t upload
  ```
- [ ] Cablear el módulo RS485 (abajo) y hacer la **prueba de mesa** sin inversor: debe barrer sin errores y
      terminar en "Nada. Revisa: …". Si dice "el puente no respondió READY", el puerto o el firmware están mal.
  ```powershell
  python scripts/probe_inverter.py ports
  ```
  ```powershell
  python scripts/probe_inverter.py scan --port COM7 --bridge
  ```
- [ ] Cargar el portátil; `git pull` hecho; este documento abierto sin conexión.

### Material
| Qué | Para qué |
|---|---|
| Portátil con Python + pyserial + este repo | Toda la sesión |
| D1 Mini con `tools_bridge` + cable USB de datos | Puente |
| Módulo RS485 a 3,3 V (MAX485/MAX3485, o uno de **dirección automática**) | Bus RS485 |
| Latiguillo RJ45 cortado (T568B) con los pines 2, 7, 8 pelados + 4 dupont | Conexión al puerto WIFI |
| Polímetro | Comprobar pines antes de conectar |
| Cable USB-A ↔ USB-B (de impresora) | Plan B por el USB del inversor |
| Adaptador USB-RS485 (si lo tienes) | Plan B sin D1 Mini |
| Divisor/duplicador RJ45 (opcional) | Plan C: husmear el dongle Wi-Fi original |

### Cableado módulo RS485 ↔ D1 Mini ↔ inversor
| Módulo | D1 Mini | Inversor (RJ45) |
|---|---|---|
| VCC | 3V3 | — |
| GND | G | pin 2 (GND) |
| RO | D7 (GPIO13) | — |
| DI | D8 (GPIO15) | — |
| DE + RE (puenteados) | D5 (GPIO14) | — (sin conectar si el módulo es automático) |
| A | — | pin 7 |
| B | — | pin 8 |

El pin 1 (+5 V) **no se conecta**: el D1 Mini se alimenta del USB del portátil. Mismos pines D7/D8 que el
maestro ([hardware.md](../hardware.md)).

---

## 2. En el sitio

Antes de tocar nada: foto de la placa de características, de la pantalla y de los ajustes que muestre
(tensión de batería, modo SBU/SUB/UTI). Pregunta si hay **dongle Wi-Fi** conectado y qué app usan.

### Paso 1 · Medir el puerto (2 min, inversor encendido, nada conectado)
Polímetro en DC, punta negra en pin 2:

| Medida | Esperado | Si no |
|---|---|---|
| pin 1 | ~5 V | Otro pinout: **para** y fotografía el puerto |
| pin 7 (A) | 1–4 V | |
| pin 8 (B) | 1–4 V, algo menor que A | A y B a 0 V = el puerto no está activo; prueba el plan B |

### Paso 2 · Plan C primero si hay dongle (5 min, opcional)
Si el dongle Wi-Fi original está puesto, es un maestro que ya habla el protocolo: escucharlo lo revela todo.
Con un duplicador RJ45, dongle y puente en paralelo (el puente **solo escucha**, DE queda en bajo):
```powershell
python scripts/probe_inverter.py sniff --port COM7 --bridge --baud 9600
```
Las líneas `<- petición: esclavo 1 fc 03 reg 0x0100 …` dan esclavo, función y registros que usa el
fabricante. Si sale basura, repite con `--baud 2400`, `19200`, `115200`. **Después desconecta el dongle**: dos
maestros a la vez chocan.

### Paso 3 · Barrido (2–5 min)
Dongle desconectado, puente al puerto WIFI:
```powershell
python scripts/probe_inverter.py scan --port COM7 --bridge
```
Se para en la primera respuesta con CRC válido y te escribe la orden siguiente. Cómo leer el resultado:

| Ves | Significa | Haz |
|---|---|---|
| `*** … DATOS` | Velocidad, esclavo y función correctos | Paso 4 |
| `*** … EXCEPCIÓN 0x02` | Hablas bien con él; ese registro no existe | Paso 4 igualmente |
| `*** … EXCEPCIÓN 0x01` con fc 04 | Solo admite 0x03 | Usa `--fc 3` |
| `basura …` en una velocidad | Hay señal pero no se entiende | Intercambia A y B y repite; luego `--all` |
| Nada en ninguna velocidad | Sin comunicación | Ver "Si nada responde" |

### Paso 3b · Identidad (30 s)
```powershell
python scripts/probe_inverter.py info --port COM7 --bridge --baud 9600 --slave 1
```
Si salen versiones razonables (p. ej. `1.04`) y un **n.º de serie legible**, el mapa SRNE es el bueno:
compáralo con la pegatina del inversor.

### Paso 4 · Volcado (5–10 min)
Con los valores que dio el barrido:
```powershell
python scripts/probe_inverter.py dump --port COM7 --bridge --baud 9600 --slave 1 --fc 3
```
Genera `logs/dump-*.csv` y al final repite la identidad. Tarda más si hay rangos que no contestan (se salta
el resto del rango tras 15 silencios). Los ajustes `0xE0xx/0xE2xx` también se vuelcan, solo leídos: sirven
para saber en casa cómo está configurado (tipo de batería, SBU…).

### Paso 5 · Vigilar y comparar con la pantalla (15–20 min) — la validación de verdad
```powershell
python scripts/probe_inverter.py watch --port COM7 --bridge --baud 9600 --slave 1
```
Cada 3 s imprime los registros clave del mapa SRNE candidato: crudo, invertido y decodificado. Apunta en la
tabla (la pantalla del inversor manda):

| Prueba | Qué cambia en pantalla | Registro candidato | ¿Coincide? |
|---|---|---|---|
| En reposo | Tensión de batería | 0x0101 (÷10) | |
| En reposo | SOC | 0x0100 | |
| En reposo | Tensión y frecuencia de salida | 0x0216, 0x0218 | |
| Encender una carga conocida (hervidor, secador) | W de carga, % carga | 0x021B, 0x021C, 0x021F | |
| Con la carga | Corriente de batería (signo al descargar) | 0x0102 | |
| Con sol | Tensión y potencia FV | 0x0107, 0x0109 | |
| Con red presente | Tensión/frecuencia de red | 0x0213, 0x0215 | |
| **Solo si el cliente lo permite:** bajar el magnetotérmico de entrada de red 1 min | Paso a batería | 0x0210 (4 = red → 5 = inversor), 0x0213 → 0 | |

Lo imprescindible para LoadPilot: **tensión de batería, presencia de red, potencia de carga y estado**. Si
esos cuatro coinciden, la visita es un éxito. Un registro que no coincida no es problema: está en el CSV y se
busca en casa. Para mirar otros registros sin parar: `--regs 0x0100,0x0213,0x021B`.

### Paso 6 · Antes de irte
- [ ] Dongle Wi-Fi conectado de nuevo y la app del cliente funcionando.
- [ ] `logs/probe-*.log` y `logs/dump-*.csv` en el portátil (cópialos al móvil por si acaso).
- [ ] Fotos: pantalla durante la prueba con carga, placa de características, puerto con el cable puesto.
- [ ] Anotar: dónde irá el maestro, distancia al router, si hay 5 V del pin 1 para alimentarlo (ahorra fuente).

---

## Si nada responde

En este orden, repitiendo `scan` tras cada cambio:
1. **A/B invertidos** (lo más común): intercambia los cables de los pines 7 y 8.
2. **DE/RE**: con un MAX485, comprueba que DE y RE van juntos a D5. Con un módulo automático, D5 suelto.
3. **GND común**: el GND del módulo al pin 2.
4. **Puerto equivocado**: ¿estás en WIFI y no en RS485/CAN?
5. **El dongle sigue conectado** en otro puerto o en paralelo.
6. **USB-B** (si estabas con el puente): cable de impresora del inversor al portátil. Si aparece un COM nuevo en `ports`:
   ```powershell
   python scripts/probe_inverter.py scan --port COM9
   ```
   (sin `--bridge`). Si responde, el protocolo queda identificado igual aunque el RS485 falle hoy.
7. **Plan B', adaptador USB-RS485** en el puerto WIFI, también sin `--bridge`: descarta el D1 Mini y el módulo.

Si tampoco: `scan --all` y guarda el log; la basura con CRC inválido a una velocidad concreta ya dice mucho.

---

## En casa
Con el log y el CSV: crear `docs/inverters/srne.md` (como [sumry.md](sumry.md)), escribir `SrneDriver`
junto a [SumryDriver](../../lib/inverter/SumryDriver.cpp) con las tramas reales capturadas como autoprueba,
y probarlo con el puente antes de la instalación.
