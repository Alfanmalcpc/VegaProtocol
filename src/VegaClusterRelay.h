#pragma once
// ============================================================================
//  VegaClusterRelay.h — Mesin Bawaan Distributed SD Relay & Auto-Channel Sync
//  Bagian resmi dari library VegaProtocol (v0.3.6+)
//
//  Fungsi Bawaan:
//    1. Auto-Channel Sync ESP-NOW: Worker ESP yang tidak terhubung internet
//       otomatis menyapu channel Wi-Fi 1..13 hingga menemukan channel Master
//       online (jeda otomatis jika ada HP tersambung ke AP VEGA-SETUP).
//    2. Distributed SD Relay (ESP-NOW + UART Backplane):
//       - Worker offline menjawab perintah CMD_SD_LIST, CMD_SD_READFILE,
//         CMD_SD_MKDIR, CMD_SD_WRITE_BEGIN/CHUNK/END, CMD_SD_TRASH_MOVE
//         secara aman di task loop() (bukan di callback driver Wi-Fi).
//       - Master online dapat memindai folder, membaca, membuat folder,
//         menulis file, dan memindah ke .trash di MicroSD milik Worker offline
//         lewat jalur virtual `/node_<NODEID>/...`.
// ============================================================================

#include <Arduino.h>
#include <FS.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <vector>

namespace VegaProto {

struct RemoteDirEntry {
  String   name;
  bool     isDir = false;
  uint64_t sizeBytes = 0;
};

typedef void (*RelaySendFn)(uint32_t dstNodeId, uint8_t cmd, const uint8_t* payload, uint8_t len);
typedef void (*RelayYieldFn)();

class VegaClusterRelay {
public:
  static constexpr uint8_t  MAX_CHUNK_BYTES = 160;
  static constexpr uint32_t REQ_TIMEOUT_MS  = 450;
  static constexpr uint8_t  MAX_RETRIES     = 3;

  void begin(uint32_t myNodeId, fs::FS* storageFs, RelaySendFn sendFn, RelayYieldFn yieldFn = nullptr) {
    _myNodeId = myNodeId;
    _fs       = storageFs;
    _sendFn   = sendFn;
    _yieldFn  = yieldFn;
    _lastPeerHeardMs = millis();
  }

  void setStorageReady(bool ready) { _sdReady = ready; }
  void setMasterOnline(bool online) { _isMasterOnline = online; }

  // Catat kontak terbaru dengan Master/peer agar auto-channel sweep mengunci channel aktif
  void noteClusterContact(uint32_t nowMs) {
    _lastPeerHeardMs = nowMs;
  }

  uint8_t currentEspNowChannel() const { return _sweepChannel; }

  // Aman dipanggil dari callback ESP-NOW (Wi-Fi task) maupun parser UART Backplane.
  // Mengembalikan true bila paket termasuk perintah Relay SD dan telah ditangani.
  bool onIncomingPacket(uint32_t srcId, uint32_t dstId, uint8_t cmd,
                        const uint8_t* payload, uint8_t len) {
    if (srcId == _myNodeId) return false;
    if (dstId != NODE_BROADCAST && dstId != _myNodeId) return false;
    if (len > 180) return false;

    _lastPeerHeardMs = millis();

    if (isRequestCmd(cmd)) {
      portENTER_CRITICAL(&_mux);
      if (!_hasPendingReq) {
        _reqSrc = srcId;
        _reqCmd = cmd;
        _reqLen = len;
        if (len > 0 && payload) memcpy(_reqBuf, payload, len);
        _hasPendingReq = true;
      }
      portEXIT_CRITICAL(&_mux);
      return true;
    }

    if (isResponseCmd(cmd)) {
      portENTER_CRITICAL(&_mux);
      _respSrc = srcId;
      _respCmd = cmd;
      _respLen = len;
      if (len > 0 && payload) memcpy(_respBuf, payload, len);
      _hasPendingResp = true;
      portEXIT_CRITICAL(&_mux);
      return true;
    }

    return false;
  }

