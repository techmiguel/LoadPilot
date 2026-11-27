// Historial (plan §7, ADR 0014): una muestra por minuto del sistema y cada evento con su motivo.
// Se guardan en anillos de registros de tamaño fijo dentro de un fichero (RecordRing), escritos por lotes
// para no desgastar la flash. C++ puro: el fichero es una interfaz (BlockFile) que la plataforma implementa
// sobre LittleFS y las pruebas en memoria.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "Rules.h"
#include "Safety.h"

// ---------------------------------------------------------------- registros

constexpr uint32_t TIME_UPTIME_FLAG = 0x80000000UL;  // t sin hora real: segundos desde el arranque

#pragma pack(push, 1)
struct Sample {          // 20 bytes: 7 días = 10 080 muestras ≈ 197 KB
  uint32_t t;            // segundos Unix, o (TIME_UPTIME_FLAG | segundos desde el arranque)
  int16_t pvW, loadW;    // medias del minuto
  uint16_t batCv;        // tensión de batería en centivoltios
  int16_t batDa;         // corriente de batería en décimas de A (+ carga, - descarga)
  uint16_t gridDv;       // tensión de red en décimas de V
  uint8_t socHalf;       // SOC combinado en medios puntos (0..200; 255 = desconocido)
  uint8_t flags;         // bit0 hubo red · bit1 en batería · bit2 alarma · bit3 inversor sin datos
  uint8_t relaysOn;      // bit i = relé i con energía al final del minuto
  uint8_t reserved;
  uint16_t gridDHz;      // frecuencia de red en décimas de Hz, media del minuto con red (0 = sin dato)
};

enum class EventType : uint8_t {
  Boot, RelayChange, ManualOverride, GridLost, GridBack, InverterLost, InverterBack, Alarm, BatteryCritical, ConfigChange,
};

struct Event {           // 16 bytes
  uint32_t t;
  EventType type;
  uint8_t relay;         // RelayChange / ManualOverride
  uint8_t reason;        // Reason (RelayChange)
  int8_t rule;           // regla de origen (-1 = por defecto)
  uint8_t actionType;    // ActionType
  uint8_t reserved;
  uint16_t onMin, offMin;  // duraciones de la acción en minutos
  uint16_t value;        // dato extra (código de alarma, SOC×2…)
};
#pragma pack(pop)
static_assert(sizeof(Sample) == 20, "Sample debe ocupar 20 bytes");
static_assert(sizeof(Event) == 16, "Event debe ocupar 16 bytes");

const char* toString(EventType t);

// Hora real de un registro apuntado "sin hora" en este mismo arranque, sabiendo la hora y el tiempo encendido de
// ahora. Un registro que ya tiene hora real se devuelve igual.
inline uint32_t toWallTime(uint32_t t, uint32_t nowEpoch, uint32_t uptimeNowS) {
  if (!(t & TIME_UPTIME_FLAG)) return t;
  uint32_t up = t & ~TIME_UPTIME_FLAG;
  return up <= uptimeNowS ? nowEpoch - (uptimeNowS - up) : t;  // de otro arranque: no se puede saber
}

// ---------------------------------------------------------------- media por minuto

// Acumula las lecturas (cada ~5 s) y entrega una Sample al cambiar de minuto.
class MinuteAggregator {
 public:
  // timeS: segundos Unix si hay hora válida, si no, segundos desde el arranque (hasWallTime = false).
  // Devuelve true y rellena `out` cuando se cierra el minuto anterior.
  bool add(const SystemState& s, bool inverterOk, uint8_t relaysOn, uint32_t timeS, bool hasWallTime, Sample& out);

 private:
  uint32_t minute_ = 0;
  bool started_ = false, wall_ = false;
  double pv_ = 0, load_ = 0, batV_ = 0, batA_ = 0, gridV_ = 0, gridF_ = 0, soc_ = 0;
  uint16_t n_ = 0, nSoc_ = 0, nPv_ = 0, nGrid_ = 0, nFreq_ = 0;
  uint8_t flags_ = 0, relays_ = 0;
  void reset();
};

// ---------------------------------------------------------------- anillo en fichero

class BlockFile {
 public:
  virtual ~BlockFile() = default;
  virtual bool readAt(uint32_t offset, void* buf, size_t n) = 0;
  virtual bool writeAt(uint32_t offset, const void* buf, size_t n) = 0;
};

// Anillo de `capacity` registros de `recSize` bytes tras una cabecera. Si la cabecera no cuadra (fichero
// nuevo, corrupto o de otro formato), empieza vacío.
class RecordRing {
 public:
  RecordRing(BlockFile& f, uint16_t recSize, uint32_t capacity) : f_(f), recSize_(recSize), cap_(capacity) {}
  bool open();
  bool append(const void* recs, uint32_t n);  // escribe n registros y después la cabecera
  uint32_t count() const { return count_; }
  uint32_t capacity() const { return cap_; }
  bool read(uint32_t i, void* rec);  // i = 0 es el más antiguo
  // Hasta n registros seguidos desde i con una sola lectura del fichero (dos si da la vuelta). Devuelve cuántos
  // leyó (0 = error o fin). Abrir el fichero por registro hacía que 1440 muestras tardaran tanto que la web cortaba.
  uint32_t readMany(uint32_t i, uint32_t n, void* recs);
  bool clear();

 private:
  struct Header {
    uint32_t magic;
    uint16_t version, recSize;
    uint32_t capacity, head, count;
  };
  static constexpr uint32_t MAGIC = 0x4C504852;  // "LPHR"
  BlockFile& f_;
  uint16_t recSize_;
  uint32_t cap_, head_ = 0, count_ = 0;
  bool writeHeader();
};
