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

### Prototipo en casa

D1 Mini y módulo MAX3232 sobre placa perforada, leyendo el inversor Sumry. En servicio desde el 26/11/2026.

| Cara superior | Cara inferior |
|---|---|
| ![D1 Mini en la placa perforada, cara superior](img/home-d1mini-top.jpg) | ![Cara inferior con el módulo MAX3232](img/home-d1mini-bottom.jpg) |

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

### Placa perforada

![Conexiones en la placa perforada](esp32s3-placa-perforada.svg)

El firmware solo usa 5V, GND, GPIO19 y GPIO20. Los relés van por Wi-Fi (SmartRele), así que la placa lleva el
devkit, el USB-A para el inversor y protección:

| Pieza | Dónde | Para qué |
|---|---|---|
| Devkit en 2 tiras de pines hembra | | Se cambia sin desoldar |
| Módulo USB-A hembra (VBUS, D−, D+, GND) | Al lado de GPIO19/20 | El cable de impresora del inversor |
| F1: fusible rearmable (PTC) 500 mA | En el 5 V hacia VBUS | Un corto en el cable del inversor no tumba la placa |
| C1 100 µF + C2 100 nF | VBUS–GND, junto al USB-A | Picos al enchufar el inversor |
| C3 470 µF | 5V–GND, junto al devkit | Las caídas de tensión que reiniciaban la placa (*brownout*) |

Prototipo del cliente montado:

| Cara superior | Cara inferior |
|---|---|
| ![Devkit ESP32-S3 en la placa perforada, cara superior](img/client-esp32s3-top.jpg) | ![Cara inferior con el USB-A y los condensadores](img/client-esp32s3-bottom.jpg) |

- D+ y D− cortos (< 5 cm) y paralelos; no hacen falta resistencias (el S3 las lleva dentro).
- Una sola fuente: el USB de la placa con un cargador de 5 V ≥ 1 A. No metas otros 5 V por el pin 5V.
- Los electrolíticos tienen polaridad: la raya (−) a GND.
- Antes de enchufar, comprueba con el téster que no hay corto entre 5V y GND.
- El módulo va en el borde, con la boca hacia fuera. Su orden de patitas cambia según el fabricante: suelda según su
  serigrafía. Antes de enchufar el inversor, con la placa alimentada: VBUS respecto a GND del módulo = +5 V (si da
  −5 V están cruzados); D− y D+ casi 0 V.
- Cable de impresora USB A–B normal (≤ 1,8 m), directo: A en la placa, B en el inversor.
- Hay **dos CH340**: el del devkit (su micro-USB, alimentación y log) y el de dentro del inversor (visita: COM nuevo
  `1A86:7523` que respondió con el n.º de serie de la pegatina). El cable del inversor nunca va al micro-USB del devkit:
  serían dos aparatos USB frente a frente.
- Prueba final sin inversor (firmware `esp32s3`): un ratón o un pendrive en el USB-A → la hoja «Inversor» de la web
  dice «USB: aparato USB que no es un CH340». Eso confirma 5 V, GND, D+ y D−. Fuente de los pines: Espressif,
  «USB OTG Console» (GPIO19 = D−, GPIO20 = D+).

**Pruebas en casa sin inversor** (entorno `esp32s3_pcsim`): no hace falta el USB-A. El Modbus va por el mismo cable
USB de la placa hacia el simulador de la PC ([tools/srne_sim](../tools/srne_sim/README.md)), que también muestra el
log. Para probar el host USB hace falta un aparato con CH340: el inversor, o un adaptador USB-serie CH340 con su
TX/RX conectados a otro adaptador en la PC con el simulador.
