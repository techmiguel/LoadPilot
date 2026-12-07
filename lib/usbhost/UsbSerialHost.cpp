#include "UsbSerialHost.h"

#if defined(ARDUINO_ARCH_ESP32)

#include <freertos/task.h>
#include <string.h>

namespace {
constexpr uint16_t VID_WCH = 0x1A86;
constexpr uint16_t PIDS[] = {0x7523, 0x7522, 0x5523};  // CH340 / CH341 (el SPI-10K-UP: 1A86:7523)
// Peticiones de fabricante del CH340 (drivers/usb/serial/ch341.c)
constexpr uint8_t REQ_READ_VERSION = 0x5F, REQ_WRITE_REG = 0x9A, REQ_SERIAL_INIT = 0xA1, REQ_MODEM_CTRL = 0xA4;
constexpr uint8_t LCR_8N1 = 0x80 | 0x40 | 0x03;  // recepción + transmisión + 8 bits, sin paridad, 1 de parada
portMUX_TYPE rxMux = portMUX_INITIALIZER_UNLOCKED;

// Divisor del CH340 para una velocidad (ch341_get_divisor de Linux). 9600 -> 0xB202.
uint16_t ch340Divisor(uint32_t speed) {
  constexpr uint32_t CLK = 48000000;
  auto clkDiv = [](int ps, int fact) { return 1u << (12 - 3 * ps - fact); };
  int ps = 3;
  for (; ps > 0; ps--)
    if (speed > CLK / (clkDiv(ps, 1) * 512)) break;
  int fact = 1;
  uint32_t cd = clkDiv(ps, fact);
  uint32_t div = CLK / (cd * speed);
  if (div < 9 || div > 255) return 0;  // fuera de rango (no pasa a 9600)
  if (16 * CLK / (cd * div) - 16 * speed >= 16 * speed - 16 * CLK / (cd * (div + 1))) div++;
  if (fact == 1 && div % 2 == 0) {
    div /= 2;
    fact = 0;
  }
  return uint16_t((0x100 - div) << 8 | fact << 2 | ps);
}

void hostTask(void*) {
  for (;;) {
    uint32_t flags = 0;
    usb_host_lib_handle_events(portMAX_DELAY, &flags);
    if (flags & USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS) usb_host_device_free_all();
  }
}

void clientTask(void* arg) { static_cast<UsbSerialHost*>(arg)->task(); }
}  // namespace

const char* UsbSerialHost::stateText() const {
  switch (state_) {
    case State::Waiting: return "sin inversor (USB vacío)";
    case State::Ready: return "inversor conectado";
    case State::Unsupported: return "aparato USB que no es un CH340";
    case State::Error: return "error del USB";
    default: return "USB apagado";
  }
}

bool UsbSerialHost::begin(uint32_t baud) {
  baud_ = baud;
  if (ch340Divisor(9600) != 0xB202 || !ch340Divisor(baud)) return false;  // autoprueba: valor del driver de Linux
  writeLock_ = xSemaphoreCreateMutex();
  usb_host_config_t hc = {};
  hc.skip_phy_setup = false;
  hc.intr_flags = ESP_INTR_FLAG_LEVEL1;
  if (usb_host_install(&hc) != ESP_OK) {
    state_ = State::Error;
    return false;
  }
  xTaskCreatePinnedToCore(hostTask, "usb_host", 3072, nullptr, 5, nullptr, 0);
  state_ = State::Waiting;
  xTaskCreatePinnedToCore(clientTask, "usb_ch340", 4096, this, 5, nullptr, 0);
  return true;
}

// ---------------------------------------------------------------- tarea del cliente: eventos y configuración

void UsbSerialHost::onClientEvent(const usb_host_client_event_msg_t* msg, void* arg) {
  auto* self = static_cast<UsbSerialHost*>(arg);
  if (msg->event == USB_HOST_CLIENT_EVENT_NEW_DEV) self->newAddr_ = msg->new_dev.address;
  else if (msg->event == USB_HOST_CLIENT_EVENT_DEV_GONE) self->gone_ = true;
}

void UsbSerialHost::task() {
  usb_host_client_config_t cc = {};
  cc.is_synchronous = false;
  cc.max_num_event_msg = 5;
  cc.async.client_event_callback = &UsbSerialHost::onClientEvent;
  cc.async.callback_arg = this;
  if (usb_host_client_register(&cc, &client_) != ESP_OK || usb_host_transfer_alloc(64, 0, &xCtrl_) != ESP_OK ||
      usb_host_transfer_alloc(64, 0, &xOut_) != ESP_OK || usb_host_transfer_alloc(64, 0, &xIn_) != ESP_OK) {
    state_ = State::Error;
    vTaskDelete(nullptr);
  }
  for (;;) {
    usb_host_client_handle_events(client_, pdMS_TO_TICKS(20));
    if (gone_) {
      gone_ = false;
      closeDevice();
      state_ = State::Waiting;
    }
    if (newAddr_) {
      uint8_t addr = newAddr_;
      newAddr_ = 0;
      if (!dev_ && !openDevice(addr)) {
        State why = state_ == State::Unsupported ? State::Unsupported : State::Error;
        closeDevice();
        state_ = why;  // se queda así hasta que se desenchufe
      }
    }
  }
}

