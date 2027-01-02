#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>

// ============================================================================
//  VEGA — Protokol Data Center & Klaster Multi-MCU Universal v0.3.9
//  Fokus     : Data Center, Klaster Multi-Arsitektur Tak Terbatas,
//              Penyimpanan Multi-MicroSD, Dynamic Master Election (Online-Aware),
//              Swarm Brain, Built-in Distributed SD Relay, USB Flash Drive,
//              High-Speed UART Backplane Parallel Cloud Upload Dispatch, dan
//              Universal UART Worker untuk SEMUA jenis mikrokontroler (*)
//  Arsitektur: ESP32 (S3/C3/S2/C6/Dual), ESP8266, RP2040/RP2350, STM32,
//              Arduino AVR (Uno/Nano/Mega), MegaAVR, UNO R4 Renesas, SAMD,
//              nRF52, Teensy, dan semua papan Arduino-compatible.
//
//  Format Frame Biner UART Backplane:
//    [0xAA][0x55][VER 1B][CMD 1B][DST 4B LE][SRC 4B LE][SEQ 2B LE][LEN 2B LE][PAYLOAD][CRC32 4B LE]
// ============================================================================

namespace VegaProto {

static constexpr uint8_t  SOF0          = 0xAA;
static constexpr uint8_t  SOF1          = 0x55;
static constexpr uint8_t  PROTO_VER     = 0x03;
#if defined(VEGA_MAX_PAYLOAD)
static constexpr uint16_t MAX_PAYLOAD   = VEGA_MAX_PAYLOAD;
#elif defined(__AVR__) || defined(ARDUINO_ARCH_AVR)
static constexpr uint16_t MAX_PAYLOAD   = 128; // Hemat SRAM untuk Arduino Uno/Nano (2 KB RAM)
#else
static constexpr uint16_t MAX_PAYLOAD   = 512;
#endif
static constexpr uint16_t HEADER_SIZE   = 14; // VER(1)+CMD(1)+DST(4)+SRC(4)+SEQ(2)+LEN(2)
static constexpr uint32_t FRAME_TIMEOUT    = 300;
static constexpr uint32_t CHAIN_BAUD       = 115200;  // Baudrate universal (semua MCU)
static constexpr uint32_t CHAIN_BAUD_FAST  = 921600;  // Baudrate cepat PCB Matrix (32-bit MCU)
static constexpr uint32_t CHAIN_BAUD_TURBO = 2000000; // Baudrate turbo PCB pendek (<15cm)

static constexpr uint32_t NODE_BROADCAST = 0xFFFFFFFFUL;
static constexpr uint32_t TRASH_TTL_SEC  = 7UL * 24UL * 3600UL; // Retensi .trash 7 hari

// Timeout Dynamic Master Election & Heartbeat
static constexpr uint32_t HEARTBEAT_INTERVAL_MS = 1000;
static constexpr uint32_t FAILOVER_TIMEOUT_MS   = 3800;
static constexpr uint32_t NODE_STALE_MS         = 9000;

// Varian Arsitektur Mikrokontroler Universal
enum ChipArch : uint8_t {
  ARCH_UNKNOWN  = 0,
  ARCH_ESP32_C3 = 1,
  ARCH_ESP32    = 2,
  ARCH_ESP32_S3 = 3,
  ARCH_ESP32_S2 = 4,
  ARCH_ESP32_C6 = 5,
  ARCH_ESP8266  = 6,
  ARCH_RP2040   = 7,
  ARCH_STM32    = 8,
  ARCH_AVR      = 9,
  ARCH_MEGAAVR  = 10,
  ARCH_RENESAS  = 11,
  ARCH_SAMD     = 12,
  ARCH_NRF52    = 13,
  ARCH_TEENSY   = 14,
  ARCH_GENERIC  = 15
};

static inline const char* archName(uint8_t arch) {
  switch (arch) {
    case ARCH_ESP32_S3: return "ESP32-S3";
    case ARCH_ESP32:    return "ESP32";
    case ARCH_ESP32_C3: return "ESP32-C3";
    case ARCH_ESP32_S2: return "ESP32-S2";
    case ARCH_ESP32_C6: return "ESP32-C6";
    case ARCH_ESP8266:  return "ESP8266";
    case ARCH_RP2040:   return "RP2040";
    case ARCH_STM32:    return "STM32";
    case ARCH_AVR:      return "AVR";
    case ARCH_MEGAAVR:  return "megaAVR";
    case ARCH_RENESAS:  return "UNO-R4";
    case ARCH_SAMD:     return "SAMD";
    case ARCH_NRF52:    return "nRF52";
    case ARCH_TEENSY:   return "Teensy";
    case ARCH_GENERIC:  return "MCU";
    default:            return "MCU-UNK";
  }
}

static inline ChipArch detectLocalArch() {
#if defined(CONFIG_IDF_TARGET_ESP32S3)
  return ARCH_ESP32_S3;
#elif defined(CONFIG_IDF_TARGET_ESP32C3)
  return ARCH_ESP32_C3;
#elif defined(CONFIG_IDF_TARGET_ESP32S2)
  return ARCH_ESP32_S2;
#elif defined(CONFIG_IDF_TARGET_ESP32C6)
  return ARCH_ESP32_C6;
#elif defined(ESP32) || defined(ARDUINO_ARCH_ESP32)
  return ARCH_ESP32;
#elif defined(ESP8266) || defined(ARDUINO_ARCH_ESP8266)
  return ARCH_ESP8266;
#elif defined(ARDUINO_ARCH_RP2040) || defined(PICO_RP2040) || defined(PICO_RP2350)
  return ARCH_RP2040;
#elif defined(ARDUINO_ARCH_STM32) || defined(STM32F1) || defined(STM32F4)
  return ARCH_STM32;
#elif defined(ARDUINO_ARCH_RENESAS) || defined(ARDUINO_ARCH_RENESAS_UNO)
  return ARCH_RENESAS;
#elif defined(ARDUINO_ARCH_MEGAAVR)
  return ARCH_MEGAAVR;
#elif defined(__AVR__) || defined(ARDUINO_ARCH_AVR)
  return ARCH_AVR;
#elif defined(ARDUINO_ARCH_SAMD)
  return ARCH_SAMD;
#elif defined(ARDUINO_ARCH_NRF52) || defined(ARDUINO_ARCH_MBED)
  return ARCH_NRF52;
#elif defined(TEENSYDUINO)
  return ARCH_TEENSY;
#else
  return ARCH_GENERIC;
#endif
}

// Estimasi skor spesifikasi hardware otomatis untuk Dynamic Master Election lintas MCU
static inline uint16_t detectLocalHwScore() {
  switch (detectLocalArch()) {
    case ARCH_ESP32_S3: return 950;
    case ARCH_TEENSY:   return 920;
    case ARCH_ESP32:    return 820;
    case ARCH_ESP32_S2: return 740;
    case ARCH_ESP32_C6: return 720;
    case ARCH_RP2040:   return 680;
    case ARCH_ESP32_C3: return 620;
    case ARCH_STM32:    return 560;
    case ARCH_RENESAS:  return 540;
    case ARCH_NRF52:    return 520;
    case ARCH_ESP8266:  return 450;
    case ARCH_SAMD:     return 420;
    case ARCH_MEGAAVR:  return 220;
    case ARCH_AVR:      return 180;
    default:            return 250;
  }
}

// Guard Strapping Pins & Pin Sistem Lintas Semua Mikrokontroler
static inline bool isSafeGpioForLocalChip(int8_t pin) {
  if (pin < 0) return false;
#if defined(CONFIG_IDF_TARGET_ESP32S3)
  static const int8_t SAFE[] = { 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 21, 38, 39, 40, 41, 42 };
  for (size_t i = 0; i < sizeof(SAFE); i++) if (SAFE[i] == pin) return true;
  return false;
#elif defined(CONFIG_IDF_TARGET_ESP32C3)
  static const int8_t SAFE[] = { 0, 1, 3, 4, 5, 6, 7, 10, 20, 21 };
  for (size_t i = 0; i < sizeof(SAFE); i++) if (SAFE[i] == pin) return true;
  return false;
#elif defined(CONFIG_IDF_TARGET_ESP32S2)
  static const int8_t SAFE[] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 21, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42 };
  for (size_t i = 0; i < sizeof(SAFE); i++) if (SAFE[i] == pin) return true;
  return false;
#elif defined(CONFIG_IDF_TARGET_ESP32C6)
  static const int8_t SAFE[] = { 0, 1, 2, 3, 4, 5, 6, 7, 10, 11, 14, 15, 18, 19, 20, 21, 22, 23 };
  for (size_t i = 0; i < sizeof(SAFE); i++) if (SAFE[i] == pin) return true;
  return false;
#elif defined(ESP32) || defined(ARDUINO_ARCH_ESP32)
  static const int8_t SAFE[] = { 4, 13, 14, 16, 17, 18, 19, 21, 22, 23, 25, 26, 27, 32, 33 };
  for (size_t i = 0; i < sizeof(SAFE); i++) if (SAFE[i] == pin) return true;
  return false;
#elif defined(ESP8266) || defined(ARDUINO_ARCH_ESP8266)
  static const int8_t SAFE[] = { 4, 5, 12, 13, 14, 16 };
  for (size_t i = 0; i < sizeof(SAFE); i++) if (SAFE[i] == pin) return true;
  return false;
#elif defined(__AVR__) || defined(ARDUINO_ARCH_AVR) || defined(ARDUINO_ARCH_MEGAAVR)
  return pin >= 2 && pin <= 69;
#elif defined(ARDUINO_ARCH_RP2040)
  return pin >= 0 && pin <= 29;
#else
  return pin >= 0 && pin <= 126;
#endif
}

