#include <Arduino.h>
#include <VegaProtocol.h>

// ============================================================================
//  Contoh Universal VegaProtocol v0.3.9 — Berjalan di SEMUA Mikrokontroler!
//  Mendukung: Arduino Uno / Nano / Mega (AVR), UNO R4, ESP8266, RP2040,
//             STM32, SAMD, nRF52, Teensy, dan ESP32 lewat UART Backplane.
// ============================================================================

VegaProto::UartWorker worker;

void onClusterFrame(const VegaProto::Frame& f) {
  if (f.cmd == VegaProto::CMD_TASK_REQ) {
    // Contoh tugas Swarm Brain: hitung checksum ringan lalu kirim balasan ke Master
    uint32_t acc = 0;
    for (uint16_t i = 0; i < f.len; i++) acc = (acc * 33UL) ^ f.payload[i];
    uint8_t resp[4];
    VegaProto::putU32(resp, acc);
    worker.sendTaskResponse(f.src, f.seq, resp, sizeof(resp));
  }
}

void setup() {
  Serial.begin(VegaProto::CHAIN_BAUD);
  delay(200);

  // Daftarkan mikrokontroler ini sebagai Worker Node di klaster Data Center Vega
  worker.begin(Serial, 0x20260001UL);
  worker.setCpuLoad(15);
  worker.onFrame(onClusterFrame);
}

void loop() {
  worker.tick(millis());
  delay(5);
}
