// Pruebas del historial (plan §7): media por minuto y anillo de registros en fichero.
#include <string.h>
#include <unity.h>

#include <vector>

#include "DaySummary.h"
#include "History.h"

void setUp() {}
void tearDown() {}

namespace {
// Fichero en memoria; `failWrites` simula un fallo de escritura.
struct MemFile : BlockFile {
  std::vector<uint8_t> data;
  bool failWrites = false;
  uint32_t reads = 0;
  bool readAt(uint32_t off, void* buf, size_t n) override {
    reads++;
    if (off + n > data.size()) return false;
    memcpy(buf, data.data() + off, n);
    return true;
  }
  bool writeAt(uint32_t off, const void* buf, size_t n) override {
    if (failWrites) return false;
    if (off + n > data.size()) data.resize(off + n);
    memcpy(data.data() + off, buf, n);
    return true;
  }
};

Event ev(uint32_t t) {
  Event e{};
  e.t = t;
  e.type = EventType::RelayChange;
  return e;
}

SystemState st(float batV, float batA, float loadW, float soc, bool grid = false) {
  SystemState s;
  s.inv.batteryVoltageV = batV;
  s.inv.batteryCurrentA = batA;
  s.inv.loadPowerW = loadW;
  s.inv.pvPowerW = 0;
  s.inv.gridVoltageV = grid ? 120 : 0;
  s.inv.gridFrequencyHz = grid ? 60 : 0;
  s.inv.mode = grid ? WorkMode::Bypass : WorkMode::Battery;
  s.socPct = soc;
  return s;
}
}  // namespace

// ---------- RecordRing ----------

void test_ring_wraps_and_keeps_newest() {
  MemFile f;
  RecordRing r(f, sizeof(Event), 3);
  TEST_ASSERT_TRUE(r.open());
  for (uint32_t t = 1; t <= 5; t++) {
    Event e = ev(t);
    TEST_ASSERT_TRUE(r.append(&e, 1));
  }
  TEST_ASSERT_EQUAL_UINT32(3, r.count());
  Event e;
  TEST_ASSERT_TRUE(r.read(0, &e));
  TEST_ASSERT_EQUAL_UINT32(3, e.t);  // el más antiguo que queda
  TEST_ASSERT_TRUE(r.read(2, &e));
  TEST_ASSERT_EQUAL_UINT32(5, e.t);
  TEST_ASSERT_FALSE(r.read(3, &e));
}

// Varios registros de una vez, cortando al final del fichero cuando el anillo da la vuelta.
void test_ring_read_many_across_wrap() {
  MemFile f;
  RecordRing r(f, sizeof(Event), 4);
  TEST_ASSERT_TRUE(r.open());
  for (uint32_t t = 1; t <= 6; t++) {  // quedan 3,4,5,6; en el fichero: [5,6,3,4]
    Event e = ev(t);
    TEST_ASSERT_TRUE(r.append(&e, 1));
  }
  Event out[4];
  TEST_ASSERT_EQUAL_UINT32(2, r.readMany(0, 4, out));  // 3,4 hasta el final del fichero
  TEST_ASSERT_EQUAL_UINT32(3, out[0].t);
  TEST_ASSERT_EQUAL_UINT32(4, out[1].t);
  TEST_ASSERT_EQUAL_UINT32(2, r.readMany(2, 4, out));  // 5,6
  TEST_ASSERT_EQUAL_UINT32(5, out[0].t);
  TEST_ASSERT_EQUAL_UINT32(6, out[1].t);
  TEST_ASSERT_EQUAL_UINT32(1, r.readMany(3, 9, out));
  TEST_ASSERT_EQUAL_UINT32(0, r.readMany(4, 1, out));  // pasado el último
  f.data.resize(8);
  TEST_ASSERT_EQUAL_UINT32(0, r.readMany(0, 4, out));  // fallo de lectura
}

// Un día entero (1440 muestras) con el anillo ya dado la vuelta: todas, en orden y con pocas lecturas.
void test_ring_read_many_full_day() {
  MemFile f;
  RecordRing r(f, sizeof(Sample), 1440);
  TEST_ASSERT_TRUE(r.open());
  for (uint32_t t = 0; t < 1440 + 500; t++) {
    Sample s{};
    s.t = t;
    TEST_ASSERT_TRUE(r.append(&s, 1));
  }
  f.reads = 0;
  Sample out[12];
  uint32_t i = 0;
  while (uint32_t got = r.readMany(i, 12, out)) {
    for (uint32_t k = 0; k < got; k++) TEST_ASSERT_EQUAL_UINT32(500 + i + k, out[k].t);
    i += got;
  }
  TEST_ASSERT_EQUAL_UINT32(1440, i);
  TEST_ASSERT_LESS_OR_EQUAL_UINT32(1440 / 12 + 1, f.reads);  // una más por la vuelta del anillo
}