// Peran Dinamis Node Klaster
enum NodeRole : uint8_t {
  ROLE_WORKER = 0,
  ROLE_MASTER = 1
};

// Mode Penyimpanan Port Samping (Jalur A) & USB-OTG
enum StorageMode : uint8_t {
  SD_MODE_NONE     = 0,
  SD_MODE_DIRECT   = 1,
  SD_MODE_CD7_MUX  = 2,
  SD_MODE_USB_OTG  = 3
};

// Bitmask Kapabilitas Node Data Center (kompatibel bit-level dengan backend Vega)
enum ModuleFlags : uint16_t {
  MOD_NONE         = 0x0000,
  MOD_OLED_SSD1306 = 0x0001,
  MOD_LCD_I2C      = 0x0002,
  MOD_MCP23017     = 0x0004,
  MOD_PCF8574      = 0x0008,
  MOD_SD_DIRECT    = 0x0010,
  MOD_CD74HC4067   = 0x0020,
  MOD_SENSOR_ENV   = 0x0040,
  MOD_FLIPPER_UI   = 0x0080,
  MOD_AI_CAPABLE   = 0x0100,
  MOD_WIFI_ONLINE  = 0x0200,
  MOD_USB_OTG_SD   = 0x0400
};

// Jenis Tugas Swarm Brain (Komputasi Paralel Terdistribusi)
enum SwarmTaskType : uint8_t {
  TASK_HASH_BENCH    = 0x01,
  TASK_INDEX_ALL_SD  = 0x02,
  TASK_TEXT_SEARCH   = 0x03,
  TASK_CRYPTO_STREAM = 0x04,
  TASK_PURGE_TRASH   = 0x05
};