  // Wajib dipanggil rutin di loop() utama Arduino:
  //   - Mengeksekusi permintaan SD masuk (sisi Worker) secara aman di task utama
  //   - Menutup handle file idle agar SD tidak terkunci
  //   - Menjalankan Auto-Channel Sync saat node tidak terhubung Wi-Fi router
  void tick(uint32_t nowMs) {
    // 1. Proses permintaan SD dari Master jika ada
    uint32_t src = 0;
    uint8_t  cmd = 0;
    uint8_t  len = 0;
    uint8_t  buf[180];
    bool     gotReq = false;

    portENTER_CRITICAL(&_mux);
    if (_hasPendingReq) {
      src = _reqSrc;
      cmd = _reqCmd;
      len = _reqLen;
      if (len > 0) memcpy(buf, _reqBuf, len);
      _hasPendingReq = false;
      gotReq = true;
    }
    portEXIT_CRITICAL(&_mux);

    if (gotReq) {
      handleWorkerRequest(src, cmd, buf, len, nowMs);
    }

    // 2. Tutup handle file read/write yang menganggur > 12 detik
    if (_readFileOpen && (uint32_t)(nowMs - _lastFileIoMs) > 12000) {
      _readFile.close();
      _readFileOpen = false;
      _readFilePath = "";
    }
    if (_writeFileOpen && (uint32_t)(nowMs - _lastFileIoMs) > 15000) {
      _writeFile.close();
      _writeFileOpen = false;
      if (_fs && !_writeFilePath.isEmpty()) _fs->remove(_writeFilePath);
      _writeFilePath = "";
    }

    // 3. Auto-Channel Sync ESP-NOW untuk Worker offline (tanpa Wi-Fi internet)
    if (WiFi.status() != WL_CONNECTED && WiFi.softAPgetStationNum() == 0) {
      if ((uint32_t)(nowMs - _lastPeerHeardMs) >= 4500 &&
          (uint32_t)(nowMs - _lastSweepMs) >= 900) {
        _lastSweepMs = nowMs;
        _sweepChannel = (uint8_t)((_sweepChannel % 13) + 1);
        esp_wifi_set_channel(_sweepChannel, WIFI_SECOND_CHAN_NONE);
        if (_sendFn) {
          _sendFn(NODE_BROADCAST, CMD_HELLO, nullptr, 0);
        }
      }
    }
  }

  // ---- API Sisi MASTER: Akses Transparan MicroSD milik Worker Offline ----

  bool listRemoteDir(uint32_t targetNodeId, const String& remoteDir,
                     std::vector<RemoteDirEntry>& outEntries, uint16_t maxEntries = 200) {
    outEntries.clear();
    if (!_sendFn || targetNodeId == 0 || targetNodeId == _myNodeId) return false;

    String cleanDir = remoteDir.isEmpty() ? "/" : remoteDir;
    if (!cleanDir.startsWith("/")) cleanDir = "/" + cleanDir;
    if (cleanDir.length() > 150) return false;

    for (uint16_t idx = 0; idx < maxEntries; idx++) {
      uint16_t reqId = ++_reqSeq;
      uint8_t req[180];
      putU16(&req[0], reqId);
      putU16(&req[2], idx);
      req[4] = (uint8_t)cleanDir.length();
      memcpy(&req[5], cleanDir.c_str(), cleanDir.length());
      uint8_t reqLen = (uint8_t)(5 + cleanDir.length());

      uint8_t resp[180];
      uint8_t respLen = 0;
      if (!transact(targetNodeId, CMD_SD_LIST, req, reqLen, CMD_SD_LIST_RESP, reqId, resp, respLen)) {
        return idx > 0;
      }
      if (respLen < 14) return false;
      uint8_t flags = resp[4];
      if (flags & 0x04) return false; // error
      if (flags & 0x02) return true;  // end of directory

      RemoteDirEntry e;
      e.isDir     = (flags & 0x01) != 0;
      e.sizeBytes = getU64(&resp[5]);
      uint8_t nLen = resp[13];
      if (14 + nLen > respLen) nLen = (uint8_t)(respLen - 14);
      char nameBuf[164];
      if (nLen > 160) nLen = 160;
      memcpy(nameBuf, &resp[14], nLen);
      nameBuf[nLen] = '\0';
      e.name = String(nameBuf);
      outEntries.push_back(e);
    }
    return true;
  }

  bool readRemoteFileChunk(uint32_t targetNodeId, const String& remotePath,
                           uint32_t offset, uint8_t* outBuf, uint8_t maxLen,
                           uint8_t& outReadLen, uint32_t& outFileSize, bool& outEof) {
    outReadLen  = 0;
    outFileSize = 0;
    outEof      = false;
    if (!_sendFn || !outBuf || maxLen == 0) return false;
    if (maxLen > MAX_CHUNK_BYTES) maxLen = MAX_CHUNK_BYTES;

    String cleanPath = remotePath.startsWith("/") ? remotePath : ("/" + remotePath);
    if (cleanPath.length() > 155) return false;

    uint16_t reqId = ++_reqSeq;
    uint8_t req[180];
    putU16(&req[0], reqId);
    putU32(&req[2], offset);
    req[6] = maxLen;
    req[7] = (uint8_t)cleanPath.length();
    memcpy(&req[8], cleanPath.c_str(), cleanPath.length());
    uint8_t reqLen = (uint8_t)(8 + cleanPath.length());

    uint8_t resp[180];
    uint8_t respLen = 0;
    if (!transact(targetNodeId, CMD_SD_READFILE, req, reqLen, CMD_SD_READ_CHUNK, reqId, resp, respLen)) {
      return false;
    }
    if (respLen < 12) return false;
    outFileSize = getU32(&resp[2]);
    uint8_t flags = resp[10];
    if (flags & 0x02) return false; // error
    outEof = (flags & 0x01) != 0;
    uint8_t dLen = resp[11];
    if (12 + dLen > respLen) dLen = (uint8_t)(respLen - 12);
    if (dLen > maxLen) dLen = maxLen;
    if (dLen > 0) memcpy(outBuf, &resp[12], dLen);
    outReadLen = dLen;
    return true;
  }