void test_ring_survives_reopen_and_batches() {
  MemFile f;
  {
    RecordRing r(f, sizeof(Event), 10);
    r.open();
    Event batch[4] = {ev(10), ev(11), ev(12), ev(13)};
    TEST_ASSERT_TRUE(r.append(batch, 4));
  }
  RecordRing again(f, sizeof(Event), 10);  // como tras un reinicio
  TEST_ASSERT_TRUE(again.open());
  TEST_ASSERT_EQUAL_UINT32(4, again.count());
  Event e;
  again.read(3, &e);
  TEST_ASSERT_EQUAL_UINT32(13, e.t);
}

void test_ring_resets_on_foreign_or_corrupt_header() {
  MemFile f;
  {
    RecordRing r(f, sizeof(Event), 10);
    r.open();
    Event e = ev(1);
    r.append(&e, 1);
  }
  RecordRing otherFormat(f, sizeof(Sample), 10);  // tamaño de registro distinto: no se mezclan
  TEST_ASSERT_TRUE(otherFormat.open());
  TEST_ASSERT_EQUAL_UINT32(0, otherFormat.count());

  f.data[0] ^= 0xFF;  // cabecera corrupta
  RecordRing r2(f, sizeof(Sample), 10);
  TEST_ASSERT_TRUE(r2.open());
  TEST_ASSERT_EQUAL_UINT32(0, r2.count());
}

void test_ring_reports_write_failure() {
  MemFile f;
  RecordRing r(f, sizeof(Event), 4);
  r.open();
  f.failWrites = true;
  Event e = ev(1);
  TEST_ASSERT_FALSE(r.append(&e, 1));
}

// ---------- MinuteAggregator ----------

void test_minute_average_and_scaling() {
  MinuteAggregator agg;
  Sample out;
  uint32_t base = 1764000000;  // múltiplo de 60: empieza un minuto
  // 12 lecturas en el minuto: 26,2 / 26,4 V alternos, -4 A, 100/200 W, SOC 44 %
  for (int i = 0; i < 12; i++)
    TEST_ASSERT_FALSE(agg.add(st(i % 2 ? 26.4f : 26.2f, -4, i % 2 ? 200 : 100, 44), true, 0x01, base + i * 5, true, out));
  TEST_ASSERT_TRUE(agg.add(st(26.0f, 0, 0, 40), true, 0, base + 60, true, out));  // nuevo minuto: cierra
  TEST_ASSERT_EQUAL_UINT32(base, out.t);
  TEST_ASSERT_EQUAL_UINT16(2630, out.batCv);
  TEST_ASSERT_EQUAL_INT16(-40, out.batDa);
  TEST_ASSERT_EQUAL_INT16(150, out.loadW);
  TEST_ASSERT_EQUAL_UINT8(88, out.socHalf);
  TEST_ASSERT_EQUAL_UINT8(0x01, out.relaysOn);
  TEST_ASSERT_EQUAL_UINT8(0x02, out.flags);  // en batería, sin red
}

void test_minute_without_wall_time_and_unknown_soc() {
  MinuteAggregator agg;
  Sample out;
  agg.add(st(26.2f, 0, 50, NAN), true, 0, 30, false, out);
  TEST_ASSERT_TRUE(agg.add(st(26.2f, 0, 50, NAN), true, 0, 61, false, out));
  TEST_ASSERT_EQUAL_UINT32(TIME_UPTIME_FLAG | 0, out.t);
  TEST_ASSERT_EQUAL_UINT8(255, out.socHalf);
}

void test_minute_marks_inverter_loss_and_grid() {
  MinuteAggregator agg;
  Sample out;
  agg.add(st(0, 0, 0, NAN), false, 0, 0, false, out);       // inversor sin datos
  agg.add(st(26.5f, 2, 300, 80, true), true, 0, 10, false, out);  // y luego con red
  TEST_ASSERT_TRUE(agg.add(st(26.5f, 2, 300, 80, true), true, 0, 60, false, out));
  TEST_ASSERT_EQUAL_UINT8(0x08 | 0x01, out.flags);
  TEST_ASSERT_EQUAL_UINT16(1200, out.gridDv);
  TEST_ASSERT_EQUAL_UINT16(600, out.gridDHz);
}

