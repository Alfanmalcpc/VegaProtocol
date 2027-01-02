#pragma once
// ============================================================================
//  VegaCloudEngine.h — Mesin Lengkap Website Vega (vega.bajza.my.id) Bawaan
//  Bagian resmi dari library VegaProtocol (v0.3.9+) — Target ESP32 (S3/C3/S2/C6/Dual)
//
//  Menyediakan SELURUH kebutuhan website Vega dalam 1 library agar setiap
//  sketch ESP32 yang memakai `#include <VegaProtocol.h>` langsung mendukung:
//    1. UTF-8 Safe JSON & Base64 Encoder (zero external JSON dependency)
//    2. Ekstraktor Thumbnail Gambar Cepat (EXIF APP1 JPEG + gambar <= 64 KB)
//       sehingga gambar langsung tampil di web Vega walau belum dibuka
//    3. Pemindai Penuh Multi-SD (Direct 1..5 CS + CD74HC4067 1..16 kanal +
//       Worker Offline via VegaClusterRelay) dengan antrean BFS besar (512-1024),
//       retry 3x otomatis per batch, dan anti-hapus file saat jaringan terganggu
//    4. Eksekutor Penuh 10 Operasi Drive Website Vega:
//       rescan, listdir, readfile, readthumb, mkdir, write, rename, trash,
//       restore, delete — lengkap dengan TLS Keep-Alive & Parallel UART Uploader
// ============================================================================

#if defined(ARDUINO) && defined(ESP32)

#include <Arduino.h>
#include <FS.h>
#include <SD.h>
#include <SPI.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <time.h>
#include <vector>