  bool remoteMkdir(uint32_t targetNodeId, const String& remoteDir) {
    return sendPathCommand(targetNodeId, CMD_SD_MKDIR, remoteDir);
  }

  bool remoteTrashMove(uint32_t targetNodeId, const String& remotePath) {
    return sendPathCommand(targetNodeId, CMD_SD_TRASH_MOVE, remotePath);
  }

  bool remoteWriteBegin(uint32_t targetNodeId, const String& remotePath) {
    return sendPathCommand(targetNodeId, CMD_SD_WRITE_BEGIN, remotePath);
  }

  bool remoteWriteChunk(uint32_t targetNodeId, uint32_t offset, const uint8_t* data, uint8_t len) {
    if (!_sendFn || len > MAX_CHUNK_BYTES) return false;
    uint16_t reqId = ++_reqSeq;
    uint8_t req[180];
    putU16(&req[0], reqId);
    putU32(&req[2], offset);
    req[6] = len;
    if (len > 0 && data) memcpy(&req[7], data, len);
    uint8_t resp[180];
    uint8_t respLen = 0;
    if (!transact(targetNodeId, CMD_SD_WRITE_CHUNK, req, (uint8_t)(7 + len), CMD_SD_ACK, reqId, resp, respLen)) {
      return false;
    }
    return respLen >= 3 && resp[2] == RELAY_OK;
  }

  bool remoteWriteEnd(uint32_t targetNodeId, bool commit) {
    if (!_sendFn) return false;
    uint16_t reqId = ++_reqSeq;
    uint8_t req[3];
    putU16(&req[0], reqId);
    req[2] = commit ? 1 : 0;
    uint8_t resp[180];
    uint8_t respLen = 0;
    if (!transact(targetNodeId, CMD_SD_WRITE_END, req, sizeof(req), CMD_SD_ACK, reqId, resp, respLen)) {
      return false;
    }
    return respLen >= 3 && resp[2] == RELAY_OK;
  }

private:
  static bool isRequestCmd(uint8_t cmd) {
    return cmd == CMD_SD_LIST || cmd == CMD_SD_READFILE || cmd == CMD_SD_MKDIR ||
           cmd == CMD_SD_WRITE_BEGIN || cmd == CMD_SD_WRITE_CHUNK ||
           cmd == CMD_SD_WRITE_END || cmd == CMD_SD_TRASH_MOVE;
  }

  static bool isResponseCmd(uint8_t cmd) {
    return cmd == CMD_SD_LIST_RESP || cmd == CMD_SD_READ_CHUNK || cmd == CMD_SD_ACK;
  }

  bool sendPathCommand(uint32_t targetNodeId, uint8_t cmd, const String& remotePath) {
    if (!_sendFn) return false;
    String clean = remotePath.startsWith("/") ? remotePath : ("/" + remotePath);
    if (clean.length() > 160) return false;
    uint16_t reqId = ++_reqSeq;
    uint8_t req[180];
    putU16(&req[0], reqId);
    req[2] = (uint8_t)clean.length();
    memcpy(&req[3], clean.c_str(), clean.length());
    uint8_t resp[180];
    uint8_t respLen = 0;
    if (!transact(targetNodeId, cmd, req, (uint8_t)(3 + clean.length()), CMD_SD_ACK, reqId, resp, respLen)) {
      return false;
    }
    return respLen >= 3 && resp[2] == RELAY_OK;
  }

  bool transact(uint32_t targetNodeId, uint8_t reqCmd, const uint8_t* req, uint8_t reqLen,
                uint8_t expectedRespCmd, uint16_t expectedReqId,
                uint8_t* outResp, uint8_t& outRespLen) {
    for (uint8_t attempt = 0; attempt < MAX_RETRIES; attempt++) {
      portENTER_CRITICAL(&_mux);
      _hasPendingResp = false;
      portEXIT_CRITICAL(&_mux);

      _sendFn(targetNodeId, reqCmd, req, reqLen);

      uint32_t t0 = millis();
      while ((uint32_t)(millis() - t0) < REQ_TIMEOUT_MS) {
        bool matched = false;
        portENTER_CRITICAL(&_mux);
        if (_hasPendingResp) {
          if (_respSrc == targetNodeId && _respCmd == expectedRespCmd &&
              _respLen >= 2 && getU16(_respBuf) == expectedReqId) {
            outRespLen = _respLen;
            memcpy(outResp, _respBuf, _respLen);
            matched = true;
          }
          _hasPendingResp = false;
        }
        portEXIT_CRITICAL(&_mux);

        if (matched) return true;
        if (_yieldFn) _yieldFn();
        delay(2);
      }
    }
    return false;
  }

  void sendAck(uint32_t dst, uint16_t reqId, uint8_t status) {
    if (!_sendFn) return;
    uint8_t out[3];
    putU16(&out[0], reqId);
    out[2] = status;
    _sendFn(dst, CMD_SD_ACK, out, sizeof(out));
  }

