# 0018 · Garantía de encendido al volver la red

Estado: aceptada · 2026-11-26

**Contexto:** el usuario necesita que, al volver la luz, el relé se encienda siempre. Había tres formas de que no
ocurriera: la detección de red dependía de un solo registro (4502) nunca visto con red; un forzado por Telegram o
un cambio manual podían bloquear la regla hasta 2 h; y un fallo solo se habría visto al día siguiente.

**Decisión:**
- Red presente = tensión de red > 80 V **o** bit de "red activa" del inversor. El bit solo cuenta si la batería no
  se descarga: un bit mal interpretado no puede dejar un relé encendido toda la noche en un apagón.
- Cuando el Controller confirma un cambio de red (30 s), se anulan los forzados y los cambios manuales: la
  situación es otra y mandan las reglas. Los avisos de red usan ese mismo estado confirmado (sin parpadeos).
- Se registran las palabras de estado crudas del inversor y se avisa por Telegram de cambios de modo, del origen
  de la detección de red y de relés sin respuesta 5 min, para validar con datos reales.

**Consecuencias:** un forzado de Telegram dura como mucho hasta el siguiente cambio de red. Si ninguna de las dos
fuentes detectara la red, el relé seguiría la rutina sin red (1 h encendido cada 4 h), no se quedaría apagado.
Pruebas: `test_grid_return_beats_forced_off`, `test_grid_return_beats_manual_change`,
`test_grid_detected_by_inverter_flag_when_voltage_reads_zero`, `test_flag_alone_ignored_while_battery_discharges`.
