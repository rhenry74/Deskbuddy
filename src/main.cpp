// Deskbuddy V.8
// Nav: Home / Weather / Notes / Status
// Full version
// - KP dots replaced with Low / Medium / High / Extreme text
// - KP level text uses same small font as wind direction and stays inside the box
// - Wind + direction added to Weather page
// - Wind direction uses Accent color
// - Weather sun event field automatically shows Sunrise or Sunset, whichever is next
// - Uptime added to Status page

#include "DeskBuddyFeatures.hpp"

#include <WiFi.h>
#ifdef DESKBUDDY_WIFI_TASK_CORE
#include <esp_wifi.h>
#endif
#include <Update.h>
#if DESKBUDDY_WEATHER_FEEDS || DESKBUDDY_HOME_ASSISTANT
#include <HTTPClient.h>
#endif
#if DESKBUDDY_WEATHER_FEEDS
#include <WiFiClientSecure.h>
#include <esp_heap_caps.h>
#include <mbedtls/ssl.h>
#endif
#if DESKBUDDY_BLUETOOTH
#include "BluetoothAudio.hpp"
#endif
#if DESKBUDDY_SD_WAV
#include "CydMusic.hpp"
#endif
#include "CydSdFirmware.hpp"
#include "CydSdWeb.hpp"
#include "CydSpi.hpp"
#include "SdWifiProfiles.hpp"
#include "LGFX_config.hpp"
#if DESKBUDDY_WAV_EQ
#include "CydEqualizer.hpp"
#endif
#if DESKBUDDY_NWS_ALERTS
#include "NwsAlerts.hpp"
#endif
#include "secrets.h"
#include <time.h>
#if DESKBUDDY_FORECAST || DESKBUDDY_SUN_TIMES || DESKBUDDY_HOME_ASSISTANT
#include <ArduinoJson.h>
#endif
#include <WebServer.h>
#include <Preferences.h>
#include <SD.h>
#include <SPI.h>
#include <XPT2046_Touchscreen.h>
#include <math.h>

// =========================================================
// DISPLAY / TOUCH
// =========================================================
LGFX tft;

const bool INV = false;

#define TOUCH_CS  33
#define TOUCH_IRQ 36

XPT2046_Touchscreen ts(TOUCH_CS);

static const int TOUCH_X_MIN = 562;
static const int TOUCH_X_MAX = 3604;
static const int TOUCH_Y_MIN = 544;
static const int TOUCH_Y_MAX = 3720;

static const bool TOUCH_SWAP_XY = false;
static const bool TOUCH_FLIP_X  = false;
static const bool TOUCH_FLIP_Y  = false;

// =========================================================
// WEB / STORAGE
// =========================================================
WebServer server(80);
Preferences prefs;
static SdWifiProfiles sdWifiProfiles;
#if DESKBUDDY_BLUETOOTH
static String bluetoothSpeakerName;
#endif

class SettingsPageResponse {
 public:
  SettingsPageResponse() {
    buffer.reserve(chunkSize);
    server.setContentLength(CONTENT_LENGTH_UNKNOWN);
    server.send(200, "text/html; charset=utf-8", "");
  }

  void operator+=(const String &text) { append(text.c_str(), text.length()); }
  void operator+=(const char *text) { append(text, strlen(text)); }

  void finish() {
    flush();
    server.sendContent("", 0);
  }

 private:
  static constexpr size_t chunkSize = 2048;
  String buffer;

  void append(const char *text, size_t length) {
    if (buffer.length() + length > chunkSize) flush();
    if (length >= chunkSize) server.sendContent(text, length);
    else buffer.concat(text, length);
  }

  void flush() {
    if (buffer.isEmpty()) return;
    server.sendContent(buffer);
    buffer.remove(0);
  }
};

// =========================================================
// LOCATION
// =========================================================
float LAT = DEFAULT_LAT;
float LNG = DEFAULT_LNG;
String locationName = DEFAULT_LOCATION;

// =========================================================
// THEME
// =========================================================
uint16_t COL_BG        = 0xE75E;
uint16_t COL_PANEL     = 0xCEFD;
uint16_t COL_PANEL_ALT = 0xC73C;
uint16_t COL_STROKE    = 0x9E19;
uint16_t COL_TEXT      = 0x1082;
uint16_t COL_DIM       = 0x6B4D;
uint16_t COL_ACCENT    = 0x2914;

const uint16_t COL_GREEN  = 0xF81F;
const uint16_t COL_YELLOW = 0xF800;
const uint16_t COL_RED    = 0xFFE0;
const uint16_t COL_BLUE   = 0x03FF;

String textColorKey = "standard";
String unitKey = "metric"; // metric = C/mm, imperial = F/in
String regionFormatKey = "europe"; // europe = 24h + dd.mm.yyyy, us = 12h + mm/dd/yyyy
String timezoneKey = "europe_central";

// =========================================================
// LAYOUT
// =========================================================
const int SCREEN_W = 240;
const int SCREEN_H = 320;
const int TOPBAR_H = 34;
const int NAV_H    = 44;

const int HOME_GRID_Y1 = 120;
const int HOME_GRID_Y2 = 198;
const int HOME_WIDGET_H = 70;

const int HOME_TIMER_X = 124;
const int HOME_TIMER_Y = HOME_GRID_Y1;
const int HOME_TIMER_W = 108;
const int HOME_TIMER_H = HOME_WIDGET_H;
const int TIMER_MENU_X = 20;
const int TIMER_MENU_Y = 68;
const int TIMER_MENU_W = 200;
const int TIMER_MENU_H = 194;
const int TIMER_DONE_X = 26;
const int TIMER_DONE_Y = 92;
const int TIMER_DONE_W = 188;
const int TIMER_DONE_H = 108;
const int PAGE_ROW1_Y = 42;
const int PAGE_ROW2_Y = 120;
const int PAGE_ROW3_Y = 198;
const int PAGE_WIDGET_H = HOME_WIDGET_H;

const uint32_t NTP_MIN_EPOCH = 1700000000UL;

// =========================================================
// NOTES
// =========================================================
#if DESKBUDDY_NOTES
String notesText = "No notes yet.";
bool notesDirty = true;
#endif
String buddyNickname = "";

enum HomeWidgetType {
  HOME_WIDGET_WEEK = 0,
  HOME_WIDGET_TIMER,
#if DESKBUDDY_FORECAST
  HOME_WIDGET_RAIN,
  HOME_WIDGET_OUTDOOR,
  HOME_WIDGET_UV,
  HOME_WIDGET_WIND,
#endif
#if DESKBUDDY_KP_INDEX
  HOME_WIDGET_KP,
#endif
#if DESKBUDDY_SUN_TIMES
  HOME_WIDGET_SUN,
#endif
  HOME_WIDGET_HYDRATION,
#if DESKBUDDY_HABITS
  HOME_WIDGET_HABITS,
#endif

#if DESKBUDDY_HOME_ASSISTANT
  HOME_WIDGET_HA1,
  HOME_WIDGET_HA2,
  HOME_WIDGET_HA3,
  HOME_WIDGET_HA4,
#endif

  HOME_WIDGET_COUNTDOWN,
#if DESKBUDDY_NOTES
  HOME_WIDGET_QUICK_NOTE,
#endif
#if DESKBUDDY_SD_WAV
  HOME_WIDGET_CURRENT_TRACK,
#endif
};

constexpr HomeWidgetType defaultHomeWidgets[] = {
  HOME_WIDGET_WEEK, HOME_WIDGET_TIMER,
#if DESKBUDDY_FORECAST
  HOME_WIDGET_RAIN, HOME_WIDGET_OUTDOOR
#else
  HOME_WIDGET_COUNTDOWN,
#if DESKBUDDY_NOTES
  HOME_WIDGET_QUICK_NOTE,
#else
  HOME_WIDGET_HYDRATION,
#endif
#endif
};
constexpr int HOME_SLOT_COUNT = sizeof(defaultHomeWidgets) / sizeof(defaultHomeWidgets[0]);
HomeWidgetType homeWidgetSlots[HOME_SLOT_COUNT] = {
  defaultHomeWidgets[0], defaultHomeWidgets[1], defaultHomeWidgets[2], defaultHomeWidgets[3]
};

String cacheHomeSlots[HOME_SLOT_COUNT];

// =========================================================
// STATE
// =========================================================
enum Page {
  PAGE_HOME = 0,
#if DESKBUDDY_WEATHER_METRICS
  PAGE_WEATHER = 1,
#endif
#if DESKBUDDY_NOTES
  PAGE_NOTES = 2,
#endif
  PAGE_STATUS = 3,
#if DESKBUDDY_HABITS
  PAGE_HABITS = 4,
#endif
#if DESKBUDDY_HOME_ASSISTANT
  PAGE_HA = 5,
#endif
#if DESKBUDDY_SD_WAV
  PAGE_AUDIO = 6,
#endif
  PAGE_SD_FIRMWARE = 7,
#if DESKBUDDY_NWS_ALERTS
  PAGE_WEATHER_ALERTS = 8,
#endif
#if DESKBUDDY_WAV_EQ
  PAGE_EQ = 9,
#endif
#if DESKBUDDY_WIFI_PROFILES
  PAGE_WIFI_PROFILES = 10,
#endif
};

constexpr struct {
  Page page;
  const char *label;
} navTabs[] = {
  {PAGE_HOME, "Home"},
#if DESKBUDDY_HABITS
  {PAGE_HABITS, "Habits"},
#endif
#if DESKBUDDY_HOME_ASSISTANT
  {PAGE_HA, "HA"},
#endif
#if DESKBUDDY_WEATHER_METRICS
  {PAGE_WEATHER, "Wthr"},
#elif DESKBUDDY_NWS_ALERTS
  {PAGE_WEATHER_ALERTS, "Alerts"},
#endif
#if DESKBUDDY_NOTES
  {PAGE_NOTES, "Notes"},
#endif
#if DESKBUDDY_SD_WAV
  {PAGE_AUDIO, "Audio"},
#endif
#if DESKBUDDY_WAV_EQ
  {PAGE_EQ, "EQ"},
#endif
};
constexpr int NAV_COUNT = sizeof(navTabs) / sizeof(navTabs[0]);

Page currentPage = PAGE_HOME;
Page lastDrawnPage = (Page)-1;

#if DESKBUDDY_NWS_ALERTS
static String weatherAlertText;
static unsigned long lastNwsCheckMs = 0;
#if DESKBUDDY_BLUETOOTH
static bool weatherAlertNeedsChime = false;
#endif
#endif

unsigned long lastClockTick = 0;
unsigned long lastDataTick  = 0;

const unsigned long CLOCK_TICK_MS = 1000;
const unsigned long DATA_TICK_MS  = 30UL * 1000UL;

bool pageDirty = true;
bool dataDirty = true;

// cache
String cacheClock = "";
String cacheClockDetails = "";
String cacheTemp = "";
String cacheFocusTimer = "";
String cacheTimerMenu = "";
String cacheTimerDone = "";
String cacheTimerDoneCountdown = "";
String cacheTimerDoneFlash = "";

String lastWifiText = "";
String lastSignalText = "";
String lastIpText = "";
String lastUptimeText = "";
#if DESKBUDDY_NOTES
String lastNotesText = "";
#endif
String lastNetworkToggleText = "";

const char* homeWidgetKey(HomeWidgetType type) {
  switch (type) {
    case HOME_WIDGET_WEEK:       return "week";
    case HOME_WIDGET_TIMER:      return "timer";
#if DESKBUDDY_FORECAST
    case HOME_WIDGET_RAIN:       return "rain";
    case HOME_WIDGET_OUTDOOR:    return "outdoor";
    case HOME_WIDGET_UV:         return "uv";
    case HOME_WIDGET_WIND:       return "wind";
#endif
#if DESKBUDDY_KP_INDEX
    case HOME_WIDGET_KP:         return "kp";
#endif
#if DESKBUDDY_SUN_TIMES
    case HOME_WIDGET_SUN:        return "sun";
#endif
    case HOME_WIDGET_HYDRATION:  return "hydration";
#if DESKBUDDY_HABITS
    case HOME_WIDGET_HABITS:     return "habits";
#endif

#if DESKBUDDY_HOME_ASSISTANT
    case HOME_WIDGET_HA1:        return "ha1";
    case HOME_WIDGET_HA2:        return "ha2";
    case HOME_WIDGET_HA3:        return "ha3";
    case HOME_WIDGET_HA4:        return "ha4";
#endif

    case HOME_WIDGET_COUNTDOWN:  return "countdown";
#if DESKBUDDY_NOTES
    case HOME_WIDGET_QUICK_NOTE: return "quicknote";
#endif
#if DESKBUDDY_SD_WAV
    case HOME_WIDGET_CURRENT_TRACK: return "current-track";
#endif
    default:                     return "week";
  }
}

const char* homeWidgetLabel(HomeWidgetType type) {
  switch (type) {
    case HOME_WIDGET_WEEK:       return "Week";
    case HOME_WIDGET_TIMER:      return "Timer";
#if DESKBUDDY_FORECAST
    case HOME_WIDGET_RAIN:       return "Rain";
    case HOME_WIDGET_OUTDOOR:    return "Outdoor";
    case HOME_WIDGET_UV:         return "UV index";
    case HOME_WIDGET_WIND:       return "Wind";
#endif
#if DESKBUDDY_KP_INDEX
    case HOME_WIDGET_KP:         return "KP index";
#endif
#if DESKBUDDY_SUN_TIMES
    case HOME_WIDGET_SUN:        return "Sun event";
#endif
    case HOME_WIDGET_HYDRATION:  return "Hydration";
#if DESKBUDDY_HABITS
    case HOME_WIDGET_HABITS:     return "Habits";
#endif

#if DESKBUDDY_HOME_ASSISTANT
    case HOME_WIDGET_HA1:        return "HA Sensor 1";
    case HOME_WIDGET_HA2:        return "HA Sensor 2";
    case HOME_WIDGET_HA3:        return "HA Sensor 3";
    case HOME_WIDGET_HA4:        return "HA Sensor 4";
#endif

    case HOME_WIDGET_COUNTDOWN:  return "Countdown";
#if DESKBUDDY_NOTES
    case HOME_WIDGET_QUICK_NOTE: return "Quick Note";
#endif
#if DESKBUDDY_SD_WAV
    case HOME_WIDGET_CURRENT_TRACK: return "Current track";
#endif
    default:                     return "Week";
  }
}

HomeWidgetType homeWidgetFromKey(const String& key, HomeWidgetType fallback) {
  if (key == "week")       return HOME_WIDGET_WEEK;
  if (key == "timer")      return HOME_WIDGET_TIMER;
#if DESKBUDDY_FORECAST
  if (key == "rain")       return HOME_WIDGET_RAIN;
  if (key == "outdoor")    return HOME_WIDGET_OUTDOOR;
  if (key == "uv")         return HOME_WIDGET_UV;
  if (key == "wind")       return HOME_WIDGET_WIND;
#endif
#if DESKBUDDY_KP_INDEX
  if (key == "kp")         return HOME_WIDGET_KP;
#endif
#if DESKBUDDY_SUN_TIMES
  if (key == "sun")        return HOME_WIDGET_SUN;
#endif
  if (key == "hydration")  return HOME_WIDGET_HYDRATION;
#if DESKBUDDY_HABITS
  if (key == "habits")     return HOME_WIDGET_HABITS;
#endif

#if DESKBUDDY_HOME_ASSISTANT
  if (key == "ha1")        return HOME_WIDGET_HA1;
  if (key == "ha2")        return HOME_WIDGET_HA2;
  if (key == "ha3")        return HOME_WIDGET_HA3;
  if (key == "ha4")        return HOME_WIDGET_HA4;
#endif

  if (key == "countdown")  return HOME_WIDGET_COUNTDOWN;
#if DESKBUDDY_NOTES
  if (key == "quicknote")  return HOME_WIDGET_QUICK_NOTE;
#endif
#if DESKBUDDY_SD_WAV
  if (key == "current-track") return HOME_WIDGET_CURRENT_TRACK;
#endif
  return fallback;
}

const char* homeSlotLabel(int slot) {
  switch (slot) {
    case 0: return "Top left";
    case 1: return "Top right";
    case 2: return "Bottom left";
    case 3: return "Bottom right";
    default: return "Slot";
  }
}

const char* timezonePosixByKey(const String& key) {
  if (key == "utc") return "UTC0";
  if (key == "atlantic_azores") return "AZOT1AZOST,M3.5.0/0,M10.5.0/1";
  if (key == "europe_west") return "WET0WEST,M3.5.0/1,M10.5.0";
  if (key == "uk") return "GMT0BST,M3.5.0/1,M10.5.0";
  if (key == "europe_central") return "CET-1CEST,M3.5.0/2,M10.5.0/3";
  if (key == "europe_east") return "EET-2EEST,M3.5.0/3,M10.5.0/4";
  if (key == "africa_south") return "SAST-2";
  if (key == "middle_east_gulf") return "GST-4";
  if (key == "india") return "IST-5:30";
  if (key == "thailand") return "ICT-7";
  if (key == "china") return "CST-8";
  if (key == "us_eastern") return "EST5EDT,M3.2.0/2,M11.1.0/2";
  if (key == "us_central") return "CST6CDT,M3.2.0/2,M11.1.0/2";
  if (key == "us_mountain") return "MST7MDT,M3.2.0/2,M11.1.0/2";
  if (key == "us_arizona") return "MST7";
  if (key == "us_pacific") return "PST8PDT,M3.2.0/2,M11.1.0/2";
  if (key == "alaska") return "AKST9AKDT,M3.2.0/2,M11.1.0/2";
  if (key == "hawaii") return "HST10";
  if (key == "canada_atlantic") return "AST4ADT,M3.2.0/2,M11.1.0/2";
  if (key == "brazil_east") return "BRT3";
  if (key == "argentina") return "ART3";
  if (key == "asia_tokyo") return "JST-9";
  if (key == "korea") return "KST-9";
  if (key == "australia_perth") return "AWST-8";
  if (key == "australia_darwin") return "ACST-9:30";
  if (key == "australia_sydney") return "AEST-10AEDT,M10.1.0,M4.1.0/3";
  if (key == "new_zealand") return "NZST-12NZDT,M9.5.0/2,M4.1.0/3";
  return "CET-1CEST,M3.5.0/2,M10.5.0/3";
}

const char* timezoneLabelByKey(const String& key) {
  if (key == "utc") return "UTC";
  if (key == "atlantic_azores") return "Azores";
  if (key == "europe_west") return "Western Europe";
  if (key == "uk") return "United Kingdom";
  if (key == "europe_central") return "Central Europe";
  if (key == "europe_east") return "Eastern Europe";
  if (key == "africa_south") return "South Africa";
  if (key == "middle_east_gulf") return "Gulf / UAE";
  if (key == "india") return "India";
  if (key == "thailand") return "Thailand / ICT";
  if (key == "china") return "China";
  if (key == "us_eastern") return "US Eastern";
  if (key == "us_central") return "US Central";
  if (key == "us_mountain") return "US Mountain";
  if (key == "us_arizona") return "US Arizona";
  if (key == "us_pacific") return "US Pacific";
  if (key == "alaska") return "Alaska";
  if (key == "hawaii") return "Hawaii";
  if (key == "canada_atlantic") return "Canada Atlantic";
  if (key == "brazil_east") return "Brazil East";
  if (key == "argentina") return "Argentina";
  if (key == "asia_tokyo") return "Japan";
  if (key == "korea") return "South Korea";
  if (key == "australia_perth") return "Australia West";
  if (key == "australia_darwin") return "Australia Central";
  if (key == "australia_sydney") return "Australia East";
  if (key == "new_zealand") return "New Zealand";
  return "Central Europe";
}

String sanitizeTimezoneKey(const String& key) {
  const char* supported[] = {
    "utc", "atlantic_azores", "europe_west", "uk", "europe_central", "europe_east",
    "africa_south", "middle_east_gulf", "india", "thailand", "china",
    "us_eastern", "us_central", "us_mountain", "us_arizona", "us_pacific",
    "alaska", "hawaii", "canada_atlantic", "brazil_east", "argentina",
    "asia_tokyo", "korea", "australia_perth", "australia_darwin",
    "australia_sydney", "new_zealand"
  };
  for (const char* supportedKey : supported) {
    if (key == supportedKey) return key;
  }
  return "europe_central";
}

void applyDeviceTimezoneByKey(const String& key) {
  timezoneKey = sanitizeTimezoneKey(key);
  setenv("TZ", timezonePosixByKey(timezoneKey), 1);
  tzset();
}

void appendTimezoneOptions(SettingsPageResponse& page, const String& selectedKey) {
  struct TimezoneGroup {
    const char* label;
    const char* keys[8];
    int count;
  };

  const TimezoneGroup groups[] = {
    {"Global", {"utc"}, 1},
    {"Europe", {"atlantic_azores", "europe_west", "uk", "europe_central", "europe_east"}, 5},
    {"Africa & Middle East", {"africa_south", "middle_east_gulf"}, 2},
    {"Asia", {"india", "thailand", "china", "asia_tokyo", "korea"}, 5},
    {"North America", {"us_eastern", "us_central", "us_mountain", "us_arizona", "us_pacific", "alaska", "hawaii", "canada_atlantic"}, 8},
    {"South America", {"brazil_east", "argentina"}, 2},
    {"Australia & Oceania", {"australia_perth", "australia_darwin", "australia_sydney", "new_zealand"}, 4}
  };

  for (const TimezoneGroup& group : groups) {
    page += "<optgroup label='";
    page += group.label;
    page += "'>";
    for (int i = 0; i < group.count; i++) {
      const char* key = group.keys[i];
      page += "<option value='";
      page += key;
      page += "'";
      if (selectedKey == key) page += " selected";
      page += ">";
      page += timezoneLabelByKey(key);
      page += "</option>";
    }
    page += "</optgroup>";
  }
}

void getHomeSlotRect(int slot, int& x, int& y, int& w, int& h) {
  const int xs[HOME_SLOT_COUNT] = {8, 124, 8, 124};
  const int ys[HOME_SLOT_COUNT] = {HOME_GRID_Y1, HOME_GRID_Y1, HOME_GRID_Y2, HOME_GRID_Y2};
  x = xs[slot];
  y = ys[slot];
  w = 108;
  h = HOME_WIDGET_H;
}

void clearHomeSlotCaches() {
  for (int i = 0; i < HOME_SLOT_COUNT; i++) {
    cacheHomeSlots[i] = "";
  }
}

// Focus timer
bool focusMenuOpen = false;
bool focusTimerRunning = false;
bool focusTimerFinished = false;
unsigned long focusEndMs = 0;
unsigned long focusDurationSec = 0;
unsigned long focusRemainingSec = 0;
bool timerDoneDialogOpen = false;
unsigned long timerDoneDialogStartedMs = 0;
const unsigned long TIMER_DONE_DIALOG_MS = 60UL * 1000UL;
bool flashModeEnabled = false;
int timerPresetMin[6] = {1, 5, 10, 15, 25, 30};

// Pomodoro
bool pomodoroEnabled   = false;
int  pomWorkMin        = 25;
int  pomBreakMin       = 5;
int  pomLongBreakMin   = 15;
bool pomInBreak        = false;
int  pomSessionCount   = 0;  // work sessions completed (0-3)
bool wifiEnabled = true;
bool wifiConnectInProgress = false;
unsigned long wifiConnectStartedMs = 0;
const unsigned long WIFI_CONNECT_TIMEOUT_MS = 15000UL;

#if DESKBUDDY_FORECAST
// Weather
static float tempC = NAN;
static float tempMinC = NAN;
static float tempMaxC = NAN;
struct RainForecast {
  time_t endsAt = 0;
  float amountMm = NAN;
  int chance = -1;
};
constexpr size_t RAIN_FORECAST_HOURS = 3;
static RainForecast rainForecasts[RAIN_FORECAST_HOURS];
static time_t rainApiTime = 0;
static unsigned long rainFetchMs = 0;
static float windSpeedMs = NAN;
static float windDirectionDeg = NAN;
static float uvIndex = NAN;
static time_t lastWeatherFetch = 0;
static const uint32_t WEATHER_INTERVAL_SEC = 10 * 60;
#endif

#if DESKBUDDY_KP_INDEX
// KP-index
static float kpIndex = NAN;
static time_t lastKpFetch = 0;
static const uint32_t KP_INTERVAL_SEC = 10 * 60;
#endif

#if DESKBUDDY_SUN_TIMES
// Sunrise / Sunset
static int sunriseMin = -1;
static int sunsetMin  = -1;
static int lastSunYmd = -1;
#endif
#if DESKBUDDY_WEATHER_METRICS
static time_t lastSyncTime = 0;
#endif

// =========================================================
// HABIT TRACKER
// =========================================================
#if DESKBUDDY_HABITS
const int HABIT_COUNT = 6;
String habitName[HABIT_COUNT]   = {"Habit 1","Habit 2","Habit 3","Habit 4","Habit 5","Habit 6"};
bool   habitDone[HABIT_COUNT]   = {};
int    habitStreak[HABIT_COUNT] = {};
String habitLastDate            = "";  // "YYYYMMDD" of last midnight reset
bool   habitsEnabled[HABIT_COUNT] = {false,false,false,false,false,false};
bool   ambientColorEnabled      = false;
String cacheHabitPage           = "";

static int habitsActiveCount() {
  int c = 0;
  for (int i = 0; i < HABIT_COUNT; i++) if (habitsEnabled[i]) c++;
  return c;
}
static int habitsDoneCount() {
  int c = 0;
  for (int i = 0; i < HABIT_COUNT; i++) if (habitsEnabled[i] && habitDone[i]) c++;
  return c;
}
#endif

// =========================================================
// HYDRATION TRACKER
// =========================================================
int    hydrationCount   = 0;
int    hydrationGoal    = 8;
String hydrationDate    = "";  // "YYYYMMDD"
String cacheHydration   = "";

// =========================================================
// COUNTDOWN WIDGET
// =========================================================
String countdownLabel = "Event";
String countdownDate  = "";  // "YYYYMMDD"

// =========================================================
// STICKY NOTES API
// =========================================================
#if DESKBUDDY_NOTES
const int STICKY_COUNT = 3;
String stickyNote[STICKY_COUNT] = {"","",""};
bool   stickyDirty = false;
#endif

// =========================================================
// HOME ASSISTANT
// =========================================================
#if DESKBUDDY_HOME_ASSISTANT
String haUrl   = "";
String haToken = "";

const int HA_SENSOR_COUNT = 4;
String haSensorEntity[HA_SENSOR_COUNT] = {"","","",""};
String haSensorLabel[HA_SENSOR_COUNT]  = {"Sensor 1","Sensor 2","Sensor 3","Sensor 4"};
String haSensorValue[HA_SENSOR_COUNT]  = {"--","--","--","--"};
String haSensorUnit[HA_SENSOR_COUNT]   = {"","","",""};

const int HA_CTRL_COUNT = 4;
String haCtrlEntity[HA_CTRL_COUNT] = {"","","",""};
String haCtrlLabel[HA_CTRL_COUNT]  = {"Control 1","Control 2","Control 3","Control 4"};
String haCtrlType[HA_CTRL_COUNT]   = {"switch","switch","scene","scene"};
bool   haCtrlState[HA_CTRL_COUNT]  = {};

int    haPageTab    = 0;  // 0=sensors 1=controls
time_t lastHaFetch  = 0;
const uint32_t HA_INTERVAL_SEC = 30;
String cacheHaPage  = "";
#endif

// =========================================================
// CONTEXT CLOCK
// =========================================================
String tz2Key   = "";   // posix key for secondary timezone, empty = disabled
String tz2Label = "";   // short display label, e.g. "NYC"

// =========================================================
// REMINDERS
// =========================================================
bool eyeBreakEnabled    = false;
int  eyeBreakIntervalMin = 20;
bool moveEnabled        = false;
int  moveIntervalMin    = 45;
constexpr char defaultEyeBreakText[] = "Look 6m away";
constexpr char defaultMoveText[] = "Time to stretch";
constexpr size_t reminderTextMax = 96;
String eyeBreakText = defaultEyeBreakText;
String moveText = defaultMoveText;
bool eyeBreakAutoClose = true;
bool moveAutoClose = false;

unsigned long lastEyeBreakMs  = 0;
bool          eyeBreakActive  = false;
unsigned long lastMoveMs  = 0;
bool          moveActive  = false;
unsigned long reminderStartMs = 0;
constexpr unsigned long REMINDER_AUTO_CLOSE_MS = 20000UL;
constexpr int REMINDER_REDRAW = -2;
int displayedReminderSeconds = REMINDER_REDRAW;

static String sanitizeReminderText(String value, const char *fallback) {
  value.trim();
  if (value.length() > reminderTextMax) {
    size_t length = reminderTextMax;
    while (length > 0 && (static_cast<uint8_t>(value[length]) & 0xc0) == 0x80) --length;
    value.remove(length);
    value.trim();
  }
  return value.isEmpty() ? String(fallback) : value;
}

// =========================================================
// SLEEP / BACKLIGHT
// =========================================================
constexpr int LIGHT_SENSOR_PIN = 34;
constexpr int LIGHT_SENSOR_MAX = 4095;
constexpr int LIGHT_HYSTERESIS = 40;
constexpr unsigned long LIGHT_SAMPLE_MS = 250;
constexpr unsigned LIGHT_CONFIRM_SAMPLES = 3;

bool sleepDimmed = false;
bool sleepOff = false;
bool manualDimMode = false;
bool screenRotated = false;
bool ambientDimmingEnabled = false;
int ambientDarkThreshold = 1800;
int ambientLightReading = -1;
bool ambientDark = false;
bool ambientBrightOverride = false;
unsigned lightCrossings = 0;
unsigned long lastLightSampleMs = 0;

unsigned long lastInteractionMs = 0;

int sleepIntervalMin = 10;
int sleepOffDelaySec = 60;

const int BL_FULL = 255;
const int BL_DIM  = 18;
const int BL_OFF  = 0;
const int FLASH_BL_LOW = 20;
const int FLASH_BL_HIGH = 255;

void wakeDisplay(bool clearManualMode = true);
void setBacklight(int value);
static void applyDisplayBacklight();
void setWifiEnabled(bool enabled);
#if DESKBUDDY_WIFI_PROFILES
static const char *selectSdWifiProfile(size_t index);
#endif
int sanitizeTimerMinutes(int value);
void drawHydrationWidget(int x, int y, int w, int h, String& cache, bool force);
#if DESKBUDDY_HABITS
void drawHabitsWidget(int x, int y, int w, int h, String& cache, bool force);
#endif

void drawCountdownWidget(int x, int y, int w, int h, String& cache, bool force);
void handleApiNote();
void handleApiNoteClear();
void handleApiHydrationReset();

// =========================================================
// HELPERS
// =========================================================
#if DESKBUDDY_SUN_TIMES
static int ymdFromLocal(time_t t) {
  struct tm tmLocal;
  localtime_r(&t, &tmLocal);
  return (tmLocal.tm_year + 1900) * 10000 + (tmLocal.tm_mon + 1) * 100 + tmLocal.tm_mday;
}

static int minutesFromLocalEpoch(time_t t) {
  struct tm tmLocal;
  localtime_r(&t, &tmLocal);
  return tmLocal.tm_hour * 60 + tmLocal.tm_min;
}

static int minutesNowLocal() {
  time_t now = time(nullptr);
  struct tm tmNow;
  localtime_r(&now, &tmNow);
  return tmNow.tm_hour * 60 + tmNow.tm_min;
}
#endif

static String wifiStatusText() {
  if (!wifiEnabled) return "Disabled";
  return WiFi.status() == WL_CONNECTED ? "Online" : "Offline";
}

static String signalText() {
  if (!wifiEnabled || WiFi.status() != WL_CONNECTED) return "-- dBm";
  return String(WiFi.RSSI()) + " dBm";
}

static String ipText() {
  if (!wifiEnabled || WiFi.status() != WL_CONNECTED) return "-";
  return WiFi.localIP().toString();
}

static bool useUsRegionFormat() {
  return regionFormatKey == "us";
}

static String formatClockParts(const struct tm& tmValue, bool withSeconds) {
  char buf[20];
  const char* pattern = useUsRegionFormat()
    ? (withSeconds ? "%I:%M:%S %p" : "%I:%M %p")
    : (withSeconds ? "%H:%M:%S" : "%H:%M");
  strftime(buf, sizeof(buf), pattern, &tmValue);
  return String(buf);
}

static String formatDateParts(const struct tm& tmValue) {
  char buf[32];
  strftime(buf, sizeof(buf), useUsRegionFormat() ? "%m/%d/%Y" : "%d.%m.%Y", &tmValue);
  return String(buf);
}

#if DESKBUDDY_SUN_TIMES
static String formatMinuteOfDay(int minOfDay) {
  if (minOfDay < 0) return "--:--";
  if (useUsRegionFormat()) {
    int hour24 = minOfDay / 60;
    int minute = minOfDay % 60;
    int hour12 = hour24 % 12;
    if (hour12 == 0) hour12 = 12;
    char buf[12];
    snprintf(buf, sizeof(buf), "%d:%02d %s", hour12, minute, hour24 >= 12 ? "PM" : "AM");
    return String(buf);
  }
  char buf[6];
  snprintf(buf, sizeof(buf), "%02d:%02d", minOfDay / 60, minOfDay % 60);
  return String(buf);
}
#endif

#if DESKBUDDY_FORECAST
static String tempText() {
  if (isnan(tempC)) return unitKey == "imperial" ? "--.-F" : "--.-C";

  if (unitKey == "imperial") {
    float f = tempC * 9.0f / 5.0f + 32.0f;
    return String(f, 1) + "F";
  }

  return String(tempC, 1) + "C";
}

static String formatDisplayTemp(float value) {
  if (isnan(value)) return "--";

  if (unitKey == "imperial") {
    float f = value * 9.0f / 5.0f + 32.0f;
    return String((int)roundf(f)) + "F";
  }

  return String((int)roundf(value)) + "C";
}

static String tempRangeText() {
  return "H:" + formatDisplayTemp(tempMaxC) + "  L:" + formatDisplayTemp(tempMinC);
}

static const RainForecast *currentRainForecast() {
  time_t now = time(nullptr);
  if (now < NTP_MIN_EPOCH && rainApiTime >= NTP_MIN_EPOCH) {
    now = rainApiTime + (millis() - rainFetchMs) / 1000;
  }
  for (const RainForecast &forecast : rainForecasts) {
    // Open-Meteo labels precipitation with the end of its accumulation hour.
    if (forecast.endsAt > now && forecast.endsAt - now <= 3600) return &forecast;
  }
  return nullptr;
}

static String rainText(float amountMm) {
  if (isnan(amountMm)) return unitKey == "imperial" ? "--.--in" : "--.-mm";

  if (unitKey == "imperial") {
    float inches = amountMm / 25.4f;
    return String(inches, 2) + "in";
  }

  return String(amountMm, 1) + "mm";
}