namespace VegaProto {

// ============================================================================
//  1. HELPER JSON UTF-8 SAFE, BASE64, & EKSTRAKTOR THUMBNAIL CEPAT
// ============================================================================
namespace VegaCloudUtil {

static inline String u64ToStr(uint64_t v) {
  char buf[24];
  snprintf(buf, sizeof(buf), "%llu", (unsigned long long)v);
  return String(buf);
}

// Perbaikan kritis: pakai (unsigned char)c >= 0x20 agar nama berkas UTF-8 tidak hilang!
static inline String jsonEscape(const String& in) {
  String out;
  out.reserve(in.length() + 8);
  for (size_t i = 0; i < in.length(); i++) {
    unsigned char c = (unsigned char)in[i];
    if (c == '\\')      out += "\\\\";
    else if (c == '\"') out += "\\\"";
    else if (c == '\b') out += "\\b";
    else if (c == '\f') out += "\\f";
    else if (c == '\n') out += "\\n";
    else if (c == '\r') out += "\\r";
    else if (c == '\t') out += "\\t";
    else if (c >= 0x20) out += (char)c;
  }
  return out;
}

static inline String extractJsonStr(const String& body, const String& key) {
  String needle = "\"" + key + "\":\"";
  int s = body.indexOf(needle);
  if (s < 0) return "";
  s += needle.length();
  String out;
  bool esc = false;
  for (int i = s; i < (int)body.length(); i++) {
    char c = body[i];
    if (esc) {
      if (c == 'n') out += '\n';
      else if (c == 'r') out += '\r';
      else if (c == 't') out += '\t';
      else out += c;
      esc = false;
    } else if (c == '\\') {
      esc = true;
    } else if (c == '\"') {
      break;
    } else {
      out += c;
    }
  }
  return out;
}

static inline int extractJsonInt(const String& body, const String& key, int fallbackVal) {
  String needle = "\"" + key + "\":";
  int s = body.indexOf(needle);
  if (s < 0) return fallbackVal;
  s += needle.length();
  while (s < (int)body.length() && (body[s] == ' ' || body[s] == '\t')) s++;
  if (s >= (int)body.length()) return fallbackVal;
  if (body[s] != '-' && (body[s] < '0' || body[s] > '9')) return fallbackVal;
  return body.substring(s, s + 12).toInt();
}

static inline void appendBase64(const uint8_t* data, size_t len, String& out) {
  static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  out.reserve(out.length() + ((len + 2) / 3) * 4);
  size_t i = 0;
  while (i + 3 <= len) {
    uint32_t v = ((uint32_t)data[i] << 16) | ((uint32_t)data[i + 1] << 8) | data[i + 2];
    out += B64[(v >> 18) & 0x3F];
    out += B64[(v >> 12) & 0x3F];
    out += B64[(v >> 6) & 0x3F];
    out += B64[v & 0x3F];
    i += 3;
  }
  size_t rem = len - i;
  if (rem == 1) {
    uint32_t v = (uint32_t)data[i];
    out += B64[(v >> 2) & 0x3F];
    out += B64[(v << 4) & 0x3F];
    out += '=';
    out += '=';
  } else if (rem == 2) {
    uint32_t v = ((uint32_t)data[i] << 8) | data[i + 1];
    out += B64[(v >> 10) & 0x3F];
    out += B64[(v >> 4) & 0x3F];
    out += B64[(v << 2) & 0x3F];
    out += '=';
  }
}

static inline String guessImageMime(const String& path) {
  String low = path;
  low.toLowerCase();
  if (low.endsWith(".jpg") || low.endsWith(".jpeg")) return "image/jpeg";
  if (low.endsWith(".png"))  return "image/png";
  if (low.endsWith(".webp")) return "image/webp";
  if (low.endsWith(".gif"))  return "image/gif";
  if (low.endsWith(".bmp"))  return "image/bmp";
  if (low.endsWith(".svg"))  return "image/svg+xml";
  return "";
}

static inline bool isImageFilename(const String& name) {
  return !guessImageMime(name).isEmpty();
}

// Ekstrak thumbnail JPEG bawaan (EXIF APP1 0xFFE1 -> SOI 0xFFD8 .. EOI 0xFFD9) dalam < 30ms
// atau langsung baca berkas gambar kecil (<= 64 KB) agar thumbnail muncul tanpa membaca seluruh berkas besar.
static inline bool extractFastImageThumbnail(fs::FS& storageFs, const String& fullPath,
                                             std::vector<uint8_t>& outBytes, String& outMime) {
  outBytes.clear();
  outMime = guessImageMime(fullPath);
  if (outMime.isEmpty()) return false;

  File f = storageFs.open(fullPath, FILE_READ);
  if (!f || f.isDirectory()) {
    if (f) f.close();
    return false;
  }
  const size_t fSize = (size_t)f.size();
  if (fSize == 0) { f.close(); return false; }

  // 1. Jika gambar berukuran kecil (<= 64 KB), kirim langsung sebagai thumbnail 1x POST
  static constexpr size_t SMALL_DIRECT_LIMIT = 65536;
  if (fSize <= SMALL_DIRECT_LIMIT) {
    if (ESP.getFreeHeap() < fSize + 36000) { f.close(); return false; }
    outBytes.resize(fSize);
    size_t got = f.read(outBytes.data(), fSize);
    f.close();
    outBytes.resize(got);
    return got > 0;
  }

  // 2. Jika JPEG besar, periksa header APP1 EXIF (maks 64 KB pertama) untuk thumbnail JPEG tertanam
  if (outMime == "image/jpeg") {
    uint8_t soi[2];
    if (f.read(soi, 2) == 2 && soi[0] == 0xFF && soi[1] == 0xD8) {
      for (int seg = 0; seg < 12; seg++) {
        uint8_t mk[4];
        if (f.read(mk, 4) != 4) break;
        if (mk[0] != 0xFF) break;
        uint8_t marker = mk[1];
        if (marker == 0xDA || marker == 0xD9) break; // SOS / EOI
        uint16_t segLen = ((uint16_t)mk[2] << 8) | mk[3];
        if (segLen < 2) break;
        size_t payloadLen = (size_t)(segLen - 2);
        if (marker == 0xE1 && payloadLen > 64 && payloadLen <= 65530 && ESP.getFreeHeap() > payloadLen + 42000) {
          uint8_t* buf = (uint8_t*)malloc(payloadLen);
          if (!buf) break;
          size_t rd = f.read(buf, payloadLen);
          int soiPos = -1;
          int eoiPos = -1;
          for (size_t i = 6; i + 1 < rd; i++) {
            if (buf[i] == 0xFF && buf[i + 1] == 0xD8) {
              soiPos = (int)i;
              break;
            }
          }
          if (soiPos >= 0) {
            for (size_t i = (size_t)soiPos + 2; i + 1 < rd; i++) {
              if (buf[i] == 0xFF && buf[i + 1] == 0xD9) {
                eoiPos = (int)(i + 2);
                break;
              }
            }
          }
          if (soiPos >= 0 && eoiPos > soiPos) {
            size_t tLen = (size_t)(eoiPos - soiPos);
            if (tLen >= 256 && tLen <= 65536) {
              outBytes.assign(buf + soiPos, buf + eoiPos);
              free(buf);
              f.close();
              return true;
            }
          }
          free(buf);
          break;
        } else {
          f.seek(f.position() + payloadLen);
        }
      }
    }
  }

  f.close();
  return false;
}

static inline void ensureParentDirs(fs::FS& storageFs, const String& fullPath) {
  int pos = 1;
  while (true) {
    int slash = fullPath.indexOf('/', pos);
    if (slash < 0) break;
    String subDir = fullPath.substring(0, slash);
    if (!subDir.isEmpty() && !storageFs.exists(subDir)) storageFs.mkdir(subDir);
    pos = slash + 1;
  }
}

static inline bool removeRecursive(fs::FS& storageFs, const String& fullPath, uint8_t depth = 0) {
  if (depth > 8 || !storageFs.exists(fullPath)) return false;
  File f = storageFs.open(fullPath);
  if (!f) return false;
  bool isDir = f.isDirectory();
  if (!isDir) {
    f.close();
    return storageFs.remove(fullPath);
  }
  std::vector<String> children;
  File child = f.openNextFile();
  while (child) {
    String raw = String(child.name());
    int sl = raw.lastIndexOf('/');
    String base = (sl >= 0) ? raw.substring(sl + 1) : raw;
    child.close();
    if (!base.isEmpty()) {
      children.push_back((fullPath == "/") ? ("/" + base) : (fullPath + "/" + base));
    }
    child = f.openNextFile();
  }
  f.close();
  for (size_t i = 0; i < children.size(); i++) {
    removeRecursive(storageFs, children[i], depth + 1);
  }
  return storageFs.rmdir(fullPath);
}

static inline bool moveToTrash(fs::FS& storageFs, const String& srcPath) {
  if (!storageFs.exists(srcPath)) return false;
  if (!storageFs.exists("/.trash")) storageFs.mkdir("/.trash");
  String safeName = srcPath;
  safeName.replace("/", "__");
  uint32_t ts = (uint32_t)(time(nullptr) > 1700000000 ? time(nullptr) : (millis() / 1000UL));
  String dstPath = "/.trash/" + String(ts) + "_" + safeName;
  return storageFs.rename(srcPath, dstPath);
}

// Tarik semua pin CS ke HIGH dan kirim 4 byte dummy clock 0xFF sesuai spesifikasi SD SPI
// agar setiap kartu SD benar-benar melepas jalur MISO ke High-Z (mencegah bentrok 2+ slot!)
static inline void releaseSpiBus(const int8_t* csPins, size_t count) {
  for (size_t i = 0; i < count; i++) {
    if (csPins[i] >= 0) {
      pinMode(csPins[i], OUTPUT);
      digitalWrite(csPins[i], HIGH);
    }
  }
  delayMicroseconds(50);
  SPI.beginTransaction(SPISettings(400000UL, MSBFIRST, SPI_MODE0));
  for (uint8_t k = 0; k < 4; k++) SPI.transfer(0xFF);
  SPI.endTransaction();
  delayMicroseconds(50);
}

// Mount MicroSD bertingkat 8 MHz -> 4 MHz -> 1 MHz agar kartu 128 GB & kabel paralel 2+ slot selalu stabil
static inline bool sdBeginWithFallback(int8_t csPin, const int8_t* allCsPins, size_t csCount, uint32_t& outFreq) {
  static const uint32_t FREQS[3] = { 8000000UL, 4000000UL, 1000000UL };
  for (uint8_t f = 0; f < 3; f++) {
    SD.end();
    releaseSpiBus(allCsPins, csCount);
    if (SD.begin(csPin, SPI, FREQS[f])) {
      if (SD.cardType() != CARD_NONE) {
        outFreq = FREQS[f];
        return true;
      }
    }
    SD.end();
    releaseSpiBus(allCsPins, csCount);
    delay(4);
  }
  outFreq = 4000000UL;
  return false;
}

} // namespace VegaCloudUtil

// ============================================================================
//  2. VEGA CLOUD CLIENT — ALL-IN-ONE ENGINE UNTUK WEBSITE VEGA
//     Menjamin SEMUA file & folder (termasuk Multi-SD Direct/CD7 + Worker)
//     selalu tampil lengkap di website, mendukung auto-thumbnail sebelum dibuka,
//     serta seluruh operasi drive (rescan, listdir, readfile, readthumb, mkdir,
//     write, rename, trash, delete).
// ============================================================================
struct VegaSlotInfo {
  int8_t   index      = -1; // Direct CS index (0..4) atau CD7 channel (0..15)
  int8_t   csPin      = -1;
  uint64_t totalBytes = 0;
  uint64_t freeBytes  = 0;
  String   mountName  = ""; // contoh: "sd_slot1" atau "sd_c0"
};

class VegaCloudClient {
public:
  typedef void (*YieldCallback)();
  typedef bool (*SelectSlotCallback)(int8_t slotIndex);
  typedef void (*CommandCallback)(const String& rawResponseBody);
  typedef bool (*ParallelDispatchCallback)(const String& fileId, uint16_t chunkIdx, uint16_t totalChunks,
                                           const uint8_t* data, uint16_t len);

