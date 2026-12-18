# Medidas en la instalación de casa

Cifras para el README, la web y el CV. Solo se publica lo que está aquí, con sus condiciones.
Placa: D1 Mini (ESP8266), inversor por RS232. Los CSV de campo y su informe son aparte (tarea LP-C4).

## 17/12/2026 · Historial y memoria

Versiones: **A** = `main` 7c77ef8 + historial por bloques · **B** = A + textos en flash y teclados fuera de la pila
(0.4.3-prueba3) · **C** = B + mensajes atendidos fuera de `poll()` (0.4.3-prueba4). B y C son de LP-C6 (PR #23).

| Medida | Versión | Valor | Cómo |
|---|---|---|---|
| CSV de 7 días por la web: espera desde el clic | C | 14 s la primera vez, 10 s la segunda | A mano, una medida de cada |
| Tamaño de ese CSV | C | 10 080 muestras, 542 231 B, ninguna línea incompleta | Fichero descargado |
| RAM libre con Telegram conectado | A | 4,6–7,1 KB; mínimo 2 320 B | Registro técnico |
| RAM libre con Telegram conectado | B | 17 288 B; mínimo 5 752 B | Registro técnico, una línea |
| Pila libre mínima tras "Últimas 24 h" | B | 64 B de 4 096 | Registro técnico, una línea |
| RAM libre con Telegram | C | 14 528 B; mínimo 5 416 B | Registro técnico, una línea |
| Pila libre mínima | C | 1 184 B de 4 096 | Registro técnico, una línea |
| Lecturas del inversor | B y C | 245 y 206, ninguna fallida | Registro técnico |
| RAM estática del firmware | `main` → LP-C6 | 49 264 → 42 636 B (−6 628 B, −13 %) | Compilación de `d1mini` |
| Pila de la función de los botones | B | 1 056 → 128 B | `-fstack-usage` |

Líneas del registro:

```text
A  resumen: lecturas 11, fallidas 1 (9.1%), heap 5720 (mín 2320, bloque 5096), pila libre 1184
A  resumen: lecturas 35, fallidas 1 (2.9%), heap 6128 (mín 2320, bloque 3368), pila libre 1008
B  resumen: lecturas 245, fallidas 0 (0.0%), heap 17288 (mín 5752, bloque 13200), pila libre 64
C  resumen: lecturas 206, fallidas 0 (0.0%), heap 14528 (mín 5416, bloque 8936), pila libre 1184
```

### Memoria al abrir la web (LP-C7)

Versiones: **D** = C + medidor de memoria mínima (0.4.3-prueba5) · **E** = D + como mucho 2 conexiones web en espera, en
vez de 5, y sin pedir favicon (0.4.3-prueba6). Telegram conectado en las dos.

| Memoria libre mínima | D, 1.er minuto | D, tras navegar | E, 1.er minuto | E, tras navegar |
|---|---|---|---|---|
| Entre vueltas del bucle (`mín` del resumen) | 10 992 B | 5 440 B | 9 880 B | **9 880 B** |
| Dentro de la web | 8 792 B | 3 992 B | 7 808 B | 7 808 B |
| Dentro de Telegram | 4 720 B | 4 720 B | 3 584 B | 3 584 B |

```text
D  resumen: lecturas 21, fallidas 1 (4.8%), heap 11912 (mín 5440, bloque 10688), pila libre 1264
D  memoria mínima: web 3992 (, con Telegram), Telegram 4720, resto 5440
E  resumen: lecturas 44, fallidas 1 (2.3%), heap 13744 (mín 9880, bloque 11864), pila libre 1616
E  memoria mínima: web 7808 (/api/config, con Telegram), Telegram 3584, resto 9880
```

Una sesión de unos minutos con cada versión, navegando a mano: los recorridos no son idénticos.

### Memoria al conectar con Telegram (LP-C8)

Versión **F** = E + mínimo durante el saludo TLS en la línea `conexion abierta` (0.4.3-prueba7), 18/12/2026.

| Conexión | Libre antes | Mínimo al conectar | Gasta el saludo | Tiempo |
|---|---|---|---|---|
| Primera, al arrancar | 29 584 B | 8 648 B | 20 936 B | 7 233 ms |
| Reconexión tras cortar el hotspot | 24 824 B | 5 832 B | 18 992 B | 6 808 ms |

```text
F  telegram: conexion abierta · 7233 ms · heap 29584 -> 15240 · mín al conectar 8648
F  telegram: conexion abierta · 6808 ms · heap 24824 -> 11688 · mín al conectar 5832
F  resumen: lecturas 8570, fallidas 10 (0.1%), heap 12992 (mín 7904, bloque 11440), pila libre 864
F  memoria mínima: web 6152 (/api/status, con Telegram), Telegram 6168, resto 7800
```

**G** = F + umbral único de 24 KB para conectar y reconectar (0.4.3-prueba8). Reconexión tras cortar el hotspot:

```text
G  telegram: conexion cerrada · 6340 ms · heap 12008 -> 24904
G  resumen: lecturas 35, fallidas 0 (0.0%), heap 25728 (mín 6872, bloque 19640), pila libre 1328, Wi-Fi sin conexión
G  memoria mínima: web 4920 (/api/status, con Telegram), Telegram 4264, resto 6656
G  telegram: conexion abierta · 6442 ms · heap 24000 -> 11200 · mín al conectar 3984
```

Con G el saludo gastó 20 016 B y dejó 3 984 B: reconecta, con poco margen. Sin Telegram conectado quedan ~25 KB
libres, así que el umbral no puede subir mucho más sin impedir la reconexión.

La reconexión gasta casi lo mismo que la primera (el código suponía ~6,5 KB). Las dos últimas líneas son de unas
12 h de uso con otro arranque de la misma versión. Una medida de cada tipo.


- No hay tiempo del CSV anterior al cambio: no se puede decir "N veces más rápido".
- El mínimo de RAM de B y C no llega a los 6 KB que pide [PILOTO.md](../../PILOTO.md) (V13).
- Son minutos de uso, no días: no sirven como dato de estabilidad.
