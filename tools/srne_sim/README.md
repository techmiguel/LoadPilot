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

1. Enchufa la placa ESP32-S3 (firmware del entorno `esp32s3_pcsim`), elige su puerto COM y pulsa **Conectar**.
   El puerto se abre con DTR y RTS apagados, así la placa no se reinicia. **Reiniciar ESP32** le da un pulso
   de reinicio normal.
2. Los **baudios** son los del enlace con el ESP32 (por defecto 115200). Aunque el enlace vaya más rápido, la
   respuesta tarda lo mismo que con el inversor real a 9600 bd.
3. Mientras el simulador tiene el puerto abierto, `pio device monitor` no puede usarlo: el log del ESP32 sale en
   la pestaña **Log del ESP32** (con "Guardar en archivo…").

### Mandos

- **RED: SÍ / NO**: con NO hay apagón (red a 0 V y 0 Hz, estado 0x0210 = 5).
- **SOC, fotovoltaica, consumo, temperatura**.
- **V batería**: automática con la curva 16S LiFePO4 (banco de 48 V; 99 % = 54,2 V como en la visita) o manual.
- **Estado 0x0210**: automático "como el real" (con red marcó 2), automático "según SRNE" (4) o un código fijo,
  para probar las hipótesis sin validar. Con un fallo activo, el automático pone 10.
- **Fallo 0x0204**: códigos del manual (cap. 7.1); se puede escribir otro número.
- **Física automática**: el SOC sube o baja según FV − consumo; con red, la batería recibe el sobrante FV más el
  "cargador de red". Velocidad ×1, ×60 o ×600. "Invertir signo de I batería" sirve para probar el otro signo de
  0x0102, que está sin validar.
- **Escenarios**: Día soleado · Nublado · Noche · Apagón · Batería baja · Fallo · Sobrecarga.
- **Comunicación**: desconectado, % de respuestas perdidas, % de CRC malo, retraso extra, bloque máximo (1 = como
  el real hasta que se valide; el driver lee bloques de hasta 20) y qué hacer si piden un bloque mayor
  (excepción 02, excepción 03 o no contestar). También el esclavo al que contesta (255) y la dirección con la que
  responde (0x02).
- **Valores del volcado real** vuelve a los valores de la visita. **Guardar/Cargar perfil** usa un JSON.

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
