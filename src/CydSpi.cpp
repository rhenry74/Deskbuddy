#include "CydSpi.hpp"

#include <SD.h>

namespace {
SPIClass sharedSpi(VSPI);
StaticSemaphore_t mutexStorage;
CydSpiDevice selectedDevice;
bool started = false;

SemaphoreHandle_t busMutex() {
  static SemaphoreHandle_t mutex = xSemaphoreCreateMutexStatic(&mutexStorage);
  return mutex;
}
}  // namespace

CydSpiLock::CydSpiLock(CydSpiDevice device, TickType_t wait)
    : locked(xSemaphoreTake(busMutex(), wait) == pdTRUE) {
  if (!locked) return;
  if (started && selectedDevice == device) return;
  if (started) sharedSpi.end();

  if (device == CydSpiDevice::Sd) sharedSpi.begin(18, 19, 23, CYD_SD_CS);
  else sharedSpi.begin(25, 39, 32);
  selectedDevice = device;
  started = true;
}

CydSpiLock::~CydSpiLock() {
  if (locked) xSemaphoreGive(busMutex());
}

SPIClass &CydSpiLock::bus() {
  return sharedSpi;
}

bool mountCydSdCard(CydSpiLock &card) {
  return SD.begin(CYD_SD_CS, card.bus(), CYD_SD_CLOCK_HZ, "/sd", 1);
}
