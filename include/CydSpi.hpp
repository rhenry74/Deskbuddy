#pragma once

#include <SPI.h>

enum class CydSpiDevice { Touch, Sd };
constexpr int CYD_SD_CS = 5;
constexpr uint32_t CYD_SD_CLOCK_HZ = 4000000;

// The touchscreen and SD slot use the same controller on different pins.
class CydSpiLock {
 public:
  explicit CydSpiLock(CydSpiDevice device, TickType_t wait = portMAX_DELAY);
  ~CydSpiLock();
  CydSpiLock(const CydSpiLock &) = delete;
  CydSpiLock &operator=(const CydSpiLock &) = delete;
  explicit operator bool() const { return locked; }
  SPIClass &bus();

 private:
  bool locked;
};

bool mountCydSdCard(CydSpiLock &card);