static String windText() {
  if (isnan(windSpeedMs)) return unitKey == "imperial" ? "--.-mph" : "--.-m/s";

  if (unitKey == "imperial") {
    float mph = windSpeedMs * 2.236936f;
    return String(mph, 1) + "mph";
  }

  return String(windSpeedMs, 1) + "m/s";
}

static String windDirectionText() {
  if (isnan(windDirectionDeg)) return "--";

  const char* dirs[] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
  int idx = (int)roundf(windDirectionDeg / 45.0f) % 8;
  return String(dirs[idx]) + " " + String((int)roundf(windDirectionDeg)) + "deg";
}
#endif

#if DESKBUDDY_KP_INDEX
static String kpText() {
  return isnan(kpIndex) ? "Kp --" : "Kp " + String(kpIndex, 1);
}

static String kpLevelText() {
  if (isnan(kpIndex)) return "--";
  if (kpIndex < 3.0f) return "Low";
  if (kpIndex < 5.0f) return "Medium";
  if (kpIndex < 7.0f) return "High";
  return "Extreme";
}
#endif

#if DESKBUDDY_FORECAST
static String uvText() {
  return isnan(uvIndex) ? "UV --" : "UV " + String(uvIndex, 1);
}

static String uvLevelText() {
  if (isnan(uvIndex)) return "--";
  if (uvIndex < 3.0f) return "Low";
  if (uvIndex < 6.0f) return "Moderate";
  if (uvIndex < 8.0f) return "High";
  if (uvIndex < 11.0f) return "Very High";
  return "Extreme";
}
#endif

static uint16_t statusColor() {
  if (textColorKey != "standard") return COL_TEXT;
  if (!wifiEnabled) return COL_YELLOW;
  return WiFi.status() == WL_CONNECTED ? COL_GREEN : COL_RED;
}

static String uptimeText() {
  unsigned long seconds = millis() / 1000UL;
  unsigned long days = seconds / 86400UL;
  seconds %= 86400UL;
  unsigned long hours = seconds / 3600UL;
  seconds %= 3600UL;
  unsigned long minutes = seconds / 60UL;

  if (days > 0) return String(days) + "d " + String(hours) + "h";
  if (hours > 0) return String(hours) + "h " + String(minutes) + "m";
  return String(minutes) + "m";
}

#if DESKBUDDY_SUN_TIMES
static String nextSunLabel() {
  int nowMin = minutesNowLocal();
  if (sunriseMin < 0 || sunsetMin < 0) return "Sun";
  if (nowMin < sunriseMin) return "Sunrise";
  if (nowMin < sunsetMin) return "Sunset";
  return "Sunrise";
}

static String nextSunTimeText() {
  int nowMin = minutesNowLocal();
  if (sunriseMin < 0 || sunsetMin < 0) return "--:--";
  if (nowMin < sunriseMin) return formatMinuteOfDay(sunriseMin);
  if (nowMin < sunsetMin) return formatMinuteOfDay(sunsetMin);
  return formatMinuteOfDay(sunriseMin);
}
#endif

static String htmlEscape(const String& s) {
  String out;
  out.reserve(s.length());
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c == '&') out += "&amp;";
    else if (c == '<') out += "&lt;";
    else if (c == '>') out += "&gt;";
    else if (c == '"') out += "&quot;";
    else out += c;
  }
  return out;
}

static String cssColorFrom565(uint16_t color) {
  uint8_t r = ((color >> 11) & 0x1F) * 255 / 31;
  uint8_t g = ((color >> 5) & 0x3F) * 255 / 63;
  uint8_t b = (color & 0x1F) * 255 / 31;
  char buf[8];
  snprintf(buf, sizeof(buf), "#%02X%02X%02X", r, g, b);
  return String(buf);
}

static String accentPreviewCss(const String& key) {
  if (key == "standard") return cssColorFrom565(0xEF7D);
  if (key == "ice")      return cssColorFrom565(0xEFFF);
  if (key == "white")    return cssColorFrom565(TFT_WHITE);
  if (key == "cyan")     return cssColorFrom565(0x5EFA);
  if (key == "mint")     return cssColorFrom565(0x07F0);
  if (key == "green")    return cssColorFrom565(TFT_GREEN);
  if (key == "blue")     return cssColorFrom565(0x3D9F);
  if (key == "purple")   return cssColorFrom565(0xA2F5);
  if (key == "pink")     return cssColorFrom565(0xF97F);
  if (key == "orange")   return cssColorFrom565(0xFD20);
  if (key == "amber")    return cssColorFrom565(0xFEA0);
  if (key == "red")      return cssColorFrom565(TFT_RED);
  return cssColorFrom565(0xEF7D);
}

static String themePreviewCss(const String& key) {
  if (key == "slate")    return cssColorFrom565(0x08A3);
  if (key == "deep")     return cssColorFrom565(0x0000);
  if (key == "nordic")   return cssColorFrom565(0x0864);
  if (key == "forest")   return cssColorFrom565(0x0208);
  if (key == "coffee")   return cssColorFrom565(0x18A3);
  if (key == "soft")     return cssColorFrom565(0x10A2);
  if (key == "midnight") return cssColorFrom565(0x0008);
  if (key == "graphite") return cssColorFrom565(0x1082);
  if (key == "garnet")   return cssColorFrom565(0x1004);
  if (key == "ochre")    return cssColorFrom565(0x20E1);
  return cssColorFrom565(0x08A3);
}

static String formatTimerClock(unsigned long totalSec) {
  unsigned long minutes = totalSec / 60UL;
  unsigned long seconds = totalSec % 60UL;

  char buf[10];
  snprintf(buf, sizeof(buf), "%02lu:%02lu", minutes, seconds);
  return String(buf);
}

static String focusHintText() {
  if (focusTimerFinished) return "Tap to reset";
  if (focusTimerRunning) return String((focusDurationSec / 60UL)) + " min session";
  return "Tap to start";
}

static String formatElapsedText(unsigned long totalSec) {
  unsigned long minutes = totalSec / 60UL;
  if (minutes == 0) return "< 1 minute elapsed";
  if (minutes == 1) return "1 minute elapsed";
  return String(minutes) + " minutes elapsed";
}

#if DESKBUDDY_WEATHER_METRICS
static String lastSyncText() {
  if (lastSyncTime <= 0) return "Sync --:--";

  struct tm tmSync;
  localtime_r(&lastSyncTime, &tmSync);
  return "Sync " + formatClockParts(tmSync, false);
}
#endif

static String weekNumberText() {
  time_t now = time(nullptr);
  struct tm tmNow;
  localtime_r(&now, &tmNow);
  char buf[4];
  strftime(buf, sizeof(buf), "%V", &tmNow);
  return String(buf);
}

static String timerDoneCountdownText() {
  if (!timerDoneDialogOpen) return "";

  unsigned long elapsedMs = millis() - timerDoneDialogStartedMs;
  unsigned long remainingMs = (elapsedMs >= TIMER_DONE_DIALOG_MS) ? 0 : (TIMER_DONE_DIALOG_MS - elapsedMs);
  unsigned long remainingSec = (remainingMs + 999UL) / 1000UL;
  return String("Auto close in ") + String(remainingSec) + "s";
}

static String homeTitleText() {
  return buddyNickname.length() > 0 ? buddyNickname : "Deskbuddy";
}

int sanitizeTimerMinutes(int value) {
  return constrain(value, 1, 180);
}

void resetFocusTimer() {
  focusTimerRunning = false;
  focusTimerFinished = false;
  focusMenuOpen = false;
  timerDoneDialogOpen = false;
  focusEndMs = 0;
  focusDurationSec = 0;
  focusRemainingSec = 0;
  cacheFocusTimer = "";
  clearHomeSlotCaches();
  cacheTimerMenu = "";
  cacheTimerDone = "";
  cacheTimerDoneCountdown = "";
  cacheTimerDoneFlash = "";
}

void startFocusTimer(unsigned long minutes) {
  focusDurationSec = minutes * 60UL;
  focusRemainingSec = focusDurationSec;
  focusEndMs = millis() + (focusDurationSec * 1000UL);
  focusTimerRunning = true;
  focusTimerFinished = false;
  focusMenuOpen = false;
  timerDoneDialogOpen = false;
  cacheFocusTimer = "";
  clearHomeSlotCaches();
  cacheTimerMenu = "";
  cacheTimerDone = "";
  cacheTimerDoneCountdown = "";
  cacheTimerDoneFlash = "";
}

void dismissTimerDoneDialog() {
  if (!timerDoneDialogOpen) return;
  timerDoneDialogOpen = false;
  timerDoneDialogStartedMs = 0;
  cacheTimerDone = "";
  cacheTimerDoneCountdown = "";
  cacheTimerDoneFlash = "";
  applyDisplayBacklight();
  pageDirty = true;
}

void openTimerDoneDialog() {
  timerDoneDialogOpen = true;
  timerDoneDialogStartedMs = millis();
  cacheTimerDone = "";
  cacheTimerDoneCountdown = "";
  wakeDisplay();
}

void updateFocusTimerState() {
  if (!focusTimerRunning) return;

  unsigned long now = millis();
  if ((long)(focusEndMs - now) <= 0) {
#if DESKBUDDY_BLUETOOTH
    playBluetoothChime();
#endif
    focusRemainingSec = 0;
    focusTimerRunning = false;
    focusMenuOpen = false;
    cacheFocusTimer = "";
    clearHomeSlotCaches();
    cacheTimerMenu = "";

    if (pomodoroEnabled) {
      if (pomInBreak) {
        pomInBreak = false;
        startFocusTimer(pomWorkMin);
      } else {
        pomSessionCount++;
        pomInBreak = true;
        if (pomSessionCount >= 4) {
          pomSessionCount = 0;
          startFocusTimer(pomLongBreakMin);
        } else {
          startFocusTimer(pomBreakMin);
        }
      }
      return;
    }

    focusTimerFinished = true;
    openTimerDoneDialog();
    return;
  }

  unsigned long remainingMs = focusEndMs - now;
  unsigned long nextRemainingSec = (remainingMs + 999UL) / 1000UL;
  if (nextRemainingSec != focusRemainingSec) {
    focusRemainingSec = nextRemainingSec;
    cacheFocusTimer = "";
    clearHomeSlotCaches();
  }
}

void updateTimerDoneDialogState() {
  if (!timerDoneDialogOpen) return;
  if (millis() - timerDoneDialogStartedMs >= TIMER_DONE_DIALOG_MS) {
    dismissTimerDoneDialog();
  }
}

void setBacklight(int value) {
  value = constrain(value, 0, 255);
  tft.setBrightness(value);
}

static bool isAmbientDimmed() {
  return ambientDimmingEnabled && ambientDark && !ambientBrightOverride;
}

static bool isBacklightDimmed() {
#if DESKBUDDY_NWS_ALERTS
  if (!weatherAlertText.isEmpty()) return false;
#endif
  return sleepDimmed || (isAmbientDimmed() && !timerDoneDialogOpen && !eyeBreakActive && !moveActive);
}

static void applyDisplayBacklight() {
  setBacklight(sleepOff ? BL_OFF : isBacklightDimmed() ? BL_DIM : BL_FULL);
}

static void applyDisplayRotation() {
  // The panel's built-in offset remains in effect in both orientations.
  tft.setRotation(screenRotated ? 2 : 0);
  tft.clearClipRect();
  pageDirty = true;
}

static void updateAmbientLight() {
  const unsigned long now = millis();
  if (ambientLightReading >= 0 && now - lastLightSampleMs < LIGHT_SAMPLE_MS) return;
  lastLightSampleMs = now;
  const int sample = analogRead(LIGHT_SENSOR_PIN);
  ambientLightReading = ambientLightReading < 0 ? sample : (ambientLightReading + sample + 1) / 2;
  if (!ambientDimmingEnabled) return;

  // The CYD divider reads higher if less light reaches the photoresistor.
  const int brightThreshold = std::max(0, ambientDarkThreshold - LIGHT_HYSTERESIS);
  const bool dark = ambientDark ? ambientLightReading > brightThreshold : ambientLightReading >= ambientDarkThreshold;
  if (dark == ambientDark) {
    lightCrossings = 0;
    return;
  }
  if (++lightCrossings < LIGHT_CONFIRM_SAMPLES) return;
  lightCrossings = 0;
  ambientDark = dark;
  ambientBrightOverride = false;
  if (!timerDoneDialogOpen) applyDisplayBacklight();
  pageDirty = true;
}

void wakeDisplay(bool clearManualMode) {
  sleepDimmed = false;
  sleepOff = false;
  if (clearManualMode) manualDimMode = false;
  lastInteractionMs = millis();
  applyDisplayBacklight();
  pageDirty = true;
}

void enterSleepDim() {
  if (sleepDimmed || sleepOff || manualDimMode) return;
  sleepDimmed = true;
  setBacklight(BL_DIM);
}

void enterSleepOff() {
  if (sleepOff) return;
  sleepOff = true;
  sleepDimmed = true;
  setBacklight(BL_OFF);
  pageDirty = true;
}

void toggleSleepMode() {
  if (manualDimMode || isAmbientDimmed()) {
    ambientBrightOverride = ambientDark;
    wakeDisplay();
    return;
  }

  manualDimMode = true;
  sleepDimmed = true;
  sleepOff = false;
  setBacklight(BL_DIM);
  pageDirty = true;
}

void handleAutoSleep() {
#if DESKBUDDY_NWS_ALERTS
  if (!weatherAlertText.isEmpty()) return;
#endif
  if (focusMenuOpen || timerDoneDialogOpen) return;
  if (sleepIntervalMin <= 0) return;

  unsigned long now = millis();
  unsigned long dimAfterMs = (unsigned long)sleepIntervalMin * 60UL * 1000UL;
  unsigned long offAfterMs = dimAfterMs + ((unsigned long)sleepOffDelaySec * 1000UL);

  if (!sleepDimmed && !sleepOff && now - lastInteractionMs > dimAfterMs) {
    enterSleepDim();
  }

  if (sleepDimmed && !sleepOff && now - lastInteractionMs > offAfterMs) {
    enterSleepOff();
  }
}

// =========================================================
// THEME / SETTINGS
// =========================================================
void applyThemeByKey(const String& accentKey, const String& bgKey) {
  if (accentKey == "standard")    COL_ACCENT = 0x1082;
  else if (accentKey == "cyan")   COL_ACCENT = 0x2914;
  else if (accentKey == "ice")    COL_ACCENT = 0x0002;
  else if (accentKey == "white")  COL_ACCENT = TFT_BLACK;
  else if (accentKey == "mint")   COL_ACCENT = 0x781F;
  else if (accentKey == "green")  COL_ACCENT = 0xF81F;
  else if (accentKey == "blue")   COL_ACCENT = 0x0278;
  else if (accentKey == "purple") COL_ACCENT = 0x550B;
  else if (accentKey == "pink")   COL_ACCENT = 0x0680;
  else if (accentKey == "orange") COL_ACCENT = 0xFAC0;
  else if (accentKey == "amber")  COL_ACCENT = 0xF940;
  else if (accentKey == "red")    COL_ACCENT = 0xFFE0;
  else                            COL_ACCENT = 0x2914;

  if (bgKey == "slate") {
    COL_BG = 0xE75E; COL_PANEL = 0xCEFD; COL_PANEL_ALT = 0xC73C; COL_STROKE = 0x9E19;
  } else if (bgKey == "deep") {
    COL_BG = 0xFFFF; COL_PANEL = 0xF7BE; COL_PANEL_ALT = 0xEF7D; COL_STROKE = 0xD6BA;
  } else if (bgKey == "nordic") {
    COL_BG = 0xDF9E; COL_PANEL = 0xCF3D; COL_PANEL_ALT = 0xBEFC; COL_STROKE = 0x95D8;
  } else if (bgKey == "forest") {
    COL_BG = 0xBDFF; COL_PANEL = 0xA53E; COL_PANEL_ALT = 0x94BD; COL_STROKE = 0x6A9A;
  } else if (bgKey == "coffee") {
    COL_BG = 0xE75C; COL_PANEL = 0xD6BA; COL_PANEL_ALT = 0xC638; COL_STROKE = 0xB574;
  } else if (bgKey == "soft") {
    COL_BG = 0xEF5D; COL_PANEL = 0xDEDC; COL_PANEL_ALT = 0xD6BB; COL_STROKE = 0xB5B8;
  } else if (bgKey == "midnight") {
    COL_BG = 0xBFFF; COL_PANEL = 0x77FF; COL_PANEL_ALT = 0x3FFF; COL_STROKE = 0x0598;
  } else if (bgKey == "graphite") {
    COL_BG = 0xEF7D; COL_PANEL = 0xE73C; COL_PANEL_ALT = 0xDEFB; COL_STROKE = 0xBDF7;
  } else if (bgKey == "garnet") {
    COL_BG = 0xDFFD; COL_PANEL = 0xCF7C; COL_PANEL_ALT = 0xBF1B; COL_STROKE = 0x9E57;
  } else if (bgKey == "ochre") {
    COL_BG = 0xF71B; COL_PANEL = 0xDE79; COL_PANEL_ALT = 0xCDD7; COL_STROKE = 0xA4D3;
  } else {
    COL_BG = 0xE75E; COL_PANEL = 0xCEFD; COL_PANEL_ALT = 0xC73C; COL_STROKE = 0x9E19;
  }
}

void applyTextColorByKey(const String& key) {
  textColorKey = key;

  if (key == "standard") {
    COL_TEXT = 0x1082; COL_DIM  = 0x6B4D;
  } else if (key == "white") {
    COL_TEXT = TFT_BLACK; COL_DIM = 0x4208;
  } else if (key == "ice") {
    COL_TEXT = 0x0002; COL_DIM = 0x028C;
  } else if (key == "mint") {
    COL_TEXT = 0x781F; COL_DIM = 0x9A1F;
  } else if (key == "orange") {
    COL_TEXT = 0xFAC0; COL_DIM = 0xCDC8;
  } else if (key == "amber") {
    COL_TEXT = 0xF940; COL_DIM = 0xFB08;
  } else if (key == "green") {
    COL_TEXT = 0xF81F; COL_DIM = 0xB90F;
  } else if (key == "cyan") {
    COL_TEXT = 0x2914; COL_DIM = 0x4A78;
  } else if (key == "blue") {
    COL_TEXT = 0x0278; COL_DIM = 0x755B;
  } else if (key == "purple") {
    COL_TEXT = 0x550B; COL_DIM = 0x9610;
  } else if (key == "red") {
    COL_TEXT = 0xFFE0; COL_DIM = 0xC608;
  } else if (key == "pink") {
    COL_TEXT = 0x0680; COL_DIM = 0x7507;
  } else {
    COL_TEXT = 0x1082;
    COL_DIM  = 0x6B4D;
    textColorKey = "standard";
  }
}

void loadStoredSettings() {
  prefs.begin("deskbuddy", false);

  String accent = prefs.getString("accent", "cyan");
  String bg     = prefs.getString("bg", "slate");
  String txt    = prefs.getString("text", "standard");

#if DESKBUDDY_NOTES
  notesText        = prefs.getString("notes", "No notes yet.");
#endif
  buddyNickname    = prefs.getString("nickname", "");
  locationName     = prefs.getString("locname", DEFAULT_LOCATION);
  LAT              = prefs.getFloat("lat", DEFAULT_LAT);
  LNG              = prefs.getFloat("lng", DEFAULT_LNG);
  sleepIntervalMin = prefs.getInt("sleepMin", 10);
  screenRotated = prefs.getBool("screenRotated", false);
  ambientDimmingEnabled = prefs.getBool("ambientDim", false);
  ambientDarkThreshold = constrain(prefs.getInt("ambientLimit", 1800), 1, LIGHT_SENSOR_MAX);
  unitKey          = prefs.getString("units", "metric");
  regionFormatKey  = prefs.getString("region", "europe");
  timezoneKey      = sanitizeTimezoneKey(prefs.getString("tz", "europe_central"));
  flashModeEnabled = prefs.getBool("flashMode", false);
  wifiEnabled      = prefs.getBool("wifiEnabled", true);

  for (int i = 0; i < HOME_SLOT_COUNT; i++) {
    String key = String("homeSlot") + String(i);
    homeWidgetSlots[i] = homeWidgetFromKey(prefs.getString(key.c_str()), defaultHomeWidgets[i]);
  }

  for (int i = 0; i < 6; i++) {
    String key = String("timer") + String(i);
    timerPresetMin[i] = sanitizeTimerMinutes(prefs.getInt(key.c_str(), timerPresetMin[i]));
  }

  if (unitKey != "metric" && unitKey != "imperial") unitKey = "metric";
  if (regionFormatKey != "europe" && regionFormatKey != "us") regionFormatKey = "europe";
  buddyNickname.trim();
  applyThemeByKey(accent, bg);
  applyTextColorByKey(txt);
  applyDeviceTimezoneByKey(timezoneKey);

#if DESKBUDDY_HABITS
  // Habits
  for (int i = 0; i < HABIT_COUNT; i++) {
    String k = "hab" + String(i);
    habitName[i]     = prefs.getString((k + "n").c_str(), habitName[i]);
    habitStreak[i]   = prefs.getInt((k + "s").c_str(), 0);
    habitsEnabled[i] = prefs.getBool((k + "e").c_str(), false);
    habitDone[i]     = false;  // always reset done state on boot
  }
  habitLastDate      = prefs.getString("habDate", "");
  ambientColorEnabled = prefs.getBool("ambColor", false);
#endif

  // Context clock
  tz2Key   = prefs.getString("tz2", "");
  tz2Label = prefs.getString("tz2label", "");
  tz2Label.trim();

  // Reminders
  eyeBreakEnabled     = prefs.getBool("eyeBreak", false);
  eyeBreakIntervalMin = constrain(prefs.getInt("eyeBreakMin", 20), 5, 120);
  moveEnabled         = prefs.getBool("moveRemind", false);
  moveIntervalMin     = constrain(prefs.getInt("moveMin", 45), 5, 120);
  eyeBreakText        = sanitizeReminderText(prefs.getString("eyeBreakText", defaultEyeBreakText), defaultEyeBreakText);
  moveText            = sanitizeReminderText(prefs.getString("moveText", defaultMoveText), defaultMoveText);
  eyeBreakAutoClose   = prefs.getBool("eyeBreakClose", true);
  moveAutoClose       = prefs.getBool("moveClose", false);
  lastEyeBreakMs      = millis();
  lastMoveMs          = millis();

  // Hydration
  hydrationCount = prefs.getInt("hydCount", 0);
  hydrationGoal  = constrain(prefs.getInt("hydGoal", 8), 1, 20);
  hydrationDate  = prefs.getString("hydDate", "");

  // Countdown widget
  countdownLabel = prefs.getString("cdLabel", "Event");
  countdownDate  = prefs.getString("cdDate", "");

  // Pomodoro
  pomodoroEnabled  = prefs.getBool("pomEn", false);
  pomWorkMin       = constrain(prefs.getInt("pomWork", 25), 1, 90);
  pomBreakMin      = constrain(prefs.getInt("pomBreak", 5), 1, 30);
  pomLongBreakMin  = constrain(prefs.getInt("pomLong", 15), 5, 60);

#if DESKBUDDY_NOTES
  // Sticky notes
  for (int i = 0; i < STICKY_COUNT; i++) {
    stickyNote[i] = prefs.getString(("sticky" + String(i)).c_str(), "");
  }
#endif

#if DESKBUDDY_HOME_ASSISTANT
  // Home Assistant
  haUrl   = prefs.getString("haUrl", "");
  haToken = prefs.getString("haToken", "");
  for (int i = 0; i < HA_SENSOR_COUNT; i++) {
    haSensorEntity[i] = prefs.getString(("haSe" + String(i)).c_str(), "");
    haSensorLabel[i]  = prefs.getString(("haSl" + String(i)).c_str(), "Sensor " + String(i+1));
    haSensorUnit[i]   = prefs.getString(("haSu" + String(i)).c_str(), "");
  }
  for (int i = 0; i < HA_CTRL_COUNT; i++) {
    haCtrlEntity[i] = prefs.getString(("haCe" + String(i)).c_str(), "");
    haCtrlLabel[i]  = prefs.getString(("haCl" + String(i)).c_str(), "Control " + String(i+1));
    haCtrlType[i]   = prefs.getString(("haCt" + String(i)).c_str(), "switch");
  }
#endif

}

void resetDataCaches() {
#if DESKBUDDY_NWS_ALERTS
  resetNwsAlerts();
  weatherAlertText.clear();
#if DESKBUDDY_BLUETOOTH
  weatherAlertNeedsChime = false;
#endif
  applyDisplayBacklight();
#endif
#if DESKBUDDY_FORECAST
  tempC = NAN;
  for (RainForecast &forecast : rainForecasts) forecast = RainForecast{};
  rainApiTime = 0;
  windSpeedMs = NAN;
  windDirectionDeg = NAN;
  lastWeatherFetch = 0;
#endif
#if DESKBUDDY_KP_INDEX
  kpIndex = NAN;
  lastKpFetch = 0;
#endif
#if DESKBUDDY_SUN_TIMES
  sunriseMin = -1;
  sunsetMin = -1;
  lastSunYmd = -1;
#endif
  dataDirty = true;
  pageDirty = true;
}

// =========================================================
// TOUCH
// =========================================================
bool readTouchXY(int& sx, int& sy) {
  if (!ts.touched()) return false;
  const TS_Point p = ts.getPoint();
  if (p.z < 80 || p.z > 4000) return false;

  int x = map(p.x, TOUCH_X_MIN, TOUCH_X_MAX, 0, SCREEN_W);
  int y = map(p.y, TOUCH_Y_MIN, TOUCH_Y_MAX, 0, SCREEN_H);

  x = constrain(x, 0, SCREEN_W - 1);
  y = constrain(y, 0, SCREEN_H - 1);

  if (TOUCH_SWAP_XY) { int tmp = x; x = y; y = tmp; }
  if (TOUCH_FLIP_X)  x = (SCREEN_W - 1) - x;
  if (TOUCH_FLIP_Y)  y = (SCREEN_H - 1) - y;
  if (screenRotated) {
    x = (SCREEN_W - 1) - x;
    y = (SCREEN_H - 1) - y;
  }

  sx = x;
  sy = y;
  return true;
}

#if DESKBUDDY_SD_WAV
static bool handleAudioListGesture(bool down, bool newContact, int x, int y);
#endif

bool touchNewPress(int& tx, int& ty) {
  static bool wasDown = false;
  static unsigned long lastPressMs = 0;
  const unsigned long now = millis();
#if DESKBUDDY_SD_WAV
  static unsigned long lastSampleMs = 0;
  const CydMusicState music = cydMusicState();
  // SD and touch share SPI. Avoid reconfiguring the bus on every UI iteration.
  if ((music == CydMusicState::Opening || music == CydMusicState::Playing) &&
      now - lastSampleMs < 32) return false;
#endif

  CydSpiLock touch(CydSpiDevice::Touch, 0);
  if (!touch) return false;
#if DESKBUDDY_SD_WAV
  lastSampleMs = now;
#endif

  bool down = false;
  int x = 0, y = 0;

  if (readTouchXY(x, y)) down = true;

#if DESKBUDDY_SD_WAV
  if (handleAudioListGesture(down, !wasDown, x, y)) {
    wasDown = down;
    return false;
  }
#endif
  bool fire = false;
  if (down && !wasDown && (now - lastPressMs > 220)) {
    fire = true;
    lastPressMs = now;
    tx = x;
    ty = y;
  }

  wasDown = down;
  return fire;
}

// =========================================================
// API
// =========================================================
#if DESKBUDDY_WEATHER_FEEDS
static bool hasTlsBufferSpace() {
  constexpr uint32_t caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
  constexpr size_t input = MBEDTLS_SSL_IN_CONTENT_LEN;
  constexpr size_t output = MBEDTLS_SSL_OUT_CONTENT_LEN;
  return heap_caps_get_free_size(caps) > input + output &&
      heap_caps_get_largest_free_block(caps) > std::max(input, output);
}
#endif

#if DESKBUDDY_SUN_TIMES
bool fetchSunriseSunset() {
  if (WiFi.status() != WL_CONNECTED || !hasTlsBufferSpace()) return false;

  WiFiClientSecure client;
  client.setInsecure();

  String url = String("https://api.sunrise-sunset.org/json?lat=") + String(LAT, 4) +
               "&lng=" + String(LNG, 4) + "&formatted=0";

  HTTPClient http;
  if (!http.begin(client, url)) return false;

  int code = http.GET();
  if (code != 200) {
    http.end();
    return false;
  }

  String body = http.getString();
  http.end();

  JsonDocument doc;
  if (deserializeJson(doc, body)) return false;

  const char* sunriseStr = doc["results"]["sunrise"];
  const char* sunsetStr  = doc["results"]["sunset"];
  if (!sunriseStr || !sunsetStr) return false;

  auto parseIsoToEpochUTC = [](const char* iso) -> time_t {
    int Y, M, D, h, m, s;
    if (sscanf(iso, "%d-%d-%dT%d:%d:%d", &Y, &M, &D, &h, &m, &s) != 6) return (time_t)-1;

    struct tm t{};
    t.tm_year = Y - 1900;
    t.tm_mon  = M - 1;
    t.tm_mday = D;
    t.tm_hour = h;
    t.tm_min  = m;
    t.tm_sec  = s;

    char* oldTz = getenv("TZ");
    String old = oldTz ? String(oldTz) : String("");

    setenv("TZ", "UTC0", 1);
    tzset();
    time_t epoch = mktime(&t);

    if (old.length()) setenv("TZ", old.c_str(), 1);
    else unsetenv("TZ");
    tzset();

    return epoch;
  };

  time_t srEpoch = parseIsoToEpochUTC(sunriseStr);
  time_t ssEpoch = parseIsoToEpochUTC(sunsetStr);
  if (srEpoch < 0 || ssEpoch < 0) return false;

  sunriseMin = minutesFromLocalEpoch(srEpoch);
  sunsetMin  = minutesFromLocalEpoch(ssEpoch);
  lastSunYmd = ymdFromLocal(time(nullptr));
  lastSyncTime = time(nullptr);
  return true;
}

void ensureSunTimesForToday() {
  time_t nowT = time(nullptr);
  int ymd = ymdFromLocal(nowT);

  if ((sunriseMin < 0 || sunsetMin < 0 || ymd != lastSunYmd) &&
      WiFi.status() == WL_CONNECTED) {
    if (fetchSunriseSunset()) dataDirty = true;
  }
}
#endif

#if DESKBUDDY_FORECAST
static bool requestForecast(WiFiClient &client, bool secure, String &body) {
  // The low-memory HTTP fallback sends city-level coordinates and no credentials.
  const int precision = secure ? 4 : 1;
  String url = String(secure ? "https://" : "http://") + "api.open-meteo.com/v1/forecast?latitude=" + String(LAT, precision) +
               "&longitude=" + String(LNG, precision) +
               "&current=temperature_2m,wind_speed_10m,wind_direction_10m,uv_index" +
               "&hourly=precipitation,precipitation_probability" +
               "&daily=temperature_2m_max,temperature_2m_min" +
               "&forecast_days=1&forecast_hours=" + String(RAIN_FORECAST_HOURS) +
               "&timeformat=unixtime&timezone=auto&wind_speed_unit=ms";

  HTTPClient http;
  http.setConnectTimeout(3500);
  http.setTimeout(3500);
  if (!http.begin(client, url)) return false;

  int code = http.GET();
  if (code != 200) {
    http.end();
    return false;
  }

  body = http.getString();
  http.end();
  return true;
}

bool fetchWeather() {
  if (WiFi.status() != WL_CONNECTED) return false;

  String body;
  bool secure = false;
  if (hasTlsBufferSpace()) {
    WiFiClientSecure client;
    client.setInsecure();
    secure = requestForecast(client, true, body);
    if (!secure) {
      char error[64];
      if (client.lastError(error, sizeof(error)) != MBEDTLS_ERR_SSL_ALLOC_FAILED) return false;
    }
  }
  if (!secure) {
    WiFiClient client;
    if (!requestForecast(client, false, body)) return false;
  }

  JsonDocument doc;
  if (deserializeJson(doc, body)) return false;

  tempC = doc["current"]["temperature_2m"] | NAN;
  windSpeedMs = doc["current"]["wind_speed_10m"] | NAN;
  windDirectionDeg = doc["current"]["wind_direction_10m"] | NAN;
  uvIndex = doc["current"]["uv_index"] | NAN;
  tempMaxC = NAN;
  tempMinC = NAN;

  JsonArray maxTemps = doc["daily"]["temperature_2m_max"];
  JsonArray minTemps = doc["daily"]["temperature_2m_min"];
  if (maxTemps && !maxTemps.isNull() && maxTemps.size() > 0) tempMaxC = maxTemps[0] | NAN;
  if (minTemps && !minTemps.isNull() && minTemps.size() > 0) tempMinC = minTemps[0] | NAN;

  const JsonObjectConst hourly = doc["hourly"];
  for (size_t i = 0; i < RAIN_FORECAST_HOURS; ++i) {
    RainForecast &forecast = rainForecasts[i];
    forecast.endsAt = hourly["time"][i] | time_t{0};
    forecast.amountMm = hourly["precipitation"][i] | NAN;
    const int chance = hourly["precipitation_probability"][i] | -1;
    forecast.chance = chance >= 0 && chance <= 100 ? chance : -1;
  }
  rainApiTime = doc["current"]["time"] | time_t{0};
  rainFetchMs = millis();

  lastWeatherFetch = time(nullptr);
  lastSyncTime = lastWeatherFetch;
  Serial.println(secure ? "Weather: HTTPS forecast updated" : "Weather: city-level forecast updated");
  const RainForecast *forecast = currentRainForecast();
  if (forecast && forecast->chance >= 0) Serial.printf("Weather: %d%% precipitation chance this hour\n", forecast->chance);
  return true;
}

void ensureWeather() {
  time_t nowT = time(nullptr);
  if ((isnan(tempC) || isnan(tempMinC) || isnan(tempMaxC) || isnan(windSpeedMs) || isnan(windDirectionDeg) || isnan(uvIndex) ||
       (nowT - lastWeatherFetch) > WEATHER_INTERVAL_SEC) &&
      WiFi.status() == WL_CONNECTED) {
    if (fetchWeather()) dataDirty = true;
  }
}
#endif

#if DESKBUDDY_KP_INDEX
bool fetchKpIndex() {
  if (WiFi.status() != WL_CONNECTED || !hasTlsBufferSpace()) return false;

  WiFiClientSecure client;
  client.setInsecure();

  HTTPClient http;
  if (!http.begin(client, "https://services.swpc.noaa.gov/products/noaa-planetary-k-index.json")) {
    return false;
  }

  int code = http.GET();
  if (code != 200) {
    http.end();
    return false;
  }

  String body = http.getString();
  http.end();

  int lastRow = body.lastIndexOf('[');
  if (lastRow < 0) return false;

  int firstComma = body.indexOf(',', lastRow);
  if (firstComma < 0) return false;

  int q1 = body.indexOf('"', firstComma);
  if (q1 < 0) return false;
  int q2 = body.indexOf('"', q1 + 1);
  if (q2 < 0) return false;

  String kpStrLocal = body.substring(q1 + 1, q2);
  kpIndex = kpStrLocal.toFloat();

  lastKpFetch = time(nullptr);
  lastSyncTime = lastKpFetch;
  return true;
}

