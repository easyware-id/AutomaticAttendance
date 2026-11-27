Dibuat oleh R.SA AKA Tachyon untuk mempermudah kehidupan WNI
Disahkan oleh Easyware Electronics
Gunakan sebaik baiknya

#include <Arduino.h>
#include <AbsensiRFID.h>

static AbsensiRFID::Config config;

void setup() {
  config.wifiSsid = "NAMA_WIFI";
  config.wifiPassword = "PASSWORD_WIFI";
  config.startupLine1 = "ABSENSI RFID";
  config.startupLine2 = "Memulai...";
  config.readyLine1 = "ABSENSI RFID";
  config.readyLine2 = "Tempelkan Kartu";
  config.websiteEnabled = true;
  // Aktifkan true hanya untuk format awal, lalu kembalikan ke false.
  config.formatLittleFSOnFail = false;

  // Pin bawaan ESP32. Ubah sesuai rangkaian bila perlu.
  // config.rfidSsPin = 5;
  // config.rfidRstPin = 27;
  // config.lcdSdaPin = 21;
  // config.lcdSclPin = 22;
  // config.lcdAddress = 0x27;

  AbsensiRFID::begin(config);
}

void loop() {
  AbsensiRFID::loop();
}
