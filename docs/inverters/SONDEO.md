# Sondeo del PowMr POW-SunSmart 6.5KP (visita de campo)

**Único objetivo:** salir con el protocolo **identificado y validado contra la pantalla**, y con los datos crudos
para desarrollar todo el software en casa. No se instala nada y **nada se escribe en el inversor**: el script
solo construye lecturas 0x03/0x04 ([ADR 0002](../adr/0002-solo-lectura-inversor.md)). Unos 45 min.

**Cómo:** portátil + cable de impresora (USB-A ↔ USB-B) al puerto **USB-B** del inversor +
[`scripts/probe_inverter.py`](../../scripts/probe_inverter.py). Sin módulos ni soldaduras.

Por qué este camino:
- El manual dice que es un equipo **SRNE** de marca blanca y que el USB-B es para el software de PC de SRNE.
- SolarAssistant conecta los POW-SunSmart SP5K/10KP "como SRNE" indistintamente por RS485, USB-B o dongle:
  **es el mismo protocolo** en los tres puertos. Lo que se valide por USB vale para el RS485 de la instalación.
- El D1 Mini no hace falta mañana. El transporte definitivo (RS485 en el ESP32-S3) se resuelve en casa.

---

## Lo que esperamos encontrar

Tres proyectos probados en equipos SRNE reales coinciden (el 6.5KP no aparece en ninguno, por eso hay que validar):
[RAR/esphome-srne-inverter](https://github.com/RAR/esphome-srne-inverter) (Anenji 12 kW),
[GaryJS3/InverterMonitor](https://github.com/GaryJS3/InverterMonitor) (SunGold SPH8048) y
[ha-solarman `srne_asf.yaml`](https://github.com/davidrapan/ha-solarman/blob/main/custom_components/solarman/inverter_definitions/srne_asf.yaml).

- **Modbus RTU, 9600 8N1, esclavo 1, función 0x03, orden de bytes estándar** (no invertido como el Sumry).
- ~50 ms de silencio entre peticiones (el script ya lo respeta); bloques de 16 registros como mucho.
- `0x0200–0x0207` y `0x0211` pueden no contestar en algunos firmwares: es normal.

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
| 0x021B / 0x021C / 0x021F | Carga: W / VA / % | 1 | ⚠️ GaryJS3 los lee como VA / VA / FP×0,01: **se decide con una carga conocida** |
| 0x0014–0x0017 | Versiones | 100 = v1.00 | |
| 0x0035–0x0048 | N.º de serie | ASCII en el byte bajo | legible = mapa correcto |
| 0xE204 | Prioridad de salida | 0 SOL, 1 UTI, 2 SBU | solo se lee |

---

## Esta noche

- [ ] En el portátil: `pip install pyserial`, `git pull` de la rama `sondeo-srne` y la autoprueba:
  ```powershell
  python scripts/probe_inverter.py selftest
  ```
  Debe decir `autoprueba OK`.
- [ ] Descargar e **instalar ya** los drivers USB-serie de las webs oficiales: **CH340** (WCH) y **CP210x**
      (Silicon Labs). FTDI suele venir con Windows. Allí puede no haber internet.
- [ ] Cable de impresora USB-A ↔ USB-B (de datos: si sirve para una impresora, sirve).
- [ ] Batería del portátil cargada: mañana se trabaja **desenchufado del cargador** (ver paso 1).
- [ ] Este documento abierto sin conexión (o impreso).
- [ ] *Recomendado, no imprescindible:* si puedes comprar un **adaptador USB-RS485** (tipo pendrive con
      bornes A/B), llévalo. Es el único plan B si el USB-B falla, y en casa será la herramienta de banco.

---

## En el sitio: una sola orden

Conecta el cable cuando el script lo pida y sigue sus instrucciones. Doble clic en `scripts\visita.cmd`, o:
```powershell
python scripts/probe_inverter.py visita
```
Hace todo seguido y en orden: autoprueba → detecta el puerto nuevo y **anota su VID/PID** → barrido →
identidad (te pide el n.º de serie de la pegatina para compararlo) → volcado completo → las 4 pruebas
contra la pantalla (reposo, carga conocida, sol, corte de red; las dos últimas se pueden saltar). En cada
prueba lee cada 2 s hasta que pulses una tecla y luego te pregunta qué marca la pantalla y si coincide.

Al terminar escribe **`LISTO. Envía este archivo: …\logs\visita-<fecha>.zip`**: ese zip es lo único que hay
que mandar (log, volcado CSV y `validacion.csv` con la tabla rellena). Si algo se corta o da error, el zip se
genera igual con lo que haya.

Los pasos de abajo explican qué hace cada fase y sirven para repetir una suelta con su orden propia.

### Paso 0 · Fotos (2 min)
Placa de características (modelo, n.º de serie), pantalla en reposo, y si se puede la pantalla de ajustes
(tipo de batería, prioridad de salida). Pregunta si usan **dongle Wi-Fi** y qué app.

### Paso 1 · Conectar (3 min)
1. **Portátil desenchufado de su cargador** (solo batería): evita bucles de masa entre el cargador y el
   inversor.
2. Cable de impresora: USB-B del inversor (puerto 1 del manual, abajo a la izquierda) → portátil.
3. Lista los puertos y busca el nuevo:
   ```powershell
   python scripts/probe_inverter.py ports
   ```
4. **Anota el VID/PID, funcione o no** (Administrador de dispositivos → el dispositivo → Propiedades →
   Detalles → Id. de hardware). `VID_1A86` = CH340, `VID_10C4` = CP210x, `VID_0403` = FTDI.

| Ves | Haz |
|---|---|
| Un COM nuevo | Paso 2 con ese COM |
| "Dispositivo desconocido" | Instala el driver según el VID y vuelve a mirar |
| Solo "Dispositivo de interfaz humana (HID)" | El USB no es un puerto serie: ver "Si falla" |
| Nada nuevo al enchufar | Prueba otro cable y otro puerto del portátil; ver "Si falla" |

Si el cliente tiene el dongle Wi-Fi puesto en el RJ45 **WIFI**, puede quedarse: está en otro puerto. Si el
barrido falla, desconéctalo y repite (por si el inversor solo atiende un puerto a la vez).

### Paso 2 · Barrido (1–5 min)
```powershell
python scripts/probe_inverter.py scan --port COM9
```
Lo esperado es acertar en la primera petición (9600, esclavo 1, `0x0100`). Se para en la primera respuesta
válida y escribe la orden siguiente con los valores encontrados: si no son 9600 / esclavo 1, añade
`--baud … --slave …` a todas las órdenes siguientes.

| Ves | Significa | Haz |
|---|---|---|
| `*** … DATOS` | Velocidad, esclavo y función correctos | Paso 3 |
| `*** … EXCEPCIÓN 0x02` | Comunicación correcta; ese registro no existe | Paso 3 igualmente |
| `*** … EXCEPCIÓN 0x01` con fc 04 | Solo admite 0x03 | Nada, es lo esperado |
| `basura …` a una velocidad | Hay señal pero no se entiende | `scan --all` y guarda el log; ver "Si falla" |
| Nada en ninguna velocidad | No contesta por este puerto | Ver "Si falla" |

### Paso 3 · Identidad (30 s) — primera validación
```powershell
python scripts/probe_inverter.py info --port COM9
```
Versiones razonables (p. ej. `1.04`) y un **n.º de serie legible que coincide con la pegatina** = el mapa
SRNE es el de este inversor.

### Paso 4 · Volcado completo (5–10 min)
```powershell
python scripts/probe_inverter.py dump --port COM9
```
Lee uno a uno todos los rangos conocidos (SRNE `0x00xx`, `0x01xx`, `0x02xx`, ajustes `0xE0xx/0xE2xx`, energía
`0xF0xx`, y por si acaso los del PowMr/Sumry) y guarda `logs/dump-*.csv`. Es la materia prima para casa.

### Paso 5 · Validar contra la pantalla (15–20 min) — lo importante
```powershell
python scripts/probe_inverter.py watch --port COM9
```
Cada 3 s imprime cada registro clave: crudo, con bytes invertidos y decodificado. **La pantalla del inversor
manda.** Rellena la tabla (una foto de la pantalla junto al portátil en cada prueba vale como evidencia):

| # | Prueba | Mira en pantalla | Registro | ¿Coincide? |
|---|---|---|---|---|
| 1 | En reposo | Tensión de batería | 0x0101 | |
| 2 | En reposo | SOC | 0x0100 | |
| 3 | En reposo | Tensión y frecuencia de salida | 0x0216, 0x0218 | |
| 4 | En reposo | Estado (red o batería) | 0x0210 (4 / 5) | |
| 5 | Encender una carga conocida (hervidor, secador: ~1000–2000 W) | W y % de carga | 0x021B, 0x021C, 0x021F | |
| 6 | Con la carga | Corriente de batería y su signo | 0x0102 | |
| 7 | Con red presente | Tensión y frecuencia de red | 0x0213, 0x0215 | |
| 8 | Con sol | Tensión y potencia FV | 0x0107, 0x0109 | |
| 9 | **Solo si el cliente lo permite:** bajar 1 min el magnetotérmico de entrada de red | Paso a batería y vuelta | 0x0210 (4 → 5 → 4), 0x0213 → 0 | |

La prueba 5 resuelve la duda de `0x021B/0x021C/0x021F`: con un hervidor (factor de potencia ~1) W y VA son
casi iguales, así que compara también con una carga de motor o un cargador si hay uno a mano. Para leer
otros registros sin parar: `watch --port COM9 --regs 0x0100,0x0213,0x021B`.

**La visita es un éxito si coinciden 1, 4, 5 y 7** (batería, estado, carga y red): es lo que necesita
LoadPilot para decidir. Lo que no coincida no es un problema: está en el CSV y se busca en casa.

### Paso 6 · Antes de irte
- [ ] `logs/probe-*.log` y `logs/dump-*.csv` en el portátil; cópialos al móvil o a la nube.
- [ ] Tabla del paso 5 rellena, fotos hechas, VID/PID anotado.
- [ ] Dongle y cables del cliente como estaban.
- [ ] Para la instalación: dónde irá el maestro, distancia al router y al RJ45 **WIFI** (allí irá el RS485).

---

## Si falla

En este orden:
1. **Repite el barrido sin el dongle Wi-Fi** conectado (algunos equipos solo atienden un puerto).
2. **Otro cable y otro puerto USB** del portátil; comprueba que el cable es de datos.
3. **Driver**: con el VID/PID, instala el que toca y repite.
4. **`scan --all`** y guarda el log: si a alguna velocidad sale "basura", hay comunicación a otra velocidad u
   otro protocolo (p. ej. ASCII tipo Voltronic); el log basta para estudiarlo en casa.
5. **Adaptador USB-RS485** (si lo conseguiste) en el RJ45 **WIFI** (no en el RS485/CAN, que es del BMS):
   cable T568B, **pin 7 → A, pin 8 → B, pin 2 → GND**; el **pin 1 da +5 V: no lo conectes**. Mismas órdenes
   con su COM. Si no contesta, intercambia A y B.
   > ⚠️ No uses el cable del Sumry: allí el pin 8 era GND; aquí es RS485-B.

Si nada de esto funciona, la visita no es en vano: fotos, VID/PID y logs permiten preparar la siguiente.

---

## En casa

Con el log, el CSV y la tabla: crear `docs/inverters/srne.md` (como [sumry.md](sumry.md)), escribir
`SrneDriver` junto a [SumryDriver](../../lib/inverter/SumryDriver.cpp) usando las tramas reales capturadas como
autoprueba, y elegir el transporte del ESP32-S3 (RS485 al puerto WIFI).

---

## Anexo: puente D1 Mini + módulo RS485 (`tools_bridge`)

No hace falta mañana. Sirve para probar el RS485 con la misma cadena de hardware que llevará LoadPilot
cuando tengas un módulo RS485 a 3,3 V. Firmware: [`src/tools/rs485_bridge.cpp`](../../src/tools/rs485_bridge.cpp);
solo deja salir lecturas aunque el PC mande otra cosa. Se usa con las mismas órdenes añadiendo `--bridge`.

```powershell
pio run -e tools_bridge -t upload
```

| Módulo RS485 | D1 Mini | Inversor (RJ45 WIFI) |
|---|---|---|
| VCC | 3V3 | — |
| GND | G | pin 2 |
| RO | D7 (GPIO13) | — |
| DI | D8 (GPIO15) | — |
| DE + RE (puenteados) | D5 (GPIO14) | — (suelto si el módulo es automático) |
| A / B | — | pin 7 / pin 8 |

Con el bus RS485 también se puede **husmear el dongle Wi-Fi original** con un duplicador RJ45 (el puente solo
escucha): `sniff --port COM7 --bridge` muestra qué registros pide el fabricante.
