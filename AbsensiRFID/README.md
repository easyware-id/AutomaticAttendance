# AbsensiRFID

Library Arduino IDE dan PlatformIO untuk sistem absensi RFID proyek ini. Fitur ESP32 mencakup MFRC522, pendaftaran melalui web admin, database LittleFS dengan backup, CSV, LCD I2C, dan waktu NTP.

## Instalasi Arduino IDE

1. Salin folder `AbsensiRFID` ke folder `libraries` di sketchbook Arduino. Dari proyek PlatformIO, folder sumber library ada di `lib/AbsensiRFID`.
2. Pasang dependensi `MFRC522-spi-i2c-uart-async` dan `LiquidCrystal_I2C` melalui Library Manager. Arduino IDE akan meminta pemasangan dependensi jika tersedia otomatis.
3. Untuk ESP32, pasang paket board ESP32 melalui Boards Manager. `WiFi`, `WebServer`, dan `LittleFS` disediakan oleh paket board ESP32.
4. Buka contoh dari menu File, Examples, AbsensiRFID, Basic. Isi kredensial Wi-Fi, lalu pilih board dan port yang benar.

Untuk diagnosis modul saja, buka contoh dari menu File, Examples, AbsensiRFID, RFID_Diagnosis. Buka Serial Monitor pada 115200 baud. Sketch ini mengecek register versi dan self-test IC, status driver antena, UID/jenis kartu, serta penurunan suplai jika ADC opsional dipasang. Pin default ESP32: SS 5/RST 27; Uno/Nano: SS 10/RST 9. Ubah konstanta pin jika rangkaian berbeda.

| Bagian | Pemeriksaan sketch | Batas pemeriksaan |
| --- | --- | --- |
| IC MFRC522 | VersionReg dan self-test internal | Self-test tidak mengukur jalur RF eksternal. |
| Antena | Bit driver TX pada TxControlReg | Resonansi/jalur antena perlu alat RF atau inspeksi rangkaian. |
| Kartu/tag | UID dan jenis kartu yang dikenali | MFRC522 ditujukan untuk ISO/IEC 14443A 13.56 MHz; firmware tidak bisa mengukur frekuensi tag yang tidak terbaca. |
| Suplai | Bacaan ADC sebelum/saat antena aktif jika `SUPPLY_SENSE_PIN` diatur | Pasang pembagi tegangan yang aman; pemeriksaan ADC nonaktif secara default. |

Untuk distribusi ZIP, arsipkan folder `AbsensiRFID` yang berisi `library.properties`, `src`, `examples`, dan `README.md`; pasang dari menu Sketch, Include Library, Add ZIP Library.

## Konfigurasi

Konfigurasi berada di `src/main.cpp` (contoh yang berjalan) atau dapat disalin ke proyek lain:

```cpp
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
  config.formatLittleFSOnFail = false;
  // Ubah pin bila rangkaian Anda memakai pin berbeda:
  // config.rfidSsPin = 5; config.rfidRstPin = 27;
  // config.rfidSckPin = 18; config.rfidMisoPin = 19; config.rfidMosiPin = 23;
  // config.lcdSdaPin = 21; config.lcdSclPin = 22;
  // config.lcdAddress = 0x27;
  AbsensiRFID::begin(config);
}

void loop() { AbsensiRFID::loop(); }
```

Panggil `begin()` sekali dan `loop()` terus-menerus. Sesuaikan target board saat kompilasi di PlatformIO/Arduino IDE; nilai `microcontroller` mengidentifikasi mode board, tetapi tidak dapat mengganti chip yang dipilih oleh toolchain.

Jika partisi LittleFS sudah tercantum pada tabel partisi ESP32 tetapi belum pernah diformat, ubah `formatLittleFSOnFail` menjadi `true` untuk startup pertama. Setelah format berhasil, ubah kembali ke `false` agar data tidak terhapus saat mount berikutnya. Opsi ini tidak membuat partisi yang belum ada di tabel partisi; pilih partition scheme yang menyediakan partisi LittleFS terlebih dahulu.

## ESP32, Uno, dan Nano

- Pada ESP32, `websiteEnabled = true` mengaktifkan web admin. Set ke `false` untuk memakai Serial Monitor sebagai antarmuka administrasi.
- Pada Arduino Uno/Nano, library otomatis menonaktifkan website dan menggunakan Serial Monitor. Pilih board Uno/Nano di toolchain sebelum kompilasi.
- Saat startup, library membaca register versi MFRC522. Jika modul belum merespons, LCD dan Serial Monitor menampilkan pesan kesalahan lalu sistem mencoba kembali setiap 3 detik.
- Di Serial Monitor (115200 baud, line ending Newline), gunakan `REG <UID> <NAMA>`, `DEL <UID>`, dan `LIST`.
- Uno/Nano memakai EEPROM untuk database (maksimal 12 kartu di SRAM/EEPROM, nama maksimal 12 karakter), menampilkan log absensi ke Serial, dan memakai waktu uptime karena tidak memiliki Wi-Fi/NTP. Pin SPI menggunakan pin hardware Uno/Nano; LCD I2C memakai pin I2C bawaan board.

## Dependensi

MFRC522, LiquidCrystal_I2C, serta komponen ESP32/AVR Arduino yang relevan (WiFi, WebServer, LittleFS, EEPROM, SPI, Wire).
