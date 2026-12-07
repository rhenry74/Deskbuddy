#pragma once

#include "DeskBuddyFeatures.hpp"
#include <stddef.h>

constexpr size_t sdWifiProfileLimit = DESKBUDDY_WIFI_PROFILES ? 5 : 1;
constexpr size_t sdWifiProfileLabelMax = 24;

struct SdWifiProfiles {
  char labels[sdWifiProfileLimit][sdWifiProfileLabelMax + 1] = {};
  size_t count = 0;
  size_t selected = 0;
  char ssid[33] = {};
  char password[65] = {};
};

// Tokenizes a mutable, null-terminated INI buffer. Keeps only the selected credentials.
bool parseSdWifiProfiles(char *contents, const char *preferred, SdWifiProfiles &profiles);
