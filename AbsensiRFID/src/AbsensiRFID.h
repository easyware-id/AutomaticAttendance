#pragma once

#include <stdint.h>

namespace AbsensiRFID {

enum class Microcontroller {
  Esp32Board,
  ArduinoUno,
  ArduinoNano
};

struct Config {
  Microcontroller microcontroller;
  const char* wifiSsid;
  const char* wifiPassword;
  const char* startupLine1;
  const char* startupLine2;
  const char* readyLine1;
  const char* readyLine2;
  bool websiteEnabled;
  bool formatLittleFSOnFail;
  uint8_t rfidSsPin;
  uint8_t rfidRstPin;
  uint8_t rfidSckPin;
  uint8_t rfidMisoPin;
  uint8_t rfidMosiPin;
  uint8_t lcdSdaPin;
  uint8_t lcdSclPin;
  uint8_t lcdAddress;

  Config();
};

// Panggil sekali dari setup() dan terus-menerus dari loop().
void begin(const Config& config);
void loop();

} // namespace AbsensiRFID
