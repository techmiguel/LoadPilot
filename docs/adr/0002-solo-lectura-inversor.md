# 0002 · Solo lectura en el inversor

Estado: aceptada · 2026-11-25

**Contexto:** el inversor está en uso con baterías LiFePO4; una escritura errónea podría cambiar tensiones de carga o cortes.

**Decisión:** solo funciones Modbus 0x03/0x04. `buildRead()` rechaza cualquier otra y una autoprueba lo comprueba en cada arranque. Nunca se escribe el bloque 50xx.

**Consecuencias:** LoadPilot no puede cambiar prioridades del inversor; solo actúa sobre las cargas mediante relés.