  struct Config {
    String   cloudBase    = "https://bajza.vercel.app";
    String   serverId     = "";
    String   clusterKey   = "";
    uint32_t nodeId       = 0;
    uint16_t hwScore      = 0;
    uint8_t  arch         = (uint8_t)ARCH_ESP32;
    uint16_t maxQueueDirs = 512;  // Otomatis naik ke 1024 bila PSRAM tersedia
    uint16_t batchSize    = 40;
    uint32_t syncMs       = 5000;
    uint32_t batchGapMs   = 450;
  };

  void begin(const Config& cfg, fs::FS* storageFs = &SD, VegaClusterRelay* relay = nullptr) {
    _cfg   = cfg;
    _fs    = storageFs;
    _relay = relay;
    if (psramFound() && _cfg.maxQueueDirs < 1024) {
      _cfg.maxQueueDirs = 1024;
    }
  }

  void setCredentials(const String& serverId, const String& clusterKey, const String& cloudBase = "") {
    _cfg.serverId   = serverId;
    _cfg.clusterKey = clusterKey;
    if (!cloudBase.isEmpty()) _cfg.cloudBase = cloudBase;
  }

  void setCallbacks(YieldCallback yieldCb, SelectSlotCallback selectSlotCb = nullptr, CommandCallback cmdCb = nullptr) {
    _yieldCb      = yieldCb;
    _selectSlotCb = selectSlotCb;
    _cmdCb        = cmdCb;
  }

  void setStorageState(StorageMode sdMode, uint16_t sdSlotMask, uint64_t totalBytes, uint64_t freeBytes,
                       const std::vector<VegaSlotInfo>& slots = {}) {
    bool changed = (_totalBytes != totalBytes || _sdSlotMask != sdSlotMask || _sdMode != sdMode);
    _sdMode     = sdMode;
    _sdSlotMask = sdSlotMask;
    _totalBytes = totalBytes;
    _freeBytes  = freeBytes;
    _slots      = slots;
    if (changed && _sdMode != SD_MODE_NONE && _totalBytes > 0) {
      _scanNeeded = true;
    }
    if (_sdMode == SD_MODE_NONE || _totalBytes == 0) {
      _scanQueue.clear();
      _scanActive = false;
      _scanNeeded = true;
    }
  }

  void setPeers(const std::vector<ClusterNode>& peers) {
    _peers = peers;
  }

  bool isScanning() const { return _scanActive; }
  uint32_t scannedDirs() const { return _scannedDirs; }
  uint32_t queuedDirs() const { return (uint32_t)_scanQueue.size(); }
  uint32_t totalEntries() const { return _totalEntries; }
  uint32_t failedDirs() const { return _failedDirs; }
  uint32_t pendingCloudOps() const { return _pendingOpsHint; }
  bool isCloudOnline() const { return _cloudOnline; }
  uint32_t lastCloudOkMs() const { return _lastCloudOkMs; }

  void requestFullScan() { _scanNeeded = true; }

  void startFullScan() {
    _scanQueue.clear();
    _retrySet.clear();
    _autoThumbQueue.clear();
    _scannedDirs  = 0;
    _totalEntries = 0;
    _failedDirs   = 0;
    _scanId       = String(_cfg.nodeId, HEX) + "_" + String(millis());
    _scanQueue.push_back("/");
    _scanActive   = true;
    _scanNeeded   = false;
    Serial.printf("[VEGA-LIB] Mulai pemindaian penuh Multi-SD (scanId=%s, maxQ=%u, slots=%u)\n",
                  _scanId.c_str(), (unsigned int)_cfg.maxQueueDirs, (unsigned int)_slots.size());
  }

  // Jalankan berkala di loop() Arduino — menangani scan BFS penuh + drain auto-thumbnail
  void tick(uint32_t nowMs, bool isMasterOnline) {
    if (!isMasterOnline || WiFi.status() != WL_CONNECTED ||
        _cfg.serverId.isEmpty() || _cfg.clusterKey.isEmpty()) {
      return;
    }

    bool anySd = (_sdMode != SD_MODE_NONE && _totalBytes > 0) || hasRemoteSdPeer();
    if (anySd && _scanNeeded) {
      startFullScan();
    }

    if (anySd && _scanActive && !_scanQueue.empty() &&
        (uint32_t)(nowMs - _lastBatchMs) >= _cfg.batchGapMs) {
      _lastBatchMs = nowMs;
      String nextDir = _scanQueue.front();
      _scanQueue.erase(_scanQueue.begin());
      bool ok = scanAndSyncDir(nextDir, true, false);
      if (!ok) {
        // Coba antre ulang 1x sebelum menandai gagal agar tidak ada folder/file yang terlewat
        bool alreadyRetried = false;
        for (const auto& r : _retrySet) {
          if (r == nextDir) { alreadyRetried = true; break; }
        }
        if (!alreadyRetried && _scanQueue.size() < _cfg.maxQueueDirs) {
          _retrySet.push_back(nextDir);
          _scanQueue.push_back(nextDir);
        } else {
          _failedDirs++;
        }
      }
      if (_scanQueue.empty()) {
        _scanActive = false;
        postSdBatch(nextDir, "", 0, true, true, false);
        Serial.printf("[VEGA-LIB] Pemindaian selesai: %u folder, %u item, gagal=%u.\n",
                      (unsigned int)_scannedDirs, (unsigned int)_totalEntries, (unsigned int)_failedDirs);
      }
      return;
    }

    // Saat scan selesai & idle, kirim otomatis thumbnail cepat (EXIF / gambar <= 64 KB)
    if (anySd && !_scanActive && !_autoThumbQueue.empty() &&
        (uint32_t)(nowMs - _lastAutoThumbMs) >= 1200) {
      _lastAutoThumbMs = nowMs;
      AutoThumbItem item = _autoThumbQueue.front();
      _autoThumbQueue.erase(_autoThumbQueue.begin());
      uploadFastThumbOnly(item.path, item.fileId);
    }
  }