  void ensureParents(const String& fullPath) {
    if (!_fs) return;
    int pos = 1;
    while (true) {
      int slash = fullPath.indexOf('/', pos);
      if (slash < 0) break;
      String sub = fullPath.substring(0, slash);
      if (!sub.isEmpty() && !_fs->exists(sub)) _fs->mkdir(sub);
      pos = slash + 1;
    }
  }

  static String extractSafePath(const uint8_t* buf, uint8_t offset, uint8_t pLen, uint8_t totalLen) {
    if (offset + pLen > totalLen) pLen = (totalLen > offset) ? (uint8_t)(totalLen - offset) : 0;
    char tmp[168];
    if (pLen > 164) pLen = 164;
    memcpy(tmp, &buf[offset], pLen);
    tmp[pLen] = '\0';
    String s(tmp);
    s.replace("..", "");
    if (!s.startsWith("/")) s = "/" + s;
    return s;
  }

  void handleWorkerRequest(uint32_t srcId, uint8_t cmd, const uint8_t* buf, uint8_t len, uint32_t nowMs) {
    if (len < 2) return;
    uint16_t reqId = getU16(&buf[0]);
    _lastFileIoMs = nowMs;

    if (!_fs || !_sdReady) {
      if (cmd == CMD_SD_LIST) {
        uint8_t out[14] = {0};
        putU16(&out[0], reqId);
        putU16(&out[2], 0xFFFF);
        out[4] = 0x04; // error
        if (_sendFn) _sendFn(srcId, CMD_SD_LIST_RESP, out, sizeof(out));
      } else if (cmd == CMD_SD_READFILE) {
        uint8_t out[12] = {0};
        putU16(&out[0], reqId);
        out[10] = 0x02; // error
        if (_sendFn) _sendFn(srcId, CMD_SD_READ_CHUNK, out, sizeof(out));
      } else {
        sendAck(srcId, reqId, RELAY_ERR_NO_SD);
      }
      return;
    }

    if (cmd == CMD_SD_LIST && len >= 5) {
      uint16_t targetIdx = getU16(&buf[2]);
      String dirPath = extractSafePath(buf, 5, buf[4], len);
      File dir = _fs->open(dirPath);
      uint8_t out[180];
      memset(out, 0, sizeof(out));
      putU16(&out[0], reqId);
      if (!dir || !dir.isDirectory()) {
        if (dir) dir.close();
        putU16(&out[2], 0xFFFF);
        out[4] = 0x04; // error
        if (_sendFn) _sendFn(srcId, CMD_SD_LIST_RESP, out, 14);
        return;
      }

      uint16_t validIdx = 0;
      bool found = false;
      File f = dir.openNextFile();
      while (f) {
        String rawName = String(f.name());
        int sl = rawName.lastIndexOf('/');
        String baseName = (sl >= 0) ? rawName.substring(sl + 1) : rawName;
        bool isDir = f.isDirectory();
        uint64_t fSize = isDir ? 0ULL : (uint64_t)f.size();
        f.close();

        if (!baseName.isEmpty() && !baseName.startsWith(".") && baseName != "System Volume Information") {
          if (validIdx == targetIdx) {
            putU16(&out[2], targetIdx);
            out[4] = isDir ? 0x01 : 0x00;
            putU64(&out[5], fSize);
            uint8_t nLen = (uint8_t)(baseName.length() > 155 ? 155 : baseName.length());
            out[13] = nLen;
            memcpy(&out[14], baseName.c_str(), nLen);
            if (_sendFn) _sendFn(srcId, CMD_SD_LIST_RESP, out, (uint8_t)(14 + nLen));
            found = true;
            break;
          }
          validIdx++;
        }
        f = dir.openNextFile();
      }
      dir.close();

      if (!found) {
        putU16(&out[2], 0xFFFF);
        out[4] = 0x02; // end of dir
        if (_sendFn) _sendFn(srcId, CMD_SD_LIST_RESP, out, 14);
      }
      return;
    }

    if (cmd == CMD_SD_READFILE && len >= 8) {
      uint32_t offset = getU32(&buf[2]);
      uint8_t maxLen  = buf[6];
      if (maxLen == 0 || maxLen > MAX_CHUNK_BYTES) maxLen = MAX_CHUNK_BYTES;
      String fPath = extractSafePath(buf, 8, buf[7], len);

      uint8_t out[180];
      memset(out, 0, sizeof(out));
      putU16(&out[0], reqId);

      if (!_readFileOpen || _readFilePath != fPath) {
        if (_readFileOpen) _readFile.close();
        _readFile = _fs->open(fPath, FILE_READ);
        _readFileOpen = (_readFile && !_readFile.isDirectory());
        if (!_readFileOpen) {
          if (_readFile) _readFile.close();
          _readFilePath = "";
          out[10] = 0x02; // error
          if (_sendFn) _sendFn(srcId, CMD_SD_READ_CHUNK, out, 12);
          return;
        }
        _readFilePath = fPath;
      }

      uint32_t fSize = (uint32_t)_readFile.size();
      putU32(&out[2], fSize);
      putU32(&out[6], offset);
      if (offset >= fSize) {
        out[10] = 0x01; // eof
        out[11] = 0;
        _readFile.close();
        _readFileOpen = false;
        _readFilePath = "";
        if (_sendFn) _sendFn(srcId, CMD_SD_READ_CHUNK, out, 12);
        return;
      }

      _readFile.seek(offset);
      size_t nRead = _readFile.read(&out[12], maxLen);
      bool eof = (offset + (uint32_t)nRead) >= fSize;
      out[10] = eof ? 0x01 : 0x00;
      out[11] = (uint8_t)nRead;
      if (eof) {
        _readFile.close();
        _readFileOpen = false;
        _readFilePath = "";
      }
      if (_sendFn) _sendFn(srcId, CMD_SD_READ_CHUNK, out, (uint8_t)(12 + nRead));
      return;
    }

    if (cmd == CMD_SD_MKDIR && len >= 3) {
      String dPath = extractSafePath(buf, 3, buf[2], len);
      ensureParents(dPath);
      bool ok = _fs->exists(dPath) || _fs->mkdir(dPath);
      sendAck(srcId, reqId, ok ? RELAY_OK : RELAY_ERR_IO);
      return;
    }

    if (cmd == CMD_SD_WRITE_BEGIN && len >= 3) {
      String fPath = extractSafePath(buf, 3, buf[2], len);
      if (_writeFileOpen) { _writeFile.close(); _writeFileOpen = false; }
      ensureParents(fPath);
      if (_fs->exists(fPath)) _fs->remove(fPath);
      _writeFile = _fs->open(fPath, FILE_WRITE);
      if (!_writeFile) {
        sendAck(srcId, reqId, RELAY_ERR_OPEN);
        return;
      }
      _writeFileOpen = true;
      _writeFilePath = fPath;
      _writePos      = 0;
      sendAck(srcId, reqId, RELAY_OK);
      return;
    }

    if (cmd == CMD_SD_WRITE_CHUNK && len >= 7) {
      if (!_writeFileOpen) { sendAck(srcId, reqId, RELAY_ERR_OPEN); return; }
      uint32_t offset = getU32(&buf[2]);
      uint8_t dLen    = buf[6];
      if (7 + dLen > len) { sendAck(srcId, reqId, RELAY_ERR_PARAM); return; }
      if (offset < _writePos && (offset + dLen) == _writePos) {
        // Retry idempoten dari chunk yang sudah tertulis sebelumnya
        sendAck(srcId, reqId, RELAY_OK);
        return;
      }
      if (offset != _writePos) { sendAck(srcId, reqId, RELAY_ERR_OFFSET); return; }
      size_t w = (dLen == 0) ? 0 : _writeFile.write(&buf[7], dLen);
      if (w != dLen) { sendAck(srcId, reqId, RELAY_ERR_IO); return; }
      _writePos += dLen;
      sendAck(srcId, reqId, RELAY_OK);
      return;
    }

    if (cmd == CMD_SD_WRITE_END && len >= 3) {
      bool commit = buf[2] != 0;
      if (_writeFileOpen) {
        _writeFile.close();
        _writeFileOpen = false;
      }
      if (!commit && !_writeFilePath.isEmpty()) {
        _fs->remove(_writeFilePath);
      }
      _writeFilePath = "";
      _writePos = 0;
      sendAck(srcId, reqId, RELAY_OK);
      return;
    }

    if (cmd == CMD_SD_TRASH_MOVE && len >= 3) {
      String fPath = extractSafePath(buf, 3, buf[2], len);
      if (!_fs->exists(fPath)) { sendAck(srcId, reqId, RELAY_ERR_OPEN); return; }
      if (!_fs->exists("/.trash")) _fs->mkdir("/.trash");
      int sl = fPath.lastIndexOf('/');
      String base = (sl >= 0) ? fPath.substring(sl + 1) : fPath;
      String dst = "/.trash/" + String((unsigned long)(millis() / 1000)) + "__" + base;
      bool ok = _fs->rename(fPath, dst);
      sendAck(srcId, reqId, ok ? RELAY_OK : RELAY_ERR_IO);
      return;
    }
  }