void ensureKpIndex() {
  time_t nowT = time(nullptr);
  if ((isnan(kpIndex) || (nowT - lastKpFetch) > KP_INTERVAL_SEC) &&
      WiFi.status() == WL_CONNECTED) {
    if (fetchKpIndex()) dataDirty = true;
  }
}
#endif

#if DESKBUDDY_WEATHER_METRICS
static void updateWeatherMetrics() {
#if DESKBUDDY_FORECAST
  ensureWeather();
#endif
#if DESKBUDDY_SUN_TIMES
  ensureSunTimesForToday();
#endif
#if DESKBUDDY_KP_INDEX
  ensureKpIndex();
#endif
}
#endif

// =========================================================
// DRAW HELPERS
// =========================================================
void drawCard(int x, int y, int w, int h, bool accent = false) {
  tft.fillRoundRect(x, y, w, h, 10, COL_PANEL);
  tft.drawRoundRect(x, y, w, h, 10, accent ? COL_ACCENT : COL_STROKE);
}

void drawTopBar(const String& title) {
  tft.fillRect(0, 0, SCREEN_W, TOPBAR_H, COL_PANEL_ALT);
  tft.drawFastHLine(0, TOPBAR_H - 1, SCREEN_W, COL_STROKE);

  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(COL_TEXT, COL_PANEL_ALT);
  tft.drawString(title, 10, 9, 2);

  const int bs = 25;
  const int by = 4;

  // Power button (rightmost)
  const int bx = SCREEN_W - bs - 6;
  const bool backlightDimmed = isBacklightDimmed() || sleepOff;
  uint16_t pwrBg = backlightDimmed ? COL_ACCENT : COL_PANEL;
  uint16_t pwrFg = backlightDimmed ? TFT_BLACK : COL_TEXT;
  tft.fillRoundRect(bx, by, bs, bs, 7, pwrBg);
  tft.drawRoundRect(bx, by, bs, bs, 7, COL_ACCENT);
  const int cx = bx + 12;
  const int cy = by + 12;
  tft.drawCircle(cx, cy + 1, 6, pwrFg);
  tft.drawFastHLine(cx - 4, cy - 5, 9, pwrBg);
  tft.drawFastVLine(cx, cy - 7, 6, pwrFg);

  // Info / Status button (left of power button)
  const int ix = bx - bs - 4;
  bool onStatus = (currentPage == PAGE_STATUS);
  uint16_t infoBg = onStatus ? COL_ACCENT : COL_PANEL;
  uint16_t infoFg = onStatus ? TFT_BLACK : COL_TEXT;
  tft.fillRoundRect(ix, by, bs, bs, 7, infoBg);
  tft.drawRoundRect(ix, by, bs, bs, 7, COL_ACCENT);
  const int icx = ix + 12;
  const int icy = by + 12;
  tft.fillCircle(icx, icy - 5, 2, infoFg);
  tft.fillRect(icx - 1, icy - 1, 3, 9, infoFg);
}

void drawNavBar() {
  const int y = SCREEN_H - NAV_H;
  tft.fillRect(0, y, SCREEN_W, NAV_H, COL_PANEL_ALT);
  tft.drawFastHLine(0, y, SCREEN_W, COL_STROKE);

  const int btnW = SCREEN_W / NAV_COUNT;

  for (int i = 0; i < NAV_COUNT; i++) {
    int bx = i * btnW;
    bool active = currentPage == navTabs[i].page;
#if DESKBUDDY_NWS_ALERTS && DESKBUDDY_WEATHER_METRICS
    active = active || (currentPage == PAGE_WEATHER_ALERTS && navTabs[i].page == PAGE_WEATHER);
#endif

    uint16_t bg = active ? COL_ACCENT : COL_PANEL;
    uint16_t fg = active ? TFT_BLACK : COL_TEXT;

    tft.fillRoundRect(bx + 2, y + 5, btnW - 4, NAV_H - 10, 7, bg);
    tft.drawRoundRect(bx + 2, y + 5, btnW - 4, NAV_H - 10, 7, active ? COL_ACCENT : COL_STROKE);

    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(fg, bg);
    tft.drawString(navTabs[i].label, bx + btnW / 2, y + NAV_H / 2, 1);
  }

  tft.setTextDatum(TL_DATUM);
}

static void beginHomeWidget(int x, int y, int w, int h, bool accent) {
  tft.startWrite();
  tft.setClipRect(x, y, w, h);
  drawCard(x, y, w, h, accent);
  tft.setTextDatum(TL_DATUM);
}

static void finishHomeWidget() {
  tft.clearClipRect();
  tft.endWrite();
}

#if DESKBUDDY_SUN_TIMES
static void drawCleanSunIcon(int cx, int cy, uint16_t c) {
  tft.fillCircle(cx, cy, 4, c);
  tft.drawLine(cx, cy - 9, cx, cy - 7, c);
  tft.drawLine(cx, cy + 7, cx, cy + 9, c);
  tft.drawLine(cx - 9, cy, cx - 7, cy, c);
  tft.drawLine(cx + 7, cy, cx + 9, cy, c);
  tft.drawLine(cx - 6, cy - 6, cx - 5, cy - 5, c);
  tft.drawLine(cx + 5, cy - 5, cx + 6, cy - 6, c);
  tft.drawLine(cx - 6, cy + 6, cx - 5, cy + 5, c);
  tft.drawLine(cx + 5, cy + 5, cx + 6, cy + 6, c);
}

static void drawMoonIcon(int cx, int cy, uint16_t c) {
  tft.fillCircle(cx, cy, 6, c);
  tft.fillCircle(cx + 4, cy - 2, 6, COL_PANEL);
}
#endif

int drawWrappedTextLimited(int x, int y, int maxW, const String& text, int font, uint16_t fg, uint16_t bg, int maxLines) {
  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(fg, bg);

  const int lineH = tft.fontHeight((uint8_t)font) + 2;
  String line = "";
  String word = "";
  int linesDrawn = 0;

  auto flushLine = [&]() {
    if (linesDrawn >= maxLines) return;
    if (line.length() > 0) tft.drawString(line, x, y, font);
    y += lineH;
    line = "";
    linesDrawn++;
  };

  auto placeWordOnEmptyLine = [&]() {
    if (word.length() == 0 || linesDrawn >= maxLines) return;

    while (tft.textWidth(word.c_str(), lgfxFont(font)) > maxW && word.length() > 1) {
      int cut = word.length();
      while (cut > 1 && tft.textWidth(word.substring(0, cut).c_str(), lgfxFont(font)) > maxW) cut--;
      if (linesDrawn >= maxLines) return;
      tft.drawString(word.substring(0, cut), x, y, font);
      y += lineH;
      linesDrawn++;
      word = word.substring(cut);
    }

    if (linesDrawn < maxLines) {
      line = word;
      word = "";
    }
  };

  auto flushWord = [&]() {
    if (word.length() == 0 || linesDrawn >= maxLines) return;

    if (line.length() == 0) {
      placeWordOnEmptyLine();
      return;
    }

    String candidate = line + " " + word;
    if (tft.textWidth(candidate.c_str(), lgfxFont(font)) <= maxW) {
      line = candidate;
      word = "";
      return;
    }

    flushLine();
    placeWordOnEmptyLine();
  };

  for (int i = 0; i < (int)text.length(); i++) {
    if (linesDrawn >= maxLines) break;
    char c = text[i];

    if (c == '\n') {
      flushWord();
      flushLine();
      continue;
    }

    if (c == ' ') {
      flushWord();
      continue;
    }

    word += c;
  }

  if (linesDrawn < maxLines) {
    flushWord();
    if (line.length() > 0) flushLine();
  }

  return y;
}

// =========================================================
// HOME WIDGETS
// =========================================================
void drawClockCard(bool force = false) {
  const int x = 8, y = PAGE_ROW1_Y, w = 224, h = HOME_WIDGET_H;
  const int textX = x + 10;
  constexpr int clockTextWidth = 131;
  constexpr int dateOffset = 43;
  constexpr int contextOffset = 59;
  constexpr int detailsBottom = 67;

  time_t now = time(nullptr);
  struct tm tmNow;
  localtime_r(&now, &tmNow);

  String timeBuf = formatClockParts(tmNow, true);
  String dateBuf = formatDateParts(tmNow);

#if DESKBUDDY_SUN_TIMES
  String sr = formatMinuteOfDay(sunriseMin);
  String ss = formatMinuteOfDay(sunsetMin);
#endif

  const String weekBuf = "W" + weekNumberText();
  String contextClock;
  if (tz2Key.length() > 0 && tz2Label.length() > 0) {
    const char* posix2 = timezonePosixByKey(tz2Key);
    setenv("TZ", posix2, 1); tzset();
    struct tm tm2; localtime_r(&now, &tm2);
    setenv("TZ", timezonePosixByKey(timezoneKey), 1); tzset();
    contextClock = tz2Label + " " + formatClockParts(tm2, false);
  }
  String details = dateBuf + "|" + weekBuf + "|" + contextClock;
#if DESKBUDDY_SUN_TIMES
  details += "|" + sr + "|" + ss;
#endif
  const bool redrawCard = force || cacheClock.isEmpty();
  const bool redrawTime = redrawCard || timeBuf != cacheClock;
  const bool redrawDetails = redrawCard || details != cacheClockDetails;
  if (!redrawTime && !redrawDetails) return;

  tft.startWrite();
  if (redrawCard) drawCard(x, y, w, h, true);
  tft.setTextDatum(TL_DATUM);
  if (redrawTime) {
    tft.fillRect(textX, y + 11, clockTextWidth, dateOffset - 11, COL_PANEL);
    tft.setTextColor(COL_TEXT, COL_PANEL);
    const int splitAt = useUsRegionFormat() ? timeBuf.lastIndexOf(' ') : -1;
    const String clockMain = splitAt > 0 ? timeBuf.substring(0, splitAt) : timeBuf;
    tft.drawString(clockMain, textX, y + 11, 4);
    if (splitAt > 0) {
      const int suffixX = x + 14 + tft.textWidth(clockMain.c_str(), lgfxFont(4));
      tft.drawString(timeBuf.substring(splitAt + 1), suffixX, y + 18, 2);
    }
    cacheClock = timeBuf;
  }

  if (redrawDetails) {
    tft.fillRect(textX, y + dateOffset, clockTextWidth, detailsBottom - dateOffset, COL_PANEL);
    tft.fillRect(x + 142, y + 12, 78, 48, COL_PANEL);
    constexpr int weekGap = 7;
    const int dateWidth = tft.textWidth(dateBuf.c_str(), lgfxFont(2)) + weekGap +
                          tft.textWidth(weekBuf.c_str(), lgfxFont(2));
    const int dateFont = dateWidth <= clockTextWidth ? 2 : 1;
    const int weekX = textX + tft.textWidth(dateBuf.c_str(), lgfxFont(dateFont)) + weekGap;
    tft.setClipRect(textX, y + dateOffset, clockTextWidth, contextOffset - dateOffset);
    tft.setTextColor(COL_DIM, COL_PANEL);
    tft.drawString(dateBuf, textX, y + dateOffset, dateFont);
    tft.drawString(weekBuf, weekX, y + dateOffset, dateFont);
    tft.clearClipRect();

    tft.setTextColor(COL_ACCENT, COL_PANEL);
    if (!contextClock.isEmpty()) {
      tft.setClipRect(textX, y + contextOffset, clockTextWidth, detailsBottom - contextOffset);
      tft.drawString(contextClock, textX, y + contextOffset, 1);
      tft.clearClipRect();
    }
#if DESKBUDDY_SUN_TIMES
    drawCleanSunIcon(x + 151, y + 22, COL_ACCENT);
    drawMoonIcon(x + 151, y + 50, COL_ACCENT);
    tft.drawString(sr, x + 165, y + 15, 2);
    tft.drawString(ss, x + 165, y + 43, 2);
#endif
    cacheClockDetails = details;
  }
  tft.endWrite();
}

void drawWeatherStyleMetricCard(int x, int y, int w, int h, const char* label, const String& value, String& cache, bool force = false, const String& detail = "") {
  String combined = String(label) + "|" + value + "|" + detail + "|" + String(COL_PANEL) + "|" +
                    String(COL_STROKE) + "|" + String(COL_TEXT);

  if (!force && combined == cache) return;
  beginHomeWidget(x, y, w, h, true);
  tft.setTextColor(COL_DIM, COL_PANEL);
  tft.drawString(label, x + 10, y + 8, 2);

  tft.setTextColor(COL_TEXT, COL_PANEL);
  tft.drawString(value, x + 10, y + 28, 4);

  if (detail.length() > 0) {
    tft.setTextColor(COL_ACCENT, COL_PANEL);
    tft.drawString(detail, x + 10, y + 52, 1);
  }

  finishHomeWidget();
  cache = combined;
}

#if DESKBUDDY_SUN_TIMES
void drawSunEventWidget(int x, int y, int w, int h, String& cache, bool force = false) {
  String label = nextSunLabel();
  String value = nextSunTimeText();
  String combined = label + "|" + value + "|" + String(COL_PANEL) + "|" +
                    String(COL_STROKE) + "|" + String(COL_TEXT) + "|" + String(COL_ACCENT);

  if (!force && combined == cache) return;
  beginHomeWidget(x, y, w, h, true);
  tft.setTextColor(COL_DIM, COL_PANEL);
  tft.drawString(label, x + 10, y + 8, 2);

  tft.setTextColor(COL_TEXT, COL_PANEL);
  if (useUsRegionFormat()) {
    int splitAt = value.lastIndexOf(' ');
    String mainValue = splitAt > 0 ? value.substring(0, splitAt) : value;
    String suffix = splitAt > 0 ? value.substring(splitAt + 1) : "";
    tft.drawString(mainValue, x + 10, y + 30, 4);
    if (suffix.length() > 0) {
      int suffixX = x + 10 + tft.textWidth(mainValue.c_str(), lgfxFont(4)) + 3;
      tft.drawString(suffix, suffixX, y + 35, 2);
    }
  } else {
    tft.drawString(value, x + 10, y + 30, 4);
  }

  finishHomeWidget();
  cache = combined;
}
#endif

void drawFocusTimerWidget(int x, int y, int w, int h, String& cache, bool force = false) {
  String value = formatTimerClock(focusRemainingSec);
  String hint = focusHintText();
  String combined = value + "|" + hint + "|" + String(focusMenuOpen ? 1 : 0) +
                    "|" + String(COL_PANEL) + "|" + String(COL_ACCENT) + "|" + String(COL_TEXT) +
                    "|" + String(pomodoroEnabled ? 1 : 0) + "|" + String(pomInBreak ? 1 : 0) + "|" + String(pomSessionCount);

  if (!force && combined == cache) return;
  beginHomeWidget(x, y, w, h, true);

  if (pomodoroEnabled) {
    tft.setTextColor(pomInBreak ? COL_GREEN : COL_ACCENT, COL_PANEL);
    tft.drawString(pomInBreak ? "BREAK" : "WORK", x + 10, y + 8, 2);
  } else {
    tft.setTextColor(COL_DIM, COL_PANEL);
    tft.drawString("Timer", x + 10, y + 8, 2);
  }

  if (focusMenuOpen && !pomodoroEnabled) {
    tft.setTextColor(COL_TEXT, COL_PANEL);
    tft.drawString("Select", x + 10, y + 22, 4);
    tft.setTextColor(COL_DIM, COL_PANEL);
    tft.drawString("duration", x + 10, y + 44, 2);
  } else if (pomodoroEnabled && !focusTimerRunning && !focusTimerFinished) {
    tft.setTextColor(COL_DIM, COL_PANEL);
    tft.drawString("Tap to", x + 10, y + 26, 2);
    tft.drawString("start", x + 10, y + 42, 2);
  } else {
    tft.setTextColor(focusTimerFinished ? COL_GREEN : COL_TEXT, COL_PANEL);
    tft.drawString(value, x + 10, y + 24, 4);
    if (pomodoroEnabled) {
      for (int i = 0; i < 4; i++) {
        uint16_t dc = (i < pomSessionCount % 4) ? COL_ACCENT : COL_STROKE;
        tft.fillCircle(x + 10 + i * 12, y + 60, 4, dc);
      }
    } else {
      tft.setTextColor(COL_DIM, COL_PANEL);
      tft.drawString(hint, x + 10, y + 49, 1);
    }
  }

  finishHomeWidget();
  cache = combined;
}

#if DESKBUDDY_FORECAST
static void drawRainCard(int x, int y, int w, int h, String &cache, bool force = false) {
  const RainForecast *forecast = currentRainForecast();
  const String amount = rainText(forecast ? forecast->amountMm : NAN);
  const String chance = forecast && forecast->chance >= 0 ? String(forecast->chance) : String("--");
  drawWeatherStyleMetricCard(x, y, w, h, "Rain", amount, cache, force, chance + "% this hour");
}
#endif

#if DESKBUDDY_NOTES
static void drawQuickNoteWidget(int x, int y, int w, int h, String &cache, bool force) {
  int latest = 0;
  while (latest + 1 < STICKY_COUNT && stickyNote[latest].isEmpty()) ++latest;
  const String &note = stickyNote[latest];
  if (!force && note == cache) return;

  beginHomeWidget(x, y, w, h, false);
  tft.setTextColor(COL_DIM, COL_PANEL);
  tft.drawString("Quick Note", x + 10, y + 8, 2);
  if (note.isEmpty()) {
    tft.drawString("No quick notes yet", x + 10, y + 33, 1);
  } else {
    const int width = w - 20;
    const int font = tft.textWidth(note.c_str(), lgfxFont(2)) <= width ? 2 : 1;
    const int maxLines = (h - 28) / (tft.fontHeight(static_cast<uint8_t>(font)) + 2);
    drawWrappedTextLimited(x + 10, y + 27, width, note, font, COL_TEXT, COL_PANEL, maxLines);
  }
  finishHomeWidget();
  cache = note;
}
#endif

#if DESKBUDDY_SD_WAV
static void drawCurrentTrackWidget(int x, int y, int w, int h, String &cache, bool force) {
  const auto state = cydMusicState();
  const bool active = state == CydMusicState::Playing || state == CydMusicState::Paused;
  char key[100];
  const size_t prefix = snprintf(key, sizeof(key), "%u:", static_cast<unsigned>(state));
  char *track = key + prefix;
  const size_t capacity = sizeof(key) - prefix;
  const size_t length = active ? copyCydMusicCurrentTrack(track, capacity) : 0;
  if (!force && cache == key) return;
  cache = key;

  beginHomeWidget(x, y, w, h, active);
  tft.setTextColor(COL_DIM, COL_PANEL);
  tft.drawString("Current track", x + 10, y + 8, 2);
  const int width = w - 20;
  const char *status = state == CydMusicState::Idle ? "Nothing playing" : cydMusicStatusText(state);
  if (*track) {
    // The player only publishes WAV, MP3, and IRD filenames.
    if (length > 4 && length < capacity) track[length - 4] = '\0';
    if (tft.textWidth(track, lgfxFont(2)) <= width) {
      tft.setTextColor(COL_TEXT, COL_PANEL);
      tft.drawString(track, x + 10, y + 29, 2);
    } else {
      drawWrappedTextLimited(x + 10, y + 26, width, track, 1, COL_TEXT, COL_PANEL, 3);
    }
    tft.setTextColor(COL_DIM, COL_PANEL);
    tft.drawString(status, x + 10, y + h - 14, 1);
  } else {
    drawWrappedTextLimited(x + 10, y + 34, width, status, 1, COL_TEXT, COL_PANEL, 2);
  }
  finishHomeWidget();
}
#endif

void drawHomeSlotWidget(int slot, bool force = false) {
  int x, y, w, h;
  getHomeSlotRect(slot, x, y, w, h);

  switch (homeWidgetSlots[slot]) {
    case HOME_WIDGET_WEEK:
      drawWeatherStyleMetricCard(x, y, w, h, "Week", weekNumberText(), cacheHomeSlots[slot], force);
      break;
    case HOME_WIDGET_TIMER:
      drawFocusTimerWidget(x, y, w, h, cacheHomeSlots[slot], force);
      break;
#if DESKBUDDY_FORECAST
    case HOME_WIDGET_RAIN:
      drawRainCard(x, y, w, h, cacheHomeSlots[slot], force);
      break;
    case HOME_WIDGET_OUTDOOR:
      drawWeatherStyleMetricCard(x, y, w, h, "Outdoor", tempText(), cacheHomeSlots[slot], force, tempRangeText());
      break;
    case HOME_WIDGET_UV:
      drawWeatherStyleMetricCard(x, y, w, h, "UV index", uvText(), cacheHomeSlots[slot], force, uvLevelText());
      break;
    case HOME_WIDGET_WIND:
      drawWeatherStyleMetricCard(x, y, w, h, "Wind", windText(), cacheHomeSlots[slot], force, windDirectionText());
      break;
#endif
#if DESKBUDDY_KP_INDEX
    case HOME_WIDGET_KP:
      drawWeatherStyleMetricCard(x, y, w, h, "KP index", kpText(), cacheHomeSlots[slot], force, kpLevelText());
      break;
#endif
#if DESKBUDDY_SUN_TIMES
    case HOME_WIDGET_SUN:
      drawSunEventWidget(x, y, w, h, cacheHomeSlots[slot], force);
      break;
#endif
    case HOME_WIDGET_HYDRATION:
      drawHydrationWidget(x, y, w, h, cacheHomeSlots[slot], force);
      break;
#if DESKBUDDY_HABITS
    case HOME_WIDGET_HABITS:
      drawHabitsWidget(x, y, w, h, cacheHomeSlots[slot], force);
      break;
#endif

#if DESKBUDDY_HOME_ASSISTANT
    case HOME_WIDGET_HA1:
    case HOME_WIDGET_HA2:
    case HOME_WIDGET_HA3:
    case HOME_WIDGET_HA4: {
      int hi = homeWidgetSlots[slot] - HOME_WIDGET_HA1;
      String lbl = haSensorLabel[hi].length() > 0 ? haSensorLabel[hi] : (String("HA ") + String(hi + 1));
      String val = haSensorValue[hi].length() > 0 ? haSensorValue[hi] : "--";
      drawWeatherStyleMetricCard(x, y, w, h, lbl.c_str(), val, cacheHomeSlots[slot], force, haSensorUnit[hi]);
      break;
    }
#endif

    case HOME_WIDGET_COUNTDOWN:
      drawCountdownWidget(x, y, w, h, cacheHomeSlots[slot], force);
      break;
#if DESKBUDDY_NOTES
    case HOME_WIDGET_QUICK_NOTE:
      drawQuickNoteWidget(x, y, w, h, cacheHomeSlots[slot], force);
      break;
#endif
#if DESKBUDDY_SD_WAV
    case HOME_WIDGET_CURRENT_TRACK:
      drawCurrentTrackWidget(x, y, w, h, cacheHomeSlots[slot], force);
      break;
#endif
  }
}

void drawFocusMenuOverlay(bool force = false) {
  String combined = String(focusTimerRunning ? 1 : 0) + "|" + String(focusTimerFinished ? 1 : 0) +
                    "|" + String(COL_PANEL_ALT) + "|" + String(COL_PANEL) + "|" + String(COL_ACCENT);
  if (!force && combined == cacheTimerMenu) return;
  cacheTimerMenu = combined;

  tft.fillRect(0, 0, SCREEN_W, SCREEN_H, COL_BG);
  tft.fillRoundRect(TIMER_MENU_X, TIMER_MENU_Y, TIMER_MENU_W, TIMER_MENU_H, 12, COL_PANEL_ALT);
  tft.drawRoundRect(TIMER_MENU_X, TIMER_MENU_Y, TIMER_MENU_W, TIMER_MENU_H, 12, COL_ACCENT);

  tft.setTextColor(COL_TEXT, COL_PANEL_ALT);
  tft.drawString("Start timer", TIMER_MENU_X + 14, TIMER_MENU_Y + 12, 2);
  tft.setTextColor(COL_DIM, COL_PANEL_ALT);
  tft.drawString("Choose a session length", TIMER_MENU_X + 14, TIMER_MENU_Y + 34, 1);

  const int btnW = 74;
  const int btnH = 28;
  const int col1X = TIMER_MENU_X + 14;
  const int col2X = TIMER_MENU_X + 112;
  const int row1Y = TIMER_MENU_Y + 54;
  const int row2Y = TIMER_MENU_Y + 88;
  const int row3Y = TIMER_MENU_Y + 122;

  String labels[6];
  const int xs[] = {col1X, col2X, col1X, col2X, col1X, col2X};
  const int ys[] = {row1Y, row1Y, row2Y, row2Y, row3Y, row3Y};
  for (int i = 0; i < 6; i++) {
    labels[i] = String(timerPresetMin[i]) + " min";
  }

  for (int i = 0; i < 6; i++) {
    tft.fillRoundRect(xs[i], ys[i], btnW, btnH, 8, COL_PANEL);
    tft.drawRoundRect(xs[i], ys[i], btnW, btnH, 8, COL_STROKE);
    tft.setTextColor(COL_TEXT, COL_PANEL);
    tft.drawCentreString(labels[i].c_str(), xs[i] + btnW / 2, ys[i] + 7, 2);
  }

  const int actionY = TIMER_MENU_Y + 160;
  const int actionW = 152;
  const int actionX = TIMER_MENU_X + 24;
  const char* actionLabel = focusTimerRunning ? "Stop" : (focusTimerFinished ? "Reset" : nullptr);
  uint16_t actionColor = focusTimerRunning ? COL_RED : COL_ACCENT;

  if (actionLabel) {
    tft.fillRoundRect(actionX, actionY - 4, actionW, 26, 8, COL_PANEL);
    tft.drawRoundRect(actionX, actionY - 4, actionW, 26, 8, actionColor);
    tft.setTextColor(actionColor, COL_PANEL);
    tft.drawCentreString(actionLabel, actionX + actionW / 2, actionY + 4, 2);
  } else {
    tft.setTextColor(COL_DIM, COL_PANEL_ALT);
    tft.drawCentreString("Tap outside to close", TIMER_MENU_X + TIMER_MENU_W / 2, TIMER_MENU_Y + TIMER_MENU_H - 13, 1);
  }
}

void drawTimerDoneOverlay(bool force = false) {
  if (!timerDoneDialogOpen) return;

  String elapsed = formatElapsedText(focusDurationSec);
  String countdown = timerDoneCountdownText();
  bool flashOn = flashModeEnabled && ((millis() / 300UL) % 2UL == 0);
  setBacklight(flashModeEnabled ? (flashOn ? FLASH_BL_HIGH : FLASH_BL_LOW) : BL_FULL);
  String combined = elapsed + "|" + String(COL_PANEL_ALT) + "|" + String(COL_ACCENT) + "|" + String(COL_TEXT);
  String flashKey = String(flashOn ? 1 : 0);
  if (force || combined != cacheTimerDone || flashKey != cacheTimerDoneFlash) {
    cacheTimerDone = combined;
    cacheTimerDoneFlash = flashKey;
    cacheTimerDoneCountdown = "";

    uint16_t backdrop = flashOn ? COL_ACCENT : COL_BG;
    uint16_t panelBorder = flashOn ? TFT_WHITE : COL_ACCENT;
    tft.fillRect(0, 0, SCREEN_W, SCREEN_H, backdrop);
    tft.fillRoundRect(TIMER_DONE_X, TIMER_DONE_Y, TIMER_DONE_W, TIMER_DONE_H, 12, COL_PANEL_ALT);
    tft.drawRoundRect(TIMER_DONE_X, TIMER_DONE_Y, TIMER_DONE_W, TIMER_DONE_H, 12, panelBorder);

    tft.setTextColor(COL_TEXT, COL_PANEL_ALT);
    tft.drawCentreString("Timer complete", TIMER_DONE_X + TIMER_DONE_W / 2, TIMER_DONE_Y + 14, 2);
    tft.setTextColor(COL_ACCENT, COL_PANEL_ALT);
    tft.drawCentreString(elapsed, TIMER_DONE_X + TIMER_DONE_W / 2, TIMER_DONE_Y + 42, 2);
    tft.setTextColor(COL_DIM, COL_PANEL_ALT);
    tft.drawCentreString("Tap anywhere to acknowledge", TIMER_DONE_X + TIMER_DONE_W / 2, TIMER_DONE_Y + 68, 1);
  }

  if (force || countdown != cacheTimerDoneCountdown) {
    cacheTimerDoneCountdown = countdown;
    tft.fillRect(TIMER_DONE_X + 28, TIMER_DONE_Y + 82, TIMER_DONE_W - 56, 12, COL_PANEL_ALT);
    tft.setTextColor(COL_DIM, COL_PANEL_ALT);
    tft.drawCentreString(countdown.c_str(), TIMER_DONE_X + TIMER_DONE_W / 2, TIMER_DONE_Y + 82, 1);
  }
}

// =========================================================
// REMINDER OVERLAYS
// =========================================================
static void dismissReminder(bool &active, unsigned long &lastDismissed) {
  active = false;
  lastDismissed = millis();
  displayedReminderSeconds = REMINDER_REDRAW;
  if (!timerDoneDialogOpen) applyDisplayBacklight();
  pageDirty = true;
}

static void drawReminderOverlay(const char *title, const String &text, bool autoClose) {
  const unsigned long elapsed = std::min(millis() - reminderStartMs, REMINDER_AUTO_CLOSE_MS);
  const int remaining = autoClose ? static_cast<int>((REMINDER_AUTO_CLOSE_MS - elapsed + 999) / 1000) : -1;
  if (remaining == displayedReminderSeconds) return;

  if (displayedReminderSeconds == REMINDER_REDRAW) {
    tft.fillScreen(COL_BG);
    tft.fillRoundRect(20, 61, 200, 198, 14, COL_PANEL_ALT);
    tft.drawRoundRect(20, 61, 200, 198, 14, COL_ACCENT);
    tft.setTextColor(COL_ACCENT, COL_PANEL_ALT);
    tft.drawCentreString(title, SCREEN_W / 2, 82, 4);

    constexpr int width = 168;
    const int textWidth = tft.textWidth(text.c_str(), lgfxFont(2));
    if (textWidth <= width && text.indexOf('\n') < 0) {
      tft.setTextColor(COL_TEXT, COL_PANEL_ALT);
      tft.drawCentreString(text, SCREEN_W / 2, 143, 2);
    } else {
      const int font = textWidth <= width * 3 ? 2 : 1;
      const int lines = 72 / (tft.fontHeight(static_cast<uint8_t>(font)) + 2);
      drawWrappedTextLimited(36, 122, width, text, font, COL_TEXT, COL_PANEL_ALT, lines);
    }
    tft.setTextColor(COL_DIM, COL_PANEL_ALT);
    tft.drawCentreString("Tap to dismiss", SCREEN_W / 2, 232, 1);
  }

  if (autoClose) {
    tft.fillRect(88, 200, 64, 20, COL_PANEL_ALT);
    tft.setTextColor(COL_DIM, COL_PANEL_ALT);
    tft.drawCentreString(String(remaining) + "s", SCREEN_W / 2, 200, 2);
  }
  displayedReminderSeconds = remaining;
}

#if DESKBUDDY_NWS_ALERTS
static void showNewWeatherAlert(String notification) {
  if (notification.isEmpty()) return;
  Serial.println("Weather: new severe alert: " + notification);
  weatherAlertText = std::move(notification);
  displayedReminderSeconds = REMINDER_REDRAW;
  wakeDisplay(false);
#if DESKBUDDY_BLUETOOTH
  weatherAlertNeedsChime = true;
#endif
}
#endif

// =========================================================
// PAGES
// =========================================================
void drawHomePageFull() {
  tft.fillScreen(COL_BG);
  drawTopBar(homeTitleText());
  drawNavBar();

  cacheClock = "";
  cacheFocusTimer = "";
  for (int i = 0; i < HOME_SLOT_COUNT; i++) {
    cacheHomeSlots[i] = "";
  }

  pageDirty = false;
  lastDrawnPage = PAGE_HOME;

  drawClockCard(true);
  for (int i = 0; i < HOME_SLOT_COUNT; i++) {
    drawHomeSlotWidget(i, true);
  }
  if (focusMenuOpen) drawFocusMenuOverlay(true);
  if (timerDoneDialogOpen) drawTimerDoneOverlay(true);
}

void updateHomeDynamic() {
  if (timerDoneDialogOpen) {
    drawTimerDoneOverlay(false);
    return;
  }

  if (focusMenuOpen) {
    drawFocusMenuOverlay(false);
    return;
  }

  drawClockCard(false);
  for (int i = 0; i < HOME_SLOT_COUNT; i++) {
    drawHomeSlotWidget(i, false);
  }
}

#if DESKBUDDY_NWS_ALERTS && DESKBUDDY_WEATHER_METRICS
constexpr int WEATHER_ALERTS_X = 104;
constexpr int WEATHER_ALERTS_W = 68;
static String weatherAlertsButton;
static void updateWeatherAlertsButton();
#endif

#if DESKBUDDY_WEATHER_METRICS
#if DESKBUDDY_FORECAST
String weatherTempCache;
String weatherRainCache;
String weatherUvCache;
String weatherWindCache;
#endif
#if DESKBUDDY_SUN_TIMES
String weatherSunCache;
#endif
#if DESKBUDDY_KP_INDEX
String weatherKpCache;
#endif

static void clearWeatherDisplayCache() {
#if DESKBUDDY_FORECAST
  weatherTempCache = "";
  weatherRainCache = "";
  weatherUvCache = "";
  weatherWindCache = "";
#endif
#if DESKBUDDY_SUN_TIMES
  weatherSunCache = "";
#endif
#if DESKBUDDY_KP_INDEX
  weatherKpCache = "";
#endif
#if DESKBUDDY_NWS_ALERTS
  weatherAlertsButton = "";
#endif
}

void drawWeatherPageFull() {
  tft.fillScreen(COL_BG);
  drawTopBar("Weather");
  drawNavBar();
  clearWeatherDisplayCache();
  pageDirty = false;
  lastDrawnPage = PAGE_WEATHER;
}

void updateWeatherDynamic() {
#if DESKBUDDY_NWS_ALERTS
  updateWeatherAlertsButton();
#endif
#if DESKBUDDY_FORECAST
  drawWeatherStyleMetricCard(8, PAGE_ROW1_Y, 108, PAGE_WIDGET_H, "Outdoor", tempText(), weatherTempCache, false, tempRangeText());
  drawRainCard(124, PAGE_ROW1_Y, 108, PAGE_WIDGET_H, weatherRainCache);
  drawWeatherStyleMetricCard(8, PAGE_ROW2_Y, 108, PAGE_WIDGET_H, "UV index", uvText(), weatherUvCache, false, uvLevelText());
  drawWeatherStyleMetricCard(124, PAGE_ROW2_Y, 108, PAGE_WIDGET_H, "Wind", windText(), weatherWindCache, false, windDirectionText());
#endif
  constexpr int extraRow = DESKBUDDY_FORECAST ? PAGE_ROW3_Y : PAGE_ROW1_Y;
#if DESKBUDDY_SUN_TIMES
  drawSunEventWidget(8, extraRow, 108, PAGE_WIDGET_H, weatherSunCache);
#endif
#if DESKBUDDY_KP_INDEX
  constexpr int kpX = DESKBUDDY_SUN_TIMES ? 124 : 8;
  drawWeatherStyleMetricCard(kpX, extraRow, 108, PAGE_WIDGET_H, "KP index", kpText(), weatherKpCache, false, kpLevelText());
#endif
}
#endif