// Espera a que termine una transferencia atendiendo los eventos (las llamadas de fin llegan desde aquí).
bool UsbSerialHost::waitDone(volatile bool& done, uint32_t ms) {
  uint32_t t0 = millis();
  while (!done) {
    if (millis() - t0 > ms) return false;
    usb_host_client_handle_events(client_, pdMS_TO_TICKS(5));
  }
  return true;
}

void UsbSerialHost::onCtrl(usb_transfer_t* x) {
  auto* self = static_cast<UsbSerialHost*>(x->context);
  self->ctrlOk_ = x->status == USB_TRANSFER_STATUS_COMPLETED;
  self->ctrlDone_ = true;
}

bool UsbSerialHost::control(uint8_t request, uint16_t value, uint16_t index, uint8_t* in, uint16_t inLen) {
  usb_transfer_t* x = xCtrl_;
  auto* setup = reinterpret_cast<usb_setup_packet_t*>(x->data_buffer);
  setup->bmRequestType = in ? 0xC0 : 0x40;  // fabricante, al dispositivo
  setup->bRequest = request;
  setup->wValue = value;
  setup->wIndex = index;
  setup->wLength = inLen;
  x->num_bytes = sizeof(usb_setup_packet_t) + inLen;
  x->device_handle = dev_;
  x->bEndpointAddress = 0;
  x->callback = &UsbSerialHost::onCtrl;
  x->context = this;
  ctrlDone_ = ctrlOk_ = false;
  if (usb_host_transfer_submit_control(client_, x) != ESP_OK) return false;
  if (!waitDone(ctrlDone_, 500) || !ctrlOk_) return false;
  if (in) memcpy(in, x->data_buffer + sizeof(usb_setup_packet_t), inLen);
  return true;
}

bool UsbSerialHost::openDevice(uint8_t addr) {
  if (usb_host_device_open(client_, addr, &dev_) != ESP_OK) {
    dev_ = nullptr;
    return false;
  }
  usb_device_handle_t dev = dev_;
  const usb_device_desc_t* dd;
  if (usb_host_get_device_descriptor(dev, &dd) != ESP_OK) return false;
  vid_ = dd->idVendor;
  pid_ = dd->idProduct;
  bool known = false;
  for (uint16_t p : PIDS) known |= vid_ == VID_WCH && pid_ == p;
  if (!known) {
    state_ = State::Unsupported;
    return false;
  }
  // Interfaz 0 con un extremo bulk de entrada y otro de salida
  const usb_config_desc_t* cd;
  if (usb_host_get_active_config_descriptor(dev, &cd) != ESP_OK) return false;
  int offset = 0;
  const usb_intf_desc_t* intf = usb_parse_interface_descriptor(cd, 0, 0, &offset);
  if (!intf) return false;
  iface_ = intf->bInterfaceNumber;
  epIn_ = epOut_ = 0;
  for (int i = 0; i < intf->bNumEndpoints; i++) {
    int off = offset;
    const usb_ep_desc_t* ep = usb_parse_endpoint_descriptor_by_index(intf, i, cd->wTotalLength, &off);
    if (!ep || (ep->bmAttributes & USB_BM_ATTRIBUTES_XFERTYPE_MASK) != USB_BM_ATTRIBUTES_XFER_BULK) continue;
    if (ep->bEndpointAddress & 0x80) {
      epIn_ = ep->bEndpointAddress;
      mpsIn_ = ep->wMaxPacketSize;
    } else {
      epOut_ = ep->bEndpointAddress;
    }
  }
  if (!epIn_ || !epOut_ || mpsIn_ > 64) return false;
  if (usb_host_interface_claim(client_, dev, iface_, 0) != ESP_OK) return false;

  // Configuración del CH340 (ch341_configure + ch341_set_baudrate_lcr + handshake de Linux)
  uint8_t ver[2] = {};
  uint16_t div = ch340Divisor(baud_);
  if (!control(REQ_READ_VERSION, 0, 0, ver, 2)) return false;
  if (!control(REQ_SERIAL_INIT, 0, 0)) return false;
  if (ver[0] > 0x27) div |= 0x80;
  if (!control(REQ_WRITE_REG, 0x1312, div)) return false;  // divisor y preescalador
  if (ver[0] > 0x27 && !control(REQ_WRITE_REG, 0x2518, LCR_8N1)) return false;
  control(REQ_MODEM_CTRL, uint16_t(~(0x20 | 0x40)), 0);  // DTR y RTS activos (algunos adaptadores los necesitan)
  portENTER_CRITICAL(&rxMux);
  rxHead_ = rxTail_ = 0;
  portEXIT_CRITICAL(&rxMux);
  state_ = State::Ready;
  submitIn();
  return true;
}

