# Cableado (instalación de referencia)

## Puerto RJ45 del inversor (etiquetado "RS232", cable T568B)

Medido respecto al pin 8 (GND), con el inversor en reposo:

| Pin | Color T568B | Medida | Función | Conexión |
|---|---|---|---|---|
| 1 | Blanco-naranja | −13 V | TX del inversor | → R1IN del MAX3232 |
| 2 | Naranja | 0 V | RX del inversor | ← T1OUT del MAX3232 |
| 4 | Azul | +13 V | Alimentación del inversor (~12 V) | **Sin conectar** |
| 3, 5, 6, 7 | — | ~0 V | Sin identificar | Sin conectar |
| 8 | Marrón | — | GND | → GND del MAX3232 |

El pinout coincide con el documentado para PowMr (pin 1 TX, pin 2 RX, pin 4 +12 V, pin 8 GND).

## MAX3232 ↔ D1 Mini

| MAX3232 | D1 Mini | Nota |
|---|---|---|
| VCC | 3V3 | El módulo trabaja a 3,3 V |
| GND | G | |
| R1OUT | **D7 (GPIO13)** | RX de la UART0 intercambiada (`Serial.swap()`) |
| T1IN | **D8 (GPIO15)** | TX de la UART0 intercambiada |
| — | D4 (GPIO2) | Mensajes del maestro (`Serial1`, solo TX, 115200) |

Línea al inversor: **2400 baudios 8N1** por UART hardware ([ADR 0017](adr/0017-uart-hardware.md)). El USB
sigue sirviendo para flashear, pero el maestro ya no escribe mensajes en él: se leen en `http://<maestro>/`
(últimos 2 KB) o con un adaptador USB-serie en D4. Las herramientas `tools_*` usan los mismos pines D7/D8.

## ESP32-S3 ↔ SPI-10K-UP (cliente, ADR 0023)

El inversor se lee por su **USB-B** (cable de impresora), que lleva un CH340 dentro. El ESP32-S3 hace de host USB
con su USB nativo, que en la placa de pruebas no tiene conector: se cablea un **USB-A hembra** en la protoboard.

| USB-A hembra | ESP32-S3 | Nota |
|---|---|---|
| VBUS (pin 1, rojo) | 5V de la placa | El CH340 del inversor puede necesitarlo para presentarse |
| D− (pin 2, blanco) | GPIO19 | Cables cortos y juntos (USB 12 Mbit/s) |
| D+ (pin 3, verde) | GPIO20 | |
| GND (pin 4, negro) | GND | |

- El USB de la placa (su propio CH340, UART0) queda para **alimentación y log** a 115200 bd.
- Antes de cablear, confirmar en el pinout de la placa que GPIO19/20 salen a los conectores y no se usan para otra
  cosa.
- En campo: fuente de 5 V ≥ 1 A para la placa (el CH340 del inversor consume poco).

**Pruebas en casa sin inversor** (entorno `esp32s3_pcsim`): no hace falta el USB-A. El Modbus va por el mismo cable
USB de la placa hacia el simulador de la PC ([tools/srne_sim](../tools/srne_sim/README.md)), que también muestra el
log. Para probar el host USB hace falta un aparato con CH340: el inversor, o un adaptador USB-serie CH340 con su
TX/RX conectados a otro adaptador en la PC con el simulador.
