#pragma once

#include "CydSdFirmware.hpp"

class WebServer;

void setupSdWeb(WebServer &server, bool (*cardBusy)(), SdFirmwareProgress progress);
void cleanUpSdUpload();
