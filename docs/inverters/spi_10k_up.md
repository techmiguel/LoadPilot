# Inversor SPI-10K-UP (cliente): datos que afectan a SmartRele v5

Fuente: `spi_10k_up_manual.pdf` (63 páginas): tabla de parámetros p. 62–63, cableado p. 10–14 y protecciones p. 60.

| Dato | Valor | Efecto en SmartRele v5 |
|---|---|---|
| Salida | 120 VAC L-N (ajustable 100–120); fase partida de 240 VAC L1-L2 (ajustable 200–240), 50/60 Hz | El relé trabaja en **L-N a 120 V**. No se admiten cargas de 240 V L1-L2: el relé corta un solo vivo y el otro seguiría con tensión (requisito ELEC-4). |
| Potencia | 10 kW nominal, **20 kW de pico** (duración no indicada); motores hasta 6 HP | En fase partida, cada rama tiene ~5 kW (41 A) y ~10 kW de pico (83 A) a 120 V. Un compresor con 35–60 A de LRA cabe sin problema. |
| Tiempo de conmutación | **10 ms** (típico) | El umbral de 50 ms del CMP-14 queda con 5× de margen. |
| Sobrecarga | 102–110 %: corta a los 5 min; 110–125 %: a los 10 s; > 125 %: a los 5 s. Rearme a los 3 min; tras 5 sobrecargas, apagado hasta reiniciar | El escalonado de arranques de LoadPilot (10 s) y el CMP-15 (informar del pico) evitan juntar arranques. |
| Cortocircuito en la salida | Corta la salida al instante; rearme **manual** | En inversor, la energía de un cortocircuito queda limitada por el propio inversor. |
| Bypass (red) | Entrada de 90–140 VAC; sobrecorriente de bypass 63 A; magnetotérmico de entrada interno | **En bypass, la falta la limita el magnetotérmico de la red/bypass** (63 A), no el inversor. |
| Magnetotérmico de salida recomendado | **3P-63A** (fase partida) / 2P-125A (monofásico); cable de 13 mm² | Un relé de 10 A **no puede depender de un magnetotérmico de 63 A**. La instalación debe tener un magnetotérmico de rama **≤ 20 A** para el circuito de la nevera (requisito de instalación ELEC-3). |
| Ambiente | −10…55 °C (con reducción de potencia por encima de 45 °C) | No afecta al relé (THERM-1: 43 °C). |

## Comunicación (validada en la visita del 27/11/2026)

Datos crudos: [`spi_10k_up_dump.csv`](spi_10k_up_dump.csv) (volcado completo) y
[`visita-261127/`](visita-261127/) (log de la sonda y validación contra la pantalla).

- **Conector:** USB-B (cable de impresora). Dentro hay un **CH340** (USB `1A86:7523`): el maestro (ESP32-S3) hace de
  **host USB** y lo maneja como un puerto serie. Mismo protocolo SRNE que su RS485.
- **Modbus RTU, 9600 bd 8N1, función 0x03**, orden de bytes estándar (no invertido como el Sumry). Solo lectura
  (ADR 0002).
- **Rareza:** solo contesta preguntando al **esclavo 255** y responde con la dirección **0x02**. Los esclavos 1 y 2
  no contestan. Trama real: `TX ff 03 01 00 00 01 90 28` → `RX 02 03 02 00 63 bc 6d` (SOC 99 %).
- Las lecturas de la visita fueron **de una en una**: no se sabe aún si acepta bloques (el driver lo intenta y, si
  falla, lee de uno en uno).
- **Identidad:** versiones en 0x0014–0x0017 (÷100: 8.20 / 1.06 / 3.00 / 3.05); n.º de serie ASCII en el byte bajo de
  0x0035–0x0048 (`SR-2507290046-301680`; la pegatina añade `-B01`).

| Reg | Dato | Escala | Validado |
|---|---|---|---|
| 0x0100 | SOC batería | % | sí (99 %) |
| 0x0101 | Tensión batería | ×0,1 V | sí (54,2 V; banco de 48 V) |
| 0x0102 | Corriente batería | ×0,1 A, con signo | **no**: el signo (carga/descarga) está por confirmar |
| 0x0107 / 0x0108 / 0x0109 | FV: V / A / W | ×0,1 / ×0,1 / 1 | sí (364 V, 5,8 A, 2124 W) |
| 0x010B | Estado de carga | 0 nada, 1 rápida, 2 tensión cte., 4 flotación, 6 activar litio | sí (2) |
| 0x0204 | Código de fallo | 0 = normal | sí (0) |
| 0x0210 | Estado de la máquina | 0…10 (4 = red, 5 = inversor según SRNE) | **no**: con red marcó **2**; falta la prueba de corte |
| 0x0213 / 0x0215 | Red: V / Hz | ×0,1 / ×0,01 | sí (120,8 V, 59,24 Hz) |
| 0x0216 / 0x0218 | Salida: V / Hz | ×0,1 / ×0,01 | sí |
| 0x021B / 0x021C / 0x021F | Carga: W / VA / % | 1 | sí (2392 W, 2498 VA, 51 %) |
| 0x0220–0x0222 | Temperaturas | ×0,1 °C | **no** (45,4 / 43,3 / 40,2: plausibles) |
| 0xE204 | Prioridad de salida | — | solo se lee |

**Red presente:** se decide por la tensión de red (> 80 V, validado). El estado 0x0210 solo se usa como indicio
cuando vale 4 (red) o 5 (inversor) hasta validar la prueba de corte.

### Pendiente para la próxima visita

Lista de la visita, paso a paso: [visita-2.md](visita-2.md).

- **Corte de red** (con permiso del cliente): cómo cambian 0x0210 y 0x0213 al bajar y subir el magnetotérmico.
- Signo de 0x0102 cargando (sol, sin consumo) y descargando (de noche, con carga).
- Temperaturas 0x0220–0x0222 frente a la pantalla.
- ¿Acepta lecturas en bloque? (el firmware lo prueba solo: `bloques` en la línea `# srne:` del log.)
- ¿La batería tiene BMS comunicado con el inversor? Decide la fuente del SOC (Ajustes → Batería).