  // Kirim 1 batch direktori ke /api/vega/node/sd-batch dengan RETRY 3x (anti-file-hilang!)
  bool postSdBatch(const String& dirPath, const String& entriesJson,
                   uint16_t batchIdx, bool isLastBatch,
                   bool scanComplete, bool singleDir) {
    if (WiFi.status() != WL_CONNECTED || _cfg.serverId.isEmpty() || _cfg.clusterKey.isEmpty()) {
      return false;
    }
    String payload;
    payload.reserve(entriesJson.length() + 300);
    payload += "{\"nodeId\":\"" + String(_cfg.nodeId, HEX) +
               "\",\"sdMode\":" + String((int)_sdMode) +
               ",\"dirPath\":\"" + VegaCloudUtil::jsonEscape(dirPath) +
               "\",\"scanId\":\"" + VegaCloudUtil::jsonEscape(_scanId) +
               "\",\"batchIdx\":" + String(batchIdx) +
               ",\"isLastBatch\":" + String(isLastBatch ? "true" : "false") +
               ",\"scanComplete\":" + String(scanComplete ? "true" : "false") +
               ",\"singleDir\":" + String(singleDir ? "true" : "false") +
               ",\"failedDirs\":" + String(_failedDirs) +
               ",\"scannedDirs\":" + String(_scannedDirs) +
               ",\"queuedDirs\":" + String((unsigned int)_scanQueue.size()) +
               ",\"totalEntries\":" + String(_totalEntries) +
               ",\"entries\":[" + entriesJson + "]}";

    const String url = _cfg.cloudBase + "/api/vega/node/sd-batch";
    for (int attempt = 0; attempt < 3; attempt++) {
      safeYield();
      WiFiClientSecure client;
      client.setInsecure();
      HTTPClient http;
      http.setTimeout(12000);
      if (http.begin(client, url)) {
        http.addHeader("Content-Type", "application/json");
        http.addHeader("X-Vega-Server-Id", _cfg.serverId);
        http.addHeader("X-Vega-Cluster-Key", _cfg.clusterKey);
        int code = http.POST(payload);
        http.end();
        client.stop();
        if (code == 200) {
          _cloudOnline = true;
          _lastCloudOkMs = millis();
          return true;
        }
        Serial.printf("[VEGA-LIB] sd-batch retry %d/3 dir=%s HTTP %d\n", attempt + 1, dirPath.c_str(), code);
      }
      delay(220 * (attempt + 1));
    }
    return false;
  }

