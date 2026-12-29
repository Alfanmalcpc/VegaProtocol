#include <Arduino.h>
#include <VegaProtocol.h>

using namespace VegaProto;

static Parser frameParser;
static uint16_t txSeq = 0;
static uint32_t myNodeId = 0x10203040UL;

void setup() {
  Serial.begin(115200);
  delay(500);

  Serial.println("VegaProtocol BasicClusterFrame Example");
  Serial.print("Protocol Version: ");
  Serial.println(PROTO_VER);

#if defined(CONFIG_IDF_TARGET_ESP32S3)
  uint8_t arch = ARCH_ESP32_S3;
#elif defined(CONFIG_IDF_TARGET_ESP32C3)
  uint8_t arch = ARCH_ESP32_C3;
#else
  uint8_t arch = ARCH_ESP32;
#endif
  Serial.print("Detected Chip Architecture: ");
  Serial.println(archName(arch));
}

void loop() {
  // Send a sample heartbeat binary frame over Serial (or UART backplane)
  const char msg[] = "VEGA_HB";
  sendFrame(Serial, NODE_BROADCAST, myNodeId, CMD_HEARTBEAT, ++txSeq,
            reinterpret_cast<const uint8_t*>(msg), sizeof(msg) - 1);

  // Parse incoming bytes if connected to a peer UART backplane
  Frame rxFrame;
  while (Serial.available()) {
    if (frameParser.feed(static_cast<uint8_t>(Serial.read()), millis(), rxFrame)) {
      Serial.print("Valid frame received CMD=0x");
      Serial.println(rxFrame.cmd, HEX);
    }
  }

  delay(HEARTBEAT_INTERVAL_MS);
}
