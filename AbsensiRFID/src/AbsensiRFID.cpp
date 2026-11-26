
#if defined(ARDUINO_ARCH_ESP32)
#include <WiFi.h>
#include <WebServer.h>
#include <LittleFS.h>
#include <time.h>
#else
#include <EEPROM.h>
#endif
#include <SPI.h>
#include <MFRC522.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include "AbsensiRFID.h"

namespace AbsensiRFID {

// =====================================================
// KONFIGURASI HARDWARE
// =====================================================

#define RFID_SS       5
#define RFID_RST      27
#define RFID_SCK      18
#define RFID_MISO     19
#define RFID_MOSI     23

#define LCD_SDA       21
#define LCD_SCL       22
#define LCD_ADDRESS   0x27

// =====================================================
// KONFIGURASI SISTEM
// =====================================================

#if defined(ARDUINO_ARCH_AVR)
#define MAX_CARDS       12
#define MAX_DB_BYTES    512
#else
#define MAX_CARDS       220
#define MAX_DB_BYTES    8192
#endif
#define MAX_UID         10
#if defined(ARDUINO_ARCH_AVR)
#define MAX_NAME        12
#define MAX_PENDING     3
#define MAX_LOGS        5
#else
#define MAX_NAME        20
#define MAX_PENDING     20
#define MAX_LOGS        20
#endif



const long GMT_OFFSET = 7 * 3600;
const int DAYLIGHT_OFFSET = 0;

// File LittleFS
const char* CARD_FILE = "/cards.bin";
const char* TEMP_FILE = "/cards.tmp";
const char* BACKUP_FILE = "/cards.bak";
const char* ATTENDANCE_FILE = "/attendance.csv";

// =====================================================
// OBJEK
// =====================================================

MFRC522* rfid = nullptr;

LiquidCrystal_I2C* lcd = nullptr;

#if defined(ARDUINO_ARCH_ESP32)
WebServer server(80);
#endif

// =====================================================
// DATABASE KARTU
// =====================================================

struct CardData {
  byte uidLen;
  byte uid[MAX_UID];
  char name[MAX_NAME + 1];
  byte state; // 0 = CHECK-OUT, 1 = CHECK-IN
};

CardData cards[MAX_CARDS];

uint16_t cardCount = 0;

// =====================================================
// KARTU BELUM TERDAFTAR
// =====================================================

struct PendingCard {
  char uid[21];
};

#if defined(ARDUINO_ARCH_ESP32)
PendingCard pending[MAX_PENDING];
#endif

uint8_t pendingCount = 0;

// =====================================================
// RIWAYAT RAM (20 TERAKHIR)
// =====================================================

struct LogData {
  char name[21];
  char uid[21];
  char status[12];
  char time[25];
};

#if defined(ARDUINO_ARCH_ESP32)
LogData logs[MAX_LOGS];
#endif

uint8_t logCount = 0;

// =====================================================
// BUFFER DATABASE
// =====================================================

#if defined(ARDUINO_ARCH_ESP32)
byte dbBuffer[MAX_DB_BYTES];
CardData tempCards[MAX_CARDS];
#endif

// =====================================================
// VARIABEL SISTEM
// =====================================================

String lastUID = "";

String lcdLine1 = "";
String lcdLine2 = "";

unsigned long lastScanTime = 0;
unsigned long lastWiFiCheck = 0;

bool webStarted = false;
Config activeConfig;
bool rfidReady = false;
unsigned long lastRfidProbe = 0;

// =====================================================
// LCD
// =====================================================

void lcdShow(String line1, String line2) {

  if (lcd == nullptr) return;

  if (line1 == lcdLine1 && line2 == lcdLine2) {
    return;
  }

  lcdLine1 = line1;
  lcdLine2 = line2;

  lcd->setCursor(0, 0);
  lcd->print("                ");

  lcd->setCursor(0, 0);
  lcd->print(line1.substring(0, 16));

  lcd->setCursor(0, 1);
  lcd->print("                ");

  lcd->setCursor(0, 1);
  lcd->print(line2.substring(0, 16));
}

// =====================================================
// WAKTU NTP
// =====================================================

bool getDateTime(String &date, String &timeStr) {
#if defined(ARDUINO_ARCH_AVR)
  unsigned long totalSeconds = millis() / 1000;
  char timeBuffer[16];
  snprintf(timeBuffer, sizeof(timeBuffer), "%02lu:%02lu:%02lu", totalSeconds / 3600, (totalSeconds / 60) % 60, totalSeconds % 60);
  date = "UPTIME";
  timeStr = String(timeBuffer);
  return true;
#else
  struct tm timeinfo;

  if (!getLocalTime(&timeinfo, 20)) {
    date = "TIME_UNAVAILABLE";
    timeStr = "TIME_UNAVAILABLE";
    return false;
  }

  char dateBuffer[16];
  char timeBuffer[12];

  strftime(
    dateBuffer,
    sizeof(dateBuffer),
    "%d/%m/%Y",
    &timeinfo
  );

  strftime(
    timeBuffer,
    sizeof(timeBuffer),
    "%H:%M:%S",
    &timeinfo
  );

  date = String(dateBuffer);
  timeStr = String(timeBuffer);

  return true;
#endif
}

String getTimeNow() {

  String date;
  String timeStr;

  getDateTime(date, timeStr);

  return date + " " + timeStr;
}

// =====================================================
// UID CONVERSION
// =====================================================

String uidToString(byte* uid, byte len) {

  String result = "";

  for (byte i = 0; i < len; i++) {

    if (uid[i] < 0x10) {
      result += "0";
    }

    result += String(uid[i], HEX);
  }

  result.toUpperCase();

  return result;
}

bool hexToUID(
  String hex,
  byte* uid,
  byte &len
) {

  hex.trim();
  hex.toUpperCase();

  if (
    hex.length() < 8 ||
    hex.length() > 20 ||
    hex.length() % 2 != 0
  ) {
    return false;
  }

  len = hex.length() / 2;

  for (byte i = 0; i < len; i++) {

    char part[3];

    part[0] = hex[i * 2];
    part[1] = hex[i * 2 + 1];
    part[2] = '\0';

    char* endPtr;

    long value = strtol(part, &endPtr, 16);

    if (*endPtr != '\0') {
      return false;
    }

    uid[i] = (byte)value;
  }

  return true;
}

// =====================================================
// CARI KARTU
// =====================================================

int findCard(byte* uid, byte len) {

  for (uint16_t i = 0; i < cardCount; i++) {

    if (cards[i].uidLen != len) {
      continue;
    }

    bool match = true;

    for (byte j = 0; j < len; j++) {

      if (cards[i].uid[j] != uid[j]) {
        match = false;
        break;
      }

    }

    if (match) {
      return i;
    }
  }

  return -1;
}

int findPending(String uid) {
#if defined(ARDUINO_ARCH_ESP32)
  for (byte i = 0; i < pendingCount; i++) {

    if (uid.equals(pending[i].uid)) {
      return i;
    }

  }
#else
  (void)uid;
#endif

  return -1;
}

// =====================================================
// CRC32
// =====================================================

uint32_t calculateCRC(
  byte* data,
  size_t length
) {

  uint32_t crc = 0xFFFFFFFF;

  for (size_t i = 0; i < length; i++) {

    crc ^= data[i];

    for (byte j = 0; j < 8; j++) {

      if (crc & 1) {

        crc = (crc >> 1) ^ 0xEDB88320;

      } else {

        crc >>= 1;

      }

    }
  }

  return ~crc;
}

// =====================================================
// SERIALIZE DATABASE
// =====================================================

#if defined(ARDUINO_ARCH_ESP32)
bool buildDatabase(size_t &pos) {

  pos = 0;

  // Header
  dbBuffer[pos++] = 0x52;
  dbBuffer[pos++] = 0x46;
  dbBuffer[pos++] = 0x01;

  // Jumlah kartu
  dbBuffer[pos++] = cardCount & 0xFF;

  dbBuffer[pos++] =
    (cardCount >> 8) & 0xFF;

  for (uint16_t i = 0; i < cardCount; i++) {

    CardData &c = cards[i];

    byte nameLen = strlen(c.name);

    if (
      c.uidLen < 4 ||
      c.uidLen > MAX_UID ||
      nameLen > MAX_NAME ||
      c.state > 1
    ) {
      return false;
    }

    size_t required =
      1 + c.uidLen + 1 + nameLen + 1 + 4;

    if (pos + required > MAX_DB_BYTES) {
      return false;
    }

    // UID length
    dbBuffer[pos++] = c.uidLen;

    // UID
    for (byte j = 0; j < c.uidLen; j++) {
      dbBuffer[pos++] = c.uid[j];
    }

    // Name length
    dbBuffer[pos++] = nameLen;

    // Name
    for (byte j = 0; j < nameLen; j++) {
      dbBuffer[pos++] = c.name[j];
    }

    // Status
    dbBuffer[pos++] = c.state;
  }

  // CRC
  uint32_t crc = calculateCRC(dbBuffer, pos);

  for (byte i = 0; i < 4; i++) {

    dbBuffer[pos++] =
      (crc >> (8 * i)) & 0xFF;

  }

  return true;
}

#endif

// =====================================================
// SAVE DATABASE LITTLEFS
// =====================================================

bool saveDatabase() {
#if defined(ARDUINO_ARCH_AVR)
  const int start = sizeof(uint16_t);
  const size_t bytes = (size_t)cardCount * sizeof(CardData);
  if (cardCount > MAX_CARDS || start + bytes > EEPROM.length()) return false;
  EEPROM.put(0, cardCount);
  for (uint16_t i = 0; i < cardCount; ++i) EEPROM.put(start + i * sizeof(CardData), cards[i]);
  Serial.print("Database EEPROM tersimpan: ");
  Serial.print(cardCount);
  Serial.println(" kartu");
  return true;
#else
  size_t pos = 0;
  if (!buildDatabase(pos)) return false;
  File file = LittleFS.open(TEMP_FILE, "w");
  if (!file) return false;
  size_t written = file.write(dbBuffer, pos);
  file.flush();
  file.close();
  if (written != pos) { LittleFS.remove(TEMP_FILE); return false; }
  LittleFS.remove(BACKUP_FILE);
  bool hadOldFile = LittleFS.exists(CARD_FILE);
  if (hadOldFile && !LittleFS.rename(CARD_FILE, BACKUP_FILE)) { LittleFS.remove(TEMP_FILE); return false; }
  if (!LittleFS.rename(TEMP_FILE, CARD_FILE)) {
    if (hadOldFile) LittleFS.rename(BACKUP_FILE, CARD_FILE);
    return false;
  }
  LittleFS.remove(BACKUP_FILE);
  Serial.print("Database tersimpan: ");
  Serial.print(cardCount);
  Serial.println(" kartu");
  return true;
#endif
}

// =====================================================
// VALIDASI DAN LOAD FILE DATABASE
// =====================================================

#if defined(ARDUINO_ARCH_ESP32)
bool loadCardFile(const char* path) {

  File file = LittleFS.open(path, "r");

  if (!file) {
    return false;
  }

  size_t fileSize = file.size();

  if (
    fileSize < 9 ||
    fileSize > MAX_DB_BYTES
  ) {
    file.close();
    return false;
  }

  size_t readSize = file.read(
    dbBuffer,
    fileSize
  );

  file.close();

  if (readSize != fileSize) {
    return false;
  }

  // Header
  if (
    dbBuffer[0] != 0x52 ||
    dbBuffer[1] != 0x46 ||
    dbBuffer[2] != 0x01
  ) {
    return false;
  }

  size_t pos = 3;

  uint16_t count = dbBuffer[pos++];

  count |=
    ((uint16_t)dbBuffer[pos++]) << 8;

  if (count > MAX_CARDS) {
    return false;
  }

  for (uint16_t i = 0; i < count; i++) {

    if (pos >= fileSize - 4) {
      return false;
    }

    byte uidLen = dbBuffer[pos++];

    if (
      uidLen < 4 ||
      uidLen > MAX_UID ||
      pos + uidLen + 1 > fileSize - 4
    ) {
      return false;
    }

    tempCards[i].uidLen = uidLen;

    for (byte j = 0; j < uidLen; j++) {
      tempCards[i].uid[j] = dbBuffer[pos++];
    }

    byte nameLen = dbBuffer[pos++];

    if (
      nameLen == 0 ||
      nameLen > MAX_NAME ||
      pos + nameLen + 1 > fileSize - 4
    ) {
      return false;
    }

    for (byte j = 0; j < nameLen; j++) {

      byte ch = dbBuffer[pos++];

      if (ch == 0) return false;

      tempCards[i].name[j] = (char)ch;
    }

    tempCards[i].name[nameLen] = '\0';

    tempCards[i].state = dbBuffer[pos++];

    if (tempCards[i].state > 1) {
      return false;
    }

    // Periksa UID duplikat
    for (uint16_t k = 0; k < i; k++) {

      if (
        tempCards[k].uidLen == uidLen &&
        memcmp(
          tempCards[k].uid,
          tempCards[i].uid,
          uidLen
        ) == 0
      ) {
        return false;
      }
    }
  }

  // Pastikan posisi CRC tepat
  if (pos + 4 != fileSize) {
    return false;
  }

  uint32_t storedCRC = 0;

  for (byte i = 0; i < 4; i++) {

    storedCRC |=
      ((uint32_t)dbBuffer[pos++]) << (8 * i);

  }

  uint32_t calculatedCRC =
    calculateCRC(dbBuffer, fileSize - 4);

  if (storedCRC != calculatedCRC) {
    Serial.println("CRC database tidak cocok!");
    return false;
  }

  // Salin setelah seluruh validasi selesai
  memcpy(
    cards,
    tempCards,
    sizeof(CardData) * count
  );

  cardCount = count;

  return true;
}

#endif

// =====================================================
// LOAD DATABASE
// =====================================================

bool loadDatabase() {
#if defined(ARDUINO_ARCH_AVR)
  EEPROM.get(0, cardCount);
  if (cardCount > MAX_CARDS || sizeof(uint16_t) + (size_t)cardCount * sizeof(CardData) > EEPROM.length()) {
    cardCount = 0;
    return true;
  }
  for (uint16_t i = 0; i < cardCount; ++i) {
    EEPROM.get(sizeof(uint16_t) + i * sizeof(CardData), cards[i]);
    if (cards[i].uidLen < 4 || cards[i].uidLen > MAX_UID || cards[i].state > 1 || cards[i].name[MAX_NAME] != '\0') {
      cardCount = 0;
      return true;
    }
  }
  Serial.print("Database EEPROM dimuat: ");
  Serial.println(cardCount);
  return true;
#else
  Serial.println("Memuat database LittleFS...");
  if (loadCardFile(CARD_FILE)) return true;
  if (loadCardFile(BACKUP_FILE)) {
    if (LittleFS.exists(CARD_FILE)) LittleFS.remove(CARD_FILE);
    LittleFS.rename(BACKUP_FILE, CARD_FILE);
    return true;
  }
  if (!LittleFS.exists(CARD_FILE) && !LittleFS.exists(BACKUP_FILE)) { cardCount = 0; return true; }
  Serial.println("DATABASE RUSAK!");
  return false;
#endif
}
// =====================================================
// CSV ESCAPE
// =====================================================

String csvEscape(String value) {

  value.replace("\"", "\"\"");

  return "\"" + value + "\"";
}

// =====================================================
// INISIALISASI CSV
// =====================================================

bool initializeAttendanceFile() {
#if defined(ARDUINO_ARCH_AVR)
  return true;
#else
  if (LittleFS.exists(ATTENDANCE_FILE)) {
    return true;
  }

  File file = LittleFS.open(
    ATTENDANCE_FILE,
    "w"
  );

  if (!file) {
    return false;
  }

  file.println("Tanggal,Waktu,UID,Nama,Status");

  file.flush();

  bool success = file.getWriteError() == 0;

  file.close();

  return success;
#endif
}

// =====================================================
// SIMPAN RIWAYAT ABSENSI
// =====================================================

bool saveAttendanceCSV(
  String uid,
  String name,
  String status
) {
#if defined(ARDUINO_ARCH_AVR)
  Serial.print(uid); Serial.print("\t"); Serial.print(name); Serial.print("\t"); Serial.print(status); Serial.print("\t"); Serial.println(getTimeNow());
  return true;
#else
  if (!initializeAttendanceFile()) {
    Serial.println("Gagal membuat CSV!");
    return false;
  }

  File file = LittleFS.open(
    ATTENDANCE_FILE,
    "a"
  );

  if (!file) {
    Serial.println("Gagal membuka CSV!");
    return false;
  }

  String date;
  String timeStr;

  getDateTime(date, timeStr);

  String line =
    csvEscape(date) + "," +
    csvEscape(timeStr) + "," +
    csvEscape(uid) + "," +
    csvEscape(name) + "," +
    csvEscape(status);

  file.println(line);

  file.flush();

  bool success = file.getWriteError() == 0;

  file.close();

  if (!success) {
    Serial.println("Gagal menulis riwayat!");
  }

  return success;
#endif
}

// =====================================================
// PENDING UNKNOWN CARD
// =====================================================

void addPending(String uid) {
#if defined(ARDUINO_ARCH_AVR)
  Serial.print("Kartu asing: ");
  Serial.println(uid);
#else
  if (findPending(uid) >= 0) {
    return;
  }

  if (pendingCount >= MAX_PENDING) {

    for (byte i = 1; i < MAX_PENDING; i++) {
      pending[i - 1] = pending[i];
    }

    pendingCount--;
  }

  uid.toCharArray(
    pending[pendingCount].uid,
    sizeof(pending[pendingCount].uid)
  );

  pendingCount++;

  Serial.println("Kartu asing: " + uid);
#endif
}

// =====================================================
// LOG RAM
// =====================================================

void addLog(
  String name,
  String uid,
  String status
) {
#if defined(ARDUINO_ARCH_ESP32)
  if (logCount >= MAX_LOGS) {

    for (byte i = 1; i < MAX_LOGS; i++) {
      logs[i - 1] = logs[i];
    }

    logCount--;
  }

  LogData &entry = logs[logCount++];

  name.toCharArray(entry.name, sizeof(entry.name));
  uid.toCharArray(entry.uid, sizeof(entry.uid));
  status.toCharArray(entry.status, sizeof(entry.status));

  getTimeNow().toCharArray(
    entry.time,
    sizeof(entry.time)
  );
#else
  (void)name;
  (void)uid;
  (void)status;
#endif
}

// =====================================================
// ABSENSI CHECK-IN / CHECK-OUT
// =====================================================

void processAttendance(int index) {

  CardData &c = cards[index];

  byte oldState = c.state;

  // Toggle status
  c.state = !c.state;

  String status =
    c.state ? "CHECK-IN" : "CHECK-OUT";

  String uid =
    uidToString(c.uid, c.uidLen);

  // Simpan status terakhir
  if (!saveDatabase()) {

    c.state = oldState;

    lcdShow("STORAGE ERROR", "Absen gagal");

    return;
  }

  // Simpan riwayat CSV
  bool logSaved = saveAttendanceCSV(
    uid,
    String(c.name),
    status
  );

  if (!logSaved) {

    Serial.println(
      "PERINGATAN: Status tersimpan, tetapi CSV gagal!"
    );

    lcdShow("LOG ERROR", "Cek penyimpanan");

    return;
  }

  addLog(
    String(c.name),
    uid,
    status
  );

  Serial.println("====================");

  Serial.print("Nama: ");
  Serial.println(c.name);

  Serial.print("UID: ");
  Serial.println(uid);

  Serial.print("Status: ");
  Serial.println(status);

  Serial.print("Waktu: ");
  Serial.println(getTimeNow());

  Serial.println("====================");

  lcdShow(
    String(c.name),
    status
  );
}

// =====================================================
// JSON ESCAPE
// =====================================================

String jsonEscape(String value) {

  String out;

  for (size_t i = 0; i < value.length(); i++) {

    char c = value[i];

    if (c == '"' || c == '\\') {

      out += '\\';
      out += c;

    } else if (c == '\n') {

      out += "\\n";

    } else if (c == '\r') {

      out += "\\r";

    } else if ((byte)c >= 32) {

      out += c;

    }
  }

  return out;
}

// =====================================================
// WEB PAGE
// =====================================================
#if defined(ARDUINO_ARCH_ESP32)

const char WEB_PAGE[] PROGMEM = R"rawliteral(

<!DOCTYPE html>
<html lang="id">

<head>

<meta charset="UTF-8">

<meta name="viewport"
content="width=device-width,initial-scale=1">

<title>RFID Attendance</title>

<style>

*{box-sizing:border-box}

body{
  margin:0;
  font-family:Arial,sans-serif;
  background:#101827;
  color:#e5e7eb;
}

header{
  background:#17243a;
  padding:20px;
  border-bottom:1px solid #334155;
}

h2{margin:0}

main{
  max-width:1000px;
  margin:auto;
  padding:15px;
}

.grid{
  display:grid;
  grid-template-columns:
  repeat(auto-fit,minmax(180px,1fr));
  gap:12px;
}

.box{
  background:#1e293b;
  padding:16px;
  border-radius:12px;
  margin-bottom:15px;
}

.number{
  font-size:30px;
  font-weight:bold;
  color:#38bdf8;
}

h3{margin-top:0}

input{
  padding:12px;
  width:100%;
  border-radius:7px;
  border:1px solid #475569;
  background:#0f172a;
  color:white;
  margin:7px 0;
}

button{
  padding:10px 14px;
  border:0;
  border-radius:7px;
  cursor:pointer;
  color:white;
  background:#0284c7;
  margin:3px;
}

button:disabled{
  opacity:.5;
  cursor:not-allowed;
}

.danger{background:#dc2626}
.success{background:#16a34a}
.download{background:#15803d}

table{
  width:100%;
  border-collapse:collapse;
  font-size:13px;
}

td,th{
  padding:10px 7px;
  border-bottom:1px solid #334155;
  text-align:left;
}

th{color:#38bdf8}

.wrap{overflow-x:auto}

.small{
  font-size:12px;
  color:#94a3b8;
}

.tag{
  padding:4px 7px;
  border-radius:5px;
  background:#334155;
}

</style>

</head>

<body>

<header>

<h2>RFID ATTENDANCE SYSTEM</h2>

<p class="small">
ESP32 Web Management
</p>

</header>

<main>

<div class="grid">

<div class="box">
<div class="small">Kartu Terdaftar</div>
<div class="number" id="total">0</div>
</div>

<div class="box">
<div class="small">Kartu Belum Terdaftar</div>
<div class="number" id="unknown">0</div>
</div>

<div class="box">
<div class="small">Riwayat Absensi</div>
<div class="number" id="attendanceCount">0</div>
</div>

</div>

<div class="box">

<h3>Pendaftaran Kartu</h3>

<p class="small">
Tempelkan kartu baru ke RFID reader.
UID akan muncul otomatis di bawah.
</p>

<div class="wrap">

<table>

<thead>
<tr>
<th>UID</th>
<th>Aksi</th>
</tr>
</thead>

<tbody id="pending"></tbody>

</table>

</div>

<input
id="uid"
placeholder="UID kartu"
readonly
>

<input
id="name"
maxlength="20"
placeholder="Nama pemilik kartu"
>

<button
class="success"
onclick="registerCard()"
>
Daftarkan Kartu
</button>

</div>

<div class="box">

<h3>Database Kartu</h3>

<div class="wrap">

<table>

<thead>
<tr>
<th>Nama</th>
<th>UID</th>
<th>Status</th>
<th>Aksi</th>
</tr>
</thead>

<tbody id="cards"></tbody>

</table>

</div>

</div>

<div class="box">

<h3>Riwayat Absensi</h3>

<p class="small">
Riwayat lengkap tersedia melalui file CSV.
</p>

<button
class="download"
onclick="downloadCSV()"
>
Download Data Absensi CSV
</button>

<div class="wrap" style="margin-top:12px">

<table>

<thead>
<tr>
<th>Waktu</th>
<th>Nama</th>
<th>UID</th>
<th>Status</th>
</tr>
</thead>

<tbody id="logs"></tbody>

</table>

</div>

</div>

<div class="box">

<h3>Status Sistem</h3>

<div id="info" class="small">
Menghubungkan ke ESP32...
</div>

</div>

</main>

<script>

let selectedUID = "";

let refreshBusy = false;

async function refresh(){

  if(refreshBusy) return;

  refreshBusy = true;

  try{

    const response = await fetch('/api/status');

    if(!response.ok) throw new Error();

    const data = await response.json();

    document.getElementById('total').textContent =
      data.total;

    document.getElementById('unknown').textContent =
      data.pending.length;

    document.getElementById('attendanceCount').textContent =
      data.attendanceCount;

    let p = '';

    data.pending.forEach(uid=>{

      p += `<tr>
      <td>${safe(uid)}</td>
      <td>
      <button onclick="selectUID('${safe(uid)}')">
      Pilih
      </button>
      </td>
      </tr>`;

    });

    document.getElementById('pending').innerHTML =
      p || '<tr><td colspan="2">Tidak ada kartu asing</td></tr>';

    let c = '';

    data.cards.forEach(card=>{

      c += `<tr>

      <td>${safe(card.name)}</td>

      <td>${safe(card.uid)}</td>

      <td>
      <span class="tag">${safe(card.state)}</span>
      </td>

      <td>
      <button class="danger"
      onclick="deleteCard('${safe(card.uid)}')">
      Hapus
      </button>
      </td>

      </tr>`;

    });

    document.getElementById('cards').innerHTML =
      c || '<tr><td colspan="4">Database kosong</td></tr>';

    let l = '';

    data.logs.slice().reverse().forEach(log=>{

      l += `<tr>

      <td>${safe(log.time)}</td>

      <td>${safe(log.name)}</td>

      <td>${safe(log.uid)}</td>

      <td>${safe(log.status)}</td>

      </tr>`;

    });

    document.getElementById('logs').innerHTML =
      l || '<tr><td colspan="4">Belum ada absensi</td></tr>';

    document.getElementById('info').textContent =
      'ESP32 terhubung. Data diperbarui otomatis.';

  }catch(e){

    document.getElementById('info').textContent =
      'Koneksi ke ESP32 terputus.';

  }

  refreshBusy = false;

}

function safe(s){

  return String(s).replace(/[&<>"']/g, c => ({
    '&':'&amp;',
    '<':'&lt;',
    '>':'&gt;',
    '"':'&quot;',
    "'":'&#39;'
  })[c]);

}

function selectUID(uid){

  selectedUID = uid;

  document.getElementById('uid').value = uid;

  document.getElementById('name').focus();

}

async function registerCard(){

  const uid = selectedUID;

  const name =
    document.getElementById('name').value.trim();

  if(!uid || !name){

    alert('Pilih UID dan masukkan nama!');
    return;

  }

  const body = new URLSearchParams();

  body.append('uid',uid);
  body.append('name',name);

  try{

    const r = await fetch('/api/register',{

      method:'POST',

      headers:{
        'Content-Type':'application/x-www-form-urlencoded'
      },

      body:body

    });

    const result = await r.text();

    alert(result);

    if(r.ok){

      selectedUID = '';

      document.getElementById('uid').value = '';
      document.getElementById('name').value = '';

      refresh();

    }

  }catch(e){

    alert('Gagal menghubungi ESP32');

  }

}

async function deleteCard(uid){

  if(!confirm('Hapus kartu '+uid+'?')) return;

  const body = new URLSearchParams();

  body.append('uid',uid);

  try{

    const r = await fetch('/api/delete',{

      method:'POST',

      headers:{
        'Content-Type':'application/x-www-form-urlencoded'
      },

      body:body

    });

    alert(await r.text());

    refresh();

  }catch(e){

    alert('Koneksi gagal');

  }

}

function downloadCSV(){

  window.location.href = '/download';

}

refresh();

setInterval(refresh,2000);

</script>

</body>
</html>

)rawliteral";

// =====================================================
// API STATUS
// =====================================================

void handleStatus() {

  String json = "{";

  json += "\"total\":" + String(cardCount) + ",";

  json += "\"attendanceCount\":" +
    String(logCount) + ",";

  json += "\"pending\":[";

  for (byte i = 0; i < pendingCount; i++) {

    if (i) json += ",";

    json += "\"" +
      jsonEscape(pending[i].uid) + "\"";

  }

  json += "],\"cards\":[";

  for (uint16_t i = 0; i < cardCount; i++) {

    if (i) json += ",";

    json += "{";

    json += "\"uid\":\"" +
      uidToString(cards[i].uid, cards[i].uidLen) + "\",";

    json += "\"name\":\"" +
      jsonEscape(cards[i].name) + "\",";

    json += "\"state\":\"" +
      String(cards[i].state ? "CHECK-IN" : "CHECK-OUT") + "\"";

    json += "}";

  }

  json += "],\"logs\":[";

  for (byte i = 0; i < logCount; i++) {

    if (i) json += ",";

    json += "{";

    json += "\"uid\":\"" +
      jsonEscape(logs[i].uid) + "\",";

    json += "\"name\":\"" +
      jsonEscape(logs[i].name) + "\",";

    json += "\"status\":\"" +
      jsonEscape(logs[i].status) + "\",";

    json += "\"time\":\"" +
      jsonEscape(logs[i].time) + "\"";

    json += "}";

  }

  json += "]}";

  // IP tidak dimasukkan ke JSON
  server.send(
    200,
    "application/json",
    json
  );
}

// =====================================================
// API REGISTER
// =====================================================

void handleRegister() {

  if (
    !server.hasArg("uid") ||
    !server.hasArg("name")
  ) {

    server.send(
      400,
      "text/plain",
      "Data tidak lengkap"
    );

    return;
  }

  String uidString = server.arg("uid");
  String name = server.arg("name");

  uidString.trim();
  uidString.toUpperCase();
  name.trim();

  if (
    name.length() == 0 ||
    name.length() > MAX_NAME
  ) {

    server.send(
      400,
      "text/plain",
      "Nama harus 1-20 byte"
    );

    return;
  }

  // Pastikan UID memang berasal dari daftar pending
  if (findPending(uidString) < 0) {

    server.send(
      400,
      "text/plain",
      "UID tidak ada di daftar pending"
    );

    return;
  }

  if (cardCount >= MAX_CARDS) {

    server.send(
      507,
      "text/plain",
      "Kapasitas kartu penuh"
    );

    return;
  }

  byte uid[MAX_UID];
  byte uidLen = 0;

  if (!hexToUID(uidString, uid, uidLen)) {

    server.send(
      400,
      "text/plain",
      "UID tidak valid"
    );

    return;
  }

  if (findCard(uid, uidLen) >= 0) {

    server.send(
      409,
      "text/plain",
      "Kartu sudah terdaftar"
    );

    return;
  }

  CardData &c = cards[cardCount];

  c.uidLen = uidLen;

  memcpy(c.uid, uid, uidLen);

  name.toCharArray(
    c.name,
    sizeof(c.name)
  );

  c.state = 0;

  cardCount++;

  if (!saveDatabase()) {

    cardCount--;

    server.send(
      500,
      "text/plain",
      "Gagal menyimpan database"
    );

    return;
  }

  // Hapus dari daftar pending
  int index = findPending(uidString);

  if (index >= 0) {

    for (
      byte i = index + 1;
      i < pendingCount;
      i++
    ) {

      pending[i - 1] = pending[i];

    }

    pendingCount--;

  }

  Serial.println("Kartu berhasil didaftarkan: " + name);

  server.send(
    200,
    "text/plain",
    "Kartu berhasil didaftarkan!"
  );
}

// =====================================================
// API DELETE
// =====================================================

void handleDelete() {

  if (!server.hasArg("uid")) {

    server.send(
      400,
      "text/plain",
      "UID tidak tersedia"
    );

    return;
  }

  String uidString = server.arg("uid");

  uidString.toUpperCase();

  int index = -1;

  for (uint16_t i = 0; i < cardCount; i++) {

    if (
      uidToString(
        cards[i].uid,
        cards[i].uidLen
      ) == uidString
    ) {

      index = i;
      break;

    }

  }

  if (index < 0) {

    server.send(
      404,
      "text/plain",
      "Kartu tidak ditemukan"
    );

    return;
  }

  CardData backup = cards[index];

  for (
    uint16_t i = index + 1;
    i < cardCount;
    i++
  ) {

    cards[i - 1] = cards[i];

  }

  cardCount--;

  if (!saveDatabase()) {

    // Pulihkan data RAM
    for (
      int i = cardCount;
      i > index;
      i--
    ) {

      cards[i] = cards[i - 1];

    }

    cards[index] = backup;

    cardCount++;

    server.send(
      500,
      "text/plain",
      "Gagal menghapus database"
    );

    return;
  }

  server.send(
    200,
    "text/plain",
    "Kartu berhasil dihapus"
  );
}

// =====================================================
// DOWNLOAD CSV
// =====================================================

void handleDownload() {

  if (!LittleFS.exists(ATTENDANCE_FILE)) {

    server.send(
      404,
      "text/plain",
      "File absensi belum tersedia"
    );

    return;
  }

  File file = LittleFS.open(
    ATTENDANCE_FILE,
    "r"
  );

  if (!file) {

    server.send(
      500,
      "text/plain",
      "Gagal membuka file absensi"
    );

    return;
  }

  server.sendHeader(
    "Content-Disposition",
    "attachment; filename=absensi.csv"
  );

  server.sendHeader(
    "Cache-Control",
    "no-store"
  );

  server.streamFile(
    file,
    "text/csv"
  );

  file.close();

  Serial.println("File absensi diunduh.");
}

// =====================================================
// WEB SERVER
// =====================================================

void setupWebServer() {

  server.on("/", HTTP_GET, []() {

    server.send_P(
      200,
      "text/html",
      WEB_PAGE
    );

  });

  server.on(
    "/api/status",
    HTTP_GET,
    handleStatus
  );

  server.on(
    "/api/register",
    HTTP_POST,
    handleRegister
  );

  server.on(
    "/api/delete",
    HTTP_POST,
    handleDelete
  );

  server.on(
    "/download",
    HTTP_GET,
    handleDownload
  );

  server.onNotFound([]() {

    server.send(
      404,
      "text/plain",
      "404 Not Found"
    );

  });

  server.begin();

  webStarted = true;

  Serial.println("Webserver aktif.");
}

// =====================================================
#endif

// RFID SCANNER
// =====================================================

bool checkRFIDModule(bool showFailure) {
  rfid->PCD_Init();
  delay(5);

  byte version = 0x00;
  for (byte attempt = 0; attempt < 3; ++attempt) {
    version = rfid->PCD_ReadRegister(MFRC522::VersionReg);
    if (version != 0x00 && version != 0xFF) {
      rfidReady = true;
      Serial.print("Modul MFRC522 terdeteksi. Versi: 0x");
      Serial.println(version, HEX);
      return true;
    }
    delay(10);
  }

  rfidReady = false;
  if (showFailure) {
    Serial.println("Modul RFID tidak terdeteksi. Periksa kabel, pin, dan catu daya.");
    lcdShow("RFID NOT FOUND", "Cek kabel/pin");
  }
  return false;
}

bool webModeEnabled() {
#if defined(ARDUINO_ARCH_ESP32)
  return activeConfig.microcontroller == Microcontroller::Esp32Board && activeConfig.websiteEnabled;
#else
  return false;
#endif
}

bool serialConsoleEnabled() {
#if defined(ARDUINO_ARCH_ESP32)
  return !webModeEnabled() || WiFi.status() != WL_CONNECTED;
#else
  return true;
#endif
}
void printSerialHelp() {
  Serial.println("Perintah Serial:");
  Serial.println("  REG <UID> <NAMA>  - daftarkan kartu");
  Serial.println("  DEL <UID>         - hapus kartu");
  Serial.println("  LIST              - tampilkan kartu terdaftar");
}

void handleSerialCommand(String command) {
  command.trim();
  if (command.equalsIgnoreCase("LIST")) {
    Serial.print("Kartu terdaftar: "); Serial.println(cardCount);
    for (uint16_t i = 0; i < cardCount; ++i) {
      Serial.print(uidToString(cards[i].uid, cards[i].uidLen));
      Serial.print("\t"); Serial.print(cards[i].name); Serial.print("\t");
      Serial.println(cards[i].state ? "CHECK-IN" : "CHECK-OUT");
    }
    return;
  }
  if (command.length() >= 4 && command.substring(0, 4).equalsIgnoreCase("REG ")) {
    String args = command.substring(4);
    int separator = args.indexOf(' ');
    if (separator < 0) { Serial.println("Format: REG <UID> <NAMA>"); return; }
    String uidText = args.substring(0, separator);
    String name = args.substring(separator + 1);
    name.trim();
    if (name.length() == 0 || name.length() > MAX_NAME || cardCount >= MAX_CARDS) {
      Serial.println("Nama tidak valid atau kapasitas kartu penuh."); return;
    }
    byte uid[MAX_UID], uidLen = 0;
    if (!hexToUID(uidText, uid, uidLen) || findCard(uid, uidLen) >= 0) {
      Serial.println("UID tidak valid atau sudah terdaftar."); return;
    }
    CardData &card = cards[cardCount];
    memset(&card, 0, sizeof(card));
    card.uidLen = uidLen;
    memcpy(card.uid, uid, uidLen);
    name.toCharArray(card.name, sizeof(card.name));
    card.state = 0;
    ++cardCount;
    if (!saveDatabase()) { --cardCount; Serial.println("Gagal menyimpan kartu."); return; }
    Serial.println("Kartu berhasil didaftarkan.");
    return;
  }
  if (command.length() >= 4 && command.substring(0, 4).equalsIgnoreCase("DEL ")) {
    String uidText = command.substring(4);
    uidText.trim();
    int index = -1;
    for (uint16_t i = 0; i < cardCount; ++i)
      if (uidToString(cards[i].uid, cards[i].uidLen) == uidText) { index = i; break; }
    if (index < 0) { Serial.println("Kartu tidak ditemukan."); return; }
    CardData removed = cards[index];
    for (uint16_t i = index + 1; i < cardCount; ++i) cards[i - 1] = cards[i];
    --cardCount;
    if (!saveDatabase()) {
      for (int i = cardCount; i > index; --i) cards[i] = cards[i - 1];
      cards[index] = removed;
      ++cardCount;
      Serial.println("Gagal menghapus kartu.");
      return;
    }
    Serial.println("Kartu berhasil dihapus.");
    return;
  }
  printSerialHelp();
}

void pollSerialMonitor() {
  if (Serial.available()) handleSerialCommand(Serial.readStringUntil('\n'));
}
void scanRFID() {

  if (!rfidReady) return;

  if (!rfid->PICC_IsNewCardPresent()) {
    return;
  }

  if (!rfid->PICC_ReadCardSerial()) {
    return;
  }

  byte uidLen = rfid->uid.size;

  if (
    uidLen < 4 ||
    uidLen > MAX_UID
  ) {

    rfid->PICC_HaltA();
    rfid->PCD_StopCrypto1();

    return;
  }

  String uidString = uidToString(
    rfid->uid.uidByte,
    uidLen
  );

  // Anti pembacaan berulang
  if (
    uidString == lastUID &&
    millis() - lastScanTime < 2000
  ) {

    rfid->PICC_HaltA();
    rfid->PCD_StopCrypto1();

    return;
  }

  lastUID = uidString;
  lastScanTime = millis();

  Serial.println("RFID: " + uidString);

  int index = findCard(
    rfid->uid.uidByte,
    uidLen
  );

  if (index >= 0) {

    processAttendance(index);

  } else {

    addPending(uidString);

    lcdShow(
      "UNKNOWN CARD",
      uidString
    );

  }

  rfid->PICC_HaltA();
  rfid->PCD_StopCrypto1();
}

// =====================================================
// SETUP
// =====================================================

Config::Config()
  : microcontroller(
#if defined(ARDUINO_ARCH_AVR)
#if defined(ARDUINO_AVR_NANO)
      Microcontroller::ArduinoNano
#else
      Microcontroller::ArduinoUno
#endif
#else
      Microcontroller::Esp32Board
#endif
    ), wifiSsid(""), wifiPassword(""),
    startupLine1("RFID ABSENSI"), startupLine2("Memulai..."),
    readyLine1("ABSENSI RFID"), readyLine2("Tempelkan Kartu"),
    websiteEnabled(true), formatLittleFSOnFail(false),
#if defined(ARDUINO_ARCH_AVR)
    rfidSsPin(10), rfidRstPin(9), rfidSckPin(13), rfidMisoPin(12), rfidMosiPin(11),
    lcdSdaPin(0), lcdSclPin(0), lcdAddress(0x27)
#else
    rfidSsPin(5), rfidRstPin(27), rfidSckPin(18), rfidMisoPin(19), rfidMosiPin(23),
    lcdSdaPin(21), lcdSclPin(22), lcdAddress(0x27)
#endif
{}

void begin(const Config& config) {
  activeConfig = config;
  Serial.begin(115200);
  rfid = new MFRC522(activeConfig.rfidSsPin, activeConfig.rfidRstPin);
  lcd = new LiquidCrystal_I2C(activeConfig.lcdAddress, 16, 2);
#if defined(ARDUINO_ARCH_ESP32)
  Wire.begin(activeConfig.lcdSdaPin, activeConfig.lcdSclPin);
#else
  Wire.begin();
#endif
  lcd->init();
  lcd->backlight();
  lcdShow(activeConfig.startupLine1, activeConfig.startupLine2);

#if defined(ARDUINO_ARCH_ESP32)
  if (!LittleFS.begin(activeConfig.formatLittleFSOnFail)) {
    Serial.println("LittleFS gagal mount!");
    lcdShow("LITTLEFS ERROR", "Check partition");
    while (true) delay(1000);
  }
#else
  Serial.println("Mode Arduino: website dinonaktifkan; keluaran melalui Serial Monitor.");
#endif

  if (!loadDatabase()) {
    lcdShow("DATABASE ERROR", "Check storage");
    while (true) delay(1000);
  }
  if (!initializeAttendanceFile()) {
    Serial.println("Attendance log initialization failed!");
    while (true) delay(1000);
  }
  Serial.print("Database siap, kartu: ");
  Serial.println(cardCount);
  lcdShow("DATABASE LOADED", String(cardCount) + " kartu");
  delay(1000);

#if defined(ARDUINO_ARCH_ESP32)
  SPI.begin(activeConfig.rfidSckPin, activeConfig.rfidMisoPin,
            activeConfig.rfidMosiPin, activeConfig.rfidSsPin);
#else
  SPI.begin(); // Uno/Nano memakai pin SPI hardware: SCK 13, MISO 12, MOSI 11.
#endif
  checkRFIDModule(true);
  lastRfidProbe = millis();

#if defined(ARDUINO_ARCH_ESP32)
  if (activeConfig.microcontroller == Microcontroller::Esp32Board && activeConfig.websiteEnabled) {
    WiFi.mode(WIFI_STA);
    WiFi.begin(activeConfig.wifiSsid, activeConfig.wifiPassword);
    lcdShow("CONNECTING WIFI", "");
    unsigned long start = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - start < 20000) {
      delay(300);
      Serial.print(".");
    }
    if (WiFi.status() == WL_CONNECTED) {
      Serial.println();
      Serial.print("ESP32 IP: ");
      Serial.println(WiFi.localIP());
      configTime(GMT_OFFSET, DAYLIGHT_OFFSET, "pool.ntp.org", "time.google.com");
      setupWebServer();
      lcdShow("WIFI CONNECTED", "RFID READY");
    } else {
      Serial.println("WiFi connection failed; RFID tetap aktif.");
      lcdShow("WIFI FAILED", "RFID READY");
    }
  } else {
    Serial.println("Mode Serial Monitor aktif.");
  }
#endif

  delay(1000);
  if (rfidReady) lcdShow(activeConfig.readyLine1, activeConfig.readyLine2);
  else lcdShow("RFID NOT FOUND", "Cek kabel/pin");
  Serial.println(rfidReady ? "RFID READY" : "RFID WAITING FOR MODULE");
  if (serialConsoleEnabled()) printSerialHelp();
}
// =====================================================
// LOOP
// =====================================================

void loop() {
#if defined(ARDUINO_ARCH_ESP32)
  if (activeConfig.microcontroller == Microcontroller::Esp32Board && activeConfig.websiteEnabled) {
    if (WiFi.status() == WL_CONNECTED) {
      if (!webStarted) {
        Serial.print("WiFi tersambung kembali. IP: ");
        Serial.println(WiFi.localIP());
        configTime(GMT_OFFSET, DAYLIGHT_OFFSET, "pool.ntp.org", "time.google.com");
        setupWebServer();
      }
      server.handleClient();
    }
    if (millis() - lastWiFiCheck >= 10000) {
      lastWiFiCheck = millis();
      if (WiFi.status() != WL_CONNECTED) WiFi.reconnect();
    }
  }
#endif
  if (!rfidReady && millis() - lastRfidProbe >= 3000) {
    lastRfidProbe = millis();
    if (checkRFIDModule(false)) {
      Serial.println("RFID siap digunakan.");
      lcdShow(activeConfig.readyLine1, activeConfig.readyLine2);
    }
  }
  if (serialConsoleEnabled()) pollSerialMonitor();
  if (rfidReady) scanRFID();
}
}