  uint32_t     _myNodeId = 0;
  fs::FS*      _fs       = nullptr;
  RelaySendFn  _sendFn   = nullptr;
  RelayYieldFn _yieldFn  = nullptr;
  bool         _sdReady  = false;
  bool         _isMasterOnline = false;

  portMUX_TYPE _mux = portMUX_INITIALIZER_UNLOCKED;

  volatile bool _hasPendingReq = false;
  uint32_t _reqSrc = 0;
  uint8_t  _reqCmd = 0;
  uint8_t  _reqLen = 0;
  uint8_t  _reqBuf[180];

  volatile bool _hasPendingResp = false;
  uint32_t _respSrc = 0;
  uint8_t  _respCmd = 0;
  uint8_t  _respLen = 0;
  uint8_t  _respBuf[180];

  uint16_t _reqSeq = 1;
  uint32_t _lastPeerHeardMs = 0;
  uint32_t _lastSweepMs     = 0;
  uint8_t  _sweepChannel    = 1;

  File     _readFile;
  bool     _readFileOpen = false;
  String   _readFilePath;

  File     _writeFile;
  bool     _writeFileOpen = false;
  String   _writeFilePath;
  uint32_t _writePos = 0;
  uint32_t _lastFileIoMs = 0;
};

// ============================================================================
//  VegaParallelUploader — Pengiriman Chunk Paralel via High-Speed UART TX/RX
//  Bagian resmi library VegaProtocol (v0.3.8+)
//
//  Cara Kerja:
//    - Sisi MASTER (pemegang SD): memecah pembacaan file menjadi potongan chunk,
//      mendorong sebagian chunk ke Worker online lewat kabel TX/RX kecepatan tinggi
//      (921.600 bps / 2 Mbps, 480B/frame ber-CRC32), sambil Master ikut mengunggah
//      chunk miliknya sendiri secara paralel.
//    - Sisi WORKER (online di Wi-Fi): merakit chunk dari UART TX/RX, langsung
//      mengunggahnya lewat koneksi Wi-Fi sendiri ke Cloud Vega, lalu membalas
//      CMD_UPLOAD_ACK (UP_STATUS_OK). Jika Worker sibuk/gagal, Master otomatis
//      mengirim ulang chunk tersebut secara lokal (100% tanpa data hilang).
// ============================================================================
typedef void (*UartFrameSendFn)(uint32_t dstNodeId, uint8_t cmd, const uint8_t* payload, uint16_t len);
typedef bool (*WorkerCloudUploadFn)(const String& fileId, uint16_t chunkIdx, uint16_t totalChunks,
                                    const uint8_t* data, uint16_t len);

class VegaParallelUploader {
public:
  static constexpr uint16_t UART_DATA_SLICE   = 480;   // <= MAX_PAYLOAD(512) - 4B header
  static constexpr uint16_t MAX_CHUNK_BYTES   = 12288; // Maks 12 KB per chunk paralel
  static constexpr uint32_t QUEUE_ACK_TIMEOUT = 450;   // ms tunggu konfirmasi QUEUED via UART
  static constexpr uint32_t MAX_INFLIGHT      = 8;     // Hingga 8 Worker online serentak