// Perintah Protokol Data Center Vega (UART Backplane & ESP-NOW Mesh)
enum Cmd : uint8_t {
  CMD_HELLO            = 0x01,
  CMD_HELLO_ACK        = 0x81,

  CMD_HEARTBEAT        = 0x10,
  CMD_MASTER_ANNOUNCE  = 0x11,
  CMD_CH_SYNC          = 0x12,

  CMD_TASK_REQ         = 0x20,
  CMD_TASK_RESP        = 0xA0,

  CMD_SD_LIST          = 0x30,
  CMD_SD_LIST_RESP     = 0xB0,
  CMD_SD_TRASH_MOVE    = 0x31,
  CMD_SD_TRASH_RESTORE = 0x32,
  CMD_SD_READFILE      = 0x33,
  CMD_SD_MKDIR         = 0x34,
  CMD_SD_WRITE_BEGIN   = 0x35,
  CMD_SD_WRITE_CHUNK   = 0x36,
  CMD_SD_WRITE_END     = 0x37,
  CMD_SD_ACK           = 0xB1,
  CMD_SD_READ_CHUNK    = 0xB2,

  CMD_UPLOAD_BEGIN     = 0x40,
  CMD_UPLOAD_DATA      = 0x41,
  CMD_UPLOAD_COMMIT    = 0x42,
  CMD_UPLOAD_ACK       = 0xC0
};