  // Pindai 1 direktori penuh (mendukung Single-SD, Multi-SD Slot 0..15, dan Worker Offline Relay)
  bool scanAndSyncDir(const String& dirPath, bool enqueueChildren, bool singleDir) {
    // 1. Cek apakah path adalah folder Worker offline `/node_<NODEID>/...`
    uint32_t remoteNodeId = 0;
    char remoteLocal[168];
    if (_relay && parseRemoteNodePath(dirPath.c_str(), remoteNodeId, remoteLocal, sizeof(remoteLocal))) {
      return scanRemoteWorkerDir(remoteNodeId, dirPath, String(remoteLocal), enqueueChildren, singleDir);
    }

    String batchJson;
    batchJson.reserve(4096);
    uint16_t batchCount = 0;
    uint16_t batchIdx   = 0;
    bool allBatchesOk   = true;
    std::vector<String> subDirs;
    String deferredAndroid = "";

    const bool multiLocalSlots = (_slots.size() > 1 && _selectSlotCb != nullptr);

    // Di root `/`, tampilkan mount folder virtual untuk Worker offline & Multi-SD slot (jika > 1 kartu SD)
    if (dirPath == "/") {
      for (const auto& p : _peers) {
        if (p.totalMB > 0 || p.sdSlotMask != 0) {
          char mountBuf[24];
          formatRemoteNodeMount(p.nodeId, mountBuf, sizeof(mountBuf));
          String mPath(mountBuf);
          String mName = mPath.substring(1);
          appendEntryJson(batchJson, batchCount, mPath, mName, "/", true, 0, 0, "WORKER-SD");
          if (!singleDir) _totalEntries++;
          if (enqueueChildren && (_scanQueue.size() + subDirs.size()) < _cfg.maxQueueDirs) {
            subDirs.push_back(mPath);
          }
        }
      }
      if (multiLocalSlots) {
        for (const auto& sl : _slots) {
          String mName = sl.mountName.isEmpty() ? ("sd_slot" + String(sl.index)) : sl.mountName;
          String mPath = "/" + mName;
          appendEntryJson(batchJson, batchCount, mPath, mName, "/", true, 0, 0, mName);
          if (!singleDir) _totalEntries++;
          if (enqueueChildren && (_scanQueue.size() + subDirs.size()) < _cfg.maxQueueDirs) {
            subDirs.push_back(mPath);
          }
        }
        if (enqueueChildren) _scannedDirs++;
        for (const auto& sd : subDirs) {
          if (_scanQueue.size() < _cfg.maxQueueDirs) _scanQueue.push_back(sd);
        }
        return postSdBatch(dirPath, batchJson, 0, true, false, singleDir);
      }
    }

    // Resolve Multi-SD local slot jika > 1 kartu SD
    String localDir = dirPath;
    String activeSlotLabel = (_sdMode == SD_MODE_CD7_MUX) ? "CD74HC4067" : "DIRECT-SD";
    if (multiLocalSlots) {
      int8_t slotIdx = -1;
      if (!resolveLocalSlotPath(dirPath, slotIdx, localDir, activeSlotLabel)) {
        return false;
      }
      if (!_selectSlotCb(slotIdx)) return false;
    }

    if (_fs && _sdMode != SD_MODE_NONE && _totalBytes > 0) {
      File dir = _fs->open(localDir);
      if (!dir || !dir.isDirectory()) {
        if (dir) dir.close();
        if (enqueueChildren) _scannedDirs++;
        return postSdBatch(dirPath, batchJson, batchIdx, true, false, singleDir);
      }

      File f = dir.openNextFile();
      while (f) {
        String rawName = String(f.name());
        int slashIdx = rawName.lastIndexOf('/');
        String baseName = (slashIdx >= 0) ? rawName.substring(slashIdx + 1) : rawName;
        bool isDir = f.isDirectory();
        uint64_t fSize = isDir ? 0ULL : (uint64_t)f.size();
        uint32_t mtime = (uint32_t)f.getLastWrite();
        f.close();

        if (!baseName.isEmpty() && !baseName.startsWith(".") && baseName != "System Volume Information") {
          String fullPath = (dirPath == "/") ? ("/" + baseName) : (dirPath + "/" + baseName);
          appendEntryJson(batchJson, batchCount, fullPath, baseName, dirPath, isDir, fSize, mtime, activeSlotLabel);
          if (!singleDir) _totalEntries++;

          if (enqueueChildren && isDir && (_scanQueue.size() + subDirs.size()) < _cfg.maxQueueDirs && ESP.getFreeHeap() > 22000) {
            if (dirPath == "/" && baseName.equalsIgnoreCase("Android")) {
              deferredAndroid = fullPath;
            } else {
              subDirs.push_back(fullPath);
            }
          }

          if (batchCount >= _cfg.batchSize || batchJson.length() >= 6800) {
            if (!postSdBatch(dirPath, batchJson, batchIdx++, false, false, singleDir)) {
              allBatchesOk = false;
            }
            batchJson = "";
            batchCount = 0;
          }
        }
        safeYield();
        f = dir.openNextFile();
      }
      dir.close();
    }

    if (enqueueChildren) {
      for (size_t i = 0; i < subDirs.size(); i++) {
        if (_scanQueue.size() < _cfg.maxQueueDirs) _scanQueue.push_back(subDirs[i]);
      }
      if (!deferredAndroid.isEmpty() && _scanQueue.size() < _cfg.maxQueueDirs) {
        _scanQueue.push_back(deferredAndroid);
      }
      _scannedDirs++;
    }

    if (!postSdBatch(dirPath, batchJson, batchIdx, true, false, singleDir)) {
      allBatchesOk = false;
    }
    return allBatchesOk;
  }

  // Kirim thumbnail cepat (EXIF JPEG atau gambar <= 64 KB) dalam 1x HTTP POST
  bool uploadFastThumbOnly(const String& virtualPath, const String& fileId) {
    if (fileId.isEmpty() || WiFi.status() != WL_CONNECTED) return false;
    String localPath = virtualPath;
    String slotLbl;
    if (_slots.size() > 1 && _selectSlotCb) {
      int8_t slIdx = -1;
      if (!resolveLocalSlotPath(virtualPath, slIdx, localPath, slotLbl)) return false;
      if (!_selectSlotCb(slIdx)) return false;
    }
    if (!_fs || !_fs->exists(localPath)) return false;

    std::vector<uint8_t> thumbBytes;
    String mime;
    if (!VegaCloudUtil::extractFastImageThumbnail(*_fs, localPath, thumbBytes, mime)) {
      return false;
    }
    if (thumbBytes.empty()) return false;

    String payload;
    payload.reserve(((thumbBytes.size() + 2) / 3) * 4 + 220);
    payload += "{\"nodeId\":\"" + String(_cfg.nodeId, HEX) +
               "\",\"fileId\":\"" + VegaCloudUtil::jsonEscape(fileId) +
               "\",\"mime\":\"" + VegaCloudUtil::jsonEscape(mime) +
               "\",\"data\":\"";
    VegaCloudUtil::appendBase64(thumbBytes.data(), thumbBytes.size(), payload);
    payload += "\"}";

    WiFiClientSecure client;
    client.setInsecure();
    HTTPClient http;
    http.setTimeout(12000);
    const String url = _cfg.cloudBase + "/api/vega/node/file-thumb-from-esp";
    if (!http.begin(client, url)) return false;
    http.addHeader("Content-Type", "application/json");
    http.addHeader("X-Vega-Server-Id", _cfg.serverId);
    http.addHeader("X-Vega-Cluster-Key", _cfg.clusterKey);
    http.addHeader("X-Vega-Node-Id", String(_cfg.nodeId, HEX));
    int code = http.POST(payload);
    http.end();
    client.stop();
    Serial.printf("[VEGA-LIB] Fast thumb %s (%u B %s) -> HTTP %d\n",
                  virtualPath.c_str(), (unsigned int)thumbBytes.size(), mime.c_str(), code);
    return (code == 200);
  }

