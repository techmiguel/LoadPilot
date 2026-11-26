// Herramienta F2: prueba el driver SmartReleHttp contra un SmartRele real.
// Se conecta a la Wi-Fi de include/secrets.h, consulta el estado del relé cada 10 s (solo lectura) y
// SOLO conmuta el relé si se le escribe una orden por el monitor serie:
//   on · off · cycle <on_s> <off_s> · onfor <s> · status
#include <Arduino.h>
#include <ESP8266WiFi.h>
#include <ESP8266mDNS.h>

#include "DigestAuth.h"
#include "SmartReleHttp.h"

#if __has_include("secrets.h")
#include "secrets.h"
#else
#include "secrets.example.h"
#endif

const char* const HOSTS[] = {LP_SMARTRELE_HOST};
SmartReleHttp relays(HOSTS, 1, LP_SMARTRELE_PASS);

String describe(const Action& a) {
  switch (a.type) {
    case ActionType::Off: return "APAGADO";
    case ActionType::On: return "ENCENDIDO";
    case ActionType::Cycle: return "RUTINA " + String(a.onS) + "s/" + String(a.offS) + "s";
    case ActionType::OnFor: return "ENCENDIDO (apaga en " + String(a.onS) + " s)";
  }
  return "?";
}

void printStatus() {
  RelayStatus st;
  uint32_t t0 = millis();
  bool ok = relays.status(0, st);
  Serial.printf("# estado: %s  (HTTP %d, %lu ms, heap %u)\n", ok ? describe(st.running).c_str() : "SIN RESPUESTA",
                relays.lastHttpCode(), (unsigned long)(millis() - t0), ESP.getFreeHeap());
}

void handleCommand(String line) {
  line.trim();
  Action a;
  if (line == "on") a = Action::on();
  else if (line == "off") a = Action::off();
  else if (line.startsWith("cycle ")) {
    int sp = line.indexOf(' ', 6);
    a = Action::cycle(line.substring(6, sp).toInt(), line.substring(sp + 1).toInt());
  } else if (line.startsWith("onfor ")) a = Action::onFor(line.substring(6).toInt());
  else if (line == "status") return printStatus();
  else return (void)Serial.println("# ordenes: on | off | cycle <on_s> <off_s> | onfor <s> | status");
  uint32_t t0 = millis();
  bool ok = relays.apply(0, a);
  Serial.printf("# orden %s: %s (HTTP %d, %lu ms)\n", describe(a).c_str(), ok ? "OK" : "FALLIDA",
                relays.lastHttpCode(), (unsigned long)(millis() - t0));
  printStatus();
}

void setup() {
  Serial.begin(115200);
  delay(1000);
  Serial.printf("\nLoadPilot %s · prueba SmartRele en %s\n", LOADPILOT_VERSION, LP_SMARTRELE_HOST);
  if (!DigestAuth::selfTest()) {
    Serial.println("FALLO autoprueba digest, detenido.");
    for (;;) delay(1000);
  }
  Serial.println("Autopruebas OK");
  WiFi.mode(WIFI_STA);
  WiFi.begin(LP_WIFI_SSID, LP_WIFI_PASS);
  Serial.print("# conectando a la Wi-Fi");
  for (int i = 0; i < 60 && WiFi.status() != WL_CONNECTED; i++) {
    delay(500);
    Serial.print('.');
  }
  Serial.printf("\n# Wi-Fi: %s  IP %s  RSSI %d dBm\n", WiFi.status() == WL_CONNECTED ? "conectada" : "SIN CONEXION",
                WiFi.localIP().toString().c_str(), WiFi.RSSI());
  MDNS.begin("loadpilot-relaytest");  // para encontrar relés por nombre .local
}

void loop() {
  MDNS.update();
  static String line;
  while (Serial.available()) {
    char ch = Serial.read();
    if (ch == '\n' || ch == '\r') {
      if (line.length()) handleCommand(line);
      line = "";
    } else {
      line += ch;
    }
  }
  static uint32_t last = 0;
  if (!last || millis() - last >= 10000) {
    last = millis();
    printStatus();
  }
}
