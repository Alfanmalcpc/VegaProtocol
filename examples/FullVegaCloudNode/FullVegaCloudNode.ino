// ============================================================================
//  FullVegaCloudNode.ino — Contoh Ringkas All-in-One Website Vega (v0.3.9)
//  Cukup `#include <VegaProtocol.h>`: seluruh kebutuhan website Vega
//  (pemindaian penuh MicroSD anti-file-hilang, thumbnail gambar otomatis
//  sebelum dibuka, unggah/unduh/rename/trash/delete, & sinkronisasi Cloud)
//  sudah tersedia langsung di dalam library VegaProtocol!
// ============================================================================

#include <Arduino.h>
#include <SPI.h>
#include <SD.h>
#include <WiFi.h>
#include <VegaProtocol.h>

using namespace VegaProto;

// Sesuaikan Wi-Fi & Kredensial Server Vega Anda (dari vega.bajza.my.id)
static const char* WIFI_SSID   = "NAMA_WIFI_24GHZ";
static const char* WIFI_PASS   = "SANDI_WIFI";
static const char* SERVER_ID   = "vg-xxxxxxxx";
static const char* CLUSTER_KEY = "KUNCI_KLASTER_32_HEX";

// Pin SPI MicroSD default ESP32-S3 (ubah sesuai board Anda)
static constexpr int8_t PIN_SCK  = 12;
static constexpr int8_t PIN_MISO = 13;
static constexpr int8_t PIN_MOSI = 11;
static constexpr int8_t PIN_CS   = 10;

static VegaCloudClient gVega;
static uint32_t gLastSyncMs = 0;

void setup() {
  Serial.begin(115200);
  delay(200);

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  while (WiFi.status() != WL_CONNECTED) {
    delay(250);
  }

  SPI.begin(PIN_SCK, PIN_MISO, PIN_MOSI, PIN_CS);
  bool sdOk = SD.begin(PIN_CS, SPI, 10000000UL);

  VegaCloudClient::Config cfg;
  cfg.serverId   = SERVER_ID;
  cfg.clusterKey = CLUSTER_KEY;
  cfg.nodeId     = (uint32_t)(ESP.getEfuseMac() & 0xFFFFFFFFULL);
  cfg.hwScore    = detectLocalHwScore();
  cfg.arch       = (uint8_t)detectLocalArch();
  gVega.begin(cfg, &SD, nullptr);

  if (sdOk) {
    uint64_t totalB = SD.totalBytes();
    uint64_t usedB  = SD.usedBytes();
    uint64_t freeB  = totalB > usedB ? (totalB - usedB) : 0ULL;
    gVega.setStorageState(SD_MODE_DIRECT, 0x0001, totalB, freeB);
  } else {
    gVega.setStorageState(SD_MODE_NONE, 0, 0, 0);
  }
}

void loop() {
  uint32_t nowMs = millis();
  gVega.tick(nowMs, WiFi.status() == WL_CONNECTED);

  uint32_t syncGap = gVega.pendingCloudOps() > 0 ? 900UL : 5000UL;
  if ((uint32_t)(nowMs - gLastSyncMs) >= syncGap) {
    gLastSyncMs = nowMs;
    uint16_t flags = MOD_WIFI_ONLINE | (SD.cardType() != CARD_NONE ? MOD_SD_DIRECT : MOD_NONE);
    gVega.syncOnce(flags, 10);
  }
}