void test_uptime_records_get_wall_time() {
  // Arranque apuntado a los 3 s; la hora llega a los 40 s (1764000000): el arranque fue a 1764000000 - 37.
  TEST_ASSERT_EQUAL_UINT32(1764000000 - 37, toWallTime(TIME_UPTIME_FLAG | 3, 1764000000, 40));
  TEST_ASSERT_EQUAL_UINT32(1763990000, toWallTime(1763990000, 1764000000, 40));  // ya con hora: igual
  TEST_ASSERT_EQUAL_UINT32(TIME_UPTIME_FLAG | 90, toWallTime(TIME_UPTIME_FLAG | 90, 1764000000, 40));  // otro arranque
}

void test_wall_time_arrival_closes_minute() {
  // Al llegar la hora por NTP no se mezclan segundos de arranque con hora real en la misma muestra.
  MinuteAggregator agg;
  Sample out;
  agg.add(st(26.2f, 0, 50, 50), true, 0, 100, false, out);
  TEST_ASSERT_TRUE(agg.add(st(26.2f, 0, 50, 50), true, 0, 1764000010, true, out));
  TEST_ASSERT_TRUE(out.t & TIME_UPTIME_FLAG);
}


// Resumen de 24 h para Telegram: un corte de 2 h, 30 min sin datos del inversor, relé encendido solo con luz.
void test_day_summary_totals() {
  const uint32_t now = 1764400000 - 1764400000 % 3600 + 3599;  // final de la hora en curso: 24 h completas
  DaySummary d;
  d.begin(now);
  for (uint32_t m = 0; m < 24 * 60; m++) {
    Sample s{};
    s.t = d.from + m * 60;
    uint32_t h = m / 60;
    bool grid = !(h == 5 || h == 6);  // corte de 2 h
    s.flags = grid ? 1 : 2;
    if (h == 10 && m % 60 < 30) s.flags = 8;  // inversor sin datos 30 min
    s.socHalf = uint8_t(grid ? 160 : 80 - (m % 60));
    s.loadW = int16_t(h == 12 ? 900 : 300);
    s.relaysOn = grid ? 1 : 0;
    d.add(s);
  }
  Sample old{};
  old.t = d.from - 60;  // de hace más de 24 h: no cuenta
  old.flags = 1;
  d.add(old);
  const char* names[] = {"Refrigerador"};
  char buf[700];
  size_t n = formatDaySummary(d, names, 1, 14, buf, sizeof buf);
  TEST_ASSERT_TRUE(n > 0 && n < sizeof buf - 1);
  TEST_ASSERT_NOT_NULL(strstr(buf, "de 14 h a 13 h"));
  TEST_ASSERT_NOT_NULL(strstr(buf, "Con luz: 21 h 30 min"));
  TEST_ASSERT_NOT_NULL(strstr(buf, "Sin luz (afectación): 2 h · 1 corte"));
  TEST_ASSERT_NOT_NULL(strstr(buf, "máximo 900 W"));
  TEST_ASSERT_NOT_NULL(strstr(buf, "promedio 325 W"));  // 1410 min: 60 a 900 W y 1350 a 300 W (325,5)
  TEST_ASSERT_NOT_NULL(strstr(buf, "mínimo 10 %"));
  TEST_ASSERT_NOT_NULL(strstr(buf, "Refrigerador: encendido 21 h 30 min · apagado 2 h"));
  TEST_ASSERT_NOT_NULL(strstr(buf, "Sin datos del inversor: 30 min"));
  TEST_ASSERT_NULL(strstr(buf, "(datos de"));  // 24 h completas
  DaySummary empty;
  empty.begin(now);
  formatDaySummary(empty, names, 1, 0, buf, sizeof buf);
  TEST_ASSERT_NOT_NULL(strstr(buf, "Aún no hay datos"));
  char tiny[30];
  TEST_ASSERT_TRUE(formatDaySummary(d, names, 1, 14, tiny, sizeof tiny) < sizeof tiny);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_ring_wraps_and_keeps_newest);
  RUN_TEST(test_ring_read_many_across_wrap);
  RUN_TEST(test_ring_read_many_full_day);
  RUN_TEST(test_ring_survives_reopen_and_batches);
  RUN_TEST(test_ring_resets_on_foreign_or_corrupt_header);
  RUN_TEST(test_ring_reports_write_failure);
  RUN_TEST(test_minute_average_and_scaling);
  RUN_TEST(test_minute_without_wall_time_and_unknown_soc);
  RUN_TEST(test_minute_marks_inverter_loss_and_grid);
  RUN_TEST(test_uptime_records_get_wall_time);
  RUN_TEST(test_wall_time_arrival_closes_minute);
  RUN_TEST(test_day_summary_totals);
  return UNITY_END();
}
