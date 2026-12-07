#include "SdWifiProfiles.hpp"

#include <ctype.h>
#include <string.h>
#include <strings.h>

namespace {
char *trim(char *text) {
  while (isspace(static_cast<unsigned char>(*text))) ++text;
  char *end = text + strlen(text);
  while (end > text && isspace(static_cast<unsigned char>(end[-1]))) --end;
  *end = '\0';
  return text;
}

const char *profileLabel(char *line) {
  const size_t length = strlen(line);
  if (length < sizeof("[wifi]") - 1 || line[length - 1] != ']') return nullptr;
  line[length - 1] = '\0';
  ++line;
  if (strcasecmp(line, "wifi") == 0) return "Default";
#if DESKBUDDY_WIFI_PROFILES
  if (strncasecmp(line, "wifi", 4) != 0 || !isspace(static_cast<unsigned char>(line[4]))) return nullptr;
  const char *label = trim(line + 5);
  return *label && strlen(label) <= sdWifiProfileLabelMax ? label : nullptr;
#else
  return nullptr;
#endif
}
}

bool parseSdWifiProfiles(char *contents, const char *preferred, SdWifiProfiles &profiles) {
  profiles = SdWifiProfiles{};
  if (strncmp(contents, "\xEF\xBB\xBF", 3) == 0) contents += 3;
  const char *label = nullptr;
  const char *ssid = nullptr;
  const char *pass = nullptr;

  auto finishProfile = [&]() {
    if (!label || !ssid || !*ssid || strlen(ssid) >= sizeof(profiles.ssid) || !pass ||
        profiles.count == sdWifiProfileLimit) return;
    const size_t length = strlen(pass);
    if (length != 0 && (length < 8 || length > 63) &&
        (length != 64 || strspn(pass, "0123456789abcdefABCDEF") != 64)) return;
#if DESKBUDDY_WIFI_PROFILES
    for (size_t i = 0; i < profiles.count; ++i) {
      if (strcasecmp(profiles.labels[i], label) == 0) return;
    }

    strcpy(profiles.labels[profiles.count], label);
    if (profiles.count == 0 || (preferred && strcasecmp(label, preferred) == 0)) {
      profiles.selected = profiles.count;
      strcpy(profiles.ssid, ssid);
      strcpy(profiles.password, pass);
    }
    ++profiles.count;
#else
    strcpy(profiles.ssid, ssid);
    strcpy(profiles.password, pass);
    profiles.count = 1;
#endif
  };

  char *next = nullptr;
  for (char *raw = strtok_r(contents, "\n", &next); raw; raw = strtok_r(nullptr, "\n", &next)) {
    char *line = trim(raw);
    if (!*line || *line == '#' || *line == ';') continue;
    if (*line == '[') {
      finishProfile();
      label = profileLabel(line);
      ssid = pass = nullptr;
    } else if (label) {
      char *equals = strchr(line, '=');
      if (!equals) continue;
      *equals = '\0';
      char *key = trim(line);
      char *value = trim(equals + 1);
      const size_t length = strlen(value);
      if (length >= 2 && value[0] == '"' && value[length - 1] == '"') {
        value[length - 1] = '\0';
        ++value;
      }
      if (strcasecmp(key, "ssid") == 0) ssid = value;
      if (strcasecmp(key, "password") == 0) pass = value;
    }
  }
  finishProfile();
  return profiles.count != 0;
}