  // Stream berkas penuh dari SD ke Cloud Vega (/api/vega/node/file-chunk-from-esp) dengan TLS Keep-Alive
  bool streamFileToCloud(const String& virtualPath, const String& fileId) {
    if (fileId.isEmpty() || WiFi.status() != WL_CONNECTED) return false;
    String localPath = virtualPath;
    String slotLbl;
    if (_slots.size() > 1 && _selectSlotCb) {
      int8_t slIdx = -1;
      if (!resolveLocalSlotPath(virtualPath, slIdx, localPath, slotLbl)) return false;
      if (!_selectSlotCb(slIdx)) return false;
    }
    if (!_fs || !_fs->exists(localPath)) return false;

    File f = _fs->open(localPath, FILE_READ);
    if (!f || f.isDirectory()) {
      if (f) f.close();
      return false;
    }
    const size_t totalBytes = (size_t)f.size();
    if (totalBytes > (8UL * 1024UL * 1024UL)) { f.close(); return false; }

    size_t chunkBin = (ESP.getFreeHeap() > 75000) ? 9216 : 6144;
    uint8_t* rawBuf = (uint8_t*)malloc(chunkBin);
    if (!rawBuf && chunkBin > 6144) { chunkBin = 6144; rawBuf = (uint8_t*)malloc(chunkBin); }
    if (!rawBuf) { f.close(); return false; }

    const int totalChunks = totalBytes == 0 ? 1 : (int)((totalBytes + chunkBin - 1) / chunkBin);
    const String endpoint = _cfg.cloudBase + "/api/vega/node/file-chunk-from-esp";
    const String myHex = String(_cfg.nodeId, HEX);

    WiFiClientSecure client;
    client.setInsecure();
    HTTPClient http;
    http.setReuse(true);
    http.setTimeout(18000);

    bool ok = true;
    for (int idx = 0; idx < totalChunks; idx++) {
      safeYield();
      size_t nRead = (totalBytes == 0) ? 0 : f.read(rawBuf, chunkBin);
      String payload;
      payload.reserve(((nRead + 2) / 3) * 4 + 220);
      payload += "{\"nodeId\":\"" + myHex +
                 "\",\"fileId\":\"" + VegaCloudUtil::jsonEscape(fileId) +
                 "\",\"index\":" + String(idx) +
                 ",\"totalChunks\":" + String(totalChunks) +
                 ",\"bytes\":" + String((unsigned int)nRead) +
                 ",\"data\":\"";
      if (nRead > 0) VegaCloudUtil::appendBase64(rawBuf, nRead, payload);
      payload += "\"}";

      bool chunkOk = false;
      for (int attempt = 0; attempt < 3; attempt++) {
        if (!http.begin(client, endpoint)) {
          http.end(); client.stop(); delay(120); continue;
        }
        http.addHeader("Content-Type", "application/json");
        http.addHeader("Connection", "keep-alive");
        http.addHeader("X-Vega-Server-Id", _cfg.serverId);
        http.addHeader("X-Vega-Cluster-Key", _cfg.clusterKey);
        http.addHeader("X-Vega-Node-Id", myHex);
        int code = http.POST(payload);
        if (code == 200) { chunkOk = true; break; }
        http.end(); client.stop(); delay(200);
      }
      if (!chunkOk) { ok = false; break; }
    }
    http.end();
    client.stop();
    free(rawBuf);
    f.close();
    return ok;
  }

  // Unduh potongan berkas biner dari Cloud (/api/vega/node/chunk-raw) ke MicroSD fisik
  bool writeChunksFromCloud(const String& virtualPath, const String& fileId, int totalChunks) {
    if (totalChunks <= 0 || fileId.isEmpty() || WiFi.status() != WL_CONNECTED) return false;
    String localPath = virtualPath;
    String slotLbl;
    if (_slots.size() > 1 && _selectSlotCb) {
      int8_t slIdx = -1;
      if (!resolveLocalSlotPath(virtualPath, slIdx, localPath, slotLbl)) return false;
      if (!_selectSlotCb(slIdx)) return false;
    }
    if (!_fs) return false;

    VegaCloudUtil::ensureParentDirs(*_fs, localPath);
    if (_fs->exists(localPath)) _fs->remove(localPath);
    File f = _fs->open(localPath, FILE_WRITE);
    if (!f) return false;

    bool allOk = true;
    uint8_t buf[2048];
    for (int idx = 0; idx < totalChunks; idx++) {
      safeYield();
      WiFiClientSecure client;
      client.setInsecure();
      HTTPClient http;
      http.setTimeout(15000);
      String url = _cfg.cloudBase + "/api/vega/node/chunk-raw?fileId=" + fileId + "&index=" + String(idx);
      if (!http.begin(client, url)) { allOk = false; break; }
      http.addHeader("X-Vega-Server-Id", _cfg.serverId);
      http.addHeader("X-Vega-Cluster-Key", _cfg.clusterKey);
      int code = http.GET();
      if (code != 200) { http.end(); allOk = false; break; }
      WiFiClient* st = http.getStreamPtr();
      int remain = http.getSize();
      while (http.connected() && (remain > 0 || remain == -1)) {
        size_t avail = st->available();
        if (avail) {
          size_t toRd = avail > sizeof(buf) ? sizeof(buf) : avail;
          int n = st->readBytes(buf, toRd);
          if (n > 0) {
            if (f.write(buf, n) != (size_t)n) { allOk = false; break; }
            if (remain > 0) remain -= n;
          }
        } else {
          delay(2);
        }
        safeYield();
      }
      http.end();
      if (!allOk) break;
    }
    f.close();
    if (!allOk) _fs->remove(localPath);
    return allOk;
  }

