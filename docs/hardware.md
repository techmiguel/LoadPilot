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
| R1OUT | D5 (GPIO14) | RX por software |
| T1IN | D6 (GPIO12) | TX por software |

`UART0` (USB) queda libre para depuración a 115200 baudios. La línea serie al inversor es
`SoftwareSerial` a **2400 baudios 8N1** (plan §11: riesgo de perder bits con Wi-Fi; mitigado con CRC y
reintentos, plan B `Serial.swap()`).
