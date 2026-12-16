# Prueba completa: reglas + SmartRele con LoadPilot ESP32-S3 y el simulador

Objetivo: comprobar, con un SmartRele (ESP-12F) de verdad y el inversor simulado en la PC, que el maestro ESP32-S3
enciende y apaga el relé como dicen sus reglas, que «Encender/Apagar» a mano funciona siempre (también sin datos del
inversor) y que «Guardar todo» guarda varios cambios con un solo reinicio.

Firmware cargado: `esp32s3_pcsim` (el Modbus va por el mismo USB de la placa hacia el simulador).
Tiempos que conviene tener en la cabeza:

| Qué | Cuánto |
|---|---|
| El maestro lee el inversor | cada 5 s |
| Cambio de red (sí/no) confirmado | 30 s |
| Condiciones de batería (SOC) confirmadas | 60 s |
| Sin datos del inversor → «Sin datos», reglas congeladas | 30 s |
| Nevera/esencial: tiempo mínimo apagado (compresor) | 3 min |
| Protección de batería (lo no esencial) | por debajo del % de Ajustes; se libera 5 % por encima |

Cada paso dice **qué hacer**, **qué ver en la web**, **qué hace el relé** y **la línea del log** que lo confirma
(`> Ventilador: …` es el maestro ordenando al relé).

---

## 0. Preparar (una vez)

1. ESP32-S3 por su micro-USB a la PC. SmartRele enchufado, a unos metros del maestro.
2. Abre el simulador: `python tools/srne_sim/srne_sim.py`. Puerto **COM3** (115200) → **Conectar**.
   - En la pestaña «Log del ESP32» sale arriba: `# Este log se guarda solo en …\logs\sim-AAMMDD-HHMMSS.log`.
     Ese archivo es el que reviso después: no hace falta guardar nada a mano.
   - En «Más opciones», deja **sin marcar** «Física: la batería se carga y descarga sola» (así el SOC solo cambia
     cuando tú lo mueves) y «Inversor desconectado».
3. Simulador: pulsa el escenario **Noche** (red sí, sol 0 W, consumo 1200 W) y pon **Batería 80 %**.
4. Web: `http://loadpilot-s3.local` si el maestro está en tu Wi-Fi; si no, conéctate a su Wi-Fi propia
   (`LoadPilot-…`: el nombre exacto sale al arrancar en el log, `# Wi-Fi propia: …`) → `http://192.168.4.1`.
   Entra con la contraseña del maestro.
5. Comprueba: arriba «Con red», batería **80 %**; en «Inversor», «Lecturas: bien».
   - Log: `# inversor OK` y líneas `SOC=80.0% … red=… V BYPASS`.

## 1. «Guardar todo»: varios cambios, un solo reinicio

1. Ajustes: desmarca **Solo observar**; batería **48 V**; en «Más opciones», marca **Usar el % de batería del
   inversor**; «Apagar lo no esencial con menos de» **20 %**.
   - Abajo aparece la barra **Cambios sin guardar · Descartar · Guardar todo**. No pulses todavía.
2. Toca el relé **Ventilador** → «Cambiar qué hace» → **Solo con red** → **Listo**. La barra sigue ahí.
3. Pulsa **Guardar todo**.
   - Esperado: un solo «Guardado. El maestro se reinicia…» y la página se recarga a los ~12 s.
   - Log: **una sola vez** `LOADPILOT-FW:esp32s3:… · reinicio: …` y después
     `# configuración: 1 relés, CONTROL ACTIVO` y `# Ventilador: por ESP-NOW (SmartRele 1.4.1)`.
4. Vuelve a Ajustes: todo lo cambiado sigue así. Sin barra.

> «Descartar» deshace todo lo apuntado sin tocar el maestro. Si cierras la pestaña con cambios, el navegador avisa.

## 2. Encender / Apagar a mano (el fallo de hoy)

Con el relé en «Solo con red» y red sí, el relé está **encendido** por su regla.

1. Toca **Ventilador** → **Apagar**.
   - Relé: se apaga en ≤ 5 s. Web: «Apagado por ti · automático en 2 h».
   - Log: `> Ventilador: APAGADO · forzado por el usuario`.