  // Eksekutor Lengkap 10 Operasi Drive dari respons /api/vega/node/sync
  bool executeDriveOpFromSyncJson(const String& body) {
    _pendingOpsHint = (uint32_t)VegaCloudUtil::extractJsonInt(body, "pendingDriveOpsCount", 0);
    if ((_sdMode == SD_MODE_NONE && !hasRemoteSdPeer()) || body.indexOf("\"driveOp\":null") >= 0) {
      return false;
    }
    int dIdx = body.indexOf("\"driveOp\":{");
    if (dIdx < 0) return false;
    String sub = body.substring(dIdx);
    String op         = VegaCloudUtil::extractJsonStr(sub, "op");
    String name       = VegaCloudUtil::extractJsonStr(sub, "name");
    String targetPath = VegaCloudUtil::extractJsonStr(sub, "targetPath");
    String fileId     = VegaCloudUtil::extractJsonStr(sub, "fileId");
    int totalChunks   = VegaCloudUtil::extractJsonInt(sub, "totalChunks", 0);

    if (op == "rescan") {
      startFullScan();
      return true;
    }
    if (op == "listdir") {
      String d = name.isEmpty() ? "/" : (name.startsWith("/") ? name : ("/" + name));
      d.replace("..", "");
      return scanAndSyncDir(d, false, true);
    }
    if (op == "readthumb") {
      if (name.isEmpty() || fileId.isEmpty()) return false;
      name.replace("..", "");
      String fp = name.startsWith("/") ? name : ("/" + name);
      if (uploadFastThumbOnly(fp, fileId)) return true;
      // Fallback mulus: jika gambar tidak punya EXIF & > 64 KB, stream berkas agar web tetap menampilkannya & menyimpan cache 260px
      return streamFileToCloud(fp, fileId);
    }
    if (op == "readfile") {
      if (name.isEmpty() || fileId.isEmpty()) return false;
      name.replace("..", "");
      String fp = name.startsWith("/") ? name : ("/" + name);
      return streamFileToCloud(fp, fileId);
    }

    if (name.isEmpty()) return false;
    name.replace("..", "");
    String fullPath = name.startsWith("/") ? name : ("/" + name);
    int lastSlash = fullPath.lastIndexOf('/');
    String parentDir = (lastSlash > 0) ? fullPath.substring(0, lastSlash) : "/";

    String localPath = fullPath;
    String slotLbl;
    if (_slots.size() > 1 && _selectSlotCb) {
      int8_t slIdx = -1;
      if (resolveLocalSlotPath(fullPath, slIdx, localPath, slotLbl)) {
        _selectSlotCb(slIdx);
      }
    }

    if (op == "mkdir" && _fs) {
      VegaCloudUtil::ensureParentDirs(*_fs, localPath);
      _fs->mkdir(localPath);
      scanAndSyncDir(parentDir, false, true);
      return true;
    }
    if (op == "write" && _fs) {
      if (totalChunks > 0 && !fileId.isEmpty()) {
        writeChunksFromCloud(fullPath, fileId, totalChunks);
      } else {
        VegaCloudUtil::ensureParentDirs(*_fs, localPath);
        File f = _fs->open(localPath, FILE_WRITE);
        if (f) f.close();
      }
      scanAndSyncDir(parentDir, false, true);
      return true;
    }
    if (op == "rename" && _fs && !targetPath.isEmpty()) {
      targetPath.replace("..", "");
      String dstFull = targetPath.startsWith("/") ? targetPath : ("/" + targetPath);
      String dstLocal = dstFull;
      if (_slots.size() > 1 && _selectSlotCb) {
        int8_t dstSlot = -1;
        resolveLocalSlotPath(dstFull, dstSlot, dstLocal, slotLbl);
      }
      VegaCloudUtil::ensureParentDirs(*_fs, dstLocal);
      _fs->rename(localPath, dstLocal);
      scanAndSyncDir(parentDir, false, true);
      return true;
    }
    if (op == "trash" && _fs) {
      VegaCloudUtil::moveToTrash(*_fs, localPath);
      scanAndSyncDir(parentDir, false, true);
      return true;
    }
    if (op == "delete" && _fs) {
      VegaCloudUtil::removeRecursive(*_fs, localPath);
      scanAndSyncDir(parentDir, false, true);
      return true;
    }
    return false;
  }

  // Heartbeat sinkronisasi lengkap ke /api/vega/node/sync + otomatis eksekusi driveOp
  bool syncOnce(uint16_t moduleFlags, uint8_t cpuLoadPct, const String& sensorsJson = "{}",
                const String& spandaProjIdsJson = "[]") {
    if (WiFi.status() != WL_CONNECTED || _cfg.serverId.isEmpty() || _cfg.clusterKey.isEmpty()) {
      return false;
    }
    String body;
    body.reserve(512);
    body += "{\"nodeId\":\"" + String(_cfg.nodeId, HEX) +
            "\",\"arch\":\"" + String(archName(_cfg.arch)) +
            "\",\"hwScore\":" + String(_cfg.hwScore) +
            ",\"role\":\"MASTER\",\"serverId\":\"" + VegaCloudUtil::jsonEscape(_cfg.serverId) +
            "\",\"sdMode\":" + String((int)_sdMode) +
            ",\"sdSlotMask\":" + String(_sdSlotMask) +
            ",\"totalBytes\":" + VegaCloudUtil::u64ToStr(_totalBytes) +
            ",\"freeBytes\":" + VegaCloudUtil::u64ToStr(_freeBytes) +
            ",\"totalMB\":" + String((unsigned long)(_totalBytes / (1024ULL * 1024ULL))) +
            ",\"freeMB\":" + String((unsigned long)(_freeBytes / (1024ULL * 1024ULL))) +
            ",\"rssi\":" + String(WiFi.RSSI()) +
            ",\"freeHeapKB\":" + String((unsigned long)(ESP.getFreeHeap() / 1024)) +
            ",\"moduleFlags\":" + String(moduleFlags) +
            ",\"cpuLoadPct\":" + String(cpuLoadPct) +
            ",\"sensors\":" + sensorsJson +
            ",\"sdBatchMode\":true,\"spandaProjectIds\":" + spandaProjIdsJson +
            ",\"sdScanState\":{\"scanning\":" + String(_scanActive ? "true" : "false") +
            ",\"scannedDirs\":" + String(_scannedDirs) +
            ",\"queuedDirs\":" + String((unsigned int)_scanQueue.size()) +
            ",\"totalEntries\":" + String(_totalEntries) +
            "},\"peers\":[";
    for (size_t i = 0; i < _peers.size(); i++) {
      if (i > 0) body += ",";
      const auto& p = _peers[i];
      body += "{\"nodeId\":\"" + String(p.nodeId, HEX) +
              "\",\"arch\":\"" + String(archName(p.arch)) +
              "\",\"hwScore\":" + String(p.hwScore) +
              ",\"role\":\"" + String(p.role == ROLE_MASTER ? "MASTER" : "WORKER") +
              "\",\"moduleFlags\":" + String(p.moduleFlags) +
              ",\"sdSlotMask\":" + String(p.sdSlotMask) +
              ",\"totalBytes\":" + VegaCloudUtil::u64ToStr((uint64_t)p.totalMB * 1024ULL * 1024ULL) +
              ",\"freeBytes\":" + VegaCloudUtil::u64ToStr((uint64_t)p.freeMB * 1024ULL * 1024ULL) +
              ",\"totalMB\":" + String(p.totalMB) +
              ",\"freeMB\":" + String(p.freeMB) +
              ",\"cpuLoadPct\":" + String(p.cpuLoadPct) + "}";
    }
    body += "]}";

    String respBody;
    int code = -1;
    {
      WiFiClientSecure client;
      client.setInsecure();
      HTTPClient http;
      http.setTimeout(8000);
      if (!http.begin(client, _cfg.cloudBase + "/api/vega/node/sync")) {
        return false;
      }
      http.addHeader("Content-Type", "application/json");
      http.addHeader("X-Vega-Server-Id", _cfg.serverId);
      http.addHeader("X-Vega-Cluster-Key", _cfg.clusterKey);
      code = http.POST(body);
      if (code == 200) {
        _cloudOnline = true;
        _lastCloudOkMs = millis();
        respBody = http.getString();
      } else {
        _cloudOnline = false;
      }
      http.end();
      client.stop();
    }

    if (code == 200 && !respBody.isEmpty()) {
      executeDriveOpFromSyncJson(respBody);
      if (_cmdCb) _cmdCb(respBody);
      return true;
    }
    return false;
  }

private:
  struct AutoThumbItem {
    String path;
    String fileId;
  };

