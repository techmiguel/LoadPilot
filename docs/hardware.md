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
