#pragma once

#include <WString.h>

enum class SdFirmwareStage { Writing, Verifying, Restarting };
using SdFirmwareProgress = void (*)(SdFirmwareStage stage, unsigned percent);

bool isSdFirmwarePath(const String &path);
// A null result means the image was verified and selected for the next boot.
const char *installSdFirmware(const String &path, SdFirmwareProgress progress);
