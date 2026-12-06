#include <Arduino.h>
#include <SD.h>
#include <Update.h>
#include <esp_app_format.h>
#include <esp_ota_ops.h>

#include "CydSdFirmware.hpp"
#include "CydSpi.hpp"

bool isSdFirmwarePath(const String &path) {
  const size_t length = path.length();
  return length > 4 && strcasecmp(path.c_str() + length - 4, ".bin") == 0;
}

const char *installSdFirmware(const String &path, SdFirmwareProgress progress) {
  if (!isSdFirmwarePath(path)) return "Choose an ESP32 firmware .bin file";
  CydSpiLock card(CydSpiDevice::Sd);
  if (!mountCydSdCard(card)) return "SD card unavailable";
  File file = SD.open(path, FILE_READ);
  if (!file || file.isDirectory()) return "Firmware file unavailable";

  const size_t length = file.size();
  const esp_partition_t *partition = esp_ota_get_next_update_partition(nullptr);
  if (!partition || length > partition->size) return "Firmware exceeds the OTA slot";

  esp_image_header_t image;
  uint32_t appMagic = 0;
  if (file.read(reinterpret_cast<uint8_t *>(&image), sizeof(image)) != sizeof(image) ||
      image.magic != ESP_IMAGE_HEADER_MAGIC || image.chip_id != ESP_CHIP_ID_ESP32 ||
      !file.seek(sizeof(image) + sizeof(esp_image_segment_header_t)) ||
      file.read(reinterpret_cast<uint8_t *>(&appMagic), sizeof(appMagic)) != sizeof(appMagic) ||
      appMagic != ESP_APP_DESC_MAGIC_WORD || !file.seek(0)) {
    return "Invalid ESP32 app image";
  }
  if (!Update.begin(length, U_FLASH)) return Update.errorString();

  unsigned lastPercent = 0;
  progress(SdFirmwareStage::Writing, lastPercent);
  uint8_t chunk[1024];
  for (size_t offset = 0; offset < length;) {
    const size_t count = std::min(sizeof(chunk), length - offset);
    if (file.read(chunk, count) != count) {
      Update.abort();
      return "Firmware read failed";
    }
    if (Update.write(chunk, count) != count) {
      if (!Update.hasError()) Update.abort();
      return Update.errorString();
    }
    offset += count;
    const unsigned percent = Update.progress() * 100 / length;
    if (percent != lastPercent) {
      progress(SdFirmwareStage::Writing, percent);
      lastPercent = percent;
    }
    delay(1);
  }

  progress(SdFirmwareStage::Verifying, 100);
  if (!Update.end()) return Update.errorString();
  progress(SdFirmwareStage::Restarting, 100);
  return nullptr;
}