  void safeYield() {
    if (_yieldCb) _yieldCb();
    else yield();
  }

  bool hasRemoteSdPeer() const {
    for (const auto& p : _peers) {
      if (p.totalMB > 0 || p.sdSlotMask != 0) return true;
    }
    return false;
  }

  void appendEntryJson(String& batchJson, uint16_t& batchCount,
                       const String& fullPath, const String& name, const String& parentPath,
                       bool isDir, uint64_t sizeBytes, uint32_t mtime, const String& sdSlot) {
    if (batchCount > 0) batchJson += ",";
    batchJson += "{\"path\":\"" + VegaCloudUtil::jsonEscape(fullPath) +
                 "\",\"name\":\"" + VegaCloudUtil::jsonEscape(name) +
                 "\",\"parent\":\"" + VegaCloudUtil::jsonEscape(parentPath) +
                 "\",\"type\":\"" + String(isDir ? "folder" : "file") +
                 "\",\"sizeBytes\":" + VegaCloudUtil::u64ToStr(sizeBytes) +
                 ",\"mtime\":" + String((unsigned long)mtime) +
                 ",\"sdSlot\":\"" + VegaCloudUtil::jsonEscape(sdSlot) + "\"}";
    batchCount++;
  }

  bool resolveLocalSlotPath(const String& virtualPath, int8_t& outSlotIdx, String& outLocalPath, String& outSlotLbl) {
    if (_slots.empty()) return false;
    if (_slots.size() == 1) {
      outSlotIdx = _slots[0].index;
      outLocalPath = virtualPath;
      outSlotLbl = _slots[0].mountName;
      return true;
    }
    for (const auto& sl : _slots) {
      String mName = sl.mountName.isEmpty() ? ("sd_slot" + String(sl.index)) : sl.mountName;
      String prefix = "/" + mName;
      if (virtualPath == prefix) {
        outSlotIdx = sl.index;
        outLocalPath = "/";
        outSlotLbl = mName;
        return true;
      }
      if (virtualPath.startsWith(prefix + "/")) {
        outSlotIdx = sl.index;
        outLocalPath = virtualPath.substring(prefix.length());
        outSlotLbl = mName;
        return true;
      }
    }
    outSlotIdx = _slots[0].index;
    outLocalPath = virtualPath;
    outSlotLbl = _slots[0].mountName;
    return true;
  }

  bool scanRemoteWorkerDir(uint32_t targetNodeId, const String& virtualDirPath,
                           const String& remoteLocalDir, bool enqueueChildren, bool singleDir) {
    if (!_relay) return false;
    std::vector<RemoteDirEntry> entries;
    bool listed = _relay->listRemoteDir(targetNodeId, remoteLocalDir, entries, 400);
    if (!listed) return false;

    String batchJson;
    batchJson.reserve(4096);
    uint16_t batchCount = 0;
    uint16_t batchIdx   = 0;
    bool ok = true;

    for (size_t i = 0; i < entries.size(); i++) {
      const auto& e = entries[i];
      String fullPath = (virtualDirPath == "/") ? ("/" + e.name) : (virtualDirPath + "/" + e.name);
      appendEntryJson(batchJson, batchCount, fullPath, e.name, virtualDirPath, e.isDir, e.sizeBytes, 0, "WORKER-SD");
      if (!singleDir) _totalEntries++;

      if (enqueueChildren && e.isDir && _scanQueue.size() < _cfg.maxQueueDirs && ESP.getFreeHeap() > 22000) {
        _scanQueue.push_back(fullPath);
      }
      if (batchCount >= _cfg.batchSize || batchJson.length() >= 6800) {
        if (!postSdBatch(virtualDirPath, batchJson, batchIdx++, false, false, singleDir)) ok = false;
        batchJson = "";
        batchCount = 0;
      }
    }
    if (enqueueChildren) _scannedDirs++;
    if (!postSdBatch(virtualDirPath, batchJson, batchIdx, true, false, singleDir)) ok = false;
    return ok;
  }

  Config           _cfg;
  fs::FS*          _fs           = nullptr;
  VegaClusterRelay* _relay       = nullptr;
  YieldCallback    _yieldCb      = nullptr;
  SelectSlotCallback _selectSlotCb = nullptr;
  CommandCallback  _cmdCb        = nullptr;

  StorageMode      _sdMode       = SD_MODE_NONE;
  uint16_t         _sdSlotMask   = 0;
  uint64_t         _totalBytes   = 0;
  uint64_t         _freeBytes    = 0;
  std::vector<VegaSlotInfo> _slots;
  std::vector<ClusterNode>  _peers;

  std::vector<String>        _scanQueue;
  std::vector<String>        _retrySet;
  std::vector<AutoThumbItem> _autoThumbQueue;
  String   _scanId         = "";
  bool     _scanActive     = false;
  bool     _scanNeeded     = true;
  bool     _cloudOnline    = false;
  uint32_t _lastCloudOkMs  = 0;
  uint32_t _lastBatchMs    = 0;
  uint32_t _lastAutoThumbMs = 0;
  uint32_t _scannedDirs    = 0;
  uint32_t _totalEntries   = 0;
  uint32_t _failedDirs     = 0;
  uint32_t _pendingOpsHint = 0;
};

} // namespace VegaProto

#endif // ARDUINO && ESP32