#if DESKBUDDY_NOTES
void drawNotesPageFull() {
  tft.fillScreen(COL_BG);
  drawTopBar("Notes");
  drawNavBar();

  drawCard(8, 42, 224, 226, true);

  pageDirty = false;
  lastDrawnPage = PAGE_NOTES;
  lastNotesText = "";
}

void updateNotesDynamic() {
  String combined = notesText;
  for (int i = 0; i < STICKY_COUNT; i++) combined += stickyNote[i];
  if (combined == lastNotesText && !notesDirty && !stickyDirty) return;
  lastNotesText = combined;
  notesDirty  = false;
  stickyDirty = false;

  tft.fillRect(18, 54, 204, 196, COL_PANEL);

  int y = 54;
  // Show sticky notes first (if any)
  for (int i = 0; i < STICKY_COUNT; i++) {
    if (stickyNote[i].length() == 0) continue;
    const int width = 188;
    const bool singleLine = stickyNote[i].indexOf('\n') < 0 && tft.textWidth(stickyNote[i].c_str(), lgfxFont(1)) <= width;
    const int height = singleLine ? 22 : 4 * (tft.fontHeight(uint8_t(1)) + 2) + 10;
    tft.fillRoundRect(18, y, 200, height, 4, COL_PANEL_ALT);
    tft.drawRoundRect(18, y, 200, height, 4, COL_ACCENT);
    drawWrappedTextLimited(24, y + 6, width, stickyNote[i], 1, COL_ACCENT, COL_PANEL_ALT, singleLine ? 1 : 4);
    y += height + 4;
  }
  if (y > 54) { tft.drawFastHLine(18, y + 2, 204, COL_STROKE); y += 8; }

  // Then the regular notes
  const int noteLines = std::min(8, (250 - y) / (tft.fontHeight(uint8_t(2)) + 2));
  if (noteLines > 0) drawWrappedTextLimited(18, y, 198, notesText, 2, COL_TEXT, COL_PANEL, noteLines);
}
#endif

constexpr int STATUS_WIFI_Y = 42;
constexpr int STATUS_IP_Y = 105;
constexpr int STATUS_SYSTEM_H = 56;
constexpr int STATUS_SD_X = 104;
constexpr int STATUS_SD_W = 68;
#if DESKBUDDY_BLUETOOTH
constexpr int STATUS_BLUETOOTH_Y = 148;
constexpr int STATUS_SYSTEM_Y = 212;
constexpr int STATUS_TEST_X = 144;
constexpr int STATUS_TEST_Y = STATUS_BLUETOOTH_Y + 33;
constexpr int STATUS_TEST_W = 78;
constexpr int STATUS_TEST_H = 20;
static const char *lastBluetoothStatus = nullptr;
#else
constexpr int STATUS_SYSTEM_Y = 148;
#endif

static void drawActionButton(int x, int y, int width, int height, const char *label, bool enabled) {
  const uint16_t color = enabled ? COL_ACCENT : COL_PANEL_ALT;
  tft.fillRoundRect(x, y, width, height, 8, color);
  tft.drawRoundRect(x, y, width, height, 8, enabled ? COL_ACCENT : COL_STROKE);
  tft.setTextColor(enabled ? TFT_BLACK : COL_DIM, color);
  tft.setTextDatum(middle_center);
  tft.drawString(label, x + width / 2, y + height / 2, 2);
  tft.setTextDatum(top_left);
}

#if DESKBUDDY_NWS_ALERTS
static const char *weatherAlertsStatus() {
  switch (nwsAlertState()) {
    case NwsAlertState::Waiting: return "Waiting to check NWS alerts";
    case NwsAlertState::Offline: return "Waiting for Wi-Fi";
    case NwsAlertState::Current: return nwsAlerts().count ? "Active NWS alerts" : "No active NWS alerts";
    case NwsAlertState::OutsideCoverage: return "NWS does not cover this location";
    case NwsAlertState::LowMemory: return "Waiting for memory to check alerts";
    case NwsAlertState::Unavailable: return "NWS alerts unavailable";
    case NwsAlertState::Stale: return "NWS alert check overdue";
  }
  return "NWS alerts unavailable";
}

#if DESKBUDDY_WEATHER_METRICS
static void updateWeatherAlertsButton() {
  String label = "Alerts";
  if (nwsAlertState() == NwsAlertState::Current && nwsAlerts().count > 0) {
    label += nwsAlerts().count > 9 ? " 9+" : " " + String(nwsAlerts().count);
  }
  if (label == weatherAlertsButton) return;
  drawActionButton(WEATHER_ALERTS_X, 4, WEATHER_ALERTS_W, 25, label.c_str(), true);
  weatherAlertsButton = label;
}
#endif

static unsigned drawnAlertsRevision = 0;
static NwsAlertState drawnAlertsState = NwsAlertState::Waiting;

static void updateWeatherAlertsPage(bool force = false) {
  const auto &data = nwsAlerts();
  const NwsAlertState state = nwsAlertState();
  if (!force && drawnAlertsRevision == data.revision && drawnAlertsState == state) return;
  drawnAlertsRevision = data.revision;
  drawnAlertsState = state;

  drawCard(8, 42, 224, 225, true);
  drawWrappedTextLimited(18, 52, 204, weatherAlertsStatus(), 2, COL_TEXT, COL_PANEL, 2);
  if (state != NwsAlertState::Current) return;

  for (size_t i = 0; i < data.shown; ++i) {
    const auto &alert = data.alerts[i];
    const int y = 76 + i * 56;
    tft.drawFastHLine(18, y, 204, COL_STROKE);
    const uint16_t color = alert.severity == "Extreme" || alert.severity == "Severe" ? COL_RED : COL_ACCENT;
    const int font = tft.textWidth(alert.event.c_str(), lgfxFont(2)) <= 204 ? 2 : 1;
    drawWrappedTextLimited(18, y + 5, 204, alert.event, font, color, COL_PANEL, 2);
    drawWrappedTextLimited(18, y + 25, 204, alert.headline, 1, COL_TEXT, COL_PANEL, 2);
  }
  if (data.count > data.shown) {
    tft.setTextColor(COL_DIM, COL_PANEL);
    tft.drawString("Showing " + String(data.shown) + " of " + String(data.count), 18, 246, 1);
  }
}

static void drawWeatherAlertsPage() {
  tft.fillScreen(COL_BG);
  drawTopBar("Weather alerts");
#if DESKBUDDY_WEATHER_METRICS
  drawActionButton(WEATHER_ALERTS_X, 4, WEATHER_ALERTS_W, 25, "Back", true);
#endif
  drawNavBar();
  updateWeatherAlertsPage(true);
  pageDirty = false;
  lastDrawnPage = PAGE_WEATHER_ALERTS;
}

#if DESKBUDDY_WEATHER_METRICS
static bool handleWeatherAlertsTouch(int x, int y) {
  if (currentPage != PAGE_WEATHER && currentPage != PAGE_WEATHER_ALERTS) return false;
  if (x < WEATHER_ALERTS_X || x >= WEATHER_ALERTS_X + WEATHER_ALERTS_W || y < 4 || y >= 29) return false;
  currentPage = currentPage == PAGE_WEATHER ? PAGE_WEATHER_ALERTS : PAGE_WEATHER;
  pageDirty = true;
  return true;
}
#endif
#endif

void drawStatusPageFull() {
  tft.fillScreen(COL_BG);
  drawTopBar("Status");
  drawActionButton(STATUS_SD_X, 4, STATUS_SD_W, 25, "SD Flash", true);
  drawNavBar();

  drawCard(8, STATUS_WIFI_Y, 108, 56, true);
  drawCard(124, STATUS_WIFI_Y, 108, 56, true);
  drawCard(8, STATUS_IP_Y, 224, 36, true);
#if DESKBUDDY_BLUETOOTH
  drawCard(8, STATUS_BLUETOOTH_Y, 224, 57, true);
#endif
  drawCard(8, STATUS_SYSTEM_Y, 108, STATUS_SYSTEM_H, true);
  drawCard(124, STATUS_SYSTEM_Y, 108, STATUS_SYSTEM_H, true);

  tft.setTextColor(COL_DIM, COL_PANEL);
#if DESKBUDDY_BLUETOOTH
  tft.drawString("Bluetooth", 18, STATUS_BLUETOOTH_Y + 6, 1);
#endif
  tft.drawString("IP address", 18, STATUS_IP_Y + 10, 2);

  pageDirty = false;
  lastDrawnPage = PAGE_STATUS;

  lastWifiText = "";
  lastSignalText = "";
  lastIpText = "";
  lastUptimeText = "";
  lastNetworkToggleText = "";
#if DESKBUDDY_BLUETOOTH
  lastBluetoothStatus = nullptr;
#endif
}

void updateStatusDynamic() {
  String w = wifiStatusText();
  if (w != lastWifiText) {
    tft.fillRect(18, STATUS_WIFI_Y + 26, 88, 27, COL_PANEL);
    tft.setTextColor(COL_DIM, COL_PANEL);
#if DESKBUDDY_WIFI_PROFILES
    tft.drawString("Wi-Fi profiles", 18, STATUS_WIFI_Y + 7, 2);
#else
    tft.drawString("WiFi", 18, STATUS_WIFI_Y + 7, 2);
#endif
    tft.setTextColor(statusColor(), COL_PANEL);
    tft.drawString(w, 18, STATUS_WIFI_Y + 28, 2);
    lastWifiText = w;
  }

  String s = signalText();
  if (s != lastSignalText) {
    tft.fillRect(134, STATUS_WIFI_Y + 25, 88, 28, COL_PANEL);
    tft.setTextColor(COL_DIM, COL_PANEL);
    tft.drawString("Signal", 134, STATUS_WIFI_Y + 7, 2);
    tft.setTextColor(COL_TEXT, COL_PANEL);
    tft.drawString(s, 134, STATUS_WIFI_Y + 25, 4);
    lastSignalText = s;
  }

  String ip = ipText();
  if (ip != lastIpText) {
    tft.fillRect(96, STATUS_IP_Y + 9, 126, 18, COL_PANEL);
    tft.setTextColor(COL_TEXT, COL_PANEL);
    tft.drawString(ip, 96, STATUS_IP_Y + 10, 2);
    lastIpText = ip;
  }

#if DESKBUDDY_BLUETOOTH
  const char *bluetooth = bluetoothAudioStatus();
  if (bluetooth != lastBluetoothStatus) {
    const bool ready = bluetoothAudioReady();
    tft.fillRect(18, STATUS_BLUETOOTH_Y + 15, 204, 18, COL_PANEL);
    tft.setClipRect(18, STATUS_BLUETOOTH_Y + 15, 204, 18);
    tft.setTextColor(COL_TEXT, COL_PANEL);
    tft.drawString(bluetoothSpeakerName.isEmpty() ? "No speaker configured" : bluetoothSpeakerName.c_str(),
                   18, STATUS_BLUETOOTH_Y + 15, 2);
    tft.clearClipRect();

    tft.fillRect(18, STATUS_BLUETOOTH_Y + 36, 121, 13, COL_PANEL);
    tft.setClipRect(18, STATUS_BLUETOOTH_Y + 36, 121, 13);
    tft.setTextColor(ready ? COL_GREEN : COL_DIM, COL_PANEL);
    tft.drawString(ready ? "Connected" : bluetooth, 18, STATUS_BLUETOOTH_Y + 38, 1);
    tft.clearClipRect();
    drawActionButton(STATUS_TEST_X, STATUS_TEST_Y, STATUS_TEST_W, STATUS_TEST_H,
                     ready ? "Test tone" : "Reconnect", ready || canReconnectBluetoothAudio());
    lastBluetoothStatus = bluetooth;
  }
#endif

  String up = uptimeText();
#if DESKBUDDY_WEATHER_METRICS
  const String sync = lastSyncText();
  String upCombined = up + "|" + sync;
#else
  const String &upCombined = up;
#endif
  if (upCombined != lastUptimeText) {
    tft.fillRect(18, STATUS_SYSTEM_Y + 23, 88, 28, COL_PANEL);
    tft.setTextColor(COL_DIM, COL_PANEL);
    tft.drawString("Uptime", 18, STATUS_SYSTEM_Y + 7, 2);
    tft.setTextColor(COL_TEXT, COL_PANEL);
    tft.drawString(up, 18, STATUS_SYSTEM_Y + 23, 2);
    tft.setTextColor(COL_DIM, COL_PANEL);
#if DESKBUDDY_WEATHER_METRICS
    tft.drawString(sync, 18, STATUS_SYSTEM_Y + 39, 1);
#endif
    lastUptimeText = upCombined;
  }

  String networkLabel = wifiEnabled ? "Enabled" : "Disabled";
  if (networkLabel != lastNetworkToggleText) {
    uint16_t btnBg = wifiEnabled ? COL_ACCENT : COL_PANEL_ALT;
    uint16_t btnFg = wifiEnabled ? TFT_BLACK : COL_TEXT;
    uint16_t btnStroke = wifiEnabled ? COL_ACCENT : COL_STROKE;

    tft.fillRect(132, STATUS_SYSTEM_Y + 7, 92, 43, COL_PANEL);
    tft.setTextColor(COL_DIM, COL_PANEL);
    tft.drawString("Network", 134, STATUS_SYSTEM_Y + 7, 2);
    tft.fillRoundRect(134, STATUS_SYSTEM_Y + 26, 88, 22, 8, btnBg);
    tft.drawRoundRect(134, STATUS_SYSTEM_Y + 26, 88, 22, 8, btnStroke);
    tft.setTextColor(btnFg, btnBg);
    tft.drawCentreString(networkLabel.c_str(), 178, STATUS_SYSTEM_Y + 29, 2);
    lastNetworkToggleText = networkLabel;
  }
}

#if DESKBUDDY_WIFI_PROFILES
constexpr int WIFI_PROFILE_ROW_Y = 45;
constexpr int WIFI_PROFILE_ROW_STEP = 33;
constexpr int WIFI_PROFILE_ROW_H = 29;
static const char *wifiProfileError = nullptr;
static const char *drawnWifiProfileStatus = nullptr;

static void updateWifiProfilesStatus() {
  const char *status = wifiProfileError;
  if (!status) {
    if (!wifiEnabled) status = "Wi-Fi disabled";
    else if (wifiConnectInProgress) status = "Connecting...";
    else status = WiFi.status() == WL_CONNECTED ? "Connected" : "Offline";
  }
  if (status == drawnWifiProfileStatus) return;
  drawnWifiProfileStatus = status;
  tft.fillRect(18, 221, 204, 35, COL_PANEL);
  drawWrappedTextLimited(18, 223, 204, status, 2, COL_DIM, COL_PANEL, 2);
}

static void drawWifiProfilesPage() {
  tft.fillScreen(COL_BG);
  drawTopBar("Wi-Fi profiles");
  drawActionButton(112, 4, 60, 25, "Back", true);
  drawNavBar();
  drawCard(8, 41, 224, 225, true);
  if (!sdWifiProfiles.count) {
    drawWrappedTextLimited(18, 52, 204, "No profiles in deskbuddy.ini", 2, COL_TEXT, COL_PANEL, 3);
  }
  for (size_t i = 0; i < sdWifiProfiles.count; ++i) {
    const int y = WIFI_PROFILE_ROW_Y + i * WIFI_PROFILE_ROW_STEP;
    const bool selected = sdWifiProfiles.selected == i;
    const uint16_t background = selected ? COL_ACCENT : COL_PANEL_ALT;
    tft.fillRoundRect(14, y, 212, WIFI_PROFILE_ROW_H, 5, background);
    tft.setClipRect(22, y, selected ? 145 : 196, WIFI_PROFILE_ROW_H);
    tft.setTextColor(selected ? TFT_BLACK : COL_TEXT, background);
    tft.drawString(sdWifiProfiles.labels[i], 22, y + 7, 2);
    tft.clearClipRect();
    if (selected) tft.drawString("Selected", 171, y + 11, 1);
  }
  drawnWifiProfileStatus = nullptr;
  updateWifiProfilesStatus();
  lastDrawnPage = PAGE_WIFI_PROFILES;
}
#endif

// =========================================================
// HABIT PAGE
// =========================================================
#if DESKBUDDY_HABITS
void drawHabitsPageFull() {
  tft.fillScreen(COL_BG);
  drawTopBar("Habits");
  drawNavBar();
  cacheHabitPage = "";
  pageDirty = false;
  lastDrawnPage = PAGE_HABITS;
}

void updateHabitsDynamic() {
  // Build cache key from state
  String key = "";
  for (int i = 0; i < HABIT_COUNT; i++) {
    if (!habitsEnabled[i]) continue;
    key += String(habitDone[i] ? "1" : "0");
    key += habitStreak[i];
  }
  key += String(COL_ACCENT);
  if (key == cacheHabitPage) return;
  cacheHabitPage = key;

  const int startY = 42;
  const int rowH   = 44;
  const int padX   = 8;
  const int w      = SCREEN_W - padX * 2;

  int row = 0;
  for (int i = 0; i < HABIT_COUNT; i++) {
    if (!habitsEnabled[i]) continue;
    if (row > 5) break;
    int y = startY + row * rowH;

    uint16_t bg = habitDone[i] ? COL_PANEL_ALT : COL_PANEL;
    uint16_t border = habitDone[i] ? COL_ACCENT : COL_STROKE;

    tft.fillRoundRect(padX, y, w, rowH - 4, 8, bg);
    tft.drawRoundRect(padX, y, w, rowH - 4, 8, border);

    // Checkbox
    int cbX = padX + 10;
    int cbY = y + (rowH - 4) / 2 - 8;
    tft.drawRoundRect(cbX, cbY, 16, 16, 3, habitDone[i] ? COL_ACCENT : COL_STROKE);
    if (habitDone[i]) {
      tft.fillRoundRect(cbX + 2, cbY + 2, 12, 12, 2, COL_ACCENT);
    }

    // Name
    tft.setTextColor(habitDone[i] ? COL_DIM : COL_TEXT, bg);
    tft.drawString(habitName[i], cbX + 24, y + 8, 2);

    // Streak
    if (habitStreak[i] > 0) {
      tft.setTextColor(COL_ACCENT, bg);
      String s = String(habitStreak[i]) + " day" + (habitStreak[i] == 1 ? "" : "s");
      tft.drawString(s, cbX + 24, y + 24, 1);
    }

    row++;
  }

  if (row == 0) {
    tft.setTextColor(COL_DIM, COL_BG);
    tft.setTextDatum(MC_DATUM);
    tft.drawString("Configure habits", SCREEN_W / 2, SCREEN_H / 2 - 10, 2);
    tft.drawString("in the web UI", SCREEN_W / 2, SCREEN_H / 2 + 10, 1);
    tft.setTextDatum(TL_DATUM);
  } else {
    // Progress bar
    int total = habitsActiveCount();
    int done  = habitsDoneCount();
    if (total > 0) {
      int barY = startY + row * rowH + 4;
      int barW = SCREEN_W - 16;
      tft.fillRoundRect(8, barY, barW, 8, 4, COL_PANEL);
      int fillW = (barW * done) / total;
      if (fillW > 0) tft.fillRoundRect(8, barY, fillW, 8, 4, COL_ACCENT);
      tft.setTextColor(COL_DIM, COL_BG);
      tft.drawString(String(done) + "/" + String(total) + " done", 8, barY + 12, 1);
    }
  }
}

bool handleHabitsTouch(int x, int y) {
  if (currentPage != PAGE_HABITS) return false;
  if (y < 42 || y > SCREEN_H - NAV_H) return false;

  const int rowH = 44;
  const int padX = 8;
  const int w    = SCREEN_W - padX * 2;
  int row = 0;

  for (int i = 0; i < HABIT_COUNT; i++) {
    if (!habitsEnabled[i]) continue;
    int ry = 42 + row * rowH;
    if (y >= ry && y < ry + rowH - 4 && x >= padX && x < padX + w) {
      habitDone[i] = !habitDone[i];
      // save done state to NVS immediately
      prefs.putBool(("hab" + String(i) + "d").c_str(), habitDone[i]);
      cacheHabitPage = "";
      // update ambient color
      if (ambientColorEnabled) {
        // Shift accent from original toward green based on completion
        int total = habitsActiveCount();
        int done  = habitsDoneCount();
        if (total > 0) {
          float r = (float)done / total;
          // cyan 0x5EFA → green 0x07E0
          int gr = (int)(11 - 11 * r);
          int gg = (int)(55 + 8 * r);
          int gb = (int)(26 - 26 * r);
          COL_ACCENT = ((uint16_t)gr << 11) | ((uint16_t)gg << 5) | (uint16_t)gb;
        }
      }
      pageDirty = true;
      return true;
    }
    row++;
  }
  return false;
}
#endif

void checkDailyResets() {
  time_t now = time(nullptr);
  if (now < NTP_MIN_EPOCH) return;
  struct tm t;
  localtime_r(&now, &t);
  char date[9];
  strftime(date, sizeof(date), "%Y%m%d", &t);
  String today = date;

  bool refreshHome = hydrationDate != today;
  if (refreshHome) {
    hydrationCount = 0;
    hydrationDate = today;
    prefs.putInt("hydCount", 0);
    prefs.putString("hydDate", hydrationDate);
    cacheHydration = "";
  }

#if DESKBUDDY_HABITS
  if (habitLastDate != today) {
    for (int i = 0; i < HABIT_COUNT; i++) {
      if (!habitsEnabled[i]) continue;
      String key = "hab" + String(i);
      bool wasDone = prefs.getBool((key + "d").c_str(), false);
      habitStreak[i] = wasDone ? habitStreak[i] + 1 : 0;
      habitDone[i] = false;
      prefs.putInt((key + "s").c_str(), habitStreak[i]);
      prefs.putBool((key + "d").c_str(), false);
    }
    habitLastDate = today;
    prefs.putString("habDate", habitLastDate);
    cacheHabitPage = "";
    refreshHome = true;
  }
#endif
  if (refreshHome) {
    clearHomeSlotCaches();
    pageDirty = true;
  }
}

// =========================================================
// HA PAGE
// =========================================================
#if DESKBUDDY_HOME_ASSISTANT
bool fetchHaSensor(int idx) {
  if (haUrl.length() == 0 || haToken.length() == 0) return false;
  if (haSensorEntity[idx].length() == 0) return false;
  if (WiFi.status() != WL_CONNECTED) return false;

  WiFiClient client;
  HTTPClient http;
  String url = haUrl + "/api/states/" + haSensorEntity[idx];
  http.begin(client, url);
  http.addHeader("Authorization", "Bearer " + haToken);
  http.addHeader("Content-Type", "application/json");
  int code = http.GET();
  if (code != 200) { http.end(); return false; }

  String body = http.getString();
  http.end();

  JsonDocument doc;
  if (deserializeJson(doc, body)) return false;
  haSensorValue[idx] = doc["state"].as<String>();
  // try to get unit from attributes
  if (doc["attributes"]["unit_of_measurement"].is<const char*>()) {
    haSensorUnit[idx] = doc["attributes"]["unit_of_measurement"].as<String>();
  }
  return true;
}

bool fetchHaCtrlState(int idx) {
  if (haUrl.length() == 0 || haToken.length() == 0) return false;
  if (haCtrlEntity[idx].length() == 0) return false;
  if (WiFi.status() != WL_CONNECTED) return false;
  if (haCtrlType[idx] == "scene" || haCtrlType[idx] == "script") return false;

  WiFiClient client;
  HTTPClient http;
  String url = haUrl + "/api/states/" + haCtrlEntity[idx];
  http.begin(client, url);
  http.addHeader("Authorization", "Bearer " + haToken);
  int code = http.GET();
  if (code != 200) { http.end(); return false; }
  String body = http.getString();
  http.end();
  JsonDocument doc;
  if (deserializeJson(doc, body)) return false;
  haCtrlState[idx] = (String(doc["state"].as<String>()) == "on");
  return true;
}

void callHaService(int idx) {
  if (haUrl.length() == 0 || haToken.length() == 0) return;
  if (haCtrlEntity[idx].length() == 0) return;
  if (WiFi.status() != WL_CONNECTED) return;

  WiFiClient client;
  HTTPClient http;
  String domain = haCtrlType[idx];
  String service;
  String body;

  if (haCtrlType[idx] == "scene") {
    domain = "scene";
    service = "turn_on";
    body = "{\"entity_id\":\"" + haCtrlEntity[idx] + "\"}";
  } else if (haCtrlType[idx] == "script") {
    domain = "script";
    service = "turn_on";
    body = "{\"entity_id\":\"" + haCtrlEntity[idx] + "\"}";
  } else {
    // switch or light — toggle
    service = haCtrlState[idx] ? "turn_off" : "turn_on";
    haCtrlState[idx] = !haCtrlState[idx];
    body = "{\"entity_id\":\"" + haCtrlEntity[idx] + "\"}";
  }

  String url = haUrl + "/api/services/" + domain + "/" + service;
  http.begin(client, url);
  http.addHeader("Authorization", "Bearer " + haToken);
  http.addHeader("Content-Type", "application/json");
  http.POST(body);
  http.end();
  cacheHaPage = "";
  pageDirty = true;
}

void ensureHaData() {
  if (haUrl.length() == 0 || haToken.length() == 0) return;
  time_t now = time(nullptr);
  if (now - lastHaFetch < HA_INTERVAL_SEC) return;
  lastHaFetch = now;
  for (int i = 0; i < HA_SENSOR_COUNT; i++) fetchHaSensor(i);
  for (int i = 0; i < HA_CTRL_COUNT; i++) fetchHaCtrlState(i);
  cacheHaPage = "";
  if (currentPage == PAGE_HA) pageDirty = true;
}

void drawHaPageFull() {
  tft.fillScreen(COL_BG);
  drawTopBar("Home Assistant");
  drawNavBar();

  // Tab row below top bar
  const int tabY = TOPBAR_H + 2;
  const int tabH = 26;
  const int tabW = SCREEN_W / 2;

  tft.fillRect(0, tabY, SCREEN_W, tabH, COL_PANEL_ALT);
  const char* tabs[2] = {"Sensors", "Controls"};
  for (int i = 0; i < 2; i++) {
    bool sel = (haPageTab == i);
    uint16_t bg = sel ? COL_ACCENT : COL_PANEL;
    uint16_t fg = sel ? TFT_BLACK : COL_DIM;
    tft.fillRoundRect(i * tabW + 2, tabY + 2, tabW - 4, tabH - 4, 6, bg);
    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(fg, bg);
    tft.drawString(tabs[i], i * tabW + tabW / 2, tabY + tabH / 2, 1);
    tft.setTextDatum(TL_DATUM);
  }

  cacheHaPage = "";
  pageDirty = false;
  lastDrawnPage = PAGE_HA;
}

void updateHaDynamic() {
  String key = String(haPageTab);
  if (haPageTab == 0) {
    for (int i = 0; i < HA_SENSOR_COUNT; i++) key += haSensorValue[i] + haSensorLabel[i];
  } else {
    for (int i = 0; i < HA_CTRL_COUNT; i++) key += String(haCtrlState[i]) + haCtrlLabel[i];
  }
  key += String(COL_ACCENT);
  if (key == cacheHaPage) return;
  cacheHaPage = key;

  const int startY = TOPBAR_H + 30;
  const int rowH   = 58;
  const int padX   = 8;
  const int w      = SCREEN_W - padX * 2;

  if (haPageTab == 0) {
    // Sensors
    for (int i = 0; i < HA_SENSOR_COUNT; i++) {
      int y = startY + i * rowH;
      if (y + rowH > SCREEN_H - NAV_H) break;
      tft.fillRoundRect(padX, y, w, rowH - 4, 8, COL_PANEL);
      tft.drawRoundRect(padX, y, w, rowH - 4, 8, COL_STROKE);
      tft.setTextColor(COL_DIM, COL_PANEL);
      String lbl = haSensorEntity[i].length() > 0 ? haSensorLabel[i] : "— not configured —";
      tft.drawString(lbl, padX + 8, y + 6, 1);
      tft.setTextColor(COL_TEXT, COL_PANEL);
      String val = haSensorValue[i] + (haSensorUnit[i].length() > 0 ? " " + haSensorUnit[i] : "");
      tft.drawString(val, padX + 8, y + 22, 4);
    }
  } else {
    // Controls
    for (int i = 0; i < HA_CTRL_COUNT; i++) {
      int y = startY + i * rowH;
      if (y + rowH > SCREEN_H - NAV_H) break;
      bool isToggle = (haCtrlType[i] == "switch" || haCtrlType[i] == "light");
      bool on = haCtrlState[i];
      uint16_t border = (isToggle && on) ? COL_ACCENT : COL_STROKE;
      uint16_t bg = (isToggle && on) ? COL_PANEL_ALT : COL_PANEL;
      tft.fillRoundRect(padX, y, w, rowH - 4, 8, bg);
      tft.drawRoundRect(padX, y, w, rowH - 4, 8, border);
      tft.setTextColor(COL_DIM, bg);
      String lbl = haCtrlEntity[i].length() > 0 ? haCtrlLabel[i] : "— not configured —";
      tft.drawString(lbl, padX + 8, y + 8, 2);
      tft.setTextColor((isToggle && on) ? COL_ACCENT : COL_DIM, bg);
      if (haCtrlType[i] == "scene") tft.drawString("Tap to activate", padX + 8, y + 30, 1);
      else if (haCtrlType[i] == "script") tft.drawString("Tap to run", padX + 8, y + 30, 1);
      else tft.drawString(on ? "ON" : "OFF", padX + 8, y + 30, 2);
    }
  }
}

bool handleHaTouch(int x, int y) {
  if (currentPage != PAGE_HA) return false;

  // Tab switch
  const int tabY = TOPBAR_H + 2;
  const int tabH = 26;
  if (y >= tabY && y < tabY + tabH) {
    int newTab = (x < SCREEN_W / 2) ? 0 : 1;
    if (newTab != haPageTab) {
      haPageTab = newTab;
      cacheHaPage = "";
      pageDirty = true;
    }
    return true;
  }

  if (haPageTab == 1) {
    const int startY = TOPBAR_H + 30;
    const int rowH   = 58;
    const int padX   = 8;
    const int w      = SCREEN_W - padX * 2;
    for (int i = 0; i < HA_CTRL_COUNT; i++) {
      int ry = startY + i * rowH;
      if (y >= ry && y < ry + rowH - 4 && x >= padX && x < padX + w) {
        if (haCtrlEntity[i].length() > 0) callHaService(i);
        return true;
      }
    }
  }
  return false;
}
#endif

// =========================================================
// HYDRATION HOME WIDGET
// =========================================================
void drawHydrationWidget(int x, int y, int w, int h, String& cache, bool force = false) {
  String today = "";
  time_t now = time(nullptr);
  if (now > NTP_MIN_EPOCH) {
    struct tm t; localtime_r(&now, &t);
    char buf[9]; strftime(buf, sizeof(buf), "%Y%m%d", &t);
    today = String(buf);
    if (today != hydrationDate) {
      hydrationCount = 0;
      hydrationDate  = today;
      prefs.putInt("hydCount", 0);
      prefs.putString("hydDate", hydrationDate);
    }
  }

  String combined = String(hydrationCount) + "|" + String(COL_PANEL) + String(COL_ACCENT);
  if (!force && combined == cache) return;
  beginHomeWidget(x, y, w, h, false);
  tft.setTextColor(COL_DIM, COL_PANEL);
  tft.drawString("Water", x + 10, y + 8, 2);

  String val = String(hydrationCount) + "/" + String(hydrationGoal);
  uint16_t col = hydrationCount >= hydrationGoal ? COL_GREEN : COL_TEXT;
  tft.setTextColor(col, COL_PANEL);
  tft.drawString(val, x + 10, y + 28, 4);

  // Progress dots (cap at 12, smaller radius if > 8)
  int dotCount = min(hydrationGoal, 12);
  int dotR = hydrationGoal > 8 ? 3 : 4;
  int dotSpacing = hydrationGoal > 8 ? 9 : 12;
  for (int i = 0; i < dotCount; i++) {
    uint16_t dc = (i < hydrationCount) ? COL_ACCENT : COL_STROKE;
    tft.fillCircle(x + 10 + i * dotSpacing, y + 60, dotR, dc);
  }
  finishHomeWidget();
  cache = combined;
}

#if DESKBUDDY_HABITS
void drawHabitsWidget(int x, int y, int w, int h, String& cache, bool force = false) {
  int total = habitsActiveCount();
  int done  = habitsDoneCount();
  String combined = String(done) + "/" + String(total) + "|" + String(COL_ACCENT);
  if (!force && combined == cache) return;
  beginHomeWidget(x, y, w, h, false);
  tft.setTextColor(COL_DIM, COL_PANEL);
  tft.drawString("Habits", x + 10, y + 8, 2);
  tft.setTextColor(done == total && total > 0 ? COL_GREEN : COL_TEXT, COL_PANEL);
  tft.drawString(String(done) + "/" + String(total), x + 10, y + 28, 4);
  tft.setTextColor(COL_DIM, COL_PANEL);
  tft.drawString(done == total && total > 0 ? "All done!" : "Tap for details", x + 10, y + 55, 1);
  finishHomeWidget();
  cache = combined;
}
#endif

void drawCountdownWidget(int x, int y, int w, int h, String& cache, bool force = false) {
  int days = 0;
  bool hasDate = countdownDate.length() == 8;
  if (hasDate) {
    int yr = countdownDate.substring(0, 4).toInt();
    int mo = countdownDate.substring(4, 6).toInt();
    int dy = countdownDate.substring(6, 8).toInt();
    time_t now = time(nullptr);
    struct tm tgt = {};
    tgt.tm_year = yr - 1900; tgt.tm_mon = mo - 1; tgt.tm_mday = dy; tgt.tm_hour = 12;
    time_t tgtTime = mktime(&tgt);
    struct tm today_tm; localtime_r(&now, &today_tm);
    today_tm.tm_hour = 12; today_tm.tm_min = 0; today_tm.tm_sec = 0;
    time_t todayNoon = mktime(&today_tm);
    days = (int)(difftime(tgtTime, todayNoon) / 86400.0 + 0.5);
  }

  String combined = String(days) + "|" + countdownLabel + "|" + String(COL_PANEL) + String(COL_ACCENT);
  if (!force && combined == cache) return;
  beginHomeWidget(x, y, w, h, false);
  tft.setTextColor(COL_DIM, COL_PANEL);
  String lbl = countdownLabel.length() > 0 ? countdownLabel : "Event";
  tft.drawString(lbl.c_str(), x + 10, y + 8, 2);

  if (!hasDate) {
    tft.setTextColor(COL_TEXT, COL_PANEL);
    tft.drawString("Set date", x + 10, y + 24, 4);
    tft.setTextColor(COL_ACCENT, COL_PANEL);
    tft.drawString("in web UI", x + 10, y + 52, 1);
  } else if (days == 0) {
    tft.setTextColor(COL_GREEN, COL_PANEL);
    tft.drawString("TODAY!", x + 10, y + 26, 4);
  } else {
    tft.setTextColor(COL_TEXT, COL_PANEL);
    tft.drawString(String(abs(days)), x + 10, y + 24, 4);
    tft.setTextColor(COL_ACCENT, COL_PANEL);
    tft.drawString(days > 0 ? "days away" : "days ago", x + 10, y + 52, 1);
  }
  finishHomeWidget();
  cache = combined;
}