  struct InFlightJob {
    bool     active    = false;
    bool     doneOk    = false;
    bool     failed    = false;
    uint16_t taskId    = 0;
    uint16_t chunkIdx  = 0;
    uint32_t workerId  = 0;
    uint32_t sentAtMs  = 0;
  };

  void begin(uint32_t myNodeId, UartFrameSendFn uartSendFn,
             WorkerCloudUploadFn cloudUploadFn, RelayYieldFn yieldFn = nullptr) {
    _myNodeId      = myNodeId;
    _uartSendFn    = uartSendFn;
    _cloudUploadFn = cloudUploadFn;
    _yieldFn       = yieldFn;
    clearInFlight();
  }

  void clearInFlight() {
    for (uint32_t i = 0; i < MAX_INFLIGHT; i++) _inFlight[i] = InFlightJob{};
  }

  bool isWorkerBusy() const { return _rxReadyToUpload || _rxReceiving; }

  // Panggil dari parser UART Backplane saat Frame valid diterima.
  // Mengembalikan true bila frame adalah perintah Parallel Upload (0x40..0x42 / 0xC0).
  bool onUartFrame(const Frame& f) {
    if (f.src == _myNodeId) return false;
    if (f.dst != NODE_BROADCAST && f.dst != _myNodeId) return false;

    if (f.cmd == CMD_UPLOAD_ACK && f.len >= 3) {
      uint16_t tid = getU16(&f.payload[0]);
      uint8_t  st  = f.payload[2];
      _lastAckTaskId = tid;
      _lastAckSrcId  = f.src;
      _lastAckStatus = st;
      _hasNewAck     = true;
      for (uint32_t i = 0; i < MAX_INFLIGHT; i++) {
        if (_inFlight[i].active && _inFlight[i].taskId == tid && _inFlight[i].workerId == f.src) {
          if (st == UP_STATUS_OK) {
            _inFlight[i].doneOk = true;
            _inFlight[i].active = false;
          } else if (st != UP_STATUS_QUEUED) {
            _inFlight[i].failed = true;
            _inFlight[i].active = false;
          }
          break;
        }
      }
      return true;
    }

    if (f.cmd == CMD_UPLOAD_BEGIN && f.len >= 9) {
      uint16_t tid   = getU16(&f.payload[0]);
      uint16_t cIdx  = getU16(&f.payload[2]);
      uint16_t cTot  = getU16(&f.payload[4]);
      uint16_t cLen  = getU16(&f.payload[6]);
      uint8_t  fidL  = f.payload[8];

      if (_rxReadyToUpload || WiFi.status() != WL_CONNECTED || !_cloudUploadFn) {
        sendAck(f.src, tid, UP_STATUS_ERR_BUSY);
        return true;
      }
      if (cLen > MAX_CHUNK_BYTES || (uint16_t)(9 + fidL) > f.len || fidL == 0 || fidL > 80) {
        sendAck(f.src, tid, UP_STATUS_ERR_DATA);
        return true;
      }
      if (ESP.getFreeHeap() < (uint32_t)(cLen + 42000)) {
        sendAck(f.src, tid, UP_STATUS_ERR_OOM);
        return true;
      }

      releaseRxBuf();
      _rxBuf = (uint8_t*)malloc(cLen > 0 ? cLen : 1);
      if (!_rxBuf) {
        sendAck(f.src, tid, UP_STATUS_ERR_OOM);
        return true;
      }

      char fidTmp[84];
      memcpy(fidTmp, &f.payload[9], fidL);
      fidTmp[fidL] = '\0';

      _rxMasterId    = f.src;
      _rxTaskId      = tid;
      _rxChunkIdx    = cIdx;
      _rxTotalChunks = cTot;
      _rxExpectedLen = cLen;
      _rxGotBytes    = 0;
      _rxFileId      = String(fidTmp);
      _rxReceiving   = true;
      _rxLastByteMs  = millis();
      return true;
    }

    if (f.cmd == CMD_UPLOAD_DATA && f.len >= 4) {
      if (!_rxReceiving || !_rxBuf) return true;
      uint16_t tid = getU16(&f.payload[0]);
      uint16_t off = getU16(&f.payload[2]);
      uint16_t dLen = (uint16_t)(f.len - 4);
      if (tid != _rxTaskId) return true;
      if ((uint32_t)off + dLen <= _rxExpectedLen) {
        if (dLen > 0) memcpy(_rxBuf + off, &f.payload[4], dLen);
        if ((uint16_t)(off + dLen) > _rxGotBytes) _rxGotBytes = (uint16_t)(off + dLen);
        _rxLastByteMs = millis();
      }
      return true;
    }

    if (f.cmd == CMD_UPLOAD_COMMIT && f.len >= 2) {
      uint16_t tid = getU16(&f.payload[0]);
      if (!_rxReceiving || tid != _rxTaskId || _rxGotBytes < _rxExpectedLen) {
        releaseRxBuf();
        sendAck(f.src, tid, UP_STATUS_ERR_DATA);
        return true;
      }
      _rxReceiving     = false;
      _rxReadyToUpload = true;
      // Konfirmasi QUEUED seketika (1 ms) agar Master langsung bisa lanjut kirim chunk berikutnya!
      sendAck(f.src, tid, UP_STATUS_QUEUED);
      return true;
    }

    return false;
  }