enum ParallelUploadStatus : uint8_t {
  UP_STATUS_QUEUED    = 0,
  UP_STATUS_OK        = 1,
  UP_STATUS_ERR_BUSY  = 2,
  UP_STATUS_ERR_OOM   = 3,
  UP_STATUS_ERR_HTTP  = 4,
  UP_STATUS_ERR_DATA  = 5
};

enum RelayStatus : uint8_t {
  RELAY_OK         = 0,
  RELAY_ERR_NO_SD  = 1,
  RELAY_ERR_OPEN   = 2,
  RELAY_ERR_IO     = 3,
  RELAY_ERR_OFFSET = 4,
  RELAY_ERR_PARAM  = 5
};

// Paket Mesh Compact (<= 250 byte) untuk sinkronisasi klaster Vega & Relay SD
struct __attribute__((packed)) EspNowPacket {
  uint8_t  magic[2];     // 0x56, 0x53 ("VS")
  uint8_t  ver;
  uint8_t  cmd;
  uint32_t srcId;
  uint32_t dstId;
  uint16_t hwScore;
  uint8_t  arch;
  uint8_t  role;
  uint16_t moduleFlags;
  uint16_t sdSlotMask;
  uint32_t totalMB;
  uint32_t freeMB;
  uint8_t  cpuLoadPct;
  uint8_t  payloadLen;
  uint8_t  payload[180];
};

struct Frame {
  uint8_t  ver;
  uint8_t  cmd;
  uint32_t dst;
  uint32_t src;
  uint16_t seq;
  uint16_t len;
  uint8_t  payload[MAX_PAYLOAD];
};

struct ClusterNode {
  uint32_t nodeId;
  uint16_t hwScore;
  uint8_t  arch;
  uint8_t  role;
  uint16_t moduleFlags;
  uint16_t sdSlotMask;
  uint32_t totalMB;
  uint32_t freeMB;
  uint8_t  cpuLoadPct;
  uint32_t lastSeenMs;
};

struct PinConfig {
  int8_t spiSck;
  int8_t spiMiso;
  int8_t spiMosi;
  int8_t spiCs;
  int8_t muxS0;
  int8_t muxS1;
  int8_t muxS2;
  int8_t muxS3;
  int8_t pinDetect;
  int8_t i2cSda;
  int8_t i2cScl;
  int8_t uartTx;
  int8_t uartRx;
};

static inline bool isHigherClusterPriority(uint16_t scoreA, uint16_t flagsA, uint32_t idA,
                                           uint16_t scoreB, uint16_t flagsB, uint32_t idB) {
  bool onlineA = (flagsA & MOD_WIFI_ONLINE) != 0;
  bool onlineB = (flagsB & MOD_WIFI_ONLINE) != 0;
  if (onlineA != onlineB) return onlineA;
  if (scoreA != scoreB)   return scoreA > scoreB;
  return idA > idB;
}

