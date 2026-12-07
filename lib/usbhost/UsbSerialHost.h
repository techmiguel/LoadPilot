// Puerto serie del CH340 que lleva el SPI-10K-UP en su USB-B, con el ESP32-S3 como host USB (ADR 0023).
// USB nativo del S3: GPIO19 = D-, GPIO20 = D+, con 5 V de la placa en VBUS (conector USB-A hembra).
// Se usa como cualquier Stream (modbus_ro.h, SrneDriver). Si se desenchufa, vuelve a configurarse solo al enchufar.
// Inicialización del CH340 según el driver ch341 de Linux; solo 8N1 y la velocidad pedida.
#pragma once
#include <Arduino.h>

#if defined(ARDUINO_ARCH_ESP32)
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <usb/usb_host.h>

class UsbSerialHost : public Stream {
 public:
  enum class State : uint8_t { Off, Waiting, Ready, Unsupported, Error };

  // Arranca el host USB y su tarea. baud: el del inversor (9600).
  bool begin(uint32_t baud);
  State state() const { return state_; }
  const char* stateText() const;  // para la web y el log
  uint16_t vid() const { return vid_; }
  uint16_t pid() const { return pid_; }

  int available() override;
  int read() override;
  int peek() override;
  size_t write(uint8_t c) override { return write(&c, 1); }
  size_t write(const uint8_t* buf, size_t n) override;
  void flush() override {}

  // Para la tarea interna (no llamar).
  void task();

 private:
  bool openDevice(uint8_t addr);
  void closeDevice();
  bool control(uint8_t request, uint16_t value, uint16_t index, uint8_t* in = nullptr, uint16_t inLen = 0);
  bool waitDone(volatile bool& done, uint32_t ms);
  void submitIn();
  static void onClientEvent(const usb_host_client_event_msg_t* msg, void* arg);
  static void onIn(usb_transfer_t* x);
  static void onOut(usb_transfer_t* x);
  static void onCtrl(usb_transfer_t* x);

  static constexpr size_t RX_SIZE = 512;
  uint8_t rx_[RX_SIZE];
  volatile size_t rxHead_ = 0, rxTail_ = 0;
  uint32_t baud_ = 9600;
  volatile State state_ = State::Off;
  volatile uint8_t newAddr_ = 0;
  volatile bool gone_ = false, ctrlDone_ = false, ctrlOk_ = false, outDone_ = false, outOk_ = false;
  volatile bool inBusy_ = false;
  uint16_t vid_ = 0, pid_ = 0;
  uint8_t epIn_ = 0, epOut_ = 0, iface_ = 0;
  uint16_t mpsIn_ = 32;
  usb_host_client_handle_t client_ = nullptr;
  usb_device_handle_t dev_ = nullptr;
  usb_transfer_t *xIn_ = nullptr, *xOut_ = nullptr, *xCtrl_ = nullptr;
  SemaphoreHandle_t writeLock_ = nullptr;  // una escritura a la vez
};

#endif