void UsbSerialHost::closeDevice() {
  if (state_ == State::Ready) state_ = State::Waiting;  // para que onIn no vuelva a pedir datos
  if (!dev_) return;
  if (epIn_) {
    usb_host_endpoint_halt(dev_, epIn_);
    usb_host_endpoint_flush(dev_, epIn_);
  }
  uint32_t t0 = millis();  // la transferencia de entrada pendiente termina (cancelada) antes de poder cerrar
  while (inBusy_ && millis() - t0 < 500) usb_host_client_handle_events(client_, pdMS_TO_TICKS(5));
  if (epIn_) usb_host_endpoint_clear(dev_, epIn_);
  usb_host_interface_release(client_, dev_, iface_);
  usb_host_device_close(client_, dev_);
  dev_ = nullptr;
  epIn_ = epOut_ = 0;
}

// ---------------------------------------------------------------- datos

void UsbSerialHost::submitIn() {
  usb_transfer_t* x = xIn_;
  x->device_handle = dev_;
  x->bEndpointAddress = epIn_;
  x->num_bytes = mpsIn_;
  x->callback = &UsbSerialHost::onIn;
  x->context = this;
  inBusy_ = true;
  if (usb_host_transfer_submit(x) != ESP_OK) {
    inBusy_ = false;
    state_ = State::Error;
  }
}

void UsbSerialHost::onIn(usb_transfer_t* x) {
  auto* self = static_cast<UsbSerialHost*>(x->context);
  self->inBusy_ = false;
  if (x->status == USB_TRANSFER_STATUS_COMPLETED) {
    portENTER_CRITICAL(&rxMux);
    for (int i = 0; i < x->actual_num_bytes; i++) {
      size_t next = (self->rxHead_ + 1) % RX_SIZE;
      if (next == self->rxTail_) break;  // lleno: se pierde lo demás (Modbus reintenta)
      self->rx_[self->rxHead_] = x->data_buffer[i];
      self->rxHead_ = next;
    }
    portEXIT_CRITICAL(&rxMux);
  }
  if (self->state_ == State::Ready && x->status != USB_TRANSFER_STATUS_NO_DEVICE &&
      x->status != USB_TRANSFER_STATUS_CANCELED)
    self->submitIn();
}

void UsbSerialHost::onOut(usb_transfer_t* x) {
  auto* self = static_cast<UsbSerialHost*>(x->context);
  self->outOk_ = x->status == USB_TRANSFER_STATUS_COMPLETED;
  self->outDone_ = true;
}

size_t UsbSerialHost::write(const uint8_t* buf, size_t n) {
  if (state_ != State::Ready || !n) return 0;
  xSemaphoreTake(writeLock_, portMAX_DELAY);
  size_t sent = 0;
  usb_transfer_t* x = xOut_;
  while (sent < n && state_ == State::Ready) {
    size_t chunk = n - sent > 64 ? 64 : n - sent;
    memcpy(x->data_buffer, buf + sent, chunk);
    x->num_bytes = chunk;
    x->device_handle = dev_;
    x->bEndpointAddress = epOut_;
    x->callback = &UsbSerialHost::onOut;
    x->context = this;
    outDone_ = outOk_ = false;
    if (usb_host_transfer_submit(x) != ESP_OK) break;
    uint32_t t0 = millis();  // la llamada de fin llega por la tarea del cliente
    while (!outDone_ && millis() - t0 < 200) delay(1);
    if (!outDone_ || !outOk_) break;
    sent += chunk;
  }
  xSemaphoreGive(writeLock_);
  return sent;
}

int UsbSerialHost::available() {
  portENTER_CRITICAL(&rxMux);
  int n = int((rxHead_ + RX_SIZE - rxTail_) % RX_SIZE);
  portEXIT_CRITICAL(&rxMux);
  return n;
}

int UsbSerialHost::read() {
  int c = -1;
  portENTER_CRITICAL(&rxMux);
  if (rxHead_ != rxTail_) {
    c = rx_[rxTail_];
    rxTail_ = (rxTail_ + 1) % RX_SIZE;
  }
  portEXIT_CRITICAL(&rxMux);
  return c;
}

int UsbSerialHost::peek() {
  int c = -1;
  portENTER_CRITICAL(&rxMux);
  if (rxHead_ != rxTail_) c = rx_[rxTail_];
  portEXIT_CRITICAL(&rxMux);
  return c;
}

#endif
