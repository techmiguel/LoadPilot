# Prueba guiada: simulador → web de LoadPilot (ESP32-S3)

> Generado por `python tools/srne_sim/srne_sim.py --prueba`. No lo edites a mano: cambia `PASOS` en
> `srne_sim.py` y vuelve a generarlo. La misma prueba está en la ventana del simulador (tarjeta
> «Prueba guiada»): cada paso pone los valores solo.

## Antes de empezar

1. Placa con el firmware `esp32s3_pcsim` (`pio run -e esp32s3_pcsim -t upload`), enchufada a la PC.
2. Abre el simulador (`python tools/srne_sim/srne_sim.py`), elige el puerto de la placa y pulsa
   **Conectar**. En la pestaña «Log del ESP32» sale una línea `SOC=…` cada 5 s.
3. Abre la web del maestro desde el móvil (misma Wi-Fi): `http://loadpilot-s3.local` o su IP. Si la PC
   tiene una VPN activa, puede que desde la PC no abra.
4. En la web, **Ajustes**: batería **48 V** y, en «Más opciones», **Usar el % de batería del inversor**
   (son los valores de fábrica del ESP32-S3; compruébalo si guardaste ajustes antes).
5. Toca **Inversor** (abajo, junto a «Qué ha pasado»): es la lista que se compara en cada paso.
   Se actualiza cada 5 s; después de cada cambio, espera unos 10 s.

Los valores salen de la misma cuenta que hace el firmware. La corriente puede variar ±0,1 A por redondeo.

## 1. Valores reales de la visita

**En el simulador:** Nada: son los valores leídos en casa del cliente (red, batería 99 %, sol 2067 W, consumo 2412 W).

**Pantalla principal:** 99 % · Con red · cargando · Consumo 2412 W

| Inversor (web) | Debe decir | ✓ |
|---|---|---|
| Batería (LoadPilot) | 99 % | ☐ |
| Batería (inversor) | 99 % | ☐ |
| Tensión de batería | 54.2 V | ☐ |
| Corriente de batería | +9.2 A · cargando | ☐ |
| Red | Sí · 121 V | ☐ |
| Salida | 121 V | ☐ |
| Consumo | 2412 W · 2566 VA | ☐ |
| Solar | 2067 W | ☐ |
| Temperatura | 45 °C | ☐ |
| Modo | BYPASS | ☐ |
| Código de fallo | 0 · ninguno | ☐ |
| Avisos del inversor | ninguno | ☐ |

_En la web toca «Inversor» (abajo). Si la batería no dice 99 %, en Ajustes elige 48 V y marca «Usar el % de batería del inversor» (Más opciones)._

## 2. Batería a la mitad

**En el simulador:** Batería a 50 %.

**Pantalla principal:** 50 % · Con red · cargando · Consumo 2412 W

| Inversor (web) | Debe decir | ✓ |
|---|---|---|
| Batería (LoadPilot) | 50 % | ☐ |
| Batería (inversor) | 50 % | ☐ |
| Tensión de batería | 52.9 V | ☐ |
| Corriente de batería | +18.9 A · cargando | ☐ |
| Red | Sí · 121 V | ☐ |
| Salida | 121 V | ☐ |
| Consumo | 2412 W · 2566 VA | ☐ |
| Solar | 2067 W | ☐ |
| Temperatura | 45 °C | ☐ |
| Modo | BYPASS | ☐ |
| Código de fallo | 0 · ninguno | ☐ |
| Avisos del inversor | ninguno | ☐ |

_El número grande de la web pasa a 50 % en 5 s. La tensión baja poco: el litio es plano._

## 3. Batería al 20 %

**En el simulador:** Batería a 20 %.

**Pantalla principal:** 20 % · Con red · cargando · Consumo 2412 W

| Inversor (web) | Debe decir | ✓ |
|---|---|---|
| Batería (LoadPilot) | 20 % | ☐ |
| Batería (inversor) | 20 % | ☐ |
| Tensión de batería | 51.6 V | ☐ |
| Corriente de batería | +19.4 A · cargando | ☐ |
| Red | Sí · 121 V | ☐ |
| Salida | 121 V | ☐ |
| Consumo | 2412 W · 2566 VA | ☐ |
| Solar | 2067 W | ☐ |
| Temperatura | 45 °C | ☐ |
| Modo | BYPASS | ☐ |
| Código de fallo | 0 · ninguno | ☐ |
| Avisos del inversor | ninguno | ☐ |

_Justo en el límite: todavía no sale el aviso de batería muy baja (es por debajo de 20 %)._

## 4. Día soleado

**En el simulador:** Batería 80 %, Solar 6500 W, Consumo 1500 W.

