# VegaProtocol (v0.3.7)

Arduino library for **Vega** — an unlimited Multi-ESP32 Data Center cluster protocol supporting **ESP32-S3**, **ESP32 Dual-Core**, and **ESP32-C3**.

Users only need a single include: `#include <VegaProtocol.h>`. Internal modules (`VegaClusterRelay.h` and `VegaUsbDrive.h`) are included automatically.

## Built-In Systems

1. **Online-Aware Dynamic Master Election (`isHigherClusterPriority`)**
   - Automatically elects the best online node (`MOD_WIFI_ONLINE`) with the highest hardware score (`ESP32-S3 > ESP32 > ESP32-C3`) as Master.
2. **Built-In Distributed MicroSD Relay for Offline Workers (`VegaClusterRelay`)**
   - Worker nodes with no internet expose their physical MicroSD cards to the online Master under `/node_<NODEID>/...` via ESP-NOW and/or UART Backplane (`listRemoteDir`, `readRemoteFileChunk`, `remoteMkdir`, `remoteWriteBegin/Chunk/End`, `remoteTrashMove`).
3. **Automatic ESP-NOW Channel Sync (`VegaClusterRelay::tick`)**
   - Offline Worker nodes automatically sweep Wi-Fi channels `1..13` to find the online Master's channel, pausing automatically when a phone connects to the local SoftAP.
4. **Built-In USB Flash Drive Mode for ESP32-S3 (`VegaUsbDrive` via `USB.h` + `USBMSC`)**
   - Exposes the ESP32-S3's SPI MicroSD card directly as a USB Mass Storage flash drive (`VEGA_SD_DRIVE`) over the left Native USB-C port when compiled with **Tools -> USB Mode -> USB-OTG (TinyUSB)**.
   - Safe default Read-Only mode (with runtime `setWritable(true/false)` and mutex-protected multi-sector raw SD I/O); gracefully compiles as a zero-error stub on ESP32-C3, ESP32, or Hardware CDC mode.
5. **UART Backplane CRC32 Binary Framing (`Parser` & `sendFrame`)**
   - `[0xAA][0x55][VER 1B][CMD 1B][DST 4B LE][SRC 4B LE][SEQ 2B LE][LEN 2B LE][PAYLOAD][CRC32 4B LE]`.
6. **ESP-NOW Compact Cluster Mesh Packet (`EspNowPacket`)**
   - <= 250-byte packed frame carrying node metadata, 16-slot MicroSD bitmask, total/free MB, CPU load, and 180-byte Swarm/Relay payload.
7. **Swarm Brain Parallel Task Protocol (`SwarmTaskType`)**
   - Standard task types for distributed hashing, SD indexing, parallel text search, stream verification, and 7-day `.trash` purge.
8. **Chip Architecture Detection & Strapping Pin Guard (`detectLocalArch`, `isSafeGpioForLocalChip`)**
   - Protects boot/strapping, flash, and USB pins across ESP32-S3, ESP32, and ESP32-C3.
9. **Minimal Header Mode (`#define VEGA_PROTOCOL_MINIMAL 1`)**
   - Optional lightweight mode that includes only framing & protocol definitions without `FS`/`WiFi`/`USB` dependencies.

## License

MIT License.
