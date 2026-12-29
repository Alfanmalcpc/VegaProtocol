# VegaProtocol (v0.3.6)

Arduino library for **Vega** — an unlimited Multi-ESP32 Data Center cluster protocol supporting **ESP32-S3**, **ESP32 Dual-Core**, and **ESP32-C3**.

## Built-In Systems

1. **Online-Aware Dynamic Master Election (`isHigherClusterPriority`)**
   - Automatically elects the best online node (`MOD_WIFI_ONLINE`) with the highest hardware score (`ESP32-S3 > ESP32 > ESP32-C3`) as Master.
   - If the Master loses Wi-Fi or power, another online node immediately promotes itself so the cluster stays connected.
2. **Built-In Distributed MicroSD Relay for Offline Workers (`VegaClusterRelay`)**
   - Worker nodes that have **no internet connection** automatically expose their physical MicroSD cards to the online Master via ESP-NOW and/or UART Backplane under the virtual path `/node_<NODEID>/...`.
   - Supports directory listing (`listRemoteDir`), chunked file reading (`readRemoteFileChunk`), directory creation (`remoteMkdir`), chunked file writing (`remoteWriteBegin`/`remoteWriteChunk`/`remoteWriteEnd`), and 7-day `.trash` moves (`remoteTrashMove`).
   - Thread-safe design: ESP-NOW receive callbacks push into a spinlock-protected inbox, and actual SD SPI I/O executes safely inside `loop()` via `relay.tick()`.
3. **Automatic ESP-NOW Channel Sync (`tick`)**
   - Offline Worker nodes automatically sweep Wi-Fi channels `1..13` until they lock onto the online Master's Wi-Fi channel (automatically pausing if a client connects to the local SoftAP).
4. **UART Backplane CRC32 Binary Framing (`Parser` & `sendFrame`)**
   - Frame format: `[0xAA][0x55][VER 1B][CMD 1B][DST 4B LE][SRC 4B LE][SEQ 2B LE][LEN 2B LE][PAYLOAD][CRC32 4B LE]`.
5. **ESP-NOW Compact Cluster Mesh Packet (`EspNowPacket`)**
   - <= 250-byte packed frame carrying node ID, architecture, role, hardware score, module capability flags, 16-slot MicroSD bitmask, total/free MB, CPU load, and 180-byte Swarm/Relay payload.
6. **Swarm Brain Parallel Task Protocol (`SwarmTaskType`)**
   - Standard task definitions for distributed hashing, SD indexing, parallel text search, stream verification, and `.trash` retention purge.
7. **Chip Architecture Detection & Strapping Pin Guard (`detectLocalArch`, `isSafeGpioForLocalChip`)**
   - Protects critical boot/strapping and flash/USB pins across ESP32-S3, ESP32, and ESP32-C3.
8. **Minimal Header Mode (`#define VEGA_PROTOCOL_MINIMAL 1`)**
   - Define `VEGA_PROTOCOL_MINIMAL 1` before `#include <VegaProtocol.h>` to include only the lightweight framing & protocol definitions without `FS`/`WiFi` dependencies.

## Quick Start

```cpp
#include <SD.h>
#include <WiFi.h>
#include <esp_now.h>
#include <VegaProtocol.h>

using namespace VegaProto;
VegaClusterRelay relay;
```

See `examples/BasicClusterFrame/BasicClusterFrame.ino` and `examples/OfflineWorkerSdRelay/OfflineWorkerSdRelay.ino`.

## License

MIT License.