2. **Volver a automático ya** → se vuelve a encender (`> Ventilador: ENCENDIDO · regla 1`).
3. **Sin datos del inversor** (lo que pasaba hoy, con el firmware del ratón no había inversor):
   - Simulador → «Más opciones» → marca **Inversor desconectado**.
   - A los ~30 s: web «Sin datos del inversor»; log `# inversor sin datos: decisiones congeladas`. El relé **no
     cambia** (sigue con su última orden).
   - Toca **Apagar**: el relé **se apaga** en ≤ 5 s (antes no hacía nada).
     Log: `> Ventilador: APAGADO · forzado por el usuario`.
   - **Encender**: se enciende. Desmarca **Inversor desconectado** → `# inversor OK`. Pulsa **Volver a automático ya**.

## 3. «Solo con red»

1. Simulador: **Apagón** (botón grande «Apagón · sin red»).
   - ~35–40 s: relé **apagado**. Web «Corte de red».
   - Log: `## sim · Corte de red …`, luego `> Ventilador: APAGADO · por defecto`.
2. Vuelve la red («⚡ Hay red»): ~35–40 s después **encendido** (`> Ventilador: ENCENDIDO · regla 1`).
3. Un corte de menos de 30 s (quitar y poner la red rápido) **no** debe mover el relé.

## 4. «Solo en corte de red» (luz de emergencia)

Configura (y **Guardar todo**): Ventilador → **Solo en corte de red**, «se apaga **1** min después de volver la red».

1. Con red: relé **apagado**.
2. **Apagón**: ~35 s → **encendido** (`ENCENDIDO · regla 1`).
3. Vuelve la red: sigue encendido **1 min** más (+30 s de confirmación) y se apaga (`APAGADO · por defecto`).

## 5. «Nevera o esencial» (racionar en el apagón)

Configura: Ventilador → **Nevera o esencial**: en corte, **5** min encendido / **5** min apagado; en «Más opciones»,
«Si la batería baja de **40** %: **5** min encendido, **10** min apagado».

1. Con red: **encendido** (`ENCENDIDO · regla 1`).
2. **Apagón**: ~35 s → `RUTINA 5/5 min`. El SmartRele alterna solo: 5 min encendido, 5 apagado (la web dice «Se
   apaga en…» / «Se enciende en…»).
3. Batería **35 %** (por debajo de 40): ~60 s después → `RUTINA 5/10 min` (austera).
4. Batería **15 %** (por debajo del 20 % de protección): **sigue racionando**: lo esencial no lo corta la
   protección de batería.
5. Vuelve la red → **encendido**. Si estaba apagado hace menos de 3 min, espera a cumplirlos («Espera … para proteger
   el motor»; `tiempo minimo apagado`).

## 6. Protección de batería (lo no esencial)

Configura: Ventilador → **Siempre igual: encendido**. Batería 80 %.

1. Batería **15 %** → relé **apagado** casi enseguida. Web: aviso «Batería muy baja…» y en el relé «apagado para
   proteger la batería». Log: `APAGADO · proteccion de bateria`.
2. Batería **23 %**: sigue apagado (hay que pasar de 25 %).
3. Batería **30 %** → **encendido** otra vez.

## 7. «Con sol» (excedente solar)

Ajustes: marca **Tengo paneles solares** y en el relé → **Con sol**: «si sobran **800** W y la batería pasa de
**60** %»; en «Más opciones», «Encendido al menos **1** min». **Guardar todo** (un solo reinicio para los dos
cambios).

1. Simulador: **Batería 80 %**, Solar **3000 W**, Consumo **1000 W** (sobran 2000 W).
   - ~2 min (el excedente se confirma 120 s): **encendido** (`ENCENDIDO · regla 1`).
2. Solar **500 W**: ~2 min después **apagado** (`APAGADO · por defecto`), una vez cumplido 1 min encendido.
3. Solar 3000 W pero Batería **50 %**: **no** se enciende (pide más de 60 %).

## 8. Fallo del inversor y del relé

1. Simulador: escenario **Fallo** → web con modo «FALLO» y código 20 en «Inversor»; las reglas siguen con lo que
   vean (no se apaga nada por el fallo en sí).
2. **Desenchufa el SmartRele** un minuto: la web lo marca «No responde». Vuelve a enchufarlo: en < 1 min vuelve a
   «por ESP-NOW» y recibe la orden que le toca (log `# Ventilador: por ESP-NOW …`).

## 9. Al terminar

- Pon el relé como lo quieras dejar y, si es para casa, vuelve a marcar **Solo observar** si no quieres que mande.
- Cierra el simulador (cierra también el archivo de log). Dime la hora aproximada de cada paso que no saliera como
  aquí: lo cruzo con `logs/sim-*.log` (cada línea lleva la hora de la PC y cada cambio del simulador sale como
  `## sim · …`).