static inline void formatRemoteNodeMount(uint32_t nodeId, char* outBuf, size_t cap) {
  if (!outBuf || cap < 16) return;
  snprintf(outBuf, cap, "/node_%08lX", (unsigned long)nodeId);
}

static inline bool parseRemoteNodePath(const char* fullPath, uint32_t& outNodeId,
                                       char* outLocalPath, size_t outLocalCap) {
  if (!fullPath || !outLocalPath || outLocalCap < 2) return false;
  const char* p = fullPath;
  if (*p == '/') p++;
  if (strncmp(p, "node_", 5) != 0 && strncmp(p, "NODE_", 5) != 0) return false;
  p += 5;

  uint32_t parsed = 0;
  int digits = 0;
  while (*p && *p != '/' && digits < 8) {
    char c = *p;
    uint8_t v = 0;
    if (c >= '0' && c <= '9') v = (uint8_t)(c - '0');
    else if (c >= 'a' && c <= 'f') v = (uint8_t)(c - 'a' + 10);
    else if (c >= 'A' && c <= 'F') v = (uint8_t)(c - 'A' + 10);
    else return false;
    parsed = (parsed << 4) | v;
    digits++;
    p++;
  }
  if (digits == 0) return false;
  if (*p != '\0' && *p != '/') return false;

  outNodeId = parsed;
  if (*p == '\0' || (p[0] == '/' && p[1] == '\0')) {
    outLocalPath[0] = '/';
    outLocalPath[1] = '\0';
  } else {
    size_t remLen = strlen(p);
    if (remLen >= outLocalCap) remLen = outLocalCap - 1;
    memcpy(outLocalPath, p, remLen);
    outLocalPath[remLen] = '\0';
  }
  return true;
}

static inline void putU16(uint8_t* p, uint16_t v) {
  p[0] = (uint8_t)(v & 0xFF);
  p[1] = (uint8_t)((v >> 8) & 0xFF);
}
static inline void putU32(uint8_t* p, uint32_t v) {
  p[0] = (uint8_t)(v & 0xFF);
  p[1] = (uint8_t)((v >> 8) & 0xFF);
  p[2] = (uint8_t)((v >> 16) & 0xFF);
  p[3] = (uint8_t)((v >> 24) & 0xFF);
}
static inline void putU64(uint8_t* p, uint64_t v) {
  putU32(p, (uint32_t)(v & 0xFFFFFFFFULL));
  putU32(p + 4, (uint32_t)((v >> 32) & 0xFFFFFFFFULL));
}
static inline uint16_t getU16(const uint8_t* p) {
  return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}
