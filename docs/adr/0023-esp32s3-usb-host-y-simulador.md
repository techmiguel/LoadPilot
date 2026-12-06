# 0023 · ESP32-S3 como host USB del inversor SPI-10K-UP y simulador en la PC

Estado: aceptada · 2026-12-06 · amplía [0002](0002-solo-lectura-inversor.md) y [0003](0003-plataformas.md)

**Contexto:** el inversor del cliente (SPI-10K-UP) se lee por su USB-B, que lleva un CH340 dentro (visita del
27/11/2026, [spi_10k_up.md](../inverters/spi_10k_up.md)). Es Modbus RTU SRNE a 9600 bd, solo contesta al esclavo 255
y responde con la dirección 0x02. En casa no hay inversor ni adaptadores USB-serie: solo la placa ESP32-S3, cuyo
único USB va a su propio CH340 (UART0).

**Decisión:**
- El maestro de producción es un **ESP32-S3** (Arduino-ESP32 3.x con pioarduino) que hace de **host USB**: el USB
  nativo (GPIO19 D−, GPIO20 D+) va a un conector USB-A hembra con 5 V. El CH340 se maneja con los drivers de
  Espressif (`usb_host_cdc_acm` + CH34x de esp-usb) envueltos en un `Stream` (`UsbSerialHost`).
- El driver `SrneDriver` recibe un `Stream&`: el mismo código lee por USB (producción) o por la UART0 (pruebas).
- `parseRead` acepta cualquier dirección de respuesta cuando se pregunta al esclavo 255.
- Para probar sin inversor, un **simulador en la PC** (`tools/srne_sim`, Python + tkinter) contesta como el
  inversor real (mismos registros, misma rareza de direcciones, fallos inyectables). En el entorno `esp32s3_pcsim`
  el Modbus va por el único cable USB de la placa, compartido con el log; el simulador separa las tramas Modbus
  (binarias con CRC) del texto del log y muestra los dos.
- Sigue siendo **solo lectura**: el simulador contesta "función no soportada" a cualquier escritura y la marca.

**Consecuencias:**
- Hay que soldar o cablear el USB-A hembra; el puerto de la placa queda para alimentación y log.
- `esp32s3_pcsim` no prueba el host USB. Para eso hace falta un dispositivo CH340: el inversor o un adaptador
  barato (entorno `esp32s3_usbloop`, que reenvía su UART al simulador).
- El estado 0x0210 y el signo de la corriente quedan sin validar hasta la próxima visita; la red se detecta por
  tensión.
