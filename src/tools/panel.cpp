// Panel web rápido del inversor. El D1 Mini crea la Wi-Fi PANEL_SSID y sirve el estado en http://192.168.4.1
// SOLO LECTURA: usa SumryDriver (o el simulado con -DUSE_SIM); la página solo consulta /api/state.
#include <Arduino.h>
#include <ESP8266WebServer.h>
#include <ESP8266WiFi.h>
#include <SoftwareSerial.h>
#include "BatterySoc.h"
#include "SimDriver.h"
#include "SumryDriver.h"
#include "modbus_ro.h"
#include "panel_page.h"

constexpr char PANEL_SSID[] = "Inversor-Panel";
constexpr char PANEL_PASS[] = "panel1234";  // mínimo 8 caracteres; cámbiala si quieres
constexpr uint32_t READ_PERIOD_MS = 5000;

#ifdef USE_SIM
SimDriver sim;
InverterDriver& inverter = sim;
#else
SoftwareSerial link;
SumryDriver sumry(link);
InverterDriver& inverter = sumry;
#endif

ESP8266WebServer server(80);
InverterState last;
bool haveData = false;
uint32_t lastOkMs = 0, readCount = 0, failCount = 0;

String num(float v, int dec) { return isnan(v) ? String("null") : String(v, dec); }

void handleState() {
  String j;
  j.reserve(640);
  j += "{\"driver\":\""; j += inverter.name();
  j += "\",\"ok\":"; j += haveData ? "true" : "false";
  j += ",\"age_s\":"; j += haveData ? String((millis() - lastOkMs) / 1000) : String("null");
  j += ",\"uptime_s\":"; j += millis() / 1000;
  j += ",\"reads\":"; j += readCount;
  j += ",\"fails\":"; j += failCount;
  j += ",\"mode\":\""; j += toString(last.mode);
  j += "\",\"grid_v\":"; j += num(last.gridVoltageV, 1);
  j += ",\"grid_hz\":"; j += num(last.gridFrequencyHz, 1);
  j += ",\"pv_w\":"; j += num(last.pvPowerW, 0);
  j += ",\"pv_v\":"; j += num(last.pvVoltageV, 1);
  j += ",\"load_w\":"; j += num(last.loadPowerW, 0);
  j += ",\"load_va\":"; j += num(last.loadApparentVA, 0);
  j += ",\"load_pct\":"; j += num(last.loadPercent, 0);
  j += ",\"bat_v\":"; j += num(last.batteryVoltageV, 1);
  j += ",\"bat_a\":"; j += num(last.batteryCurrentA, 1);
  j += ",\"soc\":"; j += num(socLfp24(last.batteryVoltageV, last.batteryCurrentA), 0);  // estimado por tensión
  j += ",\"soc_inv\":"; j += num(last.batterySocPct, 0);  // el del inversor, no fiable con LiFePO4
  j += ",\"out_v\":"; j += num(last.outputVoltageV, 1);
  j += ",\"out_hz\":"; j += num(last.outputFrequencyHz, 1);
  j += ",\"temp_c\":"; j += num(last.temperatureC, 0);
  j += ",\"alarms\":"; j += last.alarms;
  j += ",\"fault\":"; j += last.vendorFault;
  j += ",\"vendor_mode\":"; j += last.vendorMode;
  j += "}";
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", j);
}

void setup() {
  Serial.begin(115200);
  delay(1000);
  Serial.printf("\nPanel: %s\n", inverter.name());
  if (!modbusSelfTest() || !SumryDriver::selfTest() || !SimDriver::selfTest() || !batterySocSelfTest()) {
    Serial.println("FALLO autoprueba, detenido.");
    for (;;) delay(1000);
  }
#ifndef USE_SIM
  link.begin(2400, SWSERIAL_8N1, 13, 15, false, 256);  // D7 = RX, D8 = TX (mismo cableado que el maestro)
#endif
  WiFi.mode(WIFI_AP);
  WiFi.softAP(PANEL_SSID, PANEL_PASS);
  Serial.printf("Wi-Fi \"%s\" / \"%s\" -> http://%s\n", PANEL_SSID, PANEL_PASS, WiFi.softAPIP().toString().c_str());
  server.on("/", [] { server.send_P(200, "text/html; charset=utf-8", PANEL_PAGE); });
  server.on("/api/state", handleState);
  server.begin();
}

void loop() {
  server.handleClient();
  static uint32_t lastRead = 0;
  if (lastRead && millis() - lastRead < READ_PERIOD_MS) return;
  lastRead = millis();
#ifdef USE_SIM
  static float hour = 6;  // 15 min simulados por lectura, mismo escenario que driver_demo
  sim.pvW = max(0.0f, 2500.0f * sinf(PI * (hour - 6) / 12));
  sim.gridOn = int(hour / 4) % 2 == 0;
  sim.loadW = (hour >= 18 && hour < 23) ? 900 : 350;
  sim.step(900);
  hour = fmodf(hour + 0.25f, 24);
#endif
  readCount++;
  InverterState s;
  if (inverter.read(s)) {  // bloquea ~0,8 s con el inversor real; el panel lo tolera
    last = s;
    haveData = true;
    lastOkMs = millis();
  } else {
    failCount++;
  }
}
