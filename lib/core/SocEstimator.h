// SOC combinado (ADR 0013): conteo de carga con la corriente del inversor, recalibrado con la tensión.
//  - Arranque: si no hay SOC guardado, parte de la estimación por tensión.
//  - Cada lectura: integra la corriente (Ah) sobre la capacidad.
//  - Batería llena (tensión alta y corriente de carga baja sostenidas): fuerza 100 %.
//  - Sin red, la descarga es al menos (consumo - FV) / rendimiento: el inversor da la corriente en A enteros y con
//    poco consumo marca 0 A, que antes contaba como "reposo" y llevaba el SOC a la tensión (alta durante horas
//    tras cargar): se quedaba en 100 % sin red (visto en placa).
//  - En reposo (corriente casi nula sostenida): se acerca poco a poco a la estimación por tensión,
//    que entonces es más fiable; así el error del conteo no crece sin límite.
// C++ puro: el tiempo llega como parámetro (ms monotónicos).
#pragma once
#include <stdint.h>

#include "InverterDriver.h"

// Fuera de la clase: GCC no acepta una struct anidada con inicializadores como argumento por defecto.
// De dónde sale el SOC que usan las reglas (ADR 0023): el estimador propio (sin BMS comunicado) o el del inversor
// (con BMS). Con Inverter, si el inversor no da SOC se sigue usando el estimador.
enum class SocSource : uint8_t { Estimator, Inverter };

struct SocConfig {
  float capacityAh = 100;        // WattCycle 24 V 100 Ah
  uint8_t cells = 8;             // celdas LiFePO4 en serie: 8 = 24 V (casa), 16 = 48 V (SPI-10K-UP del cliente)
  SocSource source = SocSource::Estimator;
  // Por encima, con poca corriente, se considera llena (bulk 29,2 / flot. 28,6 en 8S). Tensión del banco de 8 celdas:
  // se escala con `cells` (16S: 56,8 V).
  float fullVoltageV = 28.4f;
  float fullCurrentA = 3;        // corriente de carga por debajo de la cual "ya no admite más"
  uint32_t fullHoldMs = 5 * 60 * 1000UL;
  float restCurrentA = 1.5f;     // |I| por debajo = reposo (la corriente llega en A enteros)
  uint32_t restHoldMs = 15 * 60 * 1000UL;
  float restBlend = 0.02f;       // fracción de la diferencia con la tensión corregida por lectura en reposo
  uint32_t maxStepMs = 60 * 1000UL;  // un hueco sin lecturas no se integra más de esto
  float inverterEff = 0.9f;      // sin red: la batería da al menos (consumo - FV) / rendimiento
  float restLoadW = 30;          // sin red y con más consumo que esto, la batería no está en reposo
};

class SocEstimator {
 public:
  using Config = SocConfig;

  explicit SocEstimator(const Config& cfg = Config()) : cfg_(cfg) {}

  // Restaura un SOC guardado (NAN = desconocido: se inicializará por tensión).
  void restore(float socPct) { soc_ = socPct; }

  // Procesa una lectura válida del inversor. Devuelve el SOC combinado (NAN si aún no hay datos).
  float update(const InverterState& s, uint32_t nowMs);

  float soc() const { return soc_; }
  float voltageSoc() const { return voltageSoc_; }  // última estimación solo por tensión
  bool isFull() const { return full_; }

 private:
  Config cfg_;
  float soc_ = NAN, voltageSoc_ = NAN;
  bool started_ = false, full_ = false;
  uint32_t lastMs_ = 0, fullSinceMs_ = 0, restSinceMs_ = 0;
  bool fullCandidate_ = false, restCandidate_ = false;
};
