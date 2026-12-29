// ============================================================================
//  UsbFlashDriveS3.ino — Contoh Mode Flashdisk USB-C Kiri ESP32-S3 (VegaProtocol)
//  Arduino IDE:
//    - Board    : ESP32S3 Dev Module
//    - USB Mode : USB-OTG (TinyUSB)
// ============================================================================

#include <Arduino.h>
#include <SPI.h>
#include <SD.h>
#include <VegaProtocol.h>

using namespace VegaProto;

static VegaUsbDrive gUsbDrive;

void setup() {
  Serial.begin(115200);
  delay(300);

  SPI.begin(12, 13, 11, 10);
  if (!SD.begin(10, SPI)) {
    Serial.println("MicroSD tidak terdeteksi.");
    return;
  }

  if (VegaUsbDrive::isSupported()) {
    // false = Read-Only (aman sambil diakses sistem lain), ubah ke true untuk Read-Write penuh
    if (gUsbDrive.begin(&SD, false, "VEGA", "VEGA_SD_DRIVE", "0.37")) {
      Serial.printf("USB Flash Drive AKTIF (%lu sektor)\n", (unsigned long)gUsbDrive.sectorCount());
    }
  } else {
    Serial.println("Setel Tools -> USB Mode -> USB-OTG (TinyUSB) pada ESP32-S3.");
  }
}

void loop() {
  delay(1000);
}