  // Panggil rutin di loop(): Worker mengeksekusi upload HTTPS dari chunk yang baru diterima via UART
  void tick(uint32_t nowMs) {
    if (_rxReceiving && (uint32_t)(nowMs - _rxLastByteMs) > 3000) {
      releaseRxBuf();
    }
    if (_rxReadyToUpload && _cloudUploadFn && _rxBuf) {
      bool ok = _cloudUploadFn(_rxFileId, _rxChunkIdx, _rxTotalChunks, _rxBuf, _rxExpectedLen);
      sendAck(_rxMasterId, _rxTaskId, ok ? UP_STATUS_OK : UP_STATUS_ERR_HTTP);
      releaseRxBuf();
    }
  }

  // Sisi MASTER: Dorong 1 chunk ke Worker online lewat High-Speed UART Backplane.
  // Mengembalikan true bila Worker mengonfirmasi UP_STATUS_QUEUED (Master lanjut paralel).
  bool dispatchChunkToWorker(uint32_t workerNodeId, const String& fileId,
                             uint16_t chunkIdx, uint16_t totalChunks,
                             const uint8_t* data, uint16_t len) {
    if (!_uartSendFn || workerNodeId == 0 || workerNodeId == _myNodeId) return false;
    if (len > MAX_CHUNK_BYTES || fileId.isEmpty() || fileId.length() > 80) return false;

    // Cari slot in-flight kosong (dan jangan tumpuk >1 job bersamaan ke Worker yang sama)
    int freeSlot = -1;
    for (uint32_t i = 0; i < MAX_INFLIGHT; i++) {
      if (_inFlight[i].active && _inFlight[i].workerId == workerNodeId) return false;
      if (!_inFlight[i].active && freeSlot < 0) freeSlot = (int)i;
    }
    if (freeSlot < 0) return false;

    uint16_t tid = ++_taskSeq;
    if (tid == 0) tid = ++_taskSeq;

    // 1. CMD_UPLOAD_BEGIN
    uint8_t hdr[96];
    putU16(&hdr[0], tid);
    putU16(&hdr[2], chunkIdx);
    putU16(&hdr[4], totalChunks);
    putU16(&hdr[6], len);
    hdr[8] = (uint8_t)fileId.length();
    memcpy(&hdr[9], fileId.c_str(), fileId.length());
    _hasNewAck = false;
    _uartSendFn(workerNodeId, CMD_UPLOAD_BEGIN, hdr, (uint16_t)(9 + fileId.length()));

    // 2. CMD_UPLOAD_DATA (potongan 480 B ber-CRC32 lewat UART High-Speed)
    uint8_t pkt[4 + UART_DATA_SLICE];
    uint16_t off = 0;
    while (off < len) {
      uint16_t take = (len - off) > UART_DATA_SLICE ? UART_DATA_SLICE : (uint16_t)(len - off);
      putU16(&pkt[0], tid);
      putU16(&pkt[2], off);
      memcpy(&pkt[4], data + off, take);
      _uartSendFn(workerNodeId, CMD_UPLOAD_DATA, pkt, (uint16_t)(4 + take));
      off += take;
      if (_yieldFn) _yieldFn();
    }

    // 3. CMD_UPLOAD_COMMIT + tunggu konfirmasi QUEUED (<= 450 ms)
    uint8_t com[2];
    putU16(&com[0], tid);
    _uartSendFn(workerNodeId, CMD_UPLOAD_COMMIT, com, 2);

    uint32_t t0 = millis();
    while ((uint32_t)(millis() - t0) < QUEUE_ACK_TIMEOUT) {
      if (_yieldFn) _yieldFn();
      if (_hasNewAck && _lastAckTaskId == tid && _lastAckSrcId == workerNodeId) {
        _hasNewAck = false;
        if (_lastAckStatus == UP_STATUS_QUEUED || _lastAckStatus == UP_STATUS_OK) {
          if (_lastAckStatus == UP_STATUS_QUEUED) {
            _inFlight[freeSlot].active   = true;
            _inFlight[freeSlot].doneOk   = false;
            _inFlight[freeSlot].failed   = false;
            _inFlight[freeSlot].taskId   = tid;
            _inFlight[freeSlot].chunkIdx = chunkIdx;
            _inFlight[freeSlot].workerId = workerNodeId;
            _inFlight[freeSlot].sentAtMs = millis();
          }
          return true;
        }
        return false; // BUSY / OOM / ERR_DATA -> Master akan unggah sendiri
      }
      delay(1);
    }
    return false;
  }

