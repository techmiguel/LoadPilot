# 0020 · Firmware de los relés desde Telegram, por ESP-NOW

Estado: aceptada · 2026-11-29

**Contexto:** el usuario quiere actualizar también los relés a distancia, desde el mismo bot. Se pensó que el relé
se conectara un momento a la Wi-Fi y descargara la imagen del maestro por HTTP, pero eso exige darle por radio la
clave de una red y no funciona sin router.

**Decisión:**
- Un admin envía el `.bin` al bot. El maestro lo descarga a LittleFS (`/fw.bin`), comprueba la cabecera de imagen
  de ESP8266, calcula su SHA-256 y lee su **marca**: `LOADPILOT-FW:<placa>:<versión>` o
  `SMARTRELE-FW:<placa>:<versión>` (`FwInfo`; un prefijo suelto no cuenta, y una imagen con las dos se rechaza).
- El bot ofrece solo lo que tiene sentido: "Instalar en LoadPilot" si es del maestro y de su placa, o un botón por
  relé que habla ESP-NOW (y "Todos") si es de SmartRele.
- La imagen viaja **por ESP-NOW en trozos de 200 bytes, de parada y espera**: OtaBegin (autenticado, con tamaño y
  SHA-256) → OtaData → OtaEnd. El relé dice en cada respuesta qué offset espera, así se recupera de trozos perdidos.
  Varios trozos por vuelta del bucle (40 ms): el control del resto no se para.
- El relé escribe en la segunda mitad de su flash y **solo instala** si coinciden tamaño y SHA-256, la cabecera es
  de ESP8266 y la marca es `SMARTRELE-FW` de **su** placa. Si no, la descarta; si el maestro deja de enviar 20 s,
  también. Luego se reinicia, se anuncia con la versión nueva y el maestro le devuelve su orden.
- De uno en uno; el bot muestra el progreso cada 20 % y el resultado ("Nevera: 1.3.0 → 1.4.0").

**Consecuencias:**
- Funciona sin router y sin dar ninguna clave de Wi-Fi al relé.
- La carga del relé se corta unos segundos al reiniciar (el bot lo avisa antes). Con "estado al encender = último"
  en el relé, el corte es aún menor.
- El ESP8266 no vuelve solo a la versión anterior: una versión que no arranque obliga a ir con el cable. Por eso cada
  versión de SmartRele se prueba antes en un relé de banco.
- El primer paso a 1.4 se hace una vez por la web del relé (las versiones antiguas no hablan ESP-NOW).
- El firmware del maestro también pasa por LittleFS antes de escribirse (antes iba directo a la flash).
