#include <Arduino.h>
#include <SPI.h>
#include <MFRC522.h>

// Pin default proyek. Untuk Uno/Nano, SPI memakai pin hardware 13/12/11.
#if defined(ARDUINO_ARCH_ESP32)
static constexpr uint8_t RFID_SS_PIN = 5;
static constexpr uint8_t RFID_RST_PIN = 27;
static constexpr uint8_t RFID_SCK_PIN = 18;
static constexpr uint8_t RFID_MISO_PIN = 19;
static constexpr uint8_t RFID_MOSI_PIN = 23;
#else
static constexpr uint8_t RFID_SS_PIN = 10;
static constexpr uint8_t RFID_RST_PIN = 9;
#endif

// Opsional: isi dengan pin ADC yang memantau suplai 3.3V modul.
// Biarkan -1 jika sensor tegangan tidak dipasang. Gunakan pembagi tegangan
// yang sesuai agar tegangan pada pin ADC tidak melewati batas board.
static constexpr int8_t SUPPLY_SENSE_PIN = -1;
static constexpr uint8_t SUPPLY_DROP_PERCENT = 10;

MFRC522 reader(RFID_SS_PIN, RFID_RST_PIN);
bool moduleDetected = false;
unsigned long lastProbe = 0;
unsigned long lastNoTagHint = 0;

uint16_t readSupplyAverage() {
  uint32_t total = 0;
  for (byte i = 0; i < 8; ++i) {
    total += analogRead(SUPPLY_SENSE_PIN);
    delay(2);
  }
  return total / 8;
}

void diagnoseSupply() {
  if (SUPPLY_SENSE_PIN < 0) {
    Serial.println(F("Suplai: pengukuran ADC tidak diaktifkan."));
    Serial.println(F("Untuk menguji drop tegangan, atur SUPPLY_SENSE_PIN dan pasang pembagi tegangan yang aman."));
    return;
  }

  reader.PCD_AntennaOff();
  delay(20);
  uint16_t before = readSupplyAverage();
  reader.PCD_AntennaOn();
  delay(100);
  uint16_t after = readSupplyAverage();

  Serial.print(F("ADC suplai sebelum antena: "));
  Serial.println(before);
  Serial.print(F("ADC suplai saat antena aktif: "));
  Serial.println(after);

  if (before > 0 && (uint32_t)after * 100 < (uint32_t)before * (100 - SUPPLY_DROP_PERCENT)) {
    Serial.println(F("PERINGATAN SUPLAI: tegangan turun lebih dari batas; cek regulator, kabel, dan kapasitor."));
  } else {
    Serial.println(F("Suplai: tidak terlihat penurunan ADC yang besar pada titik ukur."));
  }
}

bool diagnoseModule() {
  reader.PCD_Init();
  delay(5);

  byte version = 0;
  for (byte attempt = 0; attempt < 3; ++attempt) {
    version = reader.PCD_ReadRegister(MFRC522::VersionReg);
    if (version != 0x00 && version != 0xFF) break;
    delay(10);
  }

  if (version == 0x00 || version == 0xFF) {
    Serial.println(F("IC MFRC522 TIDAK TERDETEKSI: VersionReg 0x00/0xFF."));
    Serial.println(F("Periksa suplai 3.3V, GND, SPI, SS/SDA, dan RST."));
    moduleDetected = false;
    return false;
  }

  moduleDetected = true;
  Serial.print(F("IC MFRC522 merespons | VersionReg: 0x"));
  if (version < 0x10) Serial.print('0');
  Serial.println(version, HEX);

  if (version == 0x88 || version == 0x90 || version == 0x91 || version == 0x92) {
    bool selfTestPassed = reader.PCD_PerformSelfTest();
    if (selfTestPassed) {
      Serial.println(F("Self-test IC: LULUS."));
    } else {
      Serial.println(F("Self-test IC: GAGAL. IC merespons, tetapi fungsi digital internal perlu diperiksa."));
    }
  } else {
    Serial.println(F("Self-test IC dilewati: versi firmware ini tidak dikenal oleh library."));
  }

  // Self-test melakukan reset; inisialisasi ulang sebelum tes RF.
  reader.PCD_Init();
  reader.PCD_AntennaOn();
  delay(5);
  byte txControl = reader.PCD_ReadRegister(MFRC522::TxControlReg);
  if ((txControl & 0x03) == 0x03) {
    Serial.println(F("Driver RF antena: aktif menurut register TxControlReg."));
    Serial.println(F("Catatan: register tidak dapat memastikan jalur antena/resonansi fisik."));
  } else {
    Serial.println(F("Driver RF antena: tidak aktif; cek konfigurasi IC dan jalur antena."));
  }

  diagnoseSupply();
  Serial.println(F("Pembaca ini ditujukan untuk tag ISO/IEC 14443A pada 13.56 MHz."));
  Serial.println(F("Frekuensi tag dan resonansi antena perlu alat ukur RF untuk dipastikan."));
  Serial.println(F("Tempelkan kartu untuk menguji UID dan jenis kartu."));
  return true;
}

void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println();
  Serial.println(F("=== Diagnosis modul RFID MFRC522 ==="));

#if defined(ARDUINO_ARCH_ESP32)
  SPI.begin(RFID_SCK_PIN, RFID_MISO_PIN, RFID_MOSI_PIN, RFID_SS_PIN);
#else
  SPI.begin();
#endif

  diagnoseModule();
  lastProbe = millis();
}

void loop() {
  if (!moduleDetected) {
    if (millis() - lastProbe >= 2000) {
      lastProbe = millis();
      diagnoseModule();
    }
    return;
  }

  if (!reader.PICC_IsNewCardPresent()) {
    if (millis() - lastNoTagHint >= 10000) {
      lastNoTagHint = millis();
      Serial.println(F("Belum ada respons tag. Uji tag ISO/IEC 14443A 13.56 MHz yang diketahui berfungsi."));
      Serial.println(F("Jika tag uji juga gagal, periksa antena/jalur RF dan suplai saat antena aktif."));
    }
    return;
  }
  if (!reader.PICC_ReadCardSerial()) {
    Serial.println(F("Kartu terdeteksi tetapi UID gagal dibaca: jenis kartu mungkin tidak didukung atau sinyal RF lemah."));
    reader.PICC_HaltA();
    reader.PCD_StopCrypto1();
    return;
  }

  Serial.print(F("UID: "));
  for (byte i = 0; i < reader.uid.size; ++i) {
    if (reader.uid.uidByte[i] < 0x10) Serial.print('0');
    Serial.print(reader.uid.uidByte[i], HEX);
  }
  Serial.println();

  MFRC522::PICC_Type type = reader.PICC_GetType(reader.uid.sak);
  Serial.print(F("Jenis kartu: "));
  Serial.println(reader.PICC_GetTypeName(type));
  Serial.println(F("Jika kartu tidak terbaca, pastikan tag mendukung ISO/IEC 14443A 13.56 MHz."));

  reader.PICC_HaltA();
  reader.PCD_StopCrypto1();
}
