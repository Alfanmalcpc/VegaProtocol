#pragma once
// ============================================================================
//  VegaUsbDrive.h — Mode Flashdisk USB Mass Storage (USB.h + USBMSC) Bawaan
//  Bagian resmi dari library VegaProtocol (v0.3.7+)
//
//  Fungsi Bawaan:
//    Mengekspos MicroSD fisik yang terpasang di ESP32-S3 (via SPI / Jalur A)
//    menjadi USB Flash Drive langsung saat port USB Type-C kiri (Native USB)
//    dicolok ke PC / Laptop / HP OTG.
//
//  Pengaturan Arduino IDE untuk mengaktifkan USB Flash Drive di ESP32-S3:
//    - Board    : ESP32S3 Dev Module
//    - USB Mode : USB-OTG (TinyUSB)  -> ARDUINO_USB_MODE == 0
//
//  Catatan Kompatibilitas:
//    - Pada ESP32-C3, ESP32 reguler, atau ESP32-S3 dengan USB Mode = Hardware CDC,
//      kelas ini otomatis menjadi stub aman (0 error kompilasi, isSupported() == false).
//    - Default read-only (aman agar FAT32 tidak bentrok saat Vega Cloud juga mengakses SD).
//      Gunakan setWritable(true) atau perintah `usb rw` bila ingin menulis langsung dari PC.
// ============================================================================

#include <Arduino.h>
#include <SD.h>

#if defined(SOC_USB_OTG_SUPPORTED) && SOC_USB_OTG_SUPPORTED && \
    defined(CONFIG_TINYUSB_MSC_ENABLED) && CONFIG_TINYUSB_MSC_ENABLED && \
    defined(ARDUINO_USB_MODE) && (ARDUINO_USB_MODE == 0)
  #define VEGA_USB_MSC_AVAILABLE 1
  #include <USB.h>
  #include <USBMSC.h>
#else
  #define VEGA_USB_MSC_AVAILABLE 0
#endif

namespace VegaProto {

class VegaUsbDrive {
public:
  static constexpr bool isSupported() {
    return VEGA_USB_MSC_AVAILABLE == 1;
  }

  bool isActive() const { return _active; }
  bool isHostConnected() const { return _hostConnected; }
  bool isWritable() const { return _writable; }
  uint32_t sectorCount() const { return _sectorCount; }
  uint16_t sectorSize() const { return _sectorSize; }

  // Mulai mengekspos MicroSD sebagai USB Flash Drive (default read-only agar aman bagi FAT32)
  bool begin(fs::SDFS* sdRef = &SD, bool writable = false,
             const char* vendor = "VEGA",
             const char* product = "VEGA_SD_DRIVE",
             const char* revision = "0.37") {
#if VEGA_USB_MSC_AVAILABLE
    if (!sdRef) return false;
    size_t nSec = sdRef->numSectors();
    size_t sSz  = sdRef->sectorSize();
    if (nSec == 0 || sSz == 0 || sSz > 512) return false;

    _sd          = sdRef;
    _sectorCount = (uint32_t)nSec;
    _sectorSize  = (uint16_t)sSz;
    _writable    = writable;
    _instance    = this;

    if (!_mutex) _mutex = xSemaphoreCreateMutex();

    USB.onEvent(onUsbEventStatic);
    _msc.vendorID(vendor);
    _msc.productID(product);
    _msc.productRevision(revision);
    _msc.onStartStop(onStartStopStatic);
    _msc.onRead(onReadStatic);
    _msc.onWrite(onWriteStatic);
    _msc.mediaPresent(true);
    _msc.isWritable(_writable);

    if (!_msc.begin(_sectorCount, _sectorSize)) {
      return false;
    }
    USB.begin();
    _active = true;
    return true;
#else
    (void)sdRef; (void)writable; (void)vendor; (void)product; (void)revision;
    return false;
#endif
  }

  void setWritable(bool writable) {
    _writable = writable;
#if VEGA_USB_MSC_AVAILABLE
    if (_active) {
      _msc.isWritable(_writable);
    }
#endif
  }

  void setMediaPresent(bool present) {
#if VEGA_USB_MSC_AVAILABLE
    if (_active) {
      _msc.mediaPresent(present);
    }
#else
    (void)present;
#endif
  }