#if DESKBUDDY_SD_WAV
static String audioFolder = "/";
static String audioSelection;
static String audioPageStatus;
static bool audioPageNeedsDraw = true;
static int audioScrollRows = 0;
constexpr int AUDIO_ROW_Y = 70;
constexpr int AUDIO_ROW_STEP = 26;
constexpr int AUDIO_ROW_H = 24;
constexpr int AUDIO_LIST_BOTTOM = AUDIO_ROW_Y + cydMusicPageSize * AUDIO_ROW_STEP;
constexpr int AUDIO_PLAY_Y = 225;
constexpr int AUDIO_BUTTON_H = 34;
constexpr int AUDIO_CONTROL_X = 18;
constexpr int AUDIO_CONTROL_W = 38;
constexpr int AUDIO_CONTROL_STEP = 42;
constexpr int AUDIO_VOLUME_Y = 46;
constexpr int AUDIO_VOLUME_H = 22;
constexpr int AUDIO_VOLUME_DOWN_X = 122;
constexpr int AUDIO_VOLUME_UP_X = 198;
constexpr int AUDIO_VOLUME_W = 26;
constexpr int AUDIO_VOLUME_STEP = 10;

enum class AudioControl { Back, Play, Pause, Stop, Skip };

static bool isMusicBusy(CydMusicState state) {
  return state == CydMusicState::StartingAudio || state == CydMusicState::Playing || state == CydMusicState::Paused ||
      state == CydMusicState::Opening || state == CydMusicState::Stopping;
}

static void drawAudioControl(AudioControl control, bool enabled) {
  const int x = AUDIO_CONTROL_X + static_cast<int>(control) * AUDIO_CONTROL_STEP;
  const int cx = x + AUDIO_CONTROL_W / 2;
  const int cy = AUDIO_PLAY_Y + AUDIO_BUTTON_H / 2;
  const uint16_t color = enabled ? TFT_BLACK : COL_DIM;
  tft.fillRoundRect(x, AUDIO_PLAY_Y, AUDIO_CONTROL_W, AUDIO_BUTTON_H, 6, enabled ? COL_ACCENT : COL_PANEL_ALT);
  tft.drawRoundRect(x, AUDIO_PLAY_Y, AUDIO_CONTROL_W, AUDIO_BUTTON_H, 6, enabled ? COL_ACCENT : COL_STROKE);
  switch (control) {
    case AudioControl::Back:
      tft.fillRect(cx - 2, cy - 2, 9, 4, color);
      tft.fillTriangle(cx - 8, cy, cx, cy - 7, cx, cy + 7, color);
      break;
    case AudioControl::Play:
      tft.fillTriangle(cx - 5, cy - 8, cx - 5, cy + 8, cx + 8, cy, color);
      break;
    case AudioControl::Pause:
      tft.fillRect(cx - 6, cy - 7, 4, 14, color);
      tft.fillRect(cx + 2, cy - 7, 4, 14, color);
      break;
    case AudioControl::Stop:
      tft.fillRect(cx - 6, cy - 6, 13, 13, color);
      break;
    case AudioControl::Skip:
      tft.fillTriangle(cx - 8, cy - 7, cx - 8, cy + 7, cx + 3, cy, color);
      tft.fillRect(cx + 4, cy - 7, 3, 15, color);
      break;
  }
}

static void drawAudioVolume() {
  const unsigned volume = bluetoothMusicVolume();
  drawActionButton(AUDIO_VOLUME_DOWN_X, AUDIO_VOLUME_Y, AUDIO_VOLUME_W, AUDIO_VOLUME_H, "-", volume > 0);
  drawActionButton(AUDIO_VOLUME_UP_X, AUDIO_VOLUME_Y, AUDIO_VOLUME_W, AUDIO_VOLUME_H, "+", volume < 100);
  const int labelX = AUDIO_VOLUME_DOWN_X + AUDIO_VOLUME_W;
  const int labelWidth = AUDIO_VOLUME_UP_X - labelX;
  tft.fillRect(labelX, AUDIO_VOLUME_Y, labelWidth, AUDIO_VOLUME_H, COL_PANEL);
  char label[5];
  snprintf(label, sizeof(label), "%u%%", volume);
  tft.setTextDatum(middle_center);
  tft.setTextColor(COL_TEXT, COL_PANEL);
  tft.drawString(label, labelX + labelWidth / 2, AUDIO_VOLUME_Y + AUDIO_VOLUME_H / 2, 2);
  tft.setTextDatum(top_left);
}

static void openAudioFolder(String folder) {
  if (!requestCydMusicPage(folder, 0)) return;
  audioFolder = std::move(folder);
  audioSelection = "";
  audioScrollRows = 0;
  audioPageNeedsDraw = true;
}

static void updateAudioScroll() {
  const auto &list = cydMusicPage();
  if (!audioScrollRows || list.loading) return;

  const int step = audioScrollRows > 0 ? 1 : -1;
  if (!list.available || (step > 0 && !list.hasMore) || (step < 0 && list.first == 0)) {
    audioScrollRows = 0;
    return;
  }
  const size_t first = step > 0 ? list.first + 1 : list.first - 1;
  if (requestCydMusicPage(audioFolder, first)) {
    audioScrollRows -= step;
    audioPageNeedsDraw = true;
  }
}

static void updateAudioDynamic() {
  const auto state = cydMusicState();
  const auto &list = cydMusicPage();
  const bool active = state == CydMusicState::Playing || state == CydMusicState::Paused;
  const bool ready = bluetoothAudioReady();
  static bool lastReady = false;
  static CydMusicState lastState = CydMusicState::Idle;
  static bool lastLoading = false;
  static uint32_t lastTrackCheck = 0;
  const bool redraw = audioPageNeedsDraw || ready != lastReady || state != lastState || list.loading != lastLoading;
  const uint32_t now = millis();
  if (!redraw && (!active || now - lastTrackCheck < 250)) return;
  lastTrackCheck = now;

  String status = cydMusicStatusText(state);
  if (active) {
    status += " - ";
    status += cydMusicCurrentTrack();
  } else if (list.loading && !isMusicBusy(state)) {
    status = "Reading SD card...";
  } else if (!list.available && !isMusicBusy(state)) {
    status = "SD folder unavailable";
  } else if (list.count == 0 && state == CydMusicState::Idle) {
    status = "No folders or playable files";
  } else if (state == CydMusicState::Idle && !ready) {
    status = "See Info for speaker status";
  }
  if (!redraw && status == audioPageStatus) return;
  audioPageNeedsDraw = false;
  audioPageStatus = std::move(status);
  lastReady = ready;
  lastState = state;
  lastLoading = list.loading;

  tft.fillRect(18, 48, 208, AUDIO_LIST_BOTTOM - 48, COL_PANEL);
  tft.setTextColor(COL_DIM, COL_PANEL);
  tft.setClipRect(18, 48, AUDIO_VOLUME_DOWN_X - 23, 20);
  const char *folderName = audioFolder == "/" ? "SD card" : audioFolder.c_str() + audioFolder.lastIndexOf('/') + 1;
  tft.drawString(folderName, 18, 49, 2);
  tft.clearClipRect();
  drawAudioVolume();
  if (!list.loading) {
    for (size_t row = 0; row < list.count; ++row) {
      const int y = AUDIO_ROW_Y + row * AUDIO_ROW_STEP;
      const bool folder = list.directories[row];
      const bool selected = !folder && list.paths[row] == audioSelection;
      const uint16_t background = selected ? COL_ACCENT : COL_PANEL;
      tft.fillRoundRect(18, y, 199, AUDIO_ROW_H, 4, background);
      if (!selected) tft.drawRoundRect(18, y, 199, AUDIO_ROW_H, 4, COL_STROKE);
      if (folder) {
        tft.fillRect(24, y + 8, 6, 3, COL_ACCENT);
        tft.fillRoundRect(24, y + 10, 13, 8, 1, COL_ACCENT);
      }
      const int textX = folder ? 43 : 25;
      const String &path = list.paths[row];
      tft.setClipRect(textX, y + 2, 211 - textX, AUDIO_ROW_H - 4);
      tft.setTextColor(selected ? TFT_BLACK : COL_TEXT, background);
      tft.drawString(path.c_str() + path.lastIndexOf('/') + 1, textX, y + 4, 2);
      tft.clearClipRect();
    }
    if (list.first > 0) tft.fillTriangle(219, AUDIO_ROW_Y + 8, 225, AUDIO_ROW_Y + 8, 222, AUDIO_ROW_Y + 3, COL_DIM);
    if (list.hasMore) tft.fillTriangle(219, AUDIO_LIST_BOTTOM - 9, 225, AUDIO_LIST_BOTTOM - 9,
                                      222, AUDIO_LIST_BOTTOM - 4, COL_DIM);
  }

  tft.fillRect(18, 202, 204, 19, COL_PANEL);
  tft.setClipRect(18, 202, 204, 19);
  tft.setTextColor(COL_DIM, COL_PANEL);
  tft.drawString(audioPageStatus, 18, 207, 1);
  tft.clearClipRect();

  drawAudioControl(AudioControl::Back, audioFolder != "/" && !list.loading);
  drawAudioControl(AudioControl::Play, ready && (state == CydMusicState::Paused ||
                   (!isMusicBusy(state) && list.available && !list.loading && !audioSelection.isEmpty())));
  drawAudioControl(AudioControl::Pause, state == CydMusicState::Playing);
  drawAudioControl(AudioControl::Stop, isMusicBusy(state) && state != CydMusicState::Stopping);
  drawAudioControl(AudioControl::Skip, active);
}

static void drawAudioPageFull() {
  if (lastDrawnPage != PAGE_AUDIO) {
    audioScrollRows = 0;
    if (!cydMusicPage().loading) requestCydMusicPage(audioFolder, cydMusicPage().first);
  }
  tft.fillScreen(COL_BG);
  drawTopBar("Audio");
  drawNavBar();
  drawCard(8, 42, 224, 225, true);
  audioPageNeedsDraw = true;
  pageDirty = false;
  lastDrawnPage = PAGE_AUDIO;
}

static bool handleAudioListGesture(bool down, bool newContact, int x, int y) {
  static bool tracking = false;
  static bool dragged = false;
  static int startX = 0;
  static int startY = 0;
  static int anchorY = 0;
  if (currentPage != PAGE_AUDIO || sleepOff || (sleepDimmed && !manualDimMode) ||
      timerDoneDialogOpen || eyeBreakActive || moveActive) {
    tracking = false;
    return false;
  }
  if (down && !tracking) {
    if (!newContact || x < 18 || x >= 222 || y < AUDIO_ROW_Y || y >= AUDIO_LIST_BOTTOM) return false;
    tracking = true;
    dragged = false;
    startX = x;
    startY = anchorY = y;
    audioScrollRows = 0;
    lastInteractionMs = millis();
    return true;
  }
  if (!tracking) return false;
  if (down) {
    dragged |= abs(y - startY) >= 12 || abs(x - startX) >= 12;
    const int steps = (anchorY - y) / AUDIO_ROW_STEP;
    if (steps) {
      audioScrollRows = constrain(audioScrollRows + steps, -5, 5);
      anchorY -= steps * AUDIO_ROW_STEP;
    }
    lastInteractionMs = millis();
    return true;
  }

  tracking = false;
  const auto &list = cydMusicPage();
  const size_t row = (startY - AUDIO_ROW_Y) / AUDIO_ROW_STEP;
  if (!dragged && !list.loading && row < list.count) {
    if (list.directories[row]) {
      openAudioFolder(list.paths[row]);
    } else {
      audioSelection = list.paths[row];
      audioPageNeedsDraw = true;
    }
  }
  return true;
}

static bool handleAudioTouch(int x, int y) {
  if (currentPage != PAGE_AUDIO) return false;
  if (y >= AUDIO_VOLUME_Y && y < AUDIO_VOLUME_Y + AUDIO_VOLUME_H) {
    const bool lower = x >= AUDIO_VOLUME_DOWN_X && x < AUDIO_VOLUME_DOWN_X + AUDIO_VOLUME_W;
    const bool raise = x >= AUDIO_VOLUME_UP_X && x < AUDIO_VOLUME_UP_X + AUDIO_VOLUME_W;
    if (lower || raise) {
      const int volume = bluetoothMusicVolume();
      const int next = constrain(volume + (raise ? AUDIO_VOLUME_STEP : -AUDIO_VOLUME_STEP), 0, 100);
      if (next != volume) {
        setBluetoothMusicVolume(next);
        prefs.putUChar("musicVolume", static_cast<uint8_t>(next));
        drawAudioVolume();
      }
      return true;
    }
  }
  if (x < AUDIO_CONTROL_X || y < AUDIO_PLAY_Y ||
      y >= AUDIO_PLAY_Y + AUDIO_BUTTON_H) return false;
  const int offset = x - AUDIO_CONTROL_X;
  if (offset / AUDIO_CONTROL_STEP > static_cast<int>(AudioControl::Skip) ||
      offset % AUDIO_CONTROL_STEP >= AUDIO_CONTROL_W) return false;

  const auto state = cydMusicState();
  const auto &list = cydMusicPage();
  switch (static_cast<AudioControl>(offset / AUDIO_CONTROL_STEP)) {
    case AudioControl::Back:
      if (audioFolder != "/" && !list.loading) {
        const int slash = audioFolder.lastIndexOf('/');
        openAudioFolder(slash == 0 ? String("/") : audioFolder.substring(0, slash));
      }
      break;
    case AudioControl::Play:
      if (!bluetoothAudioReady()) break;
      if (state == CydMusicState::Paused) pauseCydMusic(false);
      else if (!isMusicBusy(state) && list.available && !list.loading && !audioSelection.isEmpty()) {
        playCydMusic(audioSelection);
      }
      break;
    case AudioControl::Pause:
      pauseCydMusic(true);
      break;
    case AudioControl::Stop:
      stopCydMusic();
      break;
    case AudioControl::Skip:
      skipCydMusic();
      break;
  }
  audioPageNeedsDraw = true;
  return true;
}
#endif

#if DESKBUDDY_WAV_EQ
constexpr int EQ_GRAPH_X = 35;
constexpr int EQ_ATTENUATION_Y = 43;
constexpr int EQ_GRAPH_Y = 72;
constexpr int EQ_GRAPH_W = 184;
constexpr int EQ_GRAPH_H = 60;
constexpr float EQ_GRAPH_MAX_DB = 10.0f;
constexpr int EQ_BAND_Y = 150;
constexpr int EQ_BAND_X = 18;
constexpr int EQ_BAND_STEP = 41;
constexpr int EQ_BAND_W = 39;
constexpr int EQ_BAND_H = 23;
constexpr int EQ_ROW_Y = 177;
constexpr int EQ_ROW_STEP = 26;
constexpr int EQ_ROW_H = 24;
constexpr char EQ_PRESET_KEY[] = "wavEqV5";
constexpr unsigned long EQ_SAVE_DELAY_MS = 900;
constexpr unsigned long EQ_SAVE_RETRY_MS = 5000;
enum EqRedraw : uint8_t {
  EQ_REDRAW_PRESETS = 1 << 0,
  EQ_REDRAW_ATTENUATION = 1 << 1,
  EQ_REDRAW_GRAPH = 1 << 2,
  EQ_REDRAW_BANDS = 1 << 3,
  EQ_REDRAW_FREQUENCY = 1 << 4,
  EQ_REDRAW_Q = 1 << 5,
  EQ_REDRAW_GAIN = 1 << 6,
  EQ_REDRAW_STATUS = 1 << 7,
  EQ_REDRAW_CONTROLS = EQ_REDRAW_FREQUENCY | EQ_REDRAW_Q | EQ_REDRAW_GAIN,
  EQ_REDRAW_ALL = 0xff,
};
static CydEqPresets eqPresets;
static unsigned eqSelectedBand = 0;
static unsigned long eqChangedMs = 0;
static bool eqSavePending = false;
static bool eqSaveFailed = false;
static uint8_t eqRedraw = 0;

static void loadEqPresets() {
  if (prefs.isKey(EQ_PRESET_KEY) &&
      prefs.getBytes(EQ_PRESET_KEY, &eqPresets, sizeof(eqPresets)) == sizeof(eqPresets)) {
    eqPresets.active = eqPresets.active == 1 ? 1 : 0;
    eqPresets.flat = eqPresets.flat != 0;
    for (auto &slot : eqPresets.slots) normalizeCydEqSettings(slot);
  } else {
    CydEqSettings storedEq;
    if (!prefs.isKey("wavEqV4") || prefs.getBytes("wavEqV4", &storedEq, sizeof(storedEq)) != sizeof(storedEq)) {
      const bool hasManualAttenuation = prefs.isKey("wavEqV3") &&
          prefs.getBytes("wavEqV3", &storedEq, sizeof(storedEq)) == sizeof(storedEq);
      if (hasManualAttenuation ||
          (prefs.isKey("wavEqV2") &&
           prefs.getBytes("wavEqV2", storedEq.bands, sizeof(storedEq.bands)) == sizeof(storedEq.bands))) {
        storedEq = cydEqSettingsFromWholeDb(storedEq);
      } else {
        storedEq = cydEqSettingsFromLegacyGains(prefs.getUInt("wavEq", 0));
      }
      normalizeCydEqSettings(storedEq);
      if (!hasManualAttenuation) storedEq.attenuationHalfDb = cydEqLegacyAttenuation(storedEq);
    }
    normalizeCydEqSettings(storedEq);
    eqPresets.slots[0] = storedEq;
    eqPresets.slots[1] = storedEq;
    eqPresets.active = 0;
    eqPresets.flat = 0;
  }
  setCydEqSettings(cydEqPlaybackSettings(eqPresets));
}

static void applyEqChange(uint8_t redraw) {
  setCydEqSettings(cydEqPlaybackSettings(eqPresets));
  eqChangedMs = millis();
  eqSavePending = true;
  eqRedraw |= redraw;
}

static void updateEqSave() {
  const unsigned long delayMs = eqSaveFailed ? EQ_SAVE_RETRY_MS : EQ_SAVE_DELAY_MS;
  if (!eqSavePending || millis() - eqChangedMs < delayMs) return;

  const bool failed = prefs.putBytes(EQ_PRESET_KEY, &eqPresets, sizeof(eqPresets)) != sizeof(eqPresets);
  if (eqSaveFailed != failed && currentPage == PAGE_EQ) eqRedraw |= EQ_REDRAW_STATUS;
  eqSaveFailed = failed;
  eqSavePending = failed;
  eqChangedMs = millis();
}

static void formatEqDb(char *text, size_t size, int halfDb, bool showPlus) {
  const char *sign = halfDb < 0 ? "-" : showPlus && halfDb > 0 ? "+" : "";
  const unsigned magnitude = abs(halfDb);
  snprintf(text, size, "%s%u.%u dB", sign, magnitude / 2, magnitude % 2 ? 5u : 0u);
}

static void drawEqControl(const char *value, int y, bool canLower, bool canRaise) {
  tft.fillRect(119, y, 69, EQ_ROW_H, COL_PANEL);
  tft.setTextColor(COL_TEXT, COL_PANEL);
  tft.drawCentreString(value, 153, y + 5, lgfxFont(2));
  drawActionButton(91, y, 28, EQ_ROW_H, "-", canLower);
  drawActionButton(188, y, 28, EQ_ROW_H, "+", canRaise);
}

constexpr int eqTickOffsets[] = {0, 43, 104, 166, EQ_GRAPH_W};

static void drawEqGraph(unsigned selectedFrequency) {
  tft.fillRect(EQ_GRAPH_X, EQ_GRAPH_Y, EQ_GRAPH_W + 1, EQ_GRAPH_H + 1, COL_PANEL);
  tft.drawRect(EQ_GRAPH_X, EQ_GRAPH_Y, EQ_GRAPH_W + 1, EQ_GRAPH_H + 1, COL_STROKE);
  tft.drawFastHLine(EQ_GRAPH_X, EQ_GRAPH_Y + EQ_GRAPH_H / 2, EQ_GRAPH_W, COL_STROKE);
  for (int offset : eqTickOffsets) {
    tft.drawFastVLine(EQ_GRAPH_X + offset, EQ_GRAPH_Y, EQ_GRAPH_H, COL_STROKE);
  }
  const int markerX = EQ_GRAPH_X + lroundf(log10f(selectedFrequency / 20.0f) * EQ_GRAPH_W / 3.0f);
  tft.drawFastVLine(markerX, EQ_GRAPH_Y, EQ_GRAPH_H, COL_DIM);
  const int centerY = EQ_GRAPH_Y + EQ_GRAPH_H / 2;
  if (eqPresets.flat) {
    tft.drawFastHLine(EQ_GRAPH_X, centerY, EQ_GRAPH_W + 1, COL_ACCENT);
    return;
  }

  CydEqualizer equalizer;
  equalizer.configure(cydEqPlaybackSettings(eqPresets));
  int previousY = centerY;
  constexpr int samples = 92;
  const float frequencyStep = powf(1000.0f, 1.0f / samples);
  float frequency = 20.0f;
  int previousX = EQ_GRAPH_X;
  for (int i = 0; i <= samples; ++i) {
    const int x = EQ_GRAPH_X + i * EQ_GRAPH_W / samples;
    const float gain = constrain(equalizer.responseDb(frequency), -EQ_GRAPH_MAX_DB, EQ_GRAPH_MAX_DB);
    const int y = centerY - lroundf(gain * EQ_GRAPH_H / (2.0f * EQ_GRAPH_MAX_DB));
    if (i) tft.drawLine(previousX, previousY, x, y, COL_ACCENT);
    previousX = x;
    previousY = y;
    frequency *= frequencyStep;
  }
}

static void updateEqPageDynamic() {
  if (!eqRedraw) return;
  const uint8_t redraw = eqRedraw;
  eqRedraw = 0;
  const auto &settings = eqPresets.slots[eqPresets.active];
  const auto &band = settings.bands[eqSelectedBand];
  tft.startWrite();

  if (redraw & EQ_REDRAW_PRESETS) {
    drawActionButton(65, 4, 43, 25, "Flat", eqPresets.flat);
    drawActionButton(112, 4, 24, 25, "A", eqPresets.active == 0);
    drawActionButton(139, 4, 24, 25, "B", eqPresets.active == 1);
  }
  char value[16];
  if (redraw & EQ_REDRAW_ATTENUATION) {
    formatEqDb(value, sizeof(value), -static_cast<int>(settings.attenuationHalfDb), false);
    drawEqControl(value, EQ_ATTENUATION_Y, settings.attenuationHalfDb < cydEqMaxAttenuationHalfDb,
                  settings.attenuationHalfDb != 0);
  }
  if (redraw & EQ_REDRAW_GRAPH) drawEqGraph(band.frequency);
  if (redraw & EQ_REDRAW_BANDS) {
    constexpr const char *labels[] = {"Low", "Mid 1", "Mid 2", "Mid 3", "High"};
    for (unsigned i = 0; i < cydEqBandCount; ++i) {
      drawActionButton(EQ_BAND_X + i * EQ_BAND_STEP, EQ_BAND_Y, EQ_BAND_W, EQ_BAND_H,
                       labels[i], i == eqSelectedBand);
    }
  }
  if (redraw & EQ_REDRAW_FREQUENCY) {
    snprintf(value, sizeof(value), "%u Hz", band.frequency);
    drawEqControl(value, EQ_ROW_Y, band.frequency > cydEqMinFrequency, band.frequency < cydEqMaxFrequency);
  }
  if (redraw & EQ_REDRAW_Q) {
    snprintf(value, sizeof(value), "%u.%02u", band.qHundredths / 100u, band.qHundredths % 100u);
    drawEqControl(value, EQ_ROW_Y + EQ_ROW_STEP, band.qHundredths > cydEqMinQ, band.qHundredths < cydEqMaxQ);
  }
  if (redraw & EQ_REDRAW_GAIN) {
    formatEqDb(value, sizeof(value), band.gainHalfDb, true);
    drawEqControl(value, EQ_ROW_Y + 2 * EQ_ROW_STEP, band.gainHalfDb > -cydEqGainLimitHalfDb,
                  band.gainHalfDb < cydEqGainLimitHalfDb);
  }
  if (redraw & EQ_REDRAW_STATUS) {
    tft.fillRect(68, 255, 104, 8, COL_PANEL);
    tft.setTextColor(COL_TEXT, COL_PANEL);
    if (eqSaveFailed) tft.drawCentreString("Couldn't save EQ", SCREEN_W / 2, 255, &fonts::Font0);
  }
  tft.endWrite();
}

static void drawEqPage() {
  tft.fillScreen(COL_BG);
  drawTopBar("WAV EQ");
  drawNavBar();
  drawCard(8, 41, 224, 225, true);

  tft.setTextDatum(top_left);
  tft.setTextColor(COL_TEXT, COL_PANEL);
  tft.drawString("Attenuation", 18, EQ_ATTENUATION_Y + 5, lgfxFont(2));
  tft.drawString("Frequency", 18, EQ_ROW_Y + 5, lgfxFont(2));
  tft.drawString("Q", 18, EQ_ROW_Y + EQ_ROW_STEP + 5, lgfxFont(2));
  tft.drawString("Gain", 18, EQ_ROW_Y + 2 * EQ_ROW_STEP + 5, lgfxFont(2));
  tft.setTextColor(COL_DIM, COL_PANEL);
  tft.drawString("+10", 13, EQ_GRAPH_Y - 2, 1);
  tft.drawString("0", 23, EQ_GRAPH_Y + EQ_GRAPH_H / 2 - 3, 1);
  tft.drawString("-10", 13, EQ_GRAPH_Y + EQ_GRAPH_H - 7, 1);
  constexpr const char *tickLabels[] = {"20", "100", "1k", "10k", "20k"};
  for (unsigned i = 0; i < 5; ++i) {
    const int labelX = EQ_GRAPH_X + eqTickOffsets[i] - (i == 3 ? 12 : 0);
    tft.drawCentreString(tickLabels[i], labelX, EQ_GRAPH_Y + EQ_GRAPH_H + 4, &fonts::Font0);
  }

  eqRedraw = EQ_REDRAW_ALL;
  updateEqPageDynamic();
  lastDrawnPage = PAGE_EQ;
}

static bool handleEqTouch(int x, int y) {
  if (currentPage != PAGE_EQ) return false;
  if (y >= 4 && y < 29) {
    if (x >= 65 && x < 108) {
      eqPresets.flat = !eqPresets.flat;
      applyEqChange(EQ_REDRAW_PRESETS | EQ_REDRAW_GRAPH);
      return true;
    }
    if ((x >= 112 && x < 136) || (x >= 139 && x < 163)) {
      const uint8_t selected = x >= 139;
      if (selected != eqPresets.active) {
        eqPresets.active = selected;
        applyEqChange(EQ_REDRAW_PRESETS | EQ_REDRAW_ATTENUATION | EQ_REDRAW_GRAPH | EQ_REDRAW_CONTROLS);
      }
      return true;
    }
  }
  if (y >= EQ_BAND_Y && y < EQ_BAND_Y + EQ_BAND_H && x >= EQ_BAND_X) {
    const int offset = x - EQ_BAND_X;
    const unsigned selected = offset / EQ_BAND_STEP;
    if (selected >= cydEqBandCount || offset % EQ_BAND_STEP >= EQ_BAND_W) return false;
    if (eqSelectedBand != selected) {
      eqSelectedBand = selected;
      eqRedraw |= EQ_REDRAW_BANDS | EQ_REDRAW_GRAPH | EQ_REDRAW_CONTROLS;
    }
    return true;
  }
  const bool lower = x >= 91 && x < 119;
  const bool raise = x >= 188 && x < 216;
  if (!lower && !raise) return false;
  CydEqSettings &settings = eqPresets.slots[eqPresets.active];
  const CydEqSettings before = settings;
  if (y >= EQ_ATTENUATION_Y && y < EQ_ATTENUATION_Y + EQ_ROW_H) {
    const int attenuation = settings.attenuationHalfDb + (lower ? 1 : -1);
    settings.attenuationHalfDb = constrain(attenuation, 0, static_cast<int>(cydEqMaxAttenuationHalfDb));
    if (settings != before) applyEqChange(EQ_REDRAW_ATTENUATION);
    return true;
  }
  const int rowOffset = y - EQ_ROW_Y;
  if (rowOffset < 0 || rowOffset >= 3 * EQ_ROW_STEP || rowOffset % EQ_ROW_STEP >= EQ_ROW_H) return false;
  auto &band = settings.bands[eqSelectedBand];
  const int direction = raise ? 1 : -1;
  const int row = rowOffset / EQ_ROW_STEP;
  switch (row) {
    case 0: {
      constexpr float sixthOctave = 1.122462f;
      const float next = raise ? band.frequency * sixthOctave : band.frequency / sixthOctave;
      band.frequency = lroundf(next);
      break;
    }
    case 1: {
      const int step = band.qHundredths < 200 || (band.qHundredths == 200 && lower) ? 10 : 50;
      band.qHundredths = std::max(cydEqMinQ, static_cast<int>(band.qHundredths) + direction * step);
      break;
    }
    case 2: band.gainHalfDb += direction; break;
  }
  normalizeCydEqSettings(settings);
  if (settings != before) {
    uint8_t redraw = EQ_REDRAW_FREQUENCY << row;
    if (row == 0 || (!eqPresets.flat && (row == 2 || band.gainHalfDb))) redraw |= EQ_REDRAW_GRAPH;
    applyEqChange(redraw);
  }
  return true;
}
#endif

static bool isSdBusy() {
#if DESKBUDDY_SD_WAV
  return isMusicBusy(cydMusicState()) || cydMusicPage().loading;
#else
  return false;
#endif
}

constexpr size_t FIRMWARE_ROWS = 3;
constexpr int FIRMWARE_ROW_Y = 69;
constexpr int FIRMWARE_ROW_STEP = 32;
constexpr int FIRMWARE_ROW_H = 28;
constexpr int FIRMWARE_NAV_Y = 169;
constexpr int FIRMWARE_ACTION_Y = 229;
String firmwarePaths[FIRMWARE_ROWS];
size_t firmwareFirst = 0;
size_t firmwareCount = 0;
int firmwareSelected = -1;
bool firmwareHasMore = false;
bool firmwareConfirm = false;
const char *firmwareMessage = "";

static void scanFirmwarePage(size_t first) {
  firmwareFirst = first;
  firmwareCount = 0;
  firmwareSelected = -1;
  firmwareHasMore = false;
  firmwareConfirm = false;
  for (String &path : firmwarePaths) path = String();
  if (isSdBusy()) {
    firmwareMessage = "Stop SD audio, then rescan.";
    return;
  }

  CydSpiLock card(CydSpiDevice::Sd);
  File root;
  if (mountCydSdCard(card)) root = SD.open("/");
  if (!root || !root.isDirectory()) {
    firmwareMessage = "SD card unavailable.";
    return;
  }

  size_t index = 0;
  for (;;) {
    bool directory = false;
    String path = root.getNextFileName(&directory);
    if (path.isEmpty()) break;
    if (directory || !isSdFirmwarePath(path) || index++ < first) continue;
    if (firmwareCount == FIRMWARE_ROWS) {
      firmwareHasMore = true;
      break;
    }
    firmwarePaths[firmwareCount++] = std::move(path);
  }
  firmwareMessage = firmwareCount ? "Select a file to flash." : "No .bin files here.";
}

static void drawSdFirmwarePage() {
  if (lastDrawnPage != PAGE_SD_FIRMWARE) scanFirmwarePage(0);
  tft.fillScreen(COL_BG);
  drawTopBar("SD Firmware");
  drawNavBar();
  drawCard(8, 42, 224, 225, true);
  tft.setTextColor(COL_TEXT, COL_PANEL);
  tft.drawString("Firmware on SD root", 18, 49, 2);
  for (size_t row = 0; row < firmwareCount; ++row) {
    const int y = FIRMWARE_ROW_Y + row * FIRMWARE_ROW_STEP;
    const bool selected = firmwareSelected == static_cast<int>(row);
    const uint16_t background = selected ? COL_ACCENT : COL_PANEL;
    tft.fillRoundRect(18, y, 204, FIRMWARE_ROW_H, 4, background);
    if (!selected) tft.drawRoundRect(18, y, 204, FIRMWARE_ROW_H, 4, COL_STROKE);
    tft.setClipRect(25, y + 4, 190, FIRMWARE_ROW_H - 8);
    tft.setTextColor(selected ? TFT_BLACK : COL_TEXT, background);
    const char *name = firmwarePaths[row].c_str() + 1;
    const bool useSmallFont = tft.textWidth(name, lgfxFont(2)) > 190;
    tft.drawString(name, 25, y + (useSmallFont ? 10 : 6), useSmallFont ? 1 : 2);
    tft.clearClipRect();
  }
  drawActionButton(18, FIRMWARE_NAV_Y, 97, 25, "Prev", !firmwareConfirm && firmwareFirst > 0);
  drawActionButton(125, FIRMWARE_NAV_Y, 97, 25, "Next", !firmwareConfirm && firmwareHasMore);
  drawWrappedTextLimited(18, 202, 204, firmwareMessage, 1, COL_DIM, COL_PANEL, 2);
  drawActionButton(18, FIRMWARE_ACTION_Y, 97, 30, firmwareConfirm ? "Cancel" : "Rescan", true);
  drawActionButton(125, FIRMWARE_ACTION_Y, 97, 30, firmwareConfirm ? "Confirm" : "Flash", firmwareSelected >= 0);
  pageDirty = false;
  lastDrawnPage = PAGE_SD_FIRMWARE;
}