**Pantalla principal:** 80 % · Con red · cargando · Consumo 1500 W

| Inversor (web) | Debe decir | ✓ |
|---|---|---|
| Batería (LoadPilot) | 80 % | ☐ |
| Batería (inversor) | 80 % | ☐ |
| Tensión de batería | 53.7 V | ☐ |
| Corriente de batería | +93.8 A · cargando | ☐ |
| Red | Sí · 121 V | ☐ |
| Salida | 121 V | ☐ |
| Consumo | 1500 W · 1596 VA | ☐ |
| Solar | 6500 W | ☐ |
| Temperatura | 42 °C | ☐ |
| Modo | BYPASS | ☐ |
| Código de fallo | 0 · ninguno | ☐ |
| Avisos del inversor | ninguno | ☐ |

_Con red y sol de sobra, la batería se carga: la web dice «cargando» y la pila parpadea._

## 5. Noche con red

**En el simulador:** Batería 60 %, Solar 0 W, Consumo 1200 W.

**Pantalla principal:** 60 % · Con red · cargando · Consumo 1200 W

| Inversor (web) | Debe decir | ✓ |
|---|---|---|
| Batería (LoadPilot) | 60 % | ☐ |
| Batería (inversor) | 60 % | ☐ |
| Tensión de batería | 53.1 V | ☐ |
| Corriente de batería | +18.9 A · cargando | ☐ |
| Red | Sí · 121 V | ☐ |
| Salida | 121 V | ☐ |
| Consumo | 1200 W · 1277 VA | ☐ |
| Solar | 0 W | ☐ |
| Temperatura | 30 °C | ☐ |
| Modo | BYPASS | ☐ |
| Código de fallo | 0 · ninguno | ☐ |
| Avisos del inversor | ninguno | ☐ |

_El consumo sale de la red y la red carga la batería (cargador de 1000 W)._

## 6. Apagón

**En el simulador:** Botón de la red → «Apagón» (Batería 60 %, Solar 0 W, Consumo 1200 W).

**Pantalla principal:** 60 % · Corte de red · usando batería · Consumo 1200 W

| Inversor (web) | Debe decir | ✓ |
|---|---|---|
| Batería (LoadPilot) | 60 % | ☐ |
| Batería (inversor) | 60 % | ☐ |
| Tensión de batería | 52.8 V | ☐ |
| Corriente de batería | -22.7 A · descargando | ☐ |
| Red | No · 0 V | ☐ |
| Salida | 121 V | ☐ |
| Consumo | 1200 W · 1277 VA | ☐ |
| Solar | 0 W | ☐ |
| Temperatura | 30 °C | ☐ |
| Modo | BATERIA | ☐ |
| Código de fallo | 0 · ninguno | ☐ |
| Avisos del inversor | ninguno | ☐ |

_La pila se pone roja. Telegram (si hay bot): «🔌 Corte de red» en menos de 1 min. Los relés «solo con red» se apagan._

## 7. Apagón con sol

**En el simulador:** Sigue sin red; Solar 3000 W.

**Pantalla principal:** 60 % · Corte de red · cargando · Consumo 1200 W

| Inversor (web) | Debe decir | ✓ |
|---|---|---|
| Batería (LoadPilot) | 60 % | ☐ |
| Batería (inversor) | 60 % | ☐ |
| Tensión de batería | 53.1 V | ☐ |
| Corriente de batería | +34.0 A · cargando | ☐ |
| Red | No · 0 V | ☐ |
| Salida | 121 V | ☐ |
| Consumo | 1200 W · 1277 VA | ☐ |
| Solar | 3000 W | ☐ |
| Temperatura | 35 °C | ☐ |
| Modo | BATERIA | ☐ |
| Código de fallo | 0 · ninguno | ☐ |
| Avisos del inversor | ninguno | ☐ |

_El sol cubre el consumo y lo que sobra carga la batería._

## 8. Batería muy baja sin red

**En el simulador:** Sin red, Solar 0 W, Batería 12 %, Consumo 1500 W.

**Pantalla principal:** 12 % · Corte de red · usando batería · Consumo 1500 W

**Aviso rojo:** Batería muy baja: lo no esencial está apagado.

| Inversor (web) | Debe decir | ✓ |
|---|---|---|
| Batería (LoadPilot) | 12 % | ☐ |
| Batería (inversor) | 12 % | ☐ |
| Tensión de batería | 50.5 V | ☐ |
| Corriente de batería | -29.6 A · descargando | ☐ |
| Red | No · 0 V | ☐ |
| Salida | 121 V | ☐ |
| Consumo | 1500 W · 1596 VA | ☐ |
| Solar | 0 W | ☐ |
| Temperatura | 30 °C | ☐ |
| Modo | BATERIA | ☐ |
| Código de fallo | 0 · ninguno | ☐ |
| Avisos del inversor | ninguno | ☐ |