  // Sisi MASTER: Tunggu seluruh Worker menyelesaikan upload chunk-nya (kumpulkan chunk yang gagal agar Master kirim ulang)
  void waitAllInFlight(uint32_t timeoutMs, std::vector<uint16_t>& outFailedChunks) {
    outFailedChunks.clear();
    uint32_t t0 = millis();
    while ((uint32_t)(millis() - t0) < timeoutMs) {
      bool anyActive = false;
      for (uint32_t i = 0; i < MAX_INFLIGHT; i++) {
        if (_inFlight[i].active) { anyActive = true; break; }
      }
      if (!anyActive) break;
      if (_yieldFn) _yieldFn();
      delay(5);
    }
    for (uint32_t i = 0; i < MAX_INFLIGHT; i++) {
      if (_inFlight[i].active || _inFlight[i].failed) {
        outFailedChunks.push_back(_inFlight[i].chunkIdx);
      }
      _inFlight[i] = InFlightJob{};
    }
  }

private:
  void sendAck(uint32_t dst, uint16_t taskId, uint8_t status) {
    if (!_uartSendFn) return;
    uint8_t out[3];
    putU16(&out[0], taskId);
    out[2] = status;
    _uartSendFn(dst, CMD_UPLOAD_ACK, out, sizeof(out));
  }

  void releaseRxBuf() {
    if (_rxBuf) { free(_rxBuf); _rxBuf = nullptr; }
    _rxReceiving     = false;
    _rxReadyToUpload = false;
    _rxExpectedLen   = 0;
    _rxGotBytes      = 0;
  }

  uint32_t            _myNodeId      = 0;
  UartFrameSendFn     _uartSendFn    = nullptr;
  WorkerCloudUploadFn _cloudUploadFn = nullptr;
  RelayYieldFn        _yieldFn       = nullptr;

  uint16_t    _taskSeq = 1;
  InFlightJob _inFlight[MAX_INFLIGHT];

  volatile bool _hasNewAck    = false;
  uint16_t      _lastAckTaskId = 0;
  uint32_t      _lastAckSrcId  = 0;
  uint8_t       _lastAckStatus = 0;

  uint8_t* _rxBuf           = nullptr;
  bool     _rxReceiving     = false;
  bool     _rxReadyToUpload = false;
  uint32_t _rxMasterId      = 0;
  uint16_t _rxTaskId        = 0;
  uint16_t _rxChunkIdx      = 0;
  uint16_t _rxTotalChunks   = 0;
  uint16_t _rxExpectedLen   = 0;
  uint16_t _rxGotBytes      = 0;
  uint32_t _rxLastByteMs    = 0;
  String   _rxFileId;
};

} // namespace VegaProto