static inline uint32_t getU32(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
         ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static inline uint64_t getU64(const uint8_t* p) {
  return (uint64_t)getU32(p) | ((uint64_t)getU32(p + 4) << 32);
}

static inline uint32_t crc32Update(uint32_t crc, const uint8_t* data, size_t len) {
  for (size_t i = 0; i < len; i++) {
    crc ^= data[i];
    for (uint8_t b = 0; b < 8; b++) {
      if (crc & 1) crc = (crc >> 1) ^ 0xEDB88320UL;
      else         crc >>= 1;
    }
  }
  return crc;
}

static inline uint32_t crc32Calc(const uint8_t* hdr, const uint8_t* payload, uint16_t len) {
  uint32_t crc = 0xFFFFFFFFUL;
  crc = crc32Update(crc, hdr, HEADER_SIZE);
  if (len > 0 && payload != nullptr) {
    crc = crc32Update(crc, payload, len);
  }
  return crc ^ 0xFFFFFFFFUL;
}

template <typename StreamT>
static inline void sendFrame(StreamT& out, uint32_t dst, uint32_t src, uint8_t cmd,
                             uint16_t seq, const uint8_t* payload, uint16_t len) {
  if (len > MAX_PAYLOAD) return;
  uint8_t sof[2] = { SOF0, SOF1 };
  uint8_t hdr[HEADER_SIZE];
  hdr[0] = PROTO_VER;
  hdr[1] = cmd;
  putU32(&hdr[2], dst);
  putU32(&hdr[6], src);
  putU16(&hdr[10], seq);
  putU16(&hdr[12], len);

  uint32_t crc = crc32Calc(hdr, payload, len);
  uint8_t crcBuf[4];
  putU32(crcBuf, crc);

  out.write(sof, 2);
  out.write(hdr, HEADER_SIZE);
  if (len > 0 && payload != nullptr) {
    out.write(payload, len);
  }
  out.write(crcBuf, 4);
}

class Parser {
public:
  enum State : uint8_t { WAIT_SOF0 = 0, WAIT_SOF1, READ_HDR, READ_PAYLOAD, READ_CRC };

  void reset() { _state = WAIT_SOF0; _idx = 0; }

  bool feed(uint8_t b, uint32_t nowMs, Frame& out) {
    if (_state != WAIT_SOF0 && (uint32_t)(nowMs - _lastByteMs) > FRAME_TIMEOUT) {
      reset();
    }
    _lastByteMs = nowMs;

    switch (_state) {
      case WAIT_SOF0:
        if (b == SOF0) _state = WAIT_SOF1;
        return false;
      case WAIT_SOF1:
        if (b == SOF1) { _state = READ_HDR; _idx = 0; }
        else if (b != SOF0) { _state = WAIT_SOF0; }
        return false;
      case READ_HDR:
        _hdr[_idx++] = b;
        if (_idx >= HEADER_SIZE) {
          _len = getU16(&_hdr[12]);
          if (_len > MAX_PAYLOAD) { reset(); return false; }
          _idx = 0;
          _state = (_len == 0) ? READ_CRC : READ_PAYLOAD;
        }
        return false;
      case READ_PAYLOAD:
        _payload[_idx++] = b;
        if (_idx >= _len) { _idx = 0; _state = READ_CRC; }
        return false;
      case READ_CRC:
        _crcBuf[_idx++] = b;
        if (_idx >= 4) {
          uint32_t got  = getU32(_crcBuf);
          uint32_t calc = crc32Calc(_hdr, _payload, _len);
          bool ok = (got == calc);
          if (ok) {
            out.ver = _hdr[0];
            out.cmd = _hdr[1];
            out.dst = getU32(&_hdr[2]);
            out.src = getU32(&_hdr[6]);
            out.seq = getU16(&_hdr[10]);
            out.len = _len;
            if (_len > 0) memcpy(out.payload, _payload, _len);
          } else {
            crcErrors++;
          }
          reset();
          return ok;
        }
        return false;
    }
    reset();
    return false;
  }

  uint32_t crcErrors = 0;

private:
  State    _state = WAIT_SOF0;
  uint8_t  _hdr[HEADER_SIZE];
  uint8_t  _payload[MAX_PAYLOAD];
  uint8_t  _crcBuf[4];
  uint16_t _idx = 0;
  uint16_t _len = 0;
  uint32_t _lastByteMs = 0;
};

} // namespace VegaProto

// Sertakan Worker UART Universal pada semua papan Arduino (Uno/Mega/UNO R4/ESP8266/RP2040/STM32/ESP32)
#if defined(ARDUINO) && !defined(VEGA_PROTOCOL_MINIMAL)
  #include "VegaUniversalWorker.h"
#endif

// Sertakan modul khusus ESP32 (ESP-NOW Distributed SD Relay + USBMSC Flash Drive + Cloud Engine Website Vega)
#if defined(ARDUINO) && defined(ESP32) && !defined(VEGA_PROTOCOL_MINIMAL)
  #include "VegaClusterRelay.h"
  #include "VegaUsbDrive.h"
  #include "VegaCloudEngine.h"
#endif
