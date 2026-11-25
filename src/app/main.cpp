// LoadPilot · firmware del maestro. Por ahora (F0) lee el inversor (o el simulado con -DUSE_SIM) e imprime
// el modelo común; el motor de reglas, los relés y los servicios llegan en las fases F1–F6 (docs/PLAN.md).
#include <Arduino.h>
#include <SoftwareSerial.h>
#include "BatterySoc.h"
#include "SimDriver.h"
#include "SocEstimator.h"
#include "SumryDriver.h"
#include "modbus_ro.h"

#ifdef USE_SIM
SimDriver sim;
InverterDriver& inverter = sim;
constexpr uint32_t PERIOD_MS = 1000;
#else
SoftwareSerial link;
SumryDriver sumry(link);
InverterDriver& inverter = sumry;
constexpr uint32_t PERIOD_MS = 5000;
#endif

SocEstimator soc;  // shortcut: arranca por tensión en cada reinicio; se guardará en flash en F3

void printState(const InverterState& s) {
  Serial.printf("modo=%s red=%.1fV/%.1fHz FV=%.0fW(%.1fV) carga=%.0fW/%.0fVA(%.0f%%) "
                "bat=%.1fV %+.1fA SOCinv=%.0f%% SOCtension=%.0f%% SOC=%.1f%% sal=%.1fV T=%.0fC "
                "alarmas=0x%X fallo=%u modoCrudo=%u\n",
                toString(s.mode), s.gridVoltageV, s.gridFrequencyHz, s.pvPowerW, s.pvVoltageV, s.loadPowerW,
                s.loadApparentVA, s.loadPercent, s.batteryVoltageV, s.batteryCurrentA, s.batterySocPct,
                soc.voltageSoc(), soc.soc(), s.outputVoltageV, s.temperatureC, s.alarms, s.vendorFault,
                s.vendorMode);
}

void setup() {
  Serial.begin(115200);
  delay(3000);  // tiempo para abrir el monitor serie
  Serial.printf("\nLoadPilot %s · driver: %s\n# reinicio: %s\n", LOADPILOT_VERSION, inverter.name(),
                ESP.getResetReason().c_str());
  if (!modbusSelfTest() || !SumryDriver::selfTest() || !SimDriver::selfTest() || !batterySocSelfTest()) {
    Serial.println("FALLO autoprueba, detenido.");
    for (;;) delay(1000);
  }
  Serial.println("Autopruebas OK");
#ifndef USE_SIM
  link.begin(2400, SWSERIAL_8N1, 14, 12, false, 256);  // D5 = RX, D6 = TX; búfer amplio para respuestas de 95 bytes
#endif
}

void loop() {
#ifdef USE_SIM
  // Escenario: 15 min simulados por segundo, sol de 6 a 18 h, apagones alternos de 4 h, pico de consumo por la noche.
  static float hour = 6;
  sim.pvW = max(0.0f, 2500.0f * sinf(PI * (hour - 6) / 12));
  sim.gridOn = int(hour / 4) % 2 == 0;
  sim.loadW = (hour >= 18 && hour < 23) ? 900 : 350;
  sim.step(900);
  Serial.printf("h=%05.2f ", hour);
  hour = fmodf(hour + 0.25f, 24);
#endif
  InverterState s;
  if (inverter.read(s)) {
    soc.update(s, millis());
    printState(s);
  } else {
    Serial.println("sin respuesta del inversor");
  }
  delay(PERIOD_MS);
}