_Aviso rojo en la web. Telegram: «🪫 Batería muy baja (12 %)». Los relés no esenciales se apagan._

## 9. Vuelve la red

**En el simulador:** Botón de la red → «Hay red»; Batería 40 %.

**Pantalla principal:** 40 % · Con red · cargando · Consumo 1500 W

| Inversor (web) | Debe decir | ✓ |
|---|---|---|
| Batería (LoadPilot) | 40 % | ☐ |
| Batería (inversor) | 40 % | ☐ |
| Tensión de batería | 52.6 V | ☐ |
| Corriente de batería | +19.1 A · cargando | ☐ |
| Red | Sí · 121 V | ☐ |
| Salida | 121 V | ☐ |
| Consumo | 1500 W · 1596 VA | ☐ |
| Solar | 0 W | ☐ |
| Temperatura | 30 °C | ☐ |
| Modo | BYPASS | ☐ |
| Código de fallo | 0 · ninguno | ☐ |
| Avisos del inversor | ninguno | ☐ |

_Telegram: «⚡ Volvió la red». El aviso de batería se quita al pasar de 25 %._

## 10. Sobrecarga

**En el simulador:** Consumo 6500 W.

**Pantalla principal:** 40 % · Con red · cargando · Consumo 6500 W

| Inversor (web) | Debe decir | ✓ |
|---|---|---|
| Batería (LoadPilot) | 40 % | ☐ |
| Batería (inversor) | 40 % | ☐ |
| Tensión de batería | 52.6 V | ☐ |
| Corriente de batería | +19.1 A · cargando | ☐ |
| Red | Sí · 121 V | ☐ |
| Salida | 121 V | ☐ |
| Consumo | 6500 W · 6915 VA | ☐ |
| Solar | 0 W | ☐ |
| Temperatura | 30 °C | ☐ |
| Modo | BYPASS | ☐ |
| Código de fallo | 0 · ninguno | ☐ |
| Avisos del inversor | sobrecarga | ☐ |

_Más que la potencia de una fase (5000 VA): el inversor marca «sobrecarga»._

## 11. Fallo del inversor

**En el simulador:** Fallo 20 (temperatura del inversor alta) y Temperatura 88 °C.

**Pantalla principal:** 40 % · Con red · cargando · Consumo 1500 W

| Inversor (web) | Debe decir | ✓ |
|---|---|---|
| Batería (LoadPilot) | 40 % | ☐ |
| Batería (inversor) | 40 % | ☐ |
| Tensión de batería | 52.6 V | ☐ |
| Corriente de batería | +19.1 A · cargando | ☐ |
| Red | Sí · 121 V | ☐ |
| Salida | 121 V | ☐ |
| Consumo | 1500 W · 1596 VA | ☐ |
| Solar | 0 W | ☐ |
| Temperatura | 88 °C | ☐ |
| Modo | FALLO | ☐ |
| Código de fallo | 20 | ☐ |
| Avisos del inversor | fallo | ☐ |

_Modo FALLO con el código 20._

## 12. Se corta la comunicación

**En el simulador:** Pestaña «Más opciones» → marca «Inversor desconectado».

**Pantalla principal:** -- · Sin datos del inversor (a los 30 s)

**Aviso rojo:** El inversor no responde: los relés siguen con su última orden.

| Inversor (web) | Debe decir | ✓ |
|---|---|---|
| Lecturas | sin datos | ☐ |

_Espera 30 s: «Sin datos del inversor» y aviso rojo. Telegram: «⚠️ No llegan datos del inversor». Los relés siguen como estaban._

## 13. Vuelve la comunicación

**En el simulador:** Desmarca «Inversor desconectado».

**Pantalla principal:** 40 % · Con red · cargando · Consumo 1500 W

| Inversor (web) | Debe decir | ✓ |
|---|---|---|
| Batería (LoadPilot) | 40 % | ☐ |
| Batería (inversor) | 40 % | ☐ |
| Tensión de batería | 52.6 V | ☐ |
| Corriente de batería | +19.1 A · cargando | ☐ |
| Red | Sí · 121 V | ☐ |
| Salida | 121 V | ☐ |
| Consumo | 1500 W · 1596 VA | ☐ |
| Solar | 0 W | ☐ |
| Temperatura | 30 °C | ☐ |
| Modo | BYPASS | ☐ |
| Código de fallo | 0 · ninguno | ☐ |
| Avisos del inversor | ninguno | ☐ |

_En 5 s vuelven los datos. Telegram: «✅ Vuelven a llegar datos del inversor»._

