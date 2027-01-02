#pragma once

// ============================================================================
//  VegaUniversalWorker.h — Node Worker Klaster Vega Universal (SEMUA MCU)
//  Bagian resmi dari library VegaProtocol (v0.3.9+)
//
//  Memungkinkan SEMUA jenis mikrokontroler (Arduino Uno, Nano, Mega, UNO R4,
//  ESP8266, RP2040, STM32, SAMD, nRF52, Teensy, dan ESP32) bergabung ke
//  klaster Data Center Vega sebagai Worker Node melalui 2 kabel UART (TX/RX + GND)
//  menggunakan frame biner ber-CRC32 standar VegaProto.
// ============================================================================

#if defined(ARDUINO)
#include <Arduino.h>

namespace VegaProto {

class UartWorker {
public:
  typedef void (*FrameCallback)(const Frame& frame);

  void begin(Stream& uartPort,
             uint32_t nodeId = 0x10000001UL,
             uint16_t hwScore = 0,
             uint16_t moduleFlags = MOD_NONE) {
    _uart        = &uartPort;
    _nodeId      = (nodeId == 0) ? 0x10000001UL : nodeId;
    _hwScore     = (hwScore == 0) ? detectLocalHwScore() : hwScore;
    _moduleFlags = moduleFlags;
    _seq         = 0;
    _lastHbMs    = 0;
    _parser.reset();
  }

  void setStorageInfo(uint32_t totalMB, uint32_t freeMB, uint16_t sdSlotMask = 0) {
    _totalMB    = totalMB;
    _freeMB     = freeMB;
    _sdSlotMask = sdSlotMask;
    if (totalMB > 0 && sdSlotMask > 0) _moduleFlags |= MOD_SD_DIRECT;
  }

  void setCpuLoad(uint8_t pct) { _cpuLoadPct = pct > 100 ? 100 : pct; }
  void setHeartbeatIntervalMs(uint32_t ms) { _hbIntervalMs = (ms < 500UL) ? 500UL : ms; }
  void onFrame(FrameCallback cb) { _cb = cb; }

  uint32_t nodeId() const { return _nodeId; }
  uint32_t crcErrors() const { return _parser.crcErrors; }

  void sendHeartbeat() {
    if (!_uart) return;
    uint8_t hb[16];
    putU16(&hb[0], _hwScore);
    hb[2] = (uint8_t)detectLocalArch();
    hb[3] = (uint8_t)ROLE_WORKER;
    putU16(&hb[4], _moduleFlags);
    putU16(&hb[6], _sdSlotMask);
    putU32(&hb[8], _totalMB);
    putU32(&hb[12], _freeMB);
    sendFrame(*_uart, NODE_BROADCAST, _nodeId, CMD_HEARTBEAT, ++_seq, hb, sizeof(hb));
  }

  void sendTaskResponse(uint32_t dstNodeId, uint16_t reqSeq, const uint8_t* data, uint16_t len) {
    if (!_uart || len > MAX_PAYLOAD) return;
    sendFrame(*_uart, dstNodeId, _nodeId, CMD_TASK_RESP, reqSeq, data, len);
  }

  // Panggil rutin di dalam loop() Arduino
  void tick(uint32_t nowMs) {
    if (!_uart) return;

    while (_uart->available() > 0) {
      uint8_t b = (uint8_t)_uart->read();
      if (_parser.feed(b, nowMs, _rxFrame)) {
        if (_rxFrame.src == _nodeId) continue;
        if (_rxFrame.dst != NODE_BROADCAST && _rxFrame.dst != _nodeId) continue;

        if (_rxFrame.cmd == CMD_HELLO) {
          uint8_t ack[6];
          putU16(&ack[0], _hwScore);
          ack[2] = (uint8_t)detectLocalArch();
          ack[3] = _cpuLoadPct;
          putU16(&ack[4], _moduleFlags);
          sendFrame(*_uart, _rxFrame.src, _nodeId, CMD_HELLO_ACK, _rxFrame.seq, ack, sizeof(ack));
        }
        if (_cb) {
          _cb(_rxFrame);
        }
      }
    }

    if ((uint32_t)(nowMs - _lastHbMs) >= _hbIntervalMs) {
      _lastHbMs = nowMs;
      sendHeartbeat();
    }
  }

private:
  Stream*       _uart = nullptr;
  Parser        _parser;
  Frame         _rxFrame = {};
  FrameCallback _cb = nullptr;
  uint32_t      _nodeId = 0x10000001UL;
  uint16_t      _hwScore = 250;
  uint16_t      _moduleFlags = MOD_NONE;
  uint16_t      _sdSlotMask = 0;
  uint32_t      _totalMB = 0;
  uint32_t      _freeMB = 0;
  uint8_t       _cpuLoadPct = 0;
  uint16_t      _seq = 0;
  uint32_t      _hbIntervalMs = HEARTBEAT_INTERVAL_MS;
  uint32_t      _lastHbMs = 0;
};

} // namespace VegaProto
#endif