static void showSdFirmwareProgress(SdFirmwareStage stage, unsigned percent) {
  // The CYD panel displays these values inverted, as on the boot screen.
  constexpr uint16_t background = TFT_WHITE;
  constexpr uint16_t foreground = TFT_BLACK;
  constexpr int barX = 22;
  constexpr int barY = 175;
  constexpr int barWidth = SCREEN_W - 2 * barX;
  constexpr int barHeight = 18;

  if (stage == SdFirmwareStage::Writing && percent == 0) {
    Serial.println("SD firmware: writing flash");
    wakeDisplay();
    tft.fillScreen(background);
    tft.setTextColor(foreground, background);
    tft.drawCentreString("Flashing firmware", SCREEN_W / 2, 67, 4);
    tft.drawCentreString("Writing to flash", SCREEN_W / 2, 108, 2);
    tft.drawRect(barX, barY, barWidth, barHeight, foreground);
    tft.drawCentreString("Keep power connected", SCREEN_W / 2, 215, 2);
  }

  if (stage == SdFirmwareStage::Writing) {
    char label[6];
    snprintf(label, sizeof(label), "%u%%", percent);
    tft.fillRect(barX, 137, barWidth, 29, background);
    tft.setTextColor(foreground, background);
    tft.drawCentreString(label, SCREEN_W / 2, 137, 4);
    const int filled = (barWidth - 4) * percent / 100;
    if (filled > 0) tft.fillRect(barX + 2, barY + 2, filled, barHeight - 4, foreground);
    return;
  }

  const char *status = stage == SdFirmwareStage::Verifying ? "Verifying..." : "Restarting...";
  Serial.printf("SD firmware: %s\n", status);
  tft.fillRect(barX, 104, barWidth, 22, background);
  tft.setTextColor(foreground, background);
  tft.drawCentreString(status, SCREEN_W / 2, 108, 2);
}

static bool handleSdFirmwareTouch(int x, int y) {
  if (currentPage != PAGE_SD_FIRMWARE || x < 18 || x >= 222) return false;
  if (y >= FIRMWARE_ACTION_Y && y < FIRMWARE_ACTION_Y + 30) {
    if (x < 115) {
      if (firmwareConfirm) {
        firmwareConfirm = false;
        firmwareMessage = "Select a file to flash.";
      } else {
        scanFirmwarePage(0);
      }
    } else if (x >= 125 && firmwareSelected >= 0) {
      if (isSdBusy()) {
        firmwareConfirm = false;
        firmwareMessage = "Stop SD audio before flashing.";
      } else if (!firmwareConfirm) {
        firmwareConfirm = true;
        firmwareMessage = "Install selected firmware and restart?";
      } else {
        const char *error = installSdFirmware(firmwarePaths[firmwareSelected], showSdFirmwareProgress);
        if (!error) {
          delay(500);
          ESP.restart();
        }
        firmwareConfirm = false;
        firmwareMessage = error;
      }
    }
    pageDirty = true;
    return true;
  }
  if (!firmwareConfirm && y >= FIRMWARE_NAV_Y && y < FIRMWARE_NAV_Y + 25) {
    if (x < 115 && firmwareFirst > 0) scanFirmwarePage(firmwareFirst - FIRMWARE_ROWS);
    if (x >= 125 && firmwareHasMore) scanFirmwarePage(firmwareFirst + FIRMWARE_ROWS);
    pageDirty = true;
    return true;
  }
  if (!firmwareConfirm && y >= FIRMWARE_ROW_Y && y < FIRMWARE_NAV_Y) {
    const size_t offset = y - FIRMWARE_ROW_Y;
    const size_t row = offset / FIRMWARE_ROW_STEP;
    if (row < firmwareCount && offset % FIRMWARE_ROW_STEP < FIRMWARE_ROW_H) {
      firmwareSelected = row;
      firmwareMessage = "Ready to flash selected file.";
      pageDirty = true;
      return true;
    }
  }
  return false;
}

void drawCurrentPageFull() {
  switch (currentPage) {
    case PAGE_HOME:    drawHomePageFull(); break;
#if DESKBUDDY_WEATHER_METRICS
    case PAGE_WEATHER: drawWeatherPageFull(); break;
#endif
#if DESKBUDDY_NWS_ALERTS
    case PAGE_WEATHER_ALERTS: drawWeatherAlertsPage(); break;
#endif
#if DESKBUDDY_NOTES
    case PAGE_NOTES:   drawNotesPageFull(); break;
#endif
    case PAGE_STATUS:  drawStatusPageFull(); break;
#if DESKBUDDY_WIFI_PROFILES
    case PAGE_WIFI_PROFILES: drawWifiProfilesPage(); break;
#endif
    case PAGE_SD_FIRMWARE: drawSdFirmwarePage(); break;
#if DESKBUDDY_HABITS
    case PAGE_HABITS:  drawHabitsPageFull(); break;
#endif
#if DESKBUDDY_HOME_ASSISTANT
    case PAGE_HA:      drawHaPageFull(); break;
#endif
#if DESKBUDDY_SD_WAV
    case PAGE_AUDIO:   drawAudioPageFull(); break;
#endif
#if DESKBUDDY_WAV_EQ
    case PAGE_EQ:     drawEqPage(); break;
#endif
  }

  if (focusMenuOpen && currentPage == PAGE_HOME) drawFocusMenuOverlay(true);
  if (timerDoneDialogOpen) drawTimerDoneOverlay(true);
}

void updateCurrentPageDynamic() {
  if (timerDoneDialogOpen) {
    drawTimerDoneOverlay(false);
    return;
  }

  if (focusMenuOpen && currentPage == PAGE_HOME) {
    drawFocusMenuOverlay(false);
    return;
  }

  switch (currentPage) {
    case PAGE_HOME:    updateHomeDynamic(); break;
#if DESKBUDDY_WEATHER_METRICS
    case PAGE_WEATHER: updateWeatherDynamic(); break;
#endif
#if DESKBUDDY_NWS_ALERTS
    case PAGE_WEATHER_ALERTS: updateWeatherAlertsPage(); break;
#endif
#if DESKBUDDY_NOTES
    case PAGE_NOTES:   updateNotesDynamic(); break;
#endif
    case PAGE_STATUS:  updateStatusDynamic(); break;
#if DESKBUDDY_WIFI_PROFILES
    case PAGE_WIFI_PROFILES: updateWifiProfilesStatus(); break;
#endif
    case PAGE_SD_FIRMWARE: break;
#if DESKBUDDY_HABITS
    case PAGE_HABITS:  updateHabitsDynamic(); break;
#endif
#if DESKBUDDY_HOME_ASSISTANT
    case PAGE_HA:      updateHaDynamic(); break;
#endif
#if DESKBUDDY_SD_WAV
    case PAGE_AUDIO:   updateAudioDynamic(); break;
#endif
#if DESKBUDDY_WAV_EQ
    case PAGE_EQ:     updateEqPageDynamic(); break;
#endif
  }
}

bool handleFocusMenuTouch(int x, int y) {
  if (!focusMenuOpen) return false;

  if (x < TIMER_MENU_X || x >= TIMER_MENU_X + TIMER_MENU_W || y < TIMER_MENU_Y || y >= TIMER_MENU_Y + TIMER_MENU_H) {
    focusMenuOpen = false;
    cacheTimerMenu = "";
    pageDirty = true;
    return true;
  }

  struct ButtonHit {
    int x;
    int y;
    int w;
    int h;
    int minutes;
  };

  const ButtonHit buttons[] = {
    {34, 124, 74, 28, timerPresetMin[0]},
    {132, 124, 74, 28, timerPresetMin[1]},
    {34, 158, 74, 28, timerPresetMin[2]},
    {132, 158, 74, 28, timerPresetMin[3]},
    {34, 192, 74, 28, timerPresetMin[4]},
    {132, 192, 74, 28, timerPresetMin[5]}
  };

  for (const ButtonHit& btn : buttons) {
    if (x >= btn.x && x < btn.x + btn.w && y >= btn.y && y < btn.y + btn.h) {
      startFocusTimer(btn.minutes);
      pageDirty = true;
      return true;
    }
  }

  if ((focusTimerRunning || focusTimerFinished) && x >= 44 && x < 196 && y >= 224 && y < 250) {
    if (focusTimerRunning || focusTimerFinished) {
      resetFocusTimer();
    } else {
      focusMenuOpen = false;
      cacheTimerMenu = "";
    }
    pageDirty = true;
    return true;
  }

  return true;
}

bool handleHomeTouch(int x, int y) {
  if (currentPage != PAGE_HOME) return false;

  if (focusMenuOpen) return handleFocusMenuTouch(x, y);

  for (int slot = 0; slot < HOME_SLOT_COUNT; slot++) {
    int slotX, slotY, slotW, slotH;
    getHomeSlotRect(slot, slotX, slotY, slotW, slotH);
    if (x < slotX || x >= slotX + slotW || y < slotY || y >= slotY + slotH) continue;

    if (homeWidgetSlots[slot] == HOME_WIDGET_TIMER) {
      if (pomodoroEnabled) {
        if (!focusTimerRunning && !focusTimerFinished) {
          pomInBreak = false;
          pomSessionCount = 0;
          startFocusTimer(pomWorkMin);
        } else {
          pomInBreak = false;
          pomSessionCount = 0;
          resetFocusTimer();
        }
        cacheFocusTimer = "";
        clearHomeSlotCaches();
        cacheTimerMenu = "";
      } else if (focusTimerFinished) {
        resetFocusTimer();
      } else {
        focusMenuOpen = true;
        cacheFocusTimer = "";
        clearHomeSlotCaches();
        cacheTimerMenu = "";
      }
      pageDirty = true;
      return true;
    }

    if (homeWidgetSlots[slot] == HOME_WIDGET_HYDRATION) {
      if (hydrationCount < hydrationGoal) {
        hydrationCount++;
        prefs.putInt("hydCount", hydrationCount);
        cacheHomeSlots[slot] = "";
        pageDirty = true;
      }
      return true;
    }

#if DESKBUDDY_NOTES
    if (homeWidgetSlots[slot] == HOME_WIDGET_QUICK_NOTE) {
      currentPage = PAGE_NOTES;
      pageDirty = true;
      return true;
    }
#endif

#if DESKBUDDY_HABITS
    if (homeWidgetSlots[slot] == HOME_WIDGET_HABITS) {
      currentPage = PAGE_HABITS;
      pageDirty = true;
      return true;
    }
#endif
#if DESKBUDDY_SD_WAV
    if (homeWidgetSlots[slot] == HOME_WIDGET_CURRENT_TRACK) {
      currentPage = PAGE_AUDIO;
      pageDirty = true;
      return true;
    }
#endif

  }

  return false;
}

bool handleTimerDoneDialogTouch(int x, int y) {
  (void)x;
  (void)y;
  if (!timerDoneDialogOpen) return false;
  dismissTimerDoneDialog();
  return true;
}

bool handleStatusTouch(int x, int y) {
#if DESKBUDDY_WIFI_PROFILES
  if (currentPage == PAGE_WIFI_PROFILES) {
    if (x >= 112 && x < 172 && y >= 4 && y < 29) {
      currentPage = PAGE_STATUS;
      pageDirty = true;
      return true;
    }
    if (x >= 14 && x < 226 && y >= WIFI_PROFILE_ROW_Y) {
      const int offset = y - WIFI_PROFILE_ROW_Y;
      const size_t index = offset / WIFI_PROFILE_ROW_STEP;
      if (index < sdWifiProfiles.count && offset % WIFI_PROFILE_ROW_STEP < WIFI_PROFILE_ROW_H) {
        wifiProfileError = selectSdWifiProfile(index);
        pageDirty = true;
        return true;
      }
    }
    return false;
  }
#endif
  if (currentPage != PAGE_STATUS) return false;

#if DESKBUDDY_WIFI_PROFILES
  if (x >= 8 && x < 116 && y >= STATUS_WIFI_Y && y < STATUS_WIFI_Y + 56) {
    wifiProfileError = nullptr;
    currentPage = PAGE_WIFI_PROFILES;
    pageDirty = true;
    return true;
  }
#endif

  if (x >= STATUS_SD_X && x < STATUS_SD_X + STATUS_SD_W && y >= 4 && y < 29) {
    currentPage = PAGE_SD_FIRMWARE;
    pageDirty = true;
    return true;
  }

#if DESKBUDDY_BLUETOOTH
  if (x >= STATUS_TEST_X && x < STATUS_TEST_X + STATUS_TEST_W &&
      y >= STATUS_TEST_Y && y < STATUS_TEST_Y + STATUS_TEST_H) {
    if (bluetoothAudioReady()) playBluetoothChime();
    else reconnectBluetoothAudio();
    return true;
  }
#endif
  if (x >= 124 && x < 232 && y >= STATUS_SYSTEM_Y && y < STATUS_SYSTEM_Y + STATUS_SYSTEM_H) {
    setWifiEnabled(!wifiEnabled);
    return true;
  }

  return false;
}

// =========================================================
// NAVIGATION
// =========================================================
void handleNavTouch(int x, int y) {
  if (y < SCREEN_H - NAV_H) return;

  int btnW = SCREEN_W / NAV_COUNT;
  int idx = x / btnW;
  if (idx < 0 || idx >= NAV_COUNT) return;

  Page newPage = navTabs[idx].page;
  if (newPage != currentPage) {
    currentPage = newPage;
    pageDirty = true;

  }
}

// =========================================================
// WEB SERVER
// =========================================================
#if DESKBUDDY_BLUETOOTH
static const char WEB_TABS_CSS[] =
    ".tabs{display:flex;gap:8px;margin-bottom:16px}"
    ".tabs a{color:#a9b7c9;padding:8px 14px;border:1px solid #334155;border-radius:10px;text-decoration:none}"
    ".tabs a[aria-current=page]{color:#edf2f7;background:#172235;border-color:#5a7fa8}";

template <typename Page>
static void appendWebTabs(Page &page, bool audioTab) {
  page += "<nav class='tabs' aria-label='DeskBuddy'><a href='/'";
  if (!audioTab) page += " aria-current='page'";
  page += ">Settings</a><a href='/audio'";
  if (audioTab) page += " aria-current='page'";
  page += ">Audio</a></nav>";
}

static void handleAudioPage() {
  const String speaker = prefs.getString("btSpeaker", "");
  String page;
  page.reserve(2900);
  page += "<!doctype html><html><head><meta charset='utf-8'>"
          "<meta name='viewport' content='width=device-width,initial-scale=1'>"
          "<title>DeskBuddy Audio</title><style>"
          ":root{color-scheme:dark}body{margin:0;background:#111827;color:#edf2f7;font:16px system-ui,sans-serif}"
          "main{max-width:640px;margin:auto;padding:28px 16px}"
          "section{padding:20px;border:1px solid #334155;border-radius:18px;background:#171b22}"
          "h1{margin:0 0 12px}p{color:#a9b7c9;line-height:1.5}label{display:block;font-weight:600}"
          "input{box-sizing:border-box;width:100%;margin:8px 0 14px;padding:10px;color:inherit;"
          "background:#0b1220;border:1px solid #334155;border-radius:10px;font:inherit}"
          "button{font:inherit;font-weight:700;padding:9px 14px;color:#001018;background:#38bdf8;"
          "border:0;border-radius:10px;cursor:pointer}button:disabled{opacity:.45;cursor:default}";
  page += WEB_TABS_CSS;
  page += "</style></head><body><main>";
  appendWebTabs(page, true);
  page += "<section><h1>Bluetooth audio</h1><p>Play notification chimes through a Bluetooth speaker or headphones.</p>"
          "<form action='/audio' method='post'><label for='speaker'>Bluetooth device name</label>"
          "<input id='speaker' name='speaker' maxlength='248' value=\"";
  page += htmlEscape(speaker);
  page += "\" aria-describedby='pairing-help'>"
          "<p id='pairing-help'>Put the speaker in pairing mode and enter its exact Bluetooth name. "
          "Applying restarts DeskBuddy. Clear the name to turn Bluetooth off.</p>"
          "<button type='submit'>Apply and restart</button></form>"
          "<p>Connection status <strong id='audio-status' role='status'>";
  page += bluetoothAudioStatus();
  page += "</strong></p><form action='/audio/test' method='post'>"
          "<button type='submit' id='test-chime'";
  if (!bluetoothAudioReady()) page += " disabled";
  page += ">Play test chime</button></form></section></main>"
          "<script>const statusEl=document.getElementById('audio-status');"
          "const testButton=document.getElementById('test-chime');"
          "async function updateAudioStatus(){try{"
          "const response=await fetch('/audio/status',{cache:'no-store'});"
          "if(response.ok){const state=await response.json();"
          "statusEl.textContent=state.status;testButton.disabled=!state.ready;}"
          "}catch(error){testButton.disabled=true;statusEl.textContent='Device unavailable';}"
          "setTimeout(updateAudioStatus,3000);}setTimeout(updateAudioStatus,3000);</script></body></html>";
  server.send(200, "text/html; charset=utf-8", page);
}

static void handleSaveAudio() {
  const String speaker = server.arg("speaker");
  if (!server.hasArg("speaker") || speaker.length() > 248 ||
      speaker.length() != strlen(speaker.c_str())) {
    server.send(400, "text/plain", "Enter a Bluetooth device name of up to 248 bytes.");
    return;
  }
  const String stored = prefs.getString("btSpeaker", "");
  if (speaker != stored) {
    const bool saved = speaker.isEmpty() ? prefs.remove("btSpeaker") :
        prefs.putString("btSpeaker", speaker) == speaker.length();
    if (!saved) {
      server.send(500, "text/plain", "Could not save the Bluetooth device name.");
      return;
    }
  }

  server.sendHeader("Connection", "close");
  server.send(200, "text/html; charset=utf-8",
      "<!doctype html><meta charset='utf-8'><meta name='viewport' content='width=device-width'>"
      "<title>Restarting DeskBuddy</title><p>DeskBuddy is restarting. "
      "<a href='/audio'>Return to Audio</a> once it reconnects to WiFi.</p>");
  delay(300);
  ESP.restart();
}
#endif

