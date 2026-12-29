// ============================================================================
//  OfflineWorkerSdRelay.ino — Contoh Built-In Distributed SD Relay VegaProtocol
//  Menunjukkan cara memakai VegaClusterRelay agar MicroSD milik Worker ESP32
//  yang TIDAK terhubung internet tetap bisa dibaca/ditulis oleh Master online.
// ============================================================================

#include <Arduino.h>
#include <SPI.h>
#include <SD.h>
#include <WiFi.h>
#include <esp_now.h>
#include <VegaProtocol.h>

using namespace VegaProto;

static const uint8_t BCAST_MAC[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
static uint32_t gNodeId = 0;
static VegaClusterRelay gRelay;

static void sendBridge(uint32_t dstId, uint8_t cmd, const uint8_t* payload, uint8_t len) {
  EspNowPacket pkt{};
  pkt.magic[0] = 0x56;
  pkt.magic[1] = 0x53;
  pkt.ver = PROTO_VER;
  pkt.cmd = cmd;
  pkt.srcId = gNodeId;
  pkt.dstId = dstId;
  pkt.arch = (uint8_t)detectLocalArch();
  pkt.payloadLen = len > 180 ? 180 : len;
  if (payload && pkt.payloadLen > 0) memcpy(pkt.payload, payload, pkt.payloadLen);
  esp_now_send(BCAST_MAC, (const uint8_t*)&pkt, sizeof(pkt));
}

#if ESP_ARDUINO_VERSION_MAJOR >= 3
static void onRecv(const esp_now_recv_info_t* /*info*/, const uint8_t* data, int len)
#else
static void onRecv(const uint8_t* /*mac*/, const uint8_t* data, int len)
#endif
{
  if (len != (int)sizeof(EspNowPacket)) return;
  const EspNowPacket* pkt = (const EspNowPacket*)data;
  if (pkt->magic[0] != 0x56 || pkt->magic[1] != 0x53 || pkt->ver != PROTO_VER) return;
  gRelay.onIncomingPacket(pkt->srcId, pkt->dstId, pkt->cmd, pkt->payload, pkt->payloadLen);
}

void setup() {
  Serial.begin(115200);
  uint64_t mac = ESP.getEfuseMac();
  gNodeId = (uint32_t)((mac >> 24) ^ (mac & 0xFFFFFFFFULL));

  WiFi.mode(WIFI_STA);
  esp_now_init();
  esp_now_register_recv_cb(onRecv);
  esp_now_peer_info_t peer{};
  memcpy(peer.peer_addr, BCAST_MAC, 6);
  peer.channel = 0;
  peer.encrypt = false;
  esp_now_add_peer(&peer);

  bool sdOk = SD.begin();
  gRelay.begin(gNodeId, &SD, sendBridge, []() { yield(); });
  gRelay.setStorageReady(sdOk);

  Serial.printf("VegaProtocol Relay Ready | NodeID=%08lX | Arch=%s | SD=%d\n",
                (unsigned long)gNodeId, archName(detectLocalArch()), sdOk ? 1 : 0);
}

void loop() {
  // Menangani permintaan SD dari Master secara aman + Auto-Channel Sync saat offline
  gRelay.tick(millis());
  delay(2);
}
