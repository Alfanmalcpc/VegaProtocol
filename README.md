# VegaProtocol

**VegaProtocol** (`v0.3.9`) is an all-in-one universal Arduino C++ library for the **Vega Distributed Data Center & Multi-Microcontroller Cluster Ecosystem** (`https://vega.bajza.my.id`).

It supports **all Arduino-compatible microcontrollers (`architectures=*`)** — allowing Arduino AVR (Uno/Nano/Mega), UNO R4, ESP8266, RP2040, STM32, SAMD, nRF52, Teensy, and ESP32 boards to join the same Vega cluster over 2-wire CRC32 UART Backplane, while unlocking the complete ESP32 Vega Website Engine (`VegaCloudEngine.h`), ESP-NOW Distributed MicroSD Relay, Parallel Cloud Upload Dispatch, and ESP32-S3 USB Flash Drive MSC automatically via a single `#include <VegaProtocol.h>`.

## Supported Microcontrollers (`architectures=*`)

- **All Arduino Boards (Core CRC32 Framing + `VegaProto::UartWorker`):** Arduino Uno, Nano, Mega 2560, MegaAVR, Arduino UNO R4 (Minima & WiFi), ESP8266, RP2040 / Pico, STM32, SAMD, nRF52, Teensy, ESP32
- **ESP32 All-in-One Website Modules (Auto-Included on ESP32):** `VegaCloudClient` & `VegaCloudUtil` (`VegaCloudEngine.h`), `VegaClusterRelay`, `VegaParallelUploader`, ESP-NOW Auto-Channel Sync, and `VegaUsbDrive` (`USB.h` + `USBMSC` on ESP32-S3)

## Features

- **Complete Vega Website Cloud Engine (`VegaCloudClient`):**
  - **Zero Missing Files Multi-SD BFS Scanner:** Scans single or multiple local SD cards (Direct 1..5 CS and CD74HC4067 1..16 channels) plus offline Worker SDs (`/node_<NODEID>/...`) with PSRAM-aware queue (`512`–`1024` directories), UTF-8 safe JSON escaping, `mtime` & `sdSlot` reporting, automatic 3x batch retry, and `failedDirs` guard.
  - **Fast Pre-Open Image Thumbnails (`extractFastImageThumbnail`):** Extracts embedded EXIF JPEG thumbnails in `< 30 ms` or uploads small images (`<= 64 KB`) directly to `/api/vega/node/file-thumb-from-esp` so images appear on `vega.bajza.my.id` before being opened, with seamless chunked fallback for larger non-EXIF images.
  - **Full 10-Op Drive Executor:** Executes `rescan`, `listdir`, `readfile`, `readthumb`, `mkdir`, `write`, `rename`, `trash` (7-day `.trash`), and `delete` with TLS Keep-Alive and accelerated queue draining (`pendingDriveOpsCount`).
- **Universal UART Backplane (`sendFrame`, `Parser`, `UartWorker`):** Binary CRC32 framing with RAM-adaptive buffer sizing (`512 B` on 32-bit MCUs, `128 B` on 8-bit AVR).
- **Online-Aware Dynamic Master Election (`isHigherClusterPriority` & `detectLocalHwScore`):** Automatically prioritizes internet-connected nodes and highest hardware capability across heterogeneous MCUs.
- **Universal Pin Safety Guard (`isSafeGpioForLocalChip`):** Protects strapping, flash, and system pins across ESP32-S3/C3/S2/C6/ESP32, ESP8266, AVR/MegaAVR, RP2040, STM32, UNO R4, SAMD, nRF52, and Teensy.
- **ESP32 Distributed SD Relay & USB Flash Drive:** Built-in `/node_<NODEID>/...` MicroSD relay for offline workers, High-Speed UART Parallel Cloud Upload Dispatch (`921600/2000000 bps`), and ESP32-S3 USB-OTG Flash Drive mode.

## Quick Start (Full ESP32 Vega Cloud Drive Node)

See `examples/FullVegaCloudNode/FullVegaCloudNode.ino`.

## Quick Start (Any Microcontroller as Vega Cluster Worker)

```cpp
#include <VegaProtocol.h>

VegaProto::UartWorker worker;

void setup() {
  Serial.begin(VegaProto::CHAIN_BAUD);
  worker.begin(Serial, 0x20260001UL);
}

void loop() {
  worker.tick(millis());
}
```

## Ecosystem Links

- Vega Web Platform: https://vega.bajza.my.id
- Companion IoT Canvas Library: https://github.com/Alfanmalcpc/SpandaProtocol

## License

MIT License. See [LICENSE](LICENSE) for details.
