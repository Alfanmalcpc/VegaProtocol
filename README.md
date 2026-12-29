# VegaProtocol

**VegaProtocol** is a lightweight, header-only Arduino C++ protocol library for the **Vega Multi-ESP32 Data Center Ecosystem** (`https://vega.bajza.my.id`).

It defines the binary framing, CRC32 integrity verification, Dynamic Master Election metadata, Swarm Brain parallel task commands, ESP-NOW compact cluster packets, and Multi-MicroSD storage modes across mixed clusters of **ESP32-S3**, **ESP32**, and **ESP32-C3** nodes.

## Features

- **UART Backplane Binary Framing (`VegaProto::sendFrame` & `VegaProto::Parser`):**
  - Frame layout: `[0xAA][0x55][VER 1B][CMD 1B][DST 4B LE][SRC 4B LE][SEQ 2B LE][LEN 2B LE][PAYLOAD][CRC32 4B LE]`
  - Built-in IEEE 802.3 CRC32 verification and frame timeout recovery.
- **ESP-NOW Compact Cluster Mesh (`VegaProto::EspNowPacket`):**
  - Packed packet format (`<= 250` bytes) carrying hardware capability score, architecture, dynamic role (`ROLE_MASTER` / `ROLE_WORKER`), active MicroSD slot bitmask, total/free storage in MB, and CPU load.
- **Multi-MicroSD Storage Modes (`VegaProto::StorageMode`):**
  - Direct SPI MicroSD (`SD_MODE_DIRECT`), `CD74HC4067` 16-channel multiplexer (`SD_MODE_CD7_MUX`), and USB-OTG Mass Storage (`SD_MODE_USB_OTG`).
- **Swarm Brain Parallel Tasks (`VegaProto::SwarmTaskType`):**
  - Distributed hashing, multi-SD directory indexing, parallel text search, crypto streaming, and `.trash` retention cleanup (`7` days).
- **Decoupled from IoT Widgets:**
  - For standalone IoT widget canvas, OLED/LCD/LED/GPIO/MCP23017 control, and detachable project IDs, use the companion library [`SpandaProtocol`](https://github.com/Alfanmalcpc/SpandaProtocol).

## Supported Architectures

- `esp32` (ESP32-S3, ESP32 Dual-Core, ESP32-C3)

## Installation

### Arduino Library Manager (once indexed)
1. Open Arduino IDE.
2. Go to **Tools -> Manage Libraries...** (or Library Manager sidebar).
3. Search for **VegaProtocol** and click **Install**.

### Manual Installation (.ZIP)
1. Download the latest release ZIP from GitHub Releases.
2. In Arduino IDE, go to **Sketch -> Include Library -> Add .ZIP Library...** and select the downloaded archive.

## Quick Start

```cpp
#include <VegaProtocol.h>

using namespace VegaProto;

Parser parser;

void setup() {
  Serial.begin(115200);
  const char ping[] = "HELLO";
  sendFrame(Serial, NODE_BROADCAST, 0x00000001UL, CMD_HELLO, 1,
            reinterpret_cast<const uint8_t*>(ping), 5);
}

void loop() {
  Frame f;
  while (Serial.available()) {
    if (parser.feed(static_cast<uint8_t>(Serial.read()), millis(), f)) {
      // Handle verified VegaProto::Frame
    }
  }
}
```

## Ecosystem Links

- Vega Web Platform: https://vega.bajza.my.id
- Companion IoT Library: https://github.com/Alfanmalcpc/SpandaProtocol

## License

MIT License. See [LICENSE](LICENSE) for details.