void handleRoot() {
  const uint32_t freeHeapBytes = ESP.getFreeHeap();
  String accent = prefs.getString("accent", "cyan");
  String bg     = prefs.getString("bg", "slate");
  String txt    = prefs.getString("text", "standard");
  String units  = prefs.getString("units", "metric");
  String region = prefs.getString("region", "europe");
  String tz     = sanitizeTimezoneKey(prefs.getString("tz", "europe_central"));
  String nickname = prefs.getString("nickname", "");
  bool flashMode = prefs.getBool("flashMode", false);
  String homeSlotKeys[HOME_SLOT_COUNT];
  for (int i = 0; i < HOME_SLOT_COUNT; i++) {
    homeSlotKeys[i] = homeWidgetKey(homeWidgetSlots[i]);
  }

  SettingsPageResponse page;

  page += "<!doctype html><html><head>";
  page += "<meta charset='utf-8'>";
  page += "<meta name='viewport' content='width=device-width,initial-scale=1'>";
  page += "<title>Deskbuddy</title>";
  page += "<style>";
#if DESKBUDDY_BLUETOOTH
  page += WEB_TABS_CSS;
#endif
  page += ":root{color-scheme:dark;}";
  page += "body{margin:0;background:linear-gradient(180deg,#0b1018 0%,#111827 100%);color:#edf2f7;font-family:system-ui,sans-serif;}";
  page += ".wrap{max-width:780px;margin:0 auto;padding:28px 16px 100px;}";
  page += ".hero{margin-bottom:18px;padding:18px 20px;border:1px solid #243244;border-radius:20px;background:linear-gradient(135deg,#111927 0%,#172235 100%);box-shadow:0 10px 30px rgba(0,0,0,.22);}";
  page += ".hero h1{font-size:30px;margin:0 0 8px 0;}";
  page += ".hero p{margin:0;color:#a9b7c9;font-size:14px;}";
  page += ".device-stat{display:inline-block;margin-top:14px;padding:8px 12px;border-radius:999px;background:#0b1220;border:1px solid #334155;color:#dbe7f5;font-size:13px;}";
  page += ".stack{display:grid;gap:14px;}";
  page += ".settings-grid{display:grid;grid-template-columns:1fr 1fr;gap:14px;}";
  page += ".panel{background:#171b22;border:1px solid #2d3748;border-radius:18px;padding:18px;margin:0;}";
  page += ".panel-toggle{width:100%;display:flex;align-items:center;justify-content:space-between;gap:12px;background:none;border:none;color:#edf2f7;padding:0;margin:0;cursor:pointer;text-align:left;}";
  page += ".panel-toggle:hover{color:#ffffff;}";
  page += ".panel-toggle h2{flex:1;}";
  page += ".panel-chevron{font-size:18px;color:#8ea3ba;transition:transform .18s ease;}";
  page += ".panel.collapsed .panel-chevron{transform:rotate(-90deg);}";
  page += ".panel-body{margin-top:12px;}";
  page += ".panel.collapsed .panel-body{display:none;}";
  page += ".panel h2{margin:0 0 6px 0;font-size:18px;}";
  page += ".panel p{margin:0 0 14px 0;color:#94a3b8;font-size:13px;line-height:1.45;}";
  page += ".grid{display:grid;grid-template-columns:1fr 1fr;gap:14px;}";
  page += ".grid-3{display:grid;grid-template-columns:1fr 1fr 1fr;gap:14px;}";
  page += ".label{display:block;font-size:13px;margin:0 0 8px 0;color:#a0aec0;font-weight:600;}";
  page +=
#if DESKBUDDY_NOTES
      "textarea,"
#endif
      "input,select{width:100%;border-radius:12px;border:1px solid #334155;background:#0b1220;color:#edf2f7;padding:12px;box-sizing:border-box;font:inherit;}";
#if DESKBUDDY_NOTES
  page += "textarea{min-height:170px;resize:vertical;}";
#endif
  page += "button{margin-top:18px;background:#38bdf8;border:none;color:#001018;padding:13px 18px;border-radius:12px;font-weight:800;cursor:pointer;font:inherit;}";
#if DESKBUDDY_NOTES
  page += "button.note-clear{margin:0;padding:4px;min-width:32px;min-height:32px;background:transparent;color:#f87171;}";
#endif
  page += ".save-bar{position:fixed;bottom:0;left:0;right:0;background:rgba(10,15,24,.97);backdrop-filter:blur(12px);border-top:1px solid #2d3748;padding:14px 16px;z-index:100;}";
  page += ".save-bar button{margin:0;width:100%;max-width:780px;display:block;margin-left:auto;margin-right:auto;padding:14px;font-size:15px;border-radius:14px;}";
  page += ".muted{font-size:13px;color:#94a3b8;line-height:1.45;}";
  page += ".footer-note{margin-top:10px;font-size:12px;color:#7f92a8;}";
  page += ".settings-block{margin-top:18px;padding-top:16px;border-top:1px solid #2b3545;}";
  page += ".settings-block:first-of-type{margin-top:0;padding-top:0;border-top:none;}";
  page += ".settings-title{display:block;margin:0 0 6px 0;font-size:14px;font-weight:700;color:#edf2f7;letter-spacing:.02em;}";
  page += ".settings-desc{margin:0 0 12px 0;font-size:12px;color:#8ea3ba;line-height:1.45;}";
  page += ".color-stack{display:grid;gap:12px;}";
  page += ".color-row{display:grid;grid-template-columns:120px 1fr;gap:12px;align-items:center;}";
  page += ".color-meta{display:flex;align-items:center;justify-content:space-between;gap:10px;}";
  page += ".color-meta .label{margin:0;color:#dbe7f5;}";
  page += ".color-value{font-size:12px;color:#8ea3ba;white-space:nowrap;}";
  page += ".swatch-row{display:flex;flex-wrap:wrap;gap:8px;}";
  page += ".swatch{width:22px;height:22px;border-radius:999px;border:1px solid rgba(255,255,255,.18);cursor:pointer;position:relative;box-sizing:border-box;}";
  page += ".swatch input{display:none;}";
  page += ".swatch.active{box-shadow:0 0 0 2px #67e8f9, 0 0 0 5px rgba(103,232,249,.18);}";
  page += ".swatch.active::after{content:'';position:absolute;inset:5px;border-radius:999px;border:1px solid rgba(0,16,24,.45);}";
  page += ".timer-slot-grid{display:grid;grid-template-columns:1fr 1fr 1fr;gap:10px;margin-top:14px;}";
  page += ".timer-slot{border:1px solid #334155;border-radius:12px;background:#0b1220;padding:10px 10px 12px 10px;}";
  page += ".timer-slot-head{font-size:12px;color:#8ea3ba;margin-bottom:8px;font-weight:600;}";
  page += ".timer-slot-input{display:flex;align-items:center;gap:8px;}";
  page += ".timer-slot input{padding:10px 12px;text-align:center;font-weight:700;}";
  page += ".timer-unit{font-size:12px;color:#8ea3ba;white-space:nowrap;}";
  page += "@media(max-width:600px){.grid,.grid-3,.timer-slot-grid,.settings-grid{grid-template-columns:1fr;}.color-row{grid-template-columns:1fr;}}";
  page += ".wdg-wrap{display:flex;gap:24px;align-items:flex-start;flex-wrap:wrap;}";
  page += ".wdg-screen{flex-shrink:0;}";
  page += ".wdg-display{width:180px;background:var(--p-bg,#0b1220);border:2px solid var(--p-stroke,#334155);border-radius:10px;overflow:hidden;display:flex;flex-direction:column;box-shadow:0 8px 24px rgba(0,0,0,.35);transition:background .3s,border-color .3s;}";
  page += ".wdg-clock{height:86px;background:var(--p-panel,#172235);border-bottom:1px solid var(--p-stroke,#334155);display:flex;flex-direction:column;align-items:center;justify-content:center;gap:4px;color:var(--p-acc,#38bdf8);text-align:center;transition:background .3s,color .3s;}";
  page += ".wdg-clock-time{font-size:22px;font-weight:700;letter-spacing:.04em;}";
  page += ".wdg-clock-sub{font-size:9px;color:var(--p-dim,#64748b);letter-spacing:.03em;transition:color .3s;}";
  page += ".wdg-grid{display:grid;grid-template-columns:1fr 1fr;gap:6px;padding:6px;}";
  page += ".wdg-slot{min-height:52px;background:var(--p-bg,#0f1c2e);border:2px dashed var(--p-stroke,#2d3f55);border-radius:6px;display:flex;align-items:center;justify-content:center;font-size:11px;color:#475569;text-align:center;padding:6px;line-height:1.3;cursor:grab;user-select:none;transition:border-color .15s,background .3s,color .15s;}";
  page += ".wdg-slot.filled{border-style:solid;border-color:var(--p-acc-dim,#38bdf840);color:var(--p-txt,#cbd5e1);background:var(--p-panel,#172235);}";
  page += ".wdg-slot.wdg-over{border-color:var(--p-acc,#38bdf8)!important;background:#0e2540!important;color:var(--p-acc,#38bdf8)!important;}";
  page += ".wdg-nav{height:28px;background:var(--p-panel,#172235);border-top:1px solid var(--p-stroke,#334155);display:flex;align-items:center;justify-content:center;font-size:8px;color:#475569;gap:6px;transition:background .3s;}";
  page += ".wdg-nav-dot{width:5px;height:5px;border-radius:50%;background:var(--p-stroke,#334155);}";
  page += ".wdg-nav-dot.active{background:var(--p-acc,#38bdf8);transition:background .3s;}";
  page += ".wdg-palette{flex:1;min-width:200px;}";
  page += ".wdg-palette-label{font-size:12px;color:#64748b;margin-bottom:10px;}";
  page += ".wdg-chips{display:flex;flex-wrap:wrap;gap:8px;}";
  page += ".wdg-chip{padding:8px 14px;background:#0b1220;border:1px solid #334155;border-radius:10px;font-size:13px;color:#edf2f7;cursor:grab;user-select:none;transition:border-color .15s,box-shadow .15s;}";
  page += ".wdg-chip:hover{border-color:#38bdf8;box-shadow:0 0 0 1px #38bdf840;}";
  page += ".wdg-chip.wdg-dragging{opacity:.35;}";
  page += "</style></head><body><div class='wrap'>";
#if DESKBUDDY_BLUETOOTH
  appendWebTabs(page, false);
#endif
  page += "<div class='hero'>";
  page += "<h1>Deskbuddy</h1>";
  page += "<p>Shape Deskbuddy into your own desk companion with widgets, colors, and smart daily tools.</p>";
  page += "<div style='display:flex;align-items:center;gap:12px;margin-top:14px;flex-wrap:wrap;'>";
  page += "<div class='device-stat'>&#128246; " + WiFi.localIP().toString() + "</div>";
  page += "<div class='device-stat'>Free heap: " + String(freeHeapBytes / 1024.0, 1) + " KiB</div>";
  page += "<a href='/sd'>SD Card</a>";
  page += "<a href='/update' title='Upload a .bin firmware file manually (backup flashing method)' style='font-size:12px;color:#5a7fa8;text-decoration:none;border:1px solid #2d3f58;border-radius:999px;padding:6px 12px;'>Update firmware &#8599;</a>";
  page += "</div></div>";

  page += "<form method='POST' action='/save'>";
  page += "<div class='stack'>";

  // ── Widget Customization (first — most interactive) ───────────────────────
  page += "<div class='panel' data-panel='widgets'>";
  page += "<button type='button' class='panel-toggle' aria-expanded='true'><h2>Widget Customization</h2><span class='panel-chevron'>&#9662;</span></button>";
  page += "<div class='panel-body'>";
  page += "<div class='wdg-wrap'>";
  String previewBg  = themePreviewCss(bg);
  String previewAcc = accentPreviewCss(accent);
  String previewTxt = accentPreviewCss(txt);
  page += "<div class='wdg-screen'>";
  page += "<div class='wdg-display' id='device-preview' style='--p-bg:" + previewBg + ";--p-acc:" + previewAcc + ";--p-txt:" + previewTxt + ";--p-panel:color-mix(in srgb," + previewBg + " 55%,#334155 45%);--p-stroke:color-mix(in srgb," + previewBg + " 30%,#334155 70%);--p-dim:color-mix(in srgb," + previewAcc + " 30%,#475569 70%);--p-acc-dim:color-mix(in srgb," + previewAcc + " 25%,transparent 75%);'>";
  page += "<div class='wdg-clock'><div class='wdg-clock-time' id='preview-clock'>00:00</div><div class='wdg-clock-sub' id='preview-date'>&mdash;</div></div>";
  page += "<div class='wdg-grid'>";
  for (int i = 0; i < HOME_SLOT_COUNT; i++) {
    HomeWidgetType slotType = homeWidgetSlots[i];
    String slotLabel = String(homeWidgetLabel(slotType));
#if DESKBUDDY_HOME_ASSISTANT
    if (slotType >= HOME_WIDGET_HA1 && slotType <= HOME_WIDGET_HA4) {
      int hi = slotType - HOME_WIDGET_HA1;
      if (haSensorLabel[hi].length() > 0) slotLabel = haSensorLabel[hi];
    }
#endif

    page += "<div class='wdg-slot filled' draggable='true' id='ws" + String(i) + "' data-slot='" + String(i) + "' data-key='" + homeSlotKeys[i] + "'>";
    page += htmlEscape(slotLabel);
    page += "</div>";
  }
  page += "</div>";
  page += "<div class='wdg-nav'><div class='wdg-nav-dot active'></div>";
  for (int i = 1; i < NAV_COUNT; i++) page += "<div class='wdg-nav-dot'></div>";
  page += "</div>";
  page += "</div></div>";
  page += "<div class='wdg-palette'>";
  page += "<p class='wdg-palette-label'>Drag onto a slot &mdash; or drag slots to swap</p>";
  page += "<div class='wdg-chips'>";
  const HomeWidgetType wdgAllTypes[] = {
    HOME_WIDGET_WEEK, HOME_WIDGET_TIMER,
#if DESKBUDDY_FORECAST
    HOME_WIDGET_RAIN, HOME_WIDGET_OUTDOOR, HOME_WIDGET_UV, HOME_WIDGET_WIND,
#endif
#if DESKBUDDY_KP_INDEX
    HOME_WIDGET_KP,
#endif
#if DESKBUDDY_SUN_TIMES
    HOME_WIDGET_SUN,
#endif
    HOME_WIDGET_HYDRATION,
#if DESKBUDDY_HABITS
    HOME_WIDGET_HABITS,
#endif
#if DESKBUDDY_HOME_ASSISTANT
    HOME_WIDGET_HA1, HOME_WIDGET_HA2, HOME_WIDGET_HA3, HOME_WIDGET_HA4,
#endif
    HOME_WIDGET_COUNTDOWN,
#if DESKBUDDY_NOTES
    HOME_WIDGET_QUICK_NOTE,
#endif
#if DESKBUDDY_SD_WAV
    HOME_WIDGET_CURRENT_TRACK,
#endif
  };
  for (HomeWidgetType wt : wdgAllTypes) {
    String chipLabel = String(homeWidgetLabel(wt));
#if DESKBUDDY_HOME_ASSISTANT
    if (wt >= HOME_WIDGET_HA1 && wt <= HOME_WIDGET_HA4) {
      int hi = wt - HOME_WIDGET_HA1;
      if (haSensorLabel[hi].length() > 0) chipLabel = haSensorLabel[hi];
    }
#endif

    page += "<div class='wdg-chip' draggable='true' data-key='" + String(homeWidgetKey(wt)) + "'>" + htmlEscape(chipLabel) + "</div>";
  }
  page += "</div></div>";
  for (int i = 0; i < HOME_SLOT_COUNT; i++) {
    page += "<input type='hidden' name='homeSlot" + String(i) + "' id='hs" + String(i) + "' value='" + homeSlotKeys[i] + "'>";
  }
  page += "</div></div></div>";

  page += "<div class='panel' data-panel='theme'>";
  page += "<button type='button' class='panel-toggle' aria-expanded='true'><h2>Appearance</h2><span class='panel-chevron'>&#9662;</span></button>";
  page += "<div class='panel-body'>";
  page += "<div class='color-stack'>";

  page += "<div class='color-row'><div class='color-meta'><label class='label'>Accent</label><span class='color-value' id='accent-value'>";
  page += accent;
  page += "</span></div><div class='swatch-row'>";
  page += "<label class='swatch" + String(accent=="standard"?" active":"") + "' style='background:" + accentPreviewCss("standard") + ";'><input type='radio' name='accent' value='standard'" + String(accent=="standard"?" checked":"") + "></label>";
  page += "<label class='swatch" + String(accent=="ice"?" active":"") + "' style='background:" + accentPreviewCss("ice") + ";'><input type='radio' name='accent' value='ice'" + String(accent=="ice"?" checked":"") + "></label>";
  page += "<label class='swatch" + String(accent=="white"?" active":"") + "' style='background:" + accentPreviewCss("white") + ";'><input type='radio' name='accent' value='white'" + String(accent=="white"?" checked":"") + "></label>";
  page += "<label class='swatch" + String(accent=="cyan"?" active":"") + "' style='background:" + accentPreviewCss("cyan") + ";'><input type='radio' name='accent' value='cyan'" + String(accent=="cyan"?" checked":"") + "></label>";
  page += "<label class='swatch" + String(accent=="mint"?" active":"") + "' style='background:" + accentPreviewCss("mint") + ";'><input type='radio' name='accent' value='mint'" + String(accent=="mint"?" checked":"") + "></label>";
  page += "<label class='swatch" + String(accent=="green"?" active":"") + "' style='background:" + accentPreviewCss("green") + ";'><input type='radio' name='accent' value='green'" + String(accent=="green"?" checked":"") + "></label>";
  page += "<label class='swatch" + String(accent=="blue"?" active":"") + "' style='background:" + accentPreviewCss("blue") + ";'><input type='radio' name='accent' value='blue'" + String(accent=="blue"?" checked":"") + "></label>";
  page += "<label class='swatch" + String(accent=="purple"?" active":"") + "' style='background:" + accentPreviewCss("purple") + ";'><input type='radio' name='accent' value='purple'" + String(accent=="purple"?" checked":"") + "></label>";
  page += "<label class='swatch" + String(accent=="pink"?" active":"") + "' style='background:" + accentPreviewCss("pink") + ";'><input type='radio' name='accent' value='pink'" + String(accent=="pink"?" checked":"") + "></label>";
  page += "<label class='swatch" + String(accent=="orange"?" active":"") + "' style='background:" + accentPreviewCss("orange") + ";'><input type='radio' name='accent' value='orange'" + String(accent=="orange"?" checked":"") + "></label>";
  page += "<label class='swatch" + String(accent=="amber"?" active":"") + "' style='background:" + accentPreviewCss("amber") + ";'><input type='radio' name='accent' value='amber'" + String(accent=="amber"?" checked":"") + "></label>";
  page += "<label class='swatch" + String(accent=="red"?" active":"") + "' style='background:" + accentPreviewCss("red") + ";'><input type='radio' name='accent' value='red'" + String(accent=="red"?" checked":"") + "></label>";
  page += "</div></div>";

  page += "<div class='color-row'><div class='color-meta'><label class='label'>Text</label><span class='color-value' id='text-value'>";
  page += txt;
  page += "</span></div><div class='swatch-row'>";
  page += "<label class='swatch" + String(txt=="standard"?" active":"") + "' style='background:" + accentPreviewCss("standard") + ";'><input type='radio' name='text' value='standard'" + String(txt=="standard"?" checked":"") + "></label>";
  page += "<label class='swatch" + String(txt=="ice"?" active":"") + "' style='background:" + accentPreviewCss("ice") + ";'><input type='radio' name='text' value='ice'" + String(txt=="ice"?" checked":"") + "></label>";
  page += "<label class='swatch" + String(txt=="white"?" active":"") + "' style='background:" + accentPreviewCss("white") + ";'><input type='radio' name='text' value='white'" + String(txt=="white"?" checked":"") + "></label>";
  page += "<label class='swatch" + String(txt=="cyan"?" active":"") + "' style='background:" + accentPreviewCss("cyan") + ";'><input type='radio' name='text' value='cyan'" + String(txt=="cyan"?" checked":"") + "></label>";
  page += "<label class='swatch" + String(txt=="mint"?" active":"") + "' style='background:" + accentPreviewCss("mint") + ";'><input type='radio' name='text' value='mint'" + String(txt=="mint"?" checked":"") + "></label>";
  page += "<label class='swatch" + String(txt=="green"?" active":"") + "' style='background:" + accentPreviewCss("green") + ";'><input type='radio' name='text' value='green'" + String(txt=="green"?" checked":"") + "></label>";
  page += "<label class='swatch" + String(txt=="blue"?" active":"") + "' style='background:" + accentPreviewCss("blue") + ";'><input type='radio' name='text' value='blue'" + String(txt=="blue"?" checked":"") + "></label>";
  page += "<label class='swatch" + String(txt=="purple"?" active":"") + "' style='background:" + accentPreviewCss("purple") + ";'><input type='radio' name='text' value='purple'" + String(txt=="purple"?" checked":"") + "></label>";
  page += "<label class='swatch" + String(txt=="pink"?" active":"") + "' style='background:" + accentPreviewCss("pink") + ";'><input type='radio' name='text' value='pink'" + String(txt=="pink"?" checked":"") + "></label>";
  page += "<label class='swatch" + String(txt=="orange"?" active":"") + "' style='background:" + accentPreviewCss("orange") + ";'><input type='radio' name='text' value='orange'" + String(txt=="orange"?" checked":"") + "></label>";
  page += "<label class='swatch" + String(txt=="amber"?" active":"") + "' style='background:" + accentPreviewCss("amber") + ";'><input type='radio' name='text' value='amber'" + String(txt=="amber"?" checked":"") + "></label>";
  page += "<label class='swatch" + String(txt=="red"?" active":"") + "' style='background:" + accentPreviewCss("red") + ";'><input type='radio' name='text' value='red'" + String(txt=="red"?" checked":"") + "></label>";
  page += "</div></div>";

  page += "<div class='color-row'><div class='color-meta'><label class='label'>Theme</label><span class='color-value' id='bg-value'>";
  page += bg;
  page += "</span></div><div class='swatch-row'>";
  page += "<label class='swatch" + String(bg=="slate"?" active":"") + "' style='background:" + themePreviewCss("slate") + ";'><input type='radio' name='bg' value='slate'" + String(bg=="slate"?" checked":"") + "></label>";
  page += "<label class='swatch" + String(bg=="deep"?" active":"") + "' style='background:" + themePreviewCss("deep") + ";'><input type='radio' name='bg' value='deep'" + String(bg=="deep"?" checked":"") + "></label>";
  page += "<label class='swatch" + String(bg=="nordic"?" active":"") + "' style='background:" + themePreviewCss("nordic") + ";'><input type='radio' name='bg' value='nordic'" + String(bg=="nordic"?" checked":"") + "></label>";
  page += "<label class='swatch" + String(bg=="forest"?" active":"") + "' style='background:" + themePreviewCss("forest") + ";'><input type='radio' name='bg' value='forest'" + String(bg=="forest"?" checked":"") + "></label>";
  page += "<label class='swatch" + String(bg=="coffee"?" active":"") + "' style='background:" + themePreviewCss("coffee") + ";'><input type='radio' name='bg' value='coffee'" + String(bg=="coffee"?" checked":"") + "></label>";
  page += "<label class='swatch" + String(bg=="soft"?" active":"") + "' style='background:" + themePreviewCss("soft") + ";'><input type='radio' name='bg' value='soft'" + String(bg=="soft"?" checked":"") + "></label>";
  page += "<label class='swatch" + String(bg=="midnight"?" active":"") + "' style='background:" + themePreviewCss("midnight") + ";'><input type='radio' name='bg' value='midnight'" + String(bg=="midnight"?" checked":"") + "></label>";
  page += "<label class='swatch" + String(bg=="graphite"?" active":"") + "' style='background:" + themePreviewCss("graphite") + ";'><input type='radio' name='bg' value='graphite'" + String(bg=="graphite"?" checked":"") + "></label>";
  page += "<label class='swatch" + String(bg=="garnet"?" active":"") + "' style='background:" + themePreviewCss("garnet") + ";'><input type='radio' name='bg' value='garnet'" + String(bg=="garnet"?" checked":"") + "></label>";
  page += "<label class='swatch" + String(bg=="ochre"?" active":"") + "' style='background:" + themePreviewCss("ochre") + ";'><input type='radio' name='bg' value='ochre'" + String(bg=="ochre"?" checked":"") + "></label>";
  page += "</div></div>";

  page += "</div></div></div>";

  page += "<div class='panel' data-panel='settings'>";
  page += "<button type='button' class='panel-toggle' aria-expanded='true'><h2>Settings</h2><span class='panel-chevron'>&#9662;</span></button>";
  page += "<div class='panel-body'>";
  page += "<p>Core behavior and timer setup.</p>";
  page += "<div class='settings-block'>";
  page += "<span class='settings-title'>General</span>";
  page += "<div class='grid'>";
  page += "<div><label class='label'>Buddy nickname</label><input name='nickname' maxlength='24' value='" + htmlEscape(nickname) + "'></div>";
  page += "<div><label class='label'>Auto sleep interval</label><select name='sleepMin'>";
  page += "<option value='0'"  + String(sleepIntervalMin==0?" selected":"")  + ">Never</option>";
  page += "<option value='1'"  + String(sleepIntervalMin==1?" selected":"")  + ">1 minute</option>";
  page += "<option value='5'"  + String(sleepIntervalMin==5?" selected":"")  + ">5 minutes</option>";
  page += "<option value='10'" + String(sleepIntervalMin==10?" selected":"") + ">10 minutes</option>";
  page += "<option value='30'" + String(sleepIntervalMin==30?" selected":"") + ">30 minutes</option>";
  page += "<option value='60'" + String(sleepIntervalMin==60?" selected":"") + ">1 hour</option>";
  page += "</select><div class='muted' style='margin-top:8px;'>Sleep dims the screen first, then turns it fully off after 60 seconds.</div></div>";
  page += "<div><label class='label'>Measurement system</label><select name='units'>";
  page += "<option value='metric'"   + String(units=="metric"?" selected":"")   + ">Celsius / mm</option>";
  page += "<option value='imperial'" + String(units=="imperial"?" selected":"") + ">Fahrenheit / inches</option>";
  page += "</select></div>";
  page += "<div><label class='label'>Date format</label><select name='region'>";
  page += "<option value='europe'" + String(region=="europe"?" selected":"") + ">European: dd.mm.yyyy</option>";
  page += "<option value='us'" + String(region=="us"?" selected":"") + ">US: mm/dd/yyyy</option>";
  page += "</select></div>";
  page += "<div><label class='label'>Time zone</label><select name='tz'>";
  appendTimezoneOptions(page, tz);
  page += "</select></div>";
  page += "</div>";
  page += "</div>";
  page += "<div class='settings-block'><span class='settings-title'>Display</span><div class='settings-grid'>";
  page += "<div><label class='label' for='screenRotation'>Screen orientation</label>"
          "<select id='screenRotation' name='screenRotation'><option value='0'" +
          String(screenRotated ? "" : " selected") + ">Default (0&deg;)</option><option value='180'" +
          String(screenRotated ? " selected" : "") + ">Rotated (180&deg;)</option></select></div>";
  page += "<div><label style='display:flex;align-items:center;gap:10px;margin-bottom:8px;'>"
          "<input type='checkbox' name='ambientDim' value='1' style='width:auto'" +
          String(ambientDimmingEnabled ? " checked" : "") + ">Dim automatically in the dark</label>"
          "<label class='label' for='ambientLimit'>Light sensor threshold</label>"
          "<input id='ambientLimit' name='ambientLimit' type='number' min='1' max='4095' value='" +
          String(ambientDarkThreshold) + "'>"
          "<div class='muted'>Current reading <output id='ambientLightReading'>" +
          (ambientLightReading >= 0 ? String(ambientLightReading) : String("--")) +
          "</output>. Higher readings mean darker surroundings.</div></div></div></div>";
  page += "<div class='settings-block'><span class='settings-title'>Timer</span><div class='settings-desc'>Choose the six quick timers shown in the popup menu.</div><div class='timer-slot-grid'>";
  for (int i = 0; i < 6; i++) {
    page += "<div class='timer-slot'><div class='timer-slot-head'>Slot " + String(i + 1) + "</div><div class='timer-slot-input'><input type='number' min='1' max='180' name='timer" + String(i) + "' value='" + String(timerPresetMin[i]) + "'><span class='timer-unit'>min</span></div></div>";
  }
  page += "</div>";
  page += "<div style='margin-top:14px;'><span class='settings-title'>Alert behavior</span><label style='display:flex;align-items:center;gap:10px;color:#edf2f7;'><input type='checkbox' name='flashMode' value='1'" + String(flashMode ? " checked" : "") + " style='width:auto;'>Flash screen when timer ends</label></div></div>";
  page += "<div class='settings-block'><span class='settings-title'>Location</span><div class='settings-desc'>Used for weather data and sun times.</div><div class='grid-3'>";
  page += "<div><label class='label'>Location name</label><input name='locname' value='" + htmlEscape(locationName) + "'></div>";
  page += "<div><label class='label'>Latitude</label><input name='lat' value='" + String(LAT, 6) + "'></div>";
  page += "<div><label class='label'>Longitude</label><input name='lng' value='" + String(LNG, 6) + "'></div>";
  page += "</div><div class='footer-note'>Enter your city's latitude and longitude (e.g. from maps.google.com).</div></div>";

  // Context Clock — merged as settings-block
  page += "<div class='settings-block'><span class='settings-title'>Context Clock</span>";
  page += "<div class='settings-desc'>Show a second timezone on the clock card, below the date. Leave label empty to disable.</div>";
  page += "<div class='settings-grid'>";
  page += "<div><label class='label'>Label (e.g. NYC, Tokyo)</label><input name='tz2label' maxlength='8' value='" + htmlEscape(tz2Label) + "'></div>";
  page += "<div><label class='label'>Timezone</label><select name='tz2'>";
  page += "<option value=''>-- Disabled --</option>";
  auto tzOpt2 = [&](const String& key, const String& label) {
    page += "<option value='" + key + "'" + (tz2Key == key ? " selected" : "") + ">" + label + "</option>";
  };
  tzOpt2("utc","UTC");
  tzOpt2("europe_west","Western Europe (WET)");
  tzOpt2("uk","UK / Ireland");
  tzOpt2("europe_central","Central Europe (CET)");
  tzOpt2("europe_east","Eastern Europe (EET)");
  tzOpt2("us_eastern","US Eastern (ET)");
  tzOpt2("us_central","US Central (CT)");
  tzOpt2("us_mountain","US Mountain (MT)");
  tzOpt2("us_pacific","US Pacific (PT)");
  tzOpt2("canada_atlantic","Canada Atlantic");
  tzOpt2("brazil_east","Brazil (BRT)");
  tzOpt2("argentina","Argentina (ART)");
  tzOpt2("africa_south","South Africa (SAST)");
  tzOpt2("middle_east_gulf","Gulf (GST)");
  tzOpt2("india","India (IST)");
  tzOpt2("thailand","Thailand (ICT)");
  tzOpt2("china","China (CST)");
  tzOpt2("asia_tokyo","Japan (JST)");
  tzOpt2("korea","Korea (KST)");
  tzOpt2("australia_sydney","Australia East (AEST)");
  tzOpt2("new_zealand","New Zealand (NZST)");
  page += "</select></div>";
  page += "</div></div>";

  // Reminders — merged as settings-block
  page += "<div class='settings-block'><span class='settings-title'>Reminders</span>";
  page += "<div class='settings-desc'>Reminders appear on the touchscreen. Tap a reminder to close it anytime.</div>";
  page += "<div class='settings-grid'>";
  page += "<div><span class='settings-title' style='font-size:13px;'>Eye break (20-20-20)</span>"
          "<label style='display:flex;align-items:center;gap:10px;color:#edf2f7;margin:8px 0;'>"
          "<input type='checkbox' name='eyeBreak' value='1'" + String(eyeBreakEnabled ? " checked" : "") + " style='width:auto;'>Enabled</label>"
          "<label class='label'>Interval (minutes)</label>"
          "<input type='number' name='eyeBreakMin' min='5' max='120' value='" + String(eyeBreakIntervalMin) + "'>"
          "<label class='label' for='eyeBreakText'>Reminder text</label>"
          "<input id='eyeBreakText' name='eyeBreakText' maxlength='" + String(reminderTextMax) + "' value='" + htmlEscape(eyeBreakText) + "'>"
          "<label style='display:flex;align-items:center;gap:10px;margin:8px 0;'>"
          "<input type='checkbox' name='eyeBreakClose' value='1'" + String(eyeBreakAutoClose ? " checked" : "") +
          " style='width:auto;'>Auto-close after 20 seconds</label></div>";
  page += "<div><span class='settings-title' style='font-size:13px;'>Movement reminder</span>"
          "<label style='display:flex;align-items:center;gap:10px;color:#edf2f7;margin:8px 0;'>"
          "<input type='checkbox' name='moveRemind' value='1'" + String(moveEnabled ? " checked" : "") + " style='width:auto;'>Enabled</label>"
          "<label class='label'>Interval (minutes)</label>"
          "<input type='number' name='moveMin' min='5' max='120' value='" + String(moveIntervalMin) + "'>"
          "<label class='label' for='moveText'>Reminder text</label>"
          "<input id='moveText' name='moveText' maxlength='" + String(reminderTextMax) + "' value='" + htmlEscape(moveText) + "'>"
          "<label style='display:flex;align-items:center;gap:10px;margin:8px 0;'>"
          "<input type='checkbox' name='moveClose' value='1'" + String(moveAutoClose ? " checked" : "") +
          " style='width:auto;'>Auto-close after 20 seconds</label></div>";
  page += "</div></div>";

  page += "<div class='settings-block'><span class='settings-title'>Hydration</span>";
  page += "<div class='settings-desc'>Daily water intake goal. Tap the widget on the home screen to log a glass.</div>";
  page += "<div class='settings-grid'>";
  page += "<div><label class='label'>Daily goal (glasses)</label><input type='number' name='hydGoal' min='1' max='20' value='" + String(hydrationGoal) + "'></div>";
  page += "<div style='display:flex;align-items:flex-end;'><button type='button' onclick=\"fetch('/api/hydration/reset',{method:'POST'}).then(function(){location.reload();})\" style='margin-bottom:0;width:100%;'>Reset today (" + String(hydrationCount) + "/" + String(hydrationGoal) + ")</button></div>";
  page += "</div></div>";

  page += "<div class='settings-block'><span class='settings-title'>Countdown Widget</span>";
  page += "<div class='settings-desc'>Home screen widget counting days to a target date.</div>";
  page += "<div class='settings-grid'>";
  page += "<div><label class='label'>Label (e.g. Vacation)</label><input name='cdLabel' maxlength='12' value='" + htmlEscape(countdownLabel) + "'></div>";
  {
    String cdDateHtml = "";
    if (countdownDate.length() == 8) {
      cdDateHtml = countdownDate.substring(0,4) + "-" + countdownDate.substring(4,6) + "-" + countdownDate.substring(6,8);
    }
    page += "<div><label class='label'>Target date</label><input type='date' name='cdDate' value='" + cdDateHtml + "'></div>";
  }
  page += "</div></div>";

  page += "<div class='settings-block'><span class='settings-title'>Pomodoro Mode</span>";
  page += "<div class='settings-desc'>Auto-cycling focus timer: work &rarr; break &rarr; work. Long break after 4 sessions.</div>";
  page += "<label style='display:flex;align-items:center;gap:10px;color:#edf2f7;margin-bottom:12px;'><input type='checkbox' name='pomEn' value='1'" + String(pomodoroEnabled ? " checked" : "") + " style='width:auto;'>Enable Pomodoro mode</label>";
  page += "<div class='settings-grid'>";
  page += "<div><label class='label'>Work (min)</label><input type='number' name='pomWork' min='1' max='90' value='" + String(pomWorkMin) + "'></div>";
  page += "<div><label class='label'>Break (min)</label><input type='number' name='pomBreak' min='1' max='30' value='" + String(pomBreakMin) + "'></div>";
  page += "<div><label class='label'>Long break (min)</label><input type='number' name='pomLong' min='5' max='60' value='" + String(pomLongBreakMin) + "'></div>";
  page += "</div></div>";

  page += "</div></div>";

#if DESKBUDDY_HABITS
  // ── Habits panel ──────────────────────────────────────────
  page += "<div class='panel' data-panel='habits'>";
  page += "<button type='button' class='panel-toggle' aria-expanded='true'><h2>Habit Tracker</h2><span class='panel-chevron'>&#9662;</span></button>";
  page += "<div class='panel-body'>";
  page += "<p>Define up to 6 daily habits. Enable the ones you want to track. Streaks reset at midnight.</p>";
  page += "<div class='settings-block'><label style='display:flex;align-items:center;gap:10px;color:#edf2f7;'><input type='checkbox' name='ambColor' value='1'" + String(ambientColorEnabled ? " checked" : "") + " style='width:auto;'>Ambient color shift (accent shifts cyan→green as habits complete)</label></div>";
  page += "<div class='timer-slot-grid' style='grid-template-columns:1fr 1fr;'>";
  for (int i = 0; i < HABIT_COUNT; i++) {
    page += "<div class='timer-slot'>";
    page += "<div class='timer-slot-head'>";
    page += "<label style='display:flex;align-items:center;gap:6px;'>";
    page += "<input type='checkbox' name='habE" + String(i) + "' value='1'" + String(habitsEnabled[i] ? " checked" : "") + " style='width:auto;'>";
    page += "Habit " + String(i+1) + "</label></div>";
    page += "<input type='text' name='habN" + String(i) + "' maxlength='20' value='" + htmlEscape(habitName[i]) + "' placeholder='Name...'>";
    if (habitStreak[i] > 0) page += "<div class='muted' style='margin-top:4px;'>Streak: " + String(habitStreak[i]) + " days</div>";
    page += "</div>";
  }
  page += "</div></div></div>";
#endif

#if DESKBUDDY_HOME_ASSISTANT
  // ── Home Assistant panel ───────────────────────────────────
  page += "<div class='panel' data-panel='ha'>";
  page += "<button type='button' class='panel-toggle' aria-expanded='true'><h2>Home Assistant</h2><span class='panel-chevron'>&#9662;</span></button>";
  page += "<div class='panel-body'>";
  page += "<p>Connect to your local Home Assistant. The token never leaves your network.</p>";
  page += "<div class='settings-block'><span class='settings-title'>Connection</span>";
  page += "<div class='grid'>";
  page += "<div><label class='label'>HA URL</label><input name='haUrl' value='" + htmlEscape(haUrl) + "' placeholder='http://homeassistant.local:8123'></div>";
  page += "<div><label class='label'>Long-lived access token</label><input type='password' name='haToken' value='" + htmlEscape(haToken) + "' placeholder='eyJ...'></div>";
  page += "</div></div>";
  page += "<div class='settings-block'><span class='settings-title'>Sensors (4 slots)</span><div class='settings-desc'>Entity IDs like sensor.office_temperature. Value + unit shown automatically.</div>";
  page += "<div class='grid'>";
  for (int i = 0; i < HA_SENSOR_COUNT; i++) {
    page += "<div><label class='label'>Sensor " + String(i+1) + " label</label><input name='haSl" + String(i) + "' value='" + htmlEscape(haSensorLabel[i]) + "'></div>";
    page += "<div><label class='label'>Entity ID</label><input name='haSe" + String(i) + "' value='" + htmlEscape(haSensorEntity[i]) + "' placeholder='sensor.xxx'></div>";
  }
  page += "</div></div>";
  page += "<div class='settings-block'><span class='settings-title'>Controls (4 buttons)</span><div class='settings-desc'>Switches, lights, scenes, or scripts. Type determines tap behaviour.</div>";
  page += "<div class='grid'>";
  for (int i = 0; i < HA_CTRL_COUNT; i++) {
    page += "<div><label class='label'>Control " + String(i+1) + " label</label><input name='haCl" + String(i) + "' value='" + htmlEscape(haCtrlLabel[i]) + "'></div>";
    page += "<div><label class='label'>Entity ID + type</label><div style='display:flex;gap:6px;'>";
    page += "<input name='haCe" + String(i) + "' value='" + htmlEscape(haCtrlEntity[i]) + "' placeholder='switch.xxx' style='flex:2;'>";
    page += "<select name='haCt" + String(i) + "' style='flex:1;'>";
    const char* types[] = {"switch","light","scene","script"};
    for (const char* t : types) {
      page += "<option value='" + String(t) + "'" + (haCtrlType[i] == t ? " selected" : "") + ">" + String(t) + "</option>";
    }
    page += "</select></div></div>";
  }
  page += "</div></div>";
  page += "</div></div>";
#endif

#if DESKBUDDY_NOTES
  // ── Notes page content ────────────────────────────────────────────────────
  page += "<div class='panel collapsed' data-panel='notes'>";
  page += "<button type='button' class='panel-toggle' aria-expanded='false'><h2>Notes</h2><span class='panel-chevron'>&#9662;</span></button>";
  page += "<div class='panel-body'>";
  page += "<p>Text shown on the Notes page of the device.</p>";
  page += "<label class='label'>Notes</label>";
  page += "<textarea name='notes' maxlength='700'>";
  page += htmlEscape(notesText);
  page += "</textarea>";
  page += "<div class='muted'>Saved notes show up right away.</div>";
  page += "</div></div>";

  // ── Quick sticky note ─────────────────────────────────────────────────────
  page += "<div class='panel collapsed' data-panel='quicknote'>";
  page += "<button type='button' class='panel-toggle' aria-expanded='false'><h2>Quick Note</h2><span class='panel-chevron'>&#9662;</span></button>";
  page += "<div class='panel-body'>";
  page += "<p>Send a sticky note to the display. Also callable via: <code>curl http://" + WiFi.localIP().toString() + "/api/note -d '{\"msg\":\"text\"}'</code></p>";
  for (int i = 0; i < STICKY_COUNT; i++) {
    if (stickyNote[i].length() == 0) continue;
    page += "<div class='note-row' style='display:flex;align-items:center;gap:8px;margin-bottom:6px;padding:8px 10px;background:#0b1220;border:1px solid #38bdf830;border-radius:8px;'>";
    page += "<span style='flex:1;font-size:13px;color:#edf2f7;'>" + htmlEscape(stickyNote[i]) + "</span>";
    page += "<button type='button' class='note-clear' aria-label='Clear quick note' data-note-id='" + String(i) + "'>&#10005;</button>";
    page += "</div>";
  }
  page += "<div id='quickNoteStatus' role='status'></div>";
  page += "<div style='display:flex;gap:8px;margin-top:8px;'>";
  page += "<input id='quickNoteInput' type='text' maxlength='80' placeholder='Type a note...' style='flex:1;'>";
  page += "<button type='button' onclick=\"var v=document.getElementById('quickNoteInput').value;if(v){fetch('/api/note',{method:'POST',body:JSON.stringify({msg:v}),headers:{'Content-Type':'application/json'}}).then(()=>{location.reload();});}\">Send</button>";
  page += "</div></div></div>";
#endif

  page += "</div>"; // end .stack
  page += "<div class='save-bar'><button type='submit'>&#128190; Save to Deskbuddy</button></div>";
  page += "</form>";
  page += "<script>(function(){var reading=document.getElementById('ambientLightReading');"
          "async function updateReading(){if(!document.hidden){try{var response=await fetch('/api/status',{cache:'no-store'});"
          "if(response.ok){var data=await response.json();reading.textContent=data.light_sensor_raw ?? '--';}}catch(error){}}"
          "setTimeout(updateReading,4000);}setTimeout(updateReading,4000);})();</script>";
#if DESKBUDDY_NOTES
  page += "<script>document.querySelectorAll('.note-clear').forEach(function(button){"
          "button.addEventListener('click',async function(){"
          "var status=document.getElementById('quickNoteStatus');"
          "button.disabled=true;status.textContent='';"
          "try{var response=await fetch('/api/note/clear?id='+encodeURIComponent(button.dataset.noteId),{method:'POST'});"
          "if(!response.ok)throw new Error();button.closest('.note-row').remove();}"
          "catch(error){status.textContent='Could not clear the note. Try again.';button.disabled=false;}"
          "});});</script>";
#endif
  page += "<script>";
  page += "var colorNames={accent:{standard:'Standard',ice:'Ice',white:'White',cyan:'Cyan',mint:'Mint',green:'Green',blue:'Blue',purple:'Purple',pink:'Pink',orange:'Orange',amber:'Amber',red:'Red'},text:{standard:'Standard',ice:'Ice',white:'White',cyan:'Cyan',mint:'Mint',green:'Green',blue:'Blue',purple:'Purple',pink:'Pink',orange:'Orange',amber:'Amber',red:'Red'},bg:{slate:'Slate',deep:'Deep black',nordic:'Nordic blue',forest:'Forest',coffee:'Coffee',soft:'Soft dark',midnight:'Midnight',graphite:'Graphite',garnet:'Garnet',ochre:'Ochre'}};";
  page += "var panelStorageKey='deskbuddy-panel-state-v1';";
  page += "document.querySelectorAll('.swatch input').forEach(function(input){";
  page += "input.addEventListener('change',function(){";
  page += "document.querySelectorAll('.swatch input[name=\"'+input.name+'\"]').forEach(function(peer){";
  page += "peer.closest('.swatch').classList.toggle('active', peer.checked);";
  page += "});";
  page += "var valueEl=document.getElementById(input.name+'-value');";
  page += "if(valueEl&&colorNames[input.name]&&colorNames[input.name][input.value]){valueEl.textContent=colorNames[input.name][input.value];}";
  page += "});";
  page += "});";
  page += "function readPanelState(){try{return JSON.parse(localStorage.getItem(panelStorageKey)||'{}');}catch(e){return {};}}";
  page += "function writePanelState(state){localStorage.setItem(panelStorageKey,JSON.stringify(state));}";
  page += "function applyPanelState(panel,collapsed){panel.classList.toggle('collapsed',collapsed);var btn=panel.querySelector('.panel-toggle');if(btn){btn.setAttribute('aria-expanded',collapsed?'false':'true');}}";
  page += "var savedPanelState=readPanelState();";
  page += "document.querySelectorAll('.panel[data-panel]').forEach(function(panel){";
  page += "var panelId=panel.getAttribute('data-panel');";
  page += "if(Object.prototype.hasOwnProperty.call(savedPanelState,panelId)){applyPanelState(panel,!!savedPanelState[panelId]);}";
  page += "});";
  page += "document.querySelectorAll('.panel-toggle').forEach(function(btn){";
  page += "btn.addEventListener('click',function(){";
  page += "var panel=btn.closest('.panel');";
  page += "var collapsed=!panel.classList.contains('collapsed');";
  page += "applyPanelState(panel,collapsed);";
  page += "var state=readPanelState();";
  page += "var panelId=panel.getAttribute('data-panel');";
  page += "if(panelId){state[panelId]=collapsed;writePanelState(state);}";
  page += "});";
  page += "});";
  // Live preview color lookup tables (generated from C++ color functions)
  page += "var BG_COLORS={";
  {
    const char* bgKeys[] = {"slate","deep","nordic","forest","coffee","soft","midnight","graphite","garnet","ochre"};
    for (int i = 0; i < 10; i++) {
      if (i > 0) page += ",";
      page += String(bgKeys[i]) + ":'" + themePreviewCss(bgKeys[i]) + "'";
    }
  }
  page += "};";
  page += "var ACCENT_COLORS={";
  {
    const char* accKeys[] = {"standard","ice","white","cyan","mint","green","blue","purple","pink","orange","amber","red"};
    for (int i = 0; i < 12; i++) {
      if (i > 0) page += ",";
      page += String(accKeys[i]) + ":'" + accentPreviewCss(accKeys[i]) + "'";
    }
  }
  page += "};";
  page += "function updatePreview(){";
  page += "var bgKey=(document.querySelector('[name=bg]:checked')||{value:'slate'}).value;";
  page += "var accKey=(document.querySelector('[name=accent]:checked')||{value:'cyan'}).value;";
  page += "var txtKey=(document.querySelector('[name=text]:checked')||{value:'standard'}).value;";
  page += "var preview=document.getElementById('device-preview');if(!preview)return;";
  page += "var bg=BG_COLORS[bgKey]||BG_COLORS['slate'];";
  page += "var acc=ACCENT_COLORS[accKey]||ACCENT_COLORS['cyan'];";
  page += "var txt=ACCENT_COLORS[txtKey]||ACCENT_COLORS['standard'];";
  page += "preview.style.setProperty('--p-bg',bg);";
  page += "preview.style.setProperty('--p-acc',acc);";
  page += "preview.style.setProperty('--p-txt',txt);";
  page += "}";
  page += "document.querySelectorAll('.swatch input').forEach(function(r){r.addEventListener('change',updatePreview);});";
  page += "updatePreview();";
  // Live clock in preview
  page += "function updatePreviewClock(){";
  page += "var c=document.getElementById('preview-clock');var d=document.getElementById('preview-date');if(!c)return;";
  page += "var now=new Date();";
  page += "c.textContent=String(now.getHours()).padStart(2,'0')+':'+String(now.getMinutes()).padStart(2,'0');";
  page += "if(d){var dy=['Sun','Mon','Tue','Wed','Thu','Fri','Sat'];var mo=['Jan','Feb','Mar','Apr','May','Jun','Jul','Aug','Sep','Oct','Nov','Dec'];";
  page += "d.textContent=dy[now.getDay()]+' '+now.getDate()+' '+mo[now.getMonth()];}";
  page += "}";
  page += "updatePreviewClock();setInterval(updatePreviewClock,30000);";
  // Widget drag-and-drop
  page += "(function(){";
  page += "var wdgLabels={week:'Week',timer:'Timer',hydration:'Hydration',countdown:'Countdown'";
#if DESKBUDDY_NOTES
  page += ",quicknote:'Quick Note'";
#endif
#if DESKBUDDY_FORECAST
  page += ",rain:'Rain',outdoor:'Outdoor',uv:'UV Index',wind:'Wind'";
#endif
#if DESKBUDDY_KP_INDEX
  page += ",kp:'KP Index'";
#endif
#if DESKBUDDY_SUN_TIMES
  page += ",sun:'Sun'";
#endif
#if DESKBUDDY_HOME_ASSISTANT
  for (int i = 0; i < HA_SENSOR_COUNT; i++) {
    String lbl = haSensorLabel[i].length() > 0 ? haSensorLabel[i] : ("HA Sensor " + String(i + 1));
    page += ",ha" + String(i + 1) + ":'" + lbl + "'";
  }
#endif

#if DESKBUDDY_HABITS
  page += ",habits:'Habits'";
#endif
  page += "};";
  page += "var dragKey=null,dragFrom=null;";
  page += "function setSlot(idx,key){";
  page += "var s=document.getElementById('ws'+idx);";
  page += "s.textContent=wdgLabels[key]||key;s.setAttribute('data-key',key);";
  page += "s.classList.toggle('filled',!!key);";
  page += "document.getElementById('hs'+idx).value=key;";
  page += "}";
  page += "document.querySelectorAll('.wdg-chip').forEach(function(c){";
  page += "c.addEventListener('dragstart',function(e){dragKey=c.getAttribute('data-key');dragFrom=null;c.classList.add('wdg-dragging');e.dataTransfer.effectAllowed='move';e.dataTransfer.setData('text/plain',dragKey);});";
  page += "c.addEventListener('dragend',function(){c.classList.remove('wdg-dragging');});";
  page += "});";
  page += "document.querySelectorAll('.wdg-slot').forEach(function(s){";
  page += "s.addEventListener('dragstart',function(e){var k=s.getAttribute('data-key');dragKey=k||null;dragFrom=+s.getAttribute('data-slot');e.dataTransfer.effectAllowed='move';e.dataTransfer.setData('text/plain',dragKey||'');});";
  page += "s.addEventListener('dragover',function(e){e.preventDefault();s.classList.add('wdg-over');e.dataTransfer.dropEffect='move';});";
  page += "s.addEventListener('dragleave',function(e){if(!s.contains(e.relatedTarget))s.classList.remove('wdg-over');});";
  page += "s.addEventListener('drop',function(e){e.preventDefault();s.classList.remove('wdg-over');";
  page += "if(dragKey===null)return;";
  page += "var to=+s.getAttribute('data-slot');";
  page += "if(dragFrom!==null&&dragFrom!==to){setSlot(dragFrom,s.getAttribute('data-key')||'');}";
  page += "setSlot(to,dragKey);dragKey=null;dragFrom=null;});";
  page += "});";
  page += "})();";
  page += "</script>";
  page += "</div></body></html>";

  page.finish();
}

