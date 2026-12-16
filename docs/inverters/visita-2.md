# Segunda visita: LoadPilot (ESP32-S3) conectado al SPI-10K-UP

Objetivo: dejar el maestro leyendo el inversor real por su USB y comprobar que LoadPilot funciona con él: lecturas,
web, Telegram, un SmartRele y lo que quedó sin validar en la primera visita ([spi_10k_up.md](spi_10k_up.md)).

**Solo lectura.** LoadPilot nunca escribe en el inversor (ADR 0002): solo pregunta registros (función 0x03). No hay
nada que se pueda desconfigurar en el inversor.

## Material

- Placa ESP32-S3 con el USB-A para el inversor ([hardware.md](../hardware.md#placa-perforada)) y su cable micro-USB
  corto y bueno.
- Cable de impresora USB A–B (≤ 1,8 m).
- Portátil con el repositorio, Python y pyserial (`pip install pyserial`). Hace de alimentación y de lector del log.
- Cargador de 5 V ≥ 1 A, por si la placa se queda instalada.
- Un SmartRele (ESP-12F) con firmware 1.4.1 y una lámpara para enchufarle (algo que se pueda apagar sin problema).
- Móvil con Telegram y, si allí no hay Wi-Fi, con el punto de acceso activado.

## En casa, antes de ir

1. **Firmware del inversor real** (no el del simulador):

   ```powershell
   pio run -e esp32s3 -t upload
   ```

   Guarda una copia del `.elf` de lo que grabaste (sirve para descifrar un fallo del log después):

   ```powershell
   Copy-Item .pio\build\esp32s3\firmware.elf out\visita-2-esp32s3.elf
   ```

2. **Arranque.** Con la placa en la PC: `python tools/esp32_log.py`. Debe salir `# telegram: activado`,
   `# USB: sin inversor (USB vacío)` y la web debe abrir (`http://loadpilot-s3.local` o la IP del log).
3. **Ajustes de la web** (se conservan al grabar): batería **48 V**, **Usar el % de batería del inversor** marcado
   (hasta saber si hay BMS) y **Solo observar** marcado.
4. **Wi-Fi del sitio.** En **Ajustes → Wi-Fi y Telegram** pon la red que habrá allí (la del cliente o el punto de acceso
   del móvil). Sin internet sigue funcionando todo menos Telegram, y la placa tiene su propia red
   (`LoadPilot-467fa3aa`, web en `http://192.168.4.1`).
5. **Prueba del USB-A** con un aparato que tenga CH340, por ejemplo un D1 Mini por su micro-USB:
   el log dice `# USB: inversor conectado (1A86:7523)` y, al quitarlo, `# USB: sin inversor`. Después habrá
   `# inversor sin datos` porque el D1 no contesta Modbus: es lo normal. Con un ratón: `aparato USB que no es un CH340`.

   *Opcional, la cadena completa:* dos placas con CH340 (D1 Mini) con su `RST` a `GND` (el ESP8266 queda dormido y
   no molesta), sus `TX`↔`RX` cruzados y `GND` común. Una al USB-A del S3, la otra a la PC con el simulador a
   **9600 bd** (`python tools/srne_sim/srne_sim.py`, Más opciones → Baudios 9600). La web del S3 debe mostrar lo que
   pongas en el simulador.
6. **SmartRele.** Grábale 1.4.1 y empareja con la placa como en la [guía](../GUIA.md#añadir-un-relé)
   (**Ajustes → Añadir relé**). Si se empareja en casa, allí ya funciona.

## En el inversor

### Conectar (en este orden)

1. Micro-USB de la placa al portátil y arranca el lector:

   ```powershell
   python tools/esp32_log.py
   ```

   Guarda todo en `logs/visita-AAMMDD-HHMMSS.log`. Escribe una nota y pulsa Enter para marcar lo que haces
   (`corto la red`, `pantalla: 52,8 V 31 °C`…); `q` y Enter para terminar.
2. Cable de impresora: **A en la placa, B en el inversor.** Nunca al micro-USB de la placa ni al portátil.
3. En el primer minuto el log debe decir, por este orden:
   - `# USB: inversor conectado (1A86:7523)`
   - `# inversor OK` y `SOC=… bat=…V … red=…V BYPASS` cada 5 s
   - `# inversor: n.º SR-2507290046-301680 · v8.20 · USB: inversor conectado` (al minuto)
   - `# srne: 0100=… 0101=… … · bloques …` una vez por minuto (los registros en crudo)

Si sale `# inversor sin datos: … silencio`, desenchufa y enchufa el cable de impresora y espera 30 s. Si sigue,
apunta lo que dice `# USB:` y sigue con el resto: el log lo explica después.

### Qué comprobar

Anota en el lector lo que diga la pantalla del inversor en cada punto (es lo que permite compararlo luego).

| # | Prueba | Qué hacer | Qué mirar |
|---|---|---|---|
| 1 | Lecturas | Compara la web (**Inversor**, abajo) con la pantalla: batería %, V, FV, red, consumo | Que coincidan |
| 2 | Lectura en bloque | Nada | Final de `# srne:`: `bloques BBBB` = acepta bloques; `1BB1` = solo de uno en uno (como en la 1.ª visita) |
| 3 | Signo de la corriente | Nota cuando la pantalla diga *cargando* y cuando diga *descargando* | `0102=` en `# srne:` (+ al cargar, si el signo es el supuesto) |
| 4 | Temperaturas | Nota las de la pantalla | `0220=`, `0221=`, `0222=` (÷10 °C) |
| 5 | BMS | ¿La pantalla muestra datos del BMS? Pregunta al cliente | Si no hay BMS: quita **Usar el % de batería del inversor** |
| 6 | **Corte de red** (con permiso) | Nota `corto la red`, baja el magnetotérmico de la entrada de red 2 min, nota `vuelve la red` y súbelo | `# inversor: modo …` y `0210=` (estado), `0213=` (red); web «Corte de red»; Telegram «🔌 Corte de red» y «⚡ Volvió la red» |
| 7 | Estabilidad | Deja todo funcionando 30 min mínimo | Que no haya líneas `!!` (reinicios) y que `fallidas` del `# resumen` sea casi 0 |

### SmartRele

Con la lámpara enchufada al SmartRele:

1. **Añadir relé** (si no se emparejó en casa): aparece en menos de un minuto. Nombre `Prueba`, plantilla
   **Solo con red**, Guardar (el maestro se reinicia).
2. Quita **Solo observar** (Ajustes). Desde la web: **Encender / Apagar** a mano; desde Telegram, el botón `Prueba`
   y `encender` / `apagar`. La lámpara debe obedecer en pocos segundos.
3. Durante la prueba 6 (corte de red): la lámpara se apaga en el corte y vuelve con la red.
4. **Cambiar qué hace** → **Siempre igual / encendido**, y luego **Quitar este relé**: comprueba que la web lo refleja.
5. Al terminar, vuelve a marcar **Solo observar** si la placa se queda instalada sin relés de verdad.

### Al terminar

1. `q` y Enter en el lector. El log queda en `logs/`; envíamelo o déjalo ahí (lo leo de esa carpeta).
2. Si la placa se queda: cámbiala al cargador de 5 V ≥ 1 A (el mismo micro-USB). Con ella sigue el log por la web
   (`/log`) y por Telegram.
