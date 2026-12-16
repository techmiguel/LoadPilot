# Simulador del inversor SRNE SPI-10K-UP

Hace de inversor en la PC para probar LoadPilot en casa. Contesta por Modbus RTU igual que el equipo del cliente
(visita del 27/11/2026), con sus rarezas, y deja cambiar los valores desde una ventana.

## Instalar

Python 3.8 o más nuevo, con tkinter (viene con el instalador de python.org) y pyserial:

```powershell
pip install pyserial
```

## Usar

```powershell
python tools/srne_sim/srne_sim.py
```

1. Enchufa la placa ESP32-S3 (firmware del entorno `esp32s3_pcsim`), elige su puerto COM (arriba) y pulsa **Conectar**.
   El puerto se abre con DTR y RTS apagados, así la placa no se reinicia. **Reiniciar ESP32** le da un pulso
   de reinicio normal.
2. Los **baudios** (Más opciones) son los del enlace con el ESP32 (por defecto 115200). Aunque el enlace vaya más rápido, la
   respuesta tarda lo mismo que con el inversor real a 9600 bd.
3. Mientras el simulador tiene el puerto abierto, `pio device monitor` no puede usarlo: el log del ESP32 sale en
   la pestaña **Log del ESP32** (con "Guardar en archivo…").

### La ventana

Tiene el mismo estilo que la web de LoadPilot y tres tarjetas:

- **El inversor** (lo que cambias): botón **Hay red / Apagón**, Batería %, Solar, Consumo, Temperatura y Fallo.
  Debajo de Batería se ve la tensión y la corriente que resultan (curva 16S LiFePO4, 48 V; 99 % = 54,2 V).
- **Lo que debe mostrar la web**: la pila, la línea de estado y la lista «Inversor» de la web, calculadas igual que
  el firmware. Sirve también cuando mueves los mandos a tu gusto.
- **Prueba guiada**: 13 pasos (red, batería, sol, apagón, batería muy baja, sobrecarga, fallo, sin comunicación).
  Cada paso pone los valores solo; compara con la web del móvil. La misma lista para imprimir está en
  [PRUEBA.md](PRUEBA.md) (`python srne_sim.py --prueba > PRUEBA.md` la regenera). Debajo, **situaciones rápidas**.

Pestañas de abajo: **Log del ESP32**, **Tráfico Modbus**, **Registros** (los 19 que lee LoadPilot) y
**Más opciones**:

- **Comunicación**: inversor desconectado, % de respuestas perdidas, % de CRC malo, retraso extra, bloque máximo
  (1 = como el real hasta que se valide) y qué hacer si piden un bloque mayor. También el esclavo al que contesta
  (255) y la dirección con la que responde (0x02).
- **Batería e inversor**: tensión automática o manual, estado 0x0210 (automático "como el real" = 2 con red,
  "según SRNE" = 4, o un código fijo) e invertir el signo de la corriente (0x0102 está sin validar).
- **Física**: el SOC sube o baja solo según FV − consumo (con red, la red carga con el "cargador de red"), a
  ×1, ×60 o ×600. Baudios del enlace y **Guardar/Cargar perfil** (JSON).

### Qué hace como el real

- Solo contesta si le preguntan como **esclavo 255**, y responde con la dirección **0x02**:
  `ff 03 01 00 00 01 90 28` → `02 03 02 00 63 bc 6d` (SOC 99 %).
- Funciones 0x03 y 0x04. Registro inexistente → excepción 02.
- **Cualquier escritura** (0x05, 0x06, 0x0F, 0x10) → excepción 01 y una franja roja arriba: LoadPilot nunca debe
  escribir en el inversor.
- El resto de registros (identidad, n.º de serie, versiones, ajustes E0xx/E2xx) son los del volcado
  `spi_10k_up_dump.csv`.

### Cable compartido

Por el mismo USB llegan las peticiones Modbus y el log de texto del ESP32. El simulador reconoce como petición
cualquier trama con dirección, función y CRC correctos; todo lo demás es log. Para que no se mezclen, el firmware
no debe escribir log en medio de una petición.

## Sin ventana

```powershell
python tools/srne_sim/srne_sim.py --headless --port COM5 --scenario apagon
```

Imprime el log del ESP32 y el tráfico Modbus. Otras opciones: `--baud`, `--perfil archivo.json`, `--fisica`,
`--velocidad 60`, `--duracion 120` (segundos) y `--listar-puertos`. Sale con código 1 si recibió alguna escritura.

## Pruebas

```powershell
python -m pytest tools/srne_sim
```