  void end() {
#if VEGA_USB_MSC_AVAILABLE
    if (_active) {
      _msc.mediaPresent(false);
      _msc.end();
      _active = false;
      _hostConnected = false;
    }
#endif
  }

private:
#if VEGA_USB_MSC_AVAILABLE
  static int32_t onReadStatic(uint32_t lba, uint32_t offset, void* buffer, uint32_t bufsize) {
    VegaUsbDrive* self = _instance;
    if (!self || !self->_sd || !self->_active || !buffer) return -1;
    if (self->_mutex && xSemaphoreTake(self->_mutex, pdMS_TO_TICKS(500)) != pdTRUE) return -1;

    uint8_t* dst = (uint8_t*)buffer;
    uint16_t secSz = self->_sectorSize;
    uint32_t startSec = lba + (offset / secSz);
    uint32_t secOff   = offset % secSz;
    uint32_t done     = 0;
    uint8_t  tmp[512];
    int32_t  ret      = (int32_t)bufsize;

    while (done < bufsize) {
      uint32_t curSec = startSec + ((secOff + done) / secSz);
      uint32_t inSec  = (secOff + done) % secSz;
      uint32_t take   = secSz - inSec;
      if (take > (bufsize - done)) take = bufsize - done;

      if (inSec == 0 && take == secSz) {
        if (!self->_sd->readRAW(dst + done, curSec)) { ret = -1; break; }
      } else {
        if (!self->_sd->readRAW(tmp, curSec)) { ret = -1; break; }
        memcpy(dst + done, tmp + inSec, take);
      }
      done += take;
    }

    if (self->_mutex) xSemaphoreGive(self->_mutex);
    return ret;
  }

  static int32_t onWriteStatic(uint32_t lba, uint32_t offset, uint8_t* buffer, uint32_t bufsize) {
    VegaUsbDrive* self = _instance;
    if (!self || !self->_sd || !self->_active || !self->_writable || !buffer) return -1;
    if (self->_mutex && xSemaphoreTake(self->_mutex, pdMS_TO_TICKS(500)) != pdTRUE) return -1;

    uint16_t secSz = self->_sectorSize;
    uint32_t startSec = lba + (offset / secSz);
    uint32_t secOff   = offset % secSz;
    uint32_t done     = 0;
    uint8_t  tmp[512];
    int32_t  ret      = (int32_t)bufsize;

    while (done < bufsize) {
      uint32_t curSec = startSec + ((secOff + done) / secSz);
      uint32_t inSec  = (secOff + done) % secSz;
      uint32_t take   = secSz - inSec;
      if (take > (bufsize - done)) take = bufsize - done;

      if (inSec == 0 && take == secSz) {
        if (!self->_sd->writeRAW(buffer + done, curSec)) { ret = -1; break; }
      } else {
        if (!self->_sd->readRAW(tmp, curSec)) { ret = -1; break; }
        memcpy(tmp + inSec, buffer + done, take);
        if (!self->_sd->writeRAW(tmp, curSec)) { ret = -1; break; }
      }
      done += take;
    }

    if (self->_mutex) xSemaphoreGive(self->_mutex);
    return ret;
  }

  static bool onStartStopStatic(uint8_t /*power_condition*/, bool start, bool load_eject) {
    VegaUsbDrive* self = _instance;
    if (self && load_eject) {
      self->_hostConnected = start;
    }
    return true;
  }

  static void onUsbEventStatic(void* /*arg*/, esp_event_base_t event_base, int32_t event_id, void* /*event_data*/) {
    VegaUsbDrive* self = _instance;
    if (!self || event_base != ARDUINO_USB_EVENTS) return;
    if (event_id == ARDUINO_USB_STARTED_EVENT || event_id == ARDUINO_USB_RESUME_EVENT) {
      self->_hostConnected = true;
    } else if (event_id == ARDUINO_USB_STOPPED_EVENT || event_id == ARDUINO_USB_SUSPEND_EVENT) {
      self->_hostConnected = false;
    }
  }

  USBMSC             _msc;
  fs::SDFS*          _sd = nullptr;
  SemaphoreHandle_t  _mutex = nullptr;
  inline static VegaUsbDrive* _instance = nullptr;
#endif

  bool     _active        = false;
  bool     _hostConnected = false;
  bool     _writable      = false;
  uint32_t _sectorCount   = 0;
  uint16_t _sectorSize    = 512;
};

} // namespace VegaProto