void handleSave() {
  String newAccent = server.hasArg("accent") ? server.arg("accent") : "cyan";
  String newBg     = server.hasArg("bg") ? server.arg("bg") : "slate";
  String newText   = server.hasArg("text") ? server.arg("text") : "standard";
  String newUnits  = server.hasArg("units") ? server.arg("units") : "metric";
  String newRegion = server.hasArg("region") ? server.arg("region") : "europe";
  String newTz     = server.hasArg("tz") ? server.arg("tz") : timezoneKey;
  String newLoc    = server.hasArg("locname") ? server.arg("locname") : locationName;
  String newNickname = server.hasArg("nickname") ? server.arg("nickname") : buddyNickname;
  for (int i = 0; i < HOME_SLOT_COUNT; i++) {
    String key = String("homeSlot") + String(i);
    HomeWidgetType type = homeWidgetFromKey(server.arg(key), homeWidgetSlots[i]);
    if (type != homeWidgetSlots[i]) {
      homeWidgetSlots[i] = type;
      prefs.putString(key.c_str(), homeWidgetKey(type));
    }
  }

  float newLat = server.hasArg("lat") ? server.arg("lat").toFloat() : LAT;
  float newLng = server.hasArg("lng") ? server.arg("lng").toFloat() : LNG;

  newLoc.trim();
  newNickname.trim();

  if (newLoc.length() == 0) newLoc = "Unknown";
  if (newNickname.length() > 24) newNickname = newNickname.substring(0, 24);
  if (newUnits != "metric" && newUnits != "imperial") newUnits = "metric";
  if (newRegion != "europe" && newRegion != "us") newRegion = "europe";
  newTz = sanitizeTimezoneKey(newTz);

  int newSleepMin = server.hasArg("sleepMin") ? server.arg("sleepMin").toInt() : sleepIntervalMin;
  sleepIntervalMin = constrain(newSleepMin, 0, 120);
  bool newFlashMode = server.hasArg("flashMode");

  bool locationChanged =
    (fabsf(newLat - LAT) > 0.0001f) ||
    (fabsf(newLng - LNG) > 0.0001f) ||
    (newLoc != locationName);

  buddyNickname = newNickname;
  locationName = newLoc;
  LAT = newLat;
  LNG = newLng;
  unitKey = newUnits;
  regionFormatKey = newRegion;
  timezoneKey = newTz;
  flashModeEnabled = newFlashMode;

  for (int i = 0; i < 6; i++) {
    String key = String("timer") + String(i);
    int currentValue = timerPresetMin[i];
    int nextValue = server.hasArg(key) ? server.arg(key).toInt() : currentValue;
    timerPresetMin[i] = sanitizeTimerMinutes(nextValue);
  }

#if DESKBUDDY_NOTES
  String newNotes = server.hasArg("notes") ? server.arg("notes") : notesText;
  newNotes.trim();
  if (newNotes.length() == 0) newNotes = "No notes yet.";
  if (newNotes.length() > 700) newNotes = newNotes.substring(0, 700);
  notesText = newNotes;
  prefs.putString("notes", notesText);
  notesDirty = true;
#endif
  prefs.putString("accent", newAccent);
  prefs.putString("bg", newBg);
  prefs.putString("text", newText);
  prefs.putString("units", unitKey);
  prefs.putString("region", regionFormatKey);
  prefs.putString("tz", timezoneKey);
  prefs.putString("nickname", buddyNickname);
  prefs.putString("locname", locationName);
  prefs.putFloat("lat", LAT);
  prefs.putFloat("lng", LNG);
  prefs.putInt("sleepMin", sleepIntervalMin);
  prefs.putBool("flashMode", flashModeEnabled);
  const String rotation = server.arg("screenRotation");
  if (rotation == "0" || rotation == "180") {
    const bool rotated = rotation == "180";
    if (rotated != screenRotated) {
      screenRotated = rotated;
      prefs.putBool("screenRotated", screenRotated);
      applyDisplayRotation();
    }
  }
  if (server.hasArg("ambientLimit")) {
    const int threshold = constrain(server.arg("ambientLimit").toInt(), 1, LIGHT_SENSOR_MAX);
    const bool enabled = server.hasArg("ambientDim");
    if (threshold != ambientDarkThreshold || enabled != ambientDimmingEnabled) {
      ambientDimmingEnabled = enabled;
      ambientDarkThreshold = threshold;
      ambientDark = enabled && ambientLightReading >= threshold;
      ambientBrightOverride = false;
      lightCrossings = 0;
      prefs.putInt("ambientLimit", ambientDarkThreshold);
      prefs.putBool("ambientDim", ambientDimmingEnabled);
    }
  }

  // Context clock
  tz2Key   = server.hasArg("tz2") ? server.arg("tz2") : "";
  tz2Label = server.hasArg("tz2label") ? server.arg("tz2label") : "";
  tz2Label.trim();
  if (tz2Label.length() > 8) tz2Label = tz2Label.substring(0, 8);
  if (tz2Key.length() == 0) tz2Label = "";
  prefs.putString("tz2", tz2Key);
  prefs.putString("tz2label", tz2Label);

  // Reminders
  eyeBreakEnabled     = server.hasArg("eyeBreak");
  eyeBreakIntervalMin = constrain(server.hasArg("eyeBreakMin") ? server.arg("eyeBreakMin").toInt() : 20, 5, 120);
  moveEnabled         = server.hasArg("moveRemind");
  moveIntervalMin     = constrain(server.hasArg("moveMin") ? server.arg("moveMin").toInt() : 45, 5, 120);
  prefs.putBool("eyeBreak", eyeBreakEnabled);
  prefs.putInt("eyeBreakMin", eyeBreakIntervalMin);
  prefs.putBool("moveRemind", moveEnabled);
  prefs.putInt("moveMin", moveIntervalMin);
  if (server.hasArg("eyeBreakText")) {
    eyeBreakText = sanitizeReminderText(server.arg("eyeBreakText"), defaultEyeBreakText);
    eyeBreakAutoClose = server.hasArg("eyeBreakClose");
    prefs.putString("eyeBreakText", eyeBreakText);
    prefs.putBool("eyeBreakClose", eyeBreakAutoClose);
  }
  if (server.hasArg("moveText")) {
    moveText = sanitizeReminderText(server.arg("moveText"), defaultMoveText);
    moveAutoClose = server.hasArg("moveClose");
    prefs.putString("moveText", moveText);
    prefs.putBool("moveClose", moveAutoClose);
  }
  displayedReminderSeconds = REMINDER_REDRAW;
  if (eyeBreakActive && !eyeBreakEnabled) dismissReminder(eyeBreakActive, lastEyeBreakMs);
  if (moveActive && !moveEnabled) dismissReminder(moveActive, lastMoveMs);

#if DESKBUDDY_HABITS
  // Habits
  ambientColorEnabled = server.hasArg("ambColor");
  prefs.putBool("ambColor", ambientColorEnabled);
  for (int i = 0; i < HABIT_COUNT; i++) {
    String k = "hab" + String(i);
    habitsEnabled[i] = server.hasArg("habE" + String(i));
    if (server.hasArg("habN" + String(i))) {
      habitName[i] = server.arg("habN" + String(i));
      habitName[i].trim();
    }
    prefs.putBool((k+"e").c_str(), habitsEnabled[i]);
    prefs.putString((k+"n").c_str(), habitName[i]);
  }
  cacheHabitPage = "";
#endif

#if DESKBUDDY_HOME_ASSISTANT
  // Home Assistant
  if (server.hasArg("haUrl"))   { haUrl   = server.arg("haUrl");   haUrl.trim();   prefs.putString("haUrl", haUrl); }
  if (server.hasArg("haToken")) { haToken = server.arg("haToken"); haToken.trim(); prefs.putString("haToken", haToken); }
  for (int i = 0; i < HA_SENSOR_COUNT; i++) {
    if (server.hasArg("haSe"+String(i))) { haSensorEntity[i] = server.arg("haSe"+String(i)); haSensorEntity[i].trim(); prefs.putString(("haSe"+String(i)).c_str(), haSensorEntity[i]); }
    if (server.hasArg("haSl"+String(i))) { haSensorLabel[i]  = server.arg("haSl"+String(i)); prefs.putString(("haSl"+String(i)).c_str(), haSensorLabel[i]); }
  }
  for (int i = 0; i < HA_CTRL_COUNT; i++) {
    if (server.hasArg("haCe"+String(i))) { haCtrlEntity[i] = server.arg("haCe"+String(i)); haCtrlEntity[i].trim(); prefs.putString(("haCe"+String(i)).c_str(), haCtrlEntity[i]); }
    if (server.hasArg("haCl"+String(i))) { haCtrlLabel[i]  = server.arg("haCl"+String(i)); prefs.putString(("haCl"+String(i)).c_str(), haCtrlLabel[i]); }
    if (server.hasArg("haCt"+String(i))) { haCtrlType[i]   = server.arg("haCt"+String(i)); prefs.putString(("haCt"+String(i)).c_str(), haCtrlType[i]); }
  }
  lastHaFetch = 0;  // force HA refresh after config change
  cacheHaPage = "";
#endif

  // Hydration goal
  if (server.hasArg("hydGoal")) {
    hydrationGoal = constrain(server.arg("hydGoal").toInt(), 1, 20);
    prefs.putInt("hydGoal", hydrationGoal);
  }

  // Countdown widget
  if (server.hasArg("cdLabel")) { countdownLabel = server.arg("cdLabel"); countdownLabel.trim(); if (countdownLabel.length() == 0) countdownLabel = "Event"; prefs.putString("cdLabel", countdownLabel); }
  if (server.hasArg("cdDate")) {
    String d = server.arg("cdDate");
    d.replace("-","");
    countdownDate = (d.length() == 8) ? d : "";
    prefs.putString("cdDate", countdownDate);
  }

  // Pomodoro
  pomodoroEnabled = server.hasArg("pomEn");
  prefs.putBool("pomEn", pomodoroEnabled);
  if (server.hasArg("pomWork"))  { pomWorkMin       = constrain(server.arg("pomWork").toInt(),  1, 90); prefs.putInt("pomWork",  pomWorkMin); }
  if (server.hasArg("pomBreak")) { pomBreakMin      = constrain(server.arg("pomBreak").toInt(), 1, 30); prefs.putInt("pomBreak", pomBreakMin); }
  if (server.hasArg("pomLong"))  { pomLongBreakMin  = constrain(server.arg("pomLong").toInt(),  5, 60); prefs.putInt("pomLong",  pomLongBreakMin); }

  for (int i = 0; i < 6; i++) {
    String key = String("timer") + String(i);
    prefs.putInt(key.c_str(), timerPresetMin[i]);
  }

  applyThemeByKey(newAccent, newBg);
  applyTextColorByKey(newText);
  applyDeviceTimezoneByKey(timezoneKey);
  if (!timerDoneDialogOpen) applyDisplayBacklight();

  pageDirty = true;
  dataDirty = true;

  cacheClock = "";
  cacheFocusTimer = "";
  cacheTimerMenu = "";
  cacheTimerDone = "";
  for (int i = 0; i < HOME_SLOT_COUNT; i++) {
    cacheHomeSlots[i] = "";
  }

#if DESKBUDDY_WEATHER_METRICS
  clearWeatherDisplayCache();
#endif
  lastUptimeText = "";

  if (locationChanged) resetDataCaches();

  server.sendHeader("Location", "/");
  server.send(303);
}

#if DESKBUDDY_NOTES
// ── Sticky Notes API ─────────────────────────────────────────
void handleApiNote() {
  if (server.method() == HTTP_POST) {
    String body = server.arg("plain");
    // Accept JSON {"msg":"..."} or plain text
    String msg = body;
    int mStart = body.indexOf("\"msg\"");
    if (mStart >= 0) {
      int q1 = body.indexOf('"', mStart + 5);
      int q2 = body.indexOf('"', q1 + 1);
      if (q1 >= 0 && q2 > q1) msg = body.substring(q1 + 1, q2);
    }
    msg.trim();
    if (msg.length() > 0) {
      // Shift notes down, add new at top
      for (int i = STICKY_COUNT - 1; i > 0; i--) stickyNote[i] = stickyNote[i-1];
      stickyNote[0] = msg.substring(0, 80);
      for (int i = 0; i < STICKY_COUNT; i++) prefs.putString(("sticky"+String(i)).c_str(), stickyNote[i]);
      stickyDirty = true;
      server.send(200, "application/json", "{\"ok\":true}");
    } else {
      server.send(400, "application/json", "{\"error\":\"empty message\"}");
    }
  } else if (server.method() == HTTP_GET) {
    // GET ?msg=text also works (bookmarkable)
    if (server.hasArg("msg")) {
      String msg = server.arg("msg");
      msg.trim();
      if (msg.length() > 0) {
        for (int i = STICKY_COUNT - 1; i > 0; i--) stickyNote[i] = stickyNote[i-1];
        stickyNote[0] = msg.substring(0, 80);
        for (int i = 0; i < STICKY_COUNT; i++) prefs.putString(("sticky"+String(i)).c_str(), stickyNote[i]);
        stickyDirty = true;
        server.send(200, "text/plain", "Note saved: " + msg);
        return;
      }
    }
    // Return current notes as JSON
    String json = "[";
    for (int i = 0; i < STICKY_COUNT; i++) {
      if (i > 0) json += ",";
      json += "\"" + stickyNote[i] + "\"";
    }
    json += "]";
    server.send(200, "application/json", json);
  } else {
    server.send(405, "text/plain", "Method not allowed");
  }
}

void handleApiNoteClear() {
  if (server.hasArg("id")) {
    const String id = server.arg("id");
    const int idx = id.toInt();
    if (idx < 0 || idx >= STICKY_COUNT || id != String(idx)) {
      server.send(400, "application/json", "{\"error\":\"invalid note id\"}");
      return;
    }
    stickyNote[idx] = "";
    prefs.putString(("sticky"+String(idx)).c_str(), "");
  } else {
    for (int i = 0; i < STICKY_COUNT; i++) { stickyNote[i] = ""; prefs.putString(("sticky"+String(i)).c_str(), ""); }
  }
  stickyDirty = true;
  server.send(200, "application/json", "{\"ok\":true}");
}
#endif

void handleApiStatus() {
  const uint32_t freeHeap = ESP.getFreeHeap();
  const uint32_t minFreeHeap = ESP.getMinFreeHeap();
  const uint32_t largestHeapBlock = ESP.getMaxAllocHeap();
  String json = "{";
  json += "\"uptime\":" + String(millis()/1000);
  json += ",\"ip\":\"" + WiFi.localIP().toString() + "\"";
  json += ",\"wifi\":\"" + wifiStatusText() + "\"";
#if DESKBUDDY_HABITS
  json += ",\"habits_done\":" + String(habitsDoneCount());
  json += ",\"habits_total\":" + String(habitsActiveCount());
#endif

  json += ",\"hydration\":" + String(hydrationCount);
  json += ",\"free_heap_bytes\":" + String(freeHeap);
  json += ",\"min_free_heap_bytes\":" + String(minFreeHeap);
  json += ",\"largest_heap_block_bytes\":" + String(largestHeapBlock);
#if DESKBUDDY_FORECAST
  json += ",\"weather_ready\":";
  json += isnan(tempC) ? "false" : "true";
  const RainForecast *rain = currentRainForecast();
  json += ",\"rain_chance_percent\":" + (rain && rain->chance >= 0 ? String(rain->chance) : String("null"));
#endif
#if DESKBUDDY_NWS_ALERTS
  json += ",\"weather_alerts_status\":\"" + String(weatherAlertsStatus()) + "\"";
  json += ",\"weather_alerts_count\":" +
          (nwsAlertState() == NwsAlertState::Current ? String(nwsAlerts().count) : String("null"));
#endif
  json += ",\"light_sensor_raw\":" + (ambientLightReading < 0 ? String("null") : String(ambientLightReading));
  json += ",\"ambient_dimming\":";
  json += ambientDimmingEnabled ? "true" : "false";
  json += ",\"ambient_threshold\":" + String(ambientDarkThreshold);
  json += ",\"screen_rotation\":" + String(screenRotated ? 180 : 0);
  json += ",\"backlight_state\":\"" + String(sleepOff ? "off" : isBacklightDimmed() ? "dim" : "bright") + "\"";
  json += "}";
  server.send(200, "application/json", json);
}

void handleApiHydrationReset() {
  hydrationCount = 0;
  prefs.putInt("hydCount", 0);
  for (int i = 0; i < HOME_SLOT_COUNT; i++) cacheHomeSlots[i] = "";
  server.send(200, "application/json", "{\"ok\":true}");
}

void handleOtaPage() {
  String page = "<!doctype html><html><head>"
    "<meta charset='utf-8'>"
    "<meta name='viewport' content='width=device-width,initial-scale=1'>"
    "<title>Deskbuddy — Update firmware</title>"
    "<style>body{font-family:sans-serif;background:#111;color:#eee;display:flex;flex-direction:column;align-items:center;justify-content:center;min-height:100vh;margin:0;}"
    "h2{margin-bottom:8px;}p{color:#888;font-size:14px;margin-bottom:24px;}"
    "input[type=file]{margin-bottom:16px;}"
    "button{background:#2196F3;color:#fff;border:none;padding:10px 28px;border-radius:8px;font-size:16px;cursor:pointer;}"
    "button:hover{background:#1976D2;}"
    "#status{margin-top:20px;font-size:14px;color:#aaa;}"
    "</style></head><body>"
    "<h2>Firmware update</h2>"
    "<p>Select the <code>firmware.bin</code> from <code>.pio/build/esp32dev/</code></p>"
    "<form method='POST' enctype='multipart/form-data'>"
    "<input type='file' name='firmware' accept='.bin' required><br>"
    "<button type='submit'>Flash firmware</button>"
    "</form>"
    "<div id='status'></div>"
    "<p style='margin-top:32px;font-size:12px;'><a href='/' style='color:#555;'>Back to settings</a></p>"
    "</body></html>";
  server.send(200, "text/html; charset=utf-8", page);
}

void setupWebServer() {
  server.on("/", HTTP_GET, handleRoot);
  server.on("/save", HTTP_POST, handleSave);
#if DESKBUDDY_BLUETOOTH
  server.on("/audio", HTTP_GET, handleAudioPage);
  server.on("/audio", HTTP_POST, handleSaveAudio);
  server.on("/audio/status", HTTP_GET, []() {
    String json = String("{\"status\":\"") + bluetoothAudioStatus() +
        "\",\"ready\":" + (bluetoothAudioReady() ? "true" : "false");
#if DESKBUDDY_SD_WAV
    json += ",\"music\":\"" + String(cydMusicStatusText(cydMusicState())) + "\"";
#endif
    json += "}";
    server.send(200, "application/json", json);
  });
  server.on("/audio/test", HTTP_POST, []() {
    if (!playBluetoothChime()) {
      server.send(409, "text/plain", "Bluetooth audio is not ready.");
      return;
    }
    server.sendHeader("Location", "/audio");
    server.send(303);
  });
#endif
#if DESKBUDDY_NOTES
  // Sticky notes API — callable from any device on the LAN
  server.on("/api/note",  HTTP_POST, handleApiNote);
  server.on("/api/note",  HTTP_GET,  handleApiNote);
  server.on("/api/note/clear", HTTP_POST, handleApiNoteClear);
  // Status JSON API
#endif
  server.on("/api/status", HTTP_GET, handleApiStatus);
  server.on("/api/hydration/reset", HTTP_POST, handleApiHydrationReset);

  server.on("/update", HTTP_GET, handleOtaPage);
  server.on("/update", HTTP_POST,
    []() {
      server.sendHeader("Connection", "close");
      server.send(200, "text/plain", Update.hasError() ? "Update failed" : "OK. Rebooting...");
      delay(300);
      ESP.restart();
    },
    []() {
      HTTPUpload& upload = server.upload();
      if (upload.status == UPLOAD_FILE_START) {
        Update.begin(UPDATE_SIZE_UNKNOWN);
      } else if (upload.status == UPLOAD_FILE_WRITE) {
        Update.write(upload.buf, upload.currentSize);
      } else if (upload.status == UPLOAD_FILE_END) {
        Update.end(true);
      }
    }
  );

  setupSdWeb(server, isSdBusy, showSdFirmwareProgress);
  server.begin();
}

// =========================================================
// SETUP / LOOP
// =========================================================
static bool readSdWifiProfiles(const char *preferred, SdWifiProfiles &profiles) {
  CydSpiLock card(CydSpiDevice::Sd);
  if (!mountCydSdCard(card)) return false;

  File file = SD.open("/deskbuddy.ini", FILE_READ);
  char contents[1025];
  const size_t size = file ? file.size() : 0;
  const bool readable = file && !file.isDirectory() && size > 0 && size < sizeof(contents) &&
      file.readBytes(contents, size) == size && !memchr(contents, '\0', size);
  file.close();
#if DESKBUDDY_SD_WAV
  if (bluetoothSpeakerName.isEmpty()) SD.end();
#else
  SD.end();
#endif
  if (!readable) return false;

  contents[size] = '\0';
  return parseSdWifiProfiles(contents, preferred, profiles);
}

static void loadSdWiFiConfig() {
#if DESKBUDDY_WIFI_PROFILES
  const String preferred = prefs.isKey("wifiProfile") ? prefs.getString("wifiProfile") : String();
  const char *label = preferred.c_str();
#else
  const char *label = nullptr;
#endif
  if (readSdWifiProfiles(label, sdWifiProfiles)) {
    WiFi.persistent(false);
    Serial.println("WiFi: using /deskbuddy.ini on SD card");
  } else {
    Serial.println("WiFi: using compiled settings");
  }
}

void waitForNtpTime() {
  time_t now = time(nullptr);
  unsigned long t0 = millis();
  while (now < NTP_MIN_EPOCH && millis() - t0 < 10000) {
    delay(200);
    now = time(nullptr);
  }
}

#ifdef DESKBUDDY_WIFI_TASK_CORE
extern "C" esp_err_t __real_esp_wifi_init(const wifi_init_config_t *config);

extern "C" esp_err_t __wrap_esp_wifi_init(const wifi_init_config_t *config) {
  // Preserve Arduino's Wi-Fi initialization and buffer settings.
  wifi_init_config_t updated = *config;
  updated.wifi_task_core_id = DESKBUDDY_WIFI_TASK_CORE;
  const esp_err_t result = __real_esp_wifi_init(&updated);
  if (result == ESP_OK) {
    if (TaskHandle_t driver = xTaskGetHandle("wifi")) {
      Serial.printf("WiFi: driver task pinned to core %d\n", static_cast<int>(xTaskGetAffinity(driver)));
    }
  }
  return result;
}
#endif

void beginWiFiConnect() {
  if (!wifiEnabled) {
    WiFi.disconnect(true, true);
    WiFi.mode(WIFI_OFF);
    wifiConnectInProgress = false;
    return;
  }

  WiFi.mode(WIFI_STA);
#if DESKBUDDY_BLUETOOTH
  // The ESP32 requires Wi-Fi modem sleep when Wi-Fi and Bluetooth coexist.
  WiFi.setSleep(!bluetoothSpeakerName.isEmpty());
#else
  WiFi.setSleep(false);
#endif
  if (sdWifiProfiles.count) {
    WiFi.begin(sdWifiProfiles.ssid, sdWifiProfiles.password);
  } else {
    WiFi.begin(WIFI_SSID, WIFI_PASS);
  }
  wifiConnectInProgress = true;
  wifiConnectStartedMs = millis();
}

void connectWiFi(bool waitForConnection = true) {
  beginWiFiConnect();
  if (!waitForConnection) return;

  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 15000) {
    delay(200);
  }
  wifiConnectInProgress = false;
}

void updateWiFiConnectionState() {
  if (!wifiEnabled || !wifiConnectInProgress) return;

  wl_status_t status = WiFi.status();
  if (status == WL_CONNECTED) {
    wifiConnectInProgress = false;
#if DESKBUDDY_WEATHER_METRICS
    updateWeatherMetrics();
#endif
    dataDirty = true;
    pageDirty = true;
    return;
  }

  if (millis() - wifiConnectStartedMs >= WIFI_CONNECT_TIMEOUT_MS) {
    wifiConnectInProgress = false;
    pageDirty = true;
  }
}

void setWifiEnabled(bool enabled) {
  wifiEnabled = enabled;
  prefs.putBool("wifiEnabled", wifiEnabled);

  if (!wifiEnabled) {
    wifiConnectInProgress = false;
    WiFi.disconnect(true, true);
    WiFi.mode(WIFI_OFF);
  } else {
    beginWiFiConnect();
  }

  dataDirty = true;
  pageDirty = true;
}

#if DESKBUDDY_WIFI_PROFILES
static const char *selectSdWifiProfile(size_t index) {
  if (index == sdWifiProfiles.selected && wifiEnabled && WiFi.status() == WL_CONNECTED) return nullptr;
  const char *wanted = sdWifiProfiles.labels[index];
  SdWifiProfiles replacement;
  if (!readSdWifiProfiles(wanted, replacement) || strcasecmp(wanted, replacement.labels[replacement.selected]) != 0) {
    return "Profile unavailable. Check deskbuddy.ini and restart.";
  }
  const String saved = prefs.isKey("wifiProfile") ? prefs.getString("wifiProfile") : String();
  if (saved != wanted && prefs.putString("wifiProfile", wanted) != strlen(wanted)) {
    return "Could not save Wi-Fi profile.";
  }
  sdWifiProfiles = replacement;
  WiFi.persistent(false);
  WiFi.mode(WIFI_OFF);
  if (wifiEnabled) beginWiFiConnect();
  else setWifiEnabled(true);
  return nullptr;
}
#endif

void setup() {
  Serial.begin(115200);

  pinMode(27, OUTPUT);
  digitalWrite(27, HIGH);

  loadStoredSettings();
#if DESKBUDDY_WAV_EQ
  loadEqPresets();
#endif
#if DESKBUDDY_BLUETOOTH
  bluetoothSpeakerName = prefs.getString("btSpeaker", "");
#endif
#if DESKBUDDY_SD_WAV
  setBluetoothMusicVolume(prefs.getUChar("musicVolume", 100));
#endif
  lastInteractionMs = millis();

  tft.init();
  applyDisplayRotation();
  analogReadResolution(12);
  analogSetPinAttenuation(LIGHT_SENSOR_PIN, ADC_6db);
  tft.invertDisplay(INV);
  tft.setSwapBytes(true);

  // The CYD's RGB565 theme palette uses inverted colors on this panel.
  constexpr uint16_t bootBackground = TFT_WHITE;
  constexpr uint16_t bootForeground = TFT_BLACK;
  tft.fillScreen(bootBackground);
  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(bootForeground, bootBackground);
  tft.drawString("Booting Deskbuddy...", 10, 10, 2);

  loadSdWiFiConfig();
  pinMode(TOUCH_CS, OUTPUT);
  digitalWrite(TOUCH_CS, HIGH);
  {
    CydSpiLock touch(CydSpiDevice::Touch);
    ts.begin(touch.bus());
  }
  ts.setRotation(2);  // Keep the raw calibration fixed and rotate calibrated pixels in readTouchXY().

  tft.drawString("Connecting WiFi...", 10, 34, 2);
  connectWiFi(true);

  tft.drawString("Syncing time...", 10, 58, 2);
  configTzTime(timezonePosixByKey(timezoneKey),
               "pool.ntp.org", "time.google.com", "time.cloudflare.com");
  waitForNtpTime();

#if DESKBUDDY_NWS_ALERTS
  // Make the first alert check before starting the Bluetooth stack.
  String startupWeatherAlert = updateNwsAlerts(LAT, LNG, hasTlsBufferSpace());
#endif
#if DESKBUDDY_WEATHER_METRICS
  updateWeatherMetrics();
#endif

#if DESKBUDDY_BLUETOOTH
  const bool hasSpeaker = !bluetoothSpeakerName.isEmpty();
  uint32_t speakerMessageMs = 0;
  if (hasSpeaker) {
    drawWrappedTextLimited(10, 82, SCREEN_W - 20, "Connecting to " + bluetoothSpeakerName + "...",
                           2, bootForeground, bootBackground, 4);
    speakerMessageMs = millis();
  }
  startBluetoothAudio(bluetoothSpeakerName.c_str());
#endif
  setupWebServer();

#if DESKBUDDY_BLUETOOTH
  constexpr uint32_t speakerMessageDurationMs = 1200;
  if (hasSpeaker) {
    const uint32_t elapsed = millis() - speakerMessageMs;
    if (elapsed < speakerMessageDurationMs) delay(speakerMessageDurationMs - elapsed);
  }
#endif

  pageDirty = true;
  dataDirty = true;
#if DESKBUDDY_NOTES
  notesDirty = true;
#endif

  drawCurrentPageFull();
  updateCurrentPageDynamic();

#if DESKBUDDY_NWS_ALERTS
  showNewWeatherAlert(std::move(startupWeatherAlert));
#endif

  lastClockTick = millis();
  lastDataTick = millis();

  Serial.print("Deskbuddy web: http://");
  Serial.println(WiFi.localIP());
}

void loop() {
#if DESKBUDDY_BLUETOOTH
  updateBluetoothAudio();
#endif
#if DESKBUDDY_SD_WAV
  if (currentPage == PAGE_AUDIO) updateAudioScroll();
  updateCydMusicPage();
#endif

  server.handleClient();
#if DESKBUDDY_WAV_EQ
  updateEqSave();
#endif
  cleanUpSdUpload();
  updateWiFiConnectionState();
  updateFocusTimerState();
  updateTimerDoneDialogState();
  handleAutoSleep();
  updateAmbientLight();

#if DESKBUDDY_NWS_ALERTS
  if (millis() - lastNwsCheckMs >= 5000) {
    lastNwsCheckMs = millis();
#if DESKBUDDY_SD_WAV
    if (!isMusicBusy(cydMusicState()))
#endif
    {
      showNewWeatherAlert(updateNwsAlerts(LAT, LNG, hasTlsBufferSpace()));
    }
  }
#if DESKBUDDY_BLUETOOTH
  if (weatherAlertNeedsChime && playBluetoothChime()) weatherAlertNeedsChime = false;
#endif
#endif

  int tx = 0, ty = 0;
  if (touchNewPress(tx, ty)) {
    lastInteractionMs = millis();

    if (sleepOff) {
      if (manualDimMode) {
        sleepOff = false;
        sleepDimmed = true;
        setBacklight(BL_DIM);
        pageDirty = true;
      } else {
        wakeDisplay();
      }
      return;
    }

#if DESKBUDDY_NWS_ALERTS
    if (!weatherAlertText.isEmpty()) {
      weatherAlertText.clear();
#if DESKBUDDY_BLUETOOTH
      weatherAlertNeedsChime = false;
#endif
      displayedReminderSeconds = REMINDER_REDRAW;
      applyDisplayBacklight();
      pageDirty = true;
      return;
    }
#endif

    if (handleTimerDoneDialogTouch(tx, ty)) {
      return;
    }

    if (eyeBreakActive) {
      dismissReminder(eyeBreakActive, lastEyeBreakMs);
      return;
    }

    if (moveActive) {
      dismissReminder(moveActive, lastMoveMs);
      return;
    }

    if (tx >= SCREEN_W - 36 && ty <= TOPBAR_H) {
      toggleSleepMode();
      pageDirty = true;
    } else if (tx >= 174 && tx <= 206 && ty <= TOPBAR_H) {
      // Info button → toggle Status page
      currentPage = (currentPage == PAGE_STATUS) ? PAGE_HOME : PAGE_STATUS;
      pageDirty = true;
    } else {
      if (sleepDimmed && !manualDimMode) {
        wakeDisplay();
      } else {
        if (!handleHomeTouch(tx, ty) && !handleStatusTouch(tx, ty) && !handleSdFirmwareTouch(tx, ty)
#if DESKBUDDY_NWS_ALERTS && DESKBUDDY_WEATHER_METRICS
            && !handleWeatherAlertsTouch(tx, ty)
#endif
#if DESKBUDDY_HABITS
            && !handleHabitsTouch(tx, ty)
#endif
#if DESKBUDDY_HOME_ASSISTANT
            && !handleHaTouch(tx, ty)
#endif
#if DESKBUDDY_SD_WAV
            && !handleAudioTouch(tx, ty)
#endif
#if DESKBUDDY_WAV_EQ
            && !handleEqTouch(tx, ty)
#endif
        ) {
          handleNavTouch(tx, ty);
        }
      }
    }
  }

  const bool reminderCountingDown = (eyeBreakActive && eyeBreakAutoClose) || (moveActive && moveAutoClose);
  if (!reminderCountingDown && millis() - lastDataTick >= DATA_TICK_MS) {
    lastDataTick = millis();
#if DESKBUDDY_SD_WAV
    if (!isMusicBusy(cydMusicState()))
#endif
    {
#if DESKBUDDY_WEATHER_METRICS
      updateWeatherMetrics();
#endif
#if DESKBUDDY_HOME_ASSISTANT
      ensureHaData();
#endif
    }
    checkDailyResets();
  }

  const unsigned long now = millis();
  if (!eyeBreakActive && !moveActive && !timerDoneDialogOpen) {
    eyeBreakActive = eyeBreakEnabled && now - lastEyeBreakMs >= eyeBreakIntervalMin * 60000UL;
    moveActive = !eyeBreakActive && moveEnabled && now - lastMoveMs >= moveIntervalMin * 60000UL;
    if (eyeBreakActive || moveActive) {
      reminderStartMs = now;
      displayedReminderSeconds = REMINDER_REDRAW;
      wakeDisplay(false);
    }
  }

  if (now - reminderStartMs >= REMINDER_AUTO_CLOSE_MS) {
    if (eyeBreakActive && eyeBreakAutoClose) dismissReminder(eyeBreakActive, lastEyeBreakMs);
    if (moveActive && moveAutoClose) dismissReminder(moveActive, lastMoveMs);
  }

#if DESKBUDDY_NWS_ALERTS
  if (!weatherAlertText.isEmpty()) {
    drawReminderOverlay("Weather alert", weatherAlertText, false);
    delay(10);
    return;
  }
#endif
  if (eyeBreakActive) {
    drawReminderOverlay("Eye break", eyeBreakText, eyeBreakAutoClose);
  } else if (moveActive) {
    drawReminderOverlay("Move!", moveText, moveAutoClose);
  } else if (pageDirty || lastDrawnPage != currentPage) {
    drawCurrentPageFull();
    updateCurrentPageDynamic();
    pageDirty = false;
    dataDirty = false;
#if DESKBUDDY_WAV_EQ
  } else if (currentPage == PAGE_EQ && eqRedraw && !timerDoneDialogOpen) {
    updateEqPageDynamic();
#endif
  } else if (millis() - lastClockTick >= CLOCK_TICK_MS) {
    lastClockTick = millis();
    updateCurrentPageDynamic();
    dataDirty = false;
  }

#if DESKBUDDY_SD_WAV
  if (currentPage == PAGE_AUDIO && !eyeBreakActive && !moveActive && !timerDoneDialogOpen) updateAudioDynamic();
#endif
  delay(10);
}
