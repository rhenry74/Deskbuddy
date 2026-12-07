# Deskbuddy Setup Guide

This guide covers how to build and flash Deskbuddy, and how to configure the features available in the device web UI.

---

## What you need

- [ESP32-2432S028 board](https://www.aliexpress.com/item/1005010525144441.html) (the "Cheap Yellow Display" / CYD)
- USB-A to USB-micro data cable (not a charge-only cable) — only needed for the initial flash
- Python 3.9+ (for the configurator)
- [PlatformIO](https://platformio.org/) (CLI or VS Code extension)

---

## 1. Clone the repo

```bash
git clone https://github.com/RolfKoenders/Deskbuddy.git
cd Deskbuddy
```

---

## 2. Create your secrets file

Deskbuddy keeps WiFi credentials and your location out of version control.

```bash
cp include/secrets.h.example include/secrets.h
```

Open `include/secrets.h` and fill in your values:

```cpp
#define WIFI_SSID "your_wifi_name"
#define WIFI_PASS "your_wifi_password"

#define DEFAULT_LAT      52.3676f   // your latitude
#define DEFAULT_LNG       4.9041f   // your longitude
#define DEFAULT_LOCATION "Amsterdam"
```

You can find coordinates for your city on [Google Maps](https://maps.google.com): right-click any point and copy the coordinates.

> `secrets.h` is listed in `.gitignore` and will never be committed.

### WiFi from the SD card

Copy the bundled `deskbuddy.ini` to the root of a FAT32-formatted microSD card. Edit the copy on the card with the SSID and password of your 2.4 GHz network. [Download `deskbuddy.ini`](sd/deskbuddy.ini)

```ini
[wifi]
ssid=Your network name
password=Your network password
```

Insert the card into the CYD and reboot. DeskBuddy reads the file at startup and uses those credentials for WiFi. A missing, unreadable, or invalid file falls back to the credentials in `secrets.h`. You can leave the example WiFi values in `secrets.h` if you use the card.

For an open network, use `password=`. Use double quotes to preserve spaces at the beginning or end of a value. Put comments on their own lines starting with `#` or `;`. The card stores the password as plain text.

Builds with the **Wi-Fi profiles** feature enabled can read up to five named networks from the same file. Use unique profile names up to 24 characters and keep the file at or below 1 KiB.

```ini
[wifi Home]
ssid=Home network
password=Example home password

[wifi Workshop]
ssid=Workshop network
password=Example workshop password
```

After rebooting, open **Info → Wi-Fi profiles** on the LCD and tap a profile to connect. DeskBuddy remembers that choice by name and tries it at startup. If the chosen profile is removed from the file, it tries the first valid one. An existing `[wifi]` section appears as **Default**.

---

## 3. Flash: PlatformIO CLI (USB)

```bash
# Build only
pio run

# Build and flash
pio run --target upload

# Open serial monitor (shows IP address on first boot)
pio device monitor
```

---

## 4. Flash: Configurator {#configurator}

The configurator is a local Python web app that handles WiFi credentials, location, feature flags, building, and flashing — all from your browser.

```bash
python3 configurator.py
```

Then open [http://localhost:8765](http://localhost:8765).

From there you can:

- Set WiFi SSID and password (written to `secrets.h`, never committed)
- Set your location (city name, latitude, longitude)
- Enable optional feature modules
- **Compile** — build the firmware only
- **Compile & Flash** — build and upload over USB
- **Flash OTA** — push the last compiled firmware to the device over WiFi (no USB needed)

> The configurator needs PlatformIO installed and the board connected by USB for the USB flash options. OTA only requires the device to be on the same network.

---

## 5. OTA updates (after initial setup)

Once the device is on your network, you can update firmware without touching a USB cable.

**From the configurator:**
1. Click **Compile** to build the latest firmware
2. Click **Flash OTA** to push it to the device — it reboots automatically

**From the device web UI:**
1. Run `pio run` to build (or use the configurator)
2. Open `http://<device-ip>/update` in your browser
3. Select the `firmware.bin` from `.pio/build/esp32dev/` and click Flash

> Changes to `deskbuddy.ini` take effect after rebooting. Changes to `secrets.h` (fallback WiFi credentials, default location) require a rebuild followed by a USB or OTA flash. Device web settings are saved to NVS and apply without reflashing.

Upgrading from a build that predates Bluetooth audio requires one USB flash to install the larger app partitions. Later builds can be updated over WiFi.

---

## 6. First boot

After a successful flash:

1. The display turns on and shows a splash/sync screen
2. The device connects to WiFi and syncs time via NTP
3. Weather data is fetched from [Open-Meteo](https://open-meteo.com/) (free, no API key needed)
4. The home screen appears

The device's local IP address is shown on the **Status page** (tap the nav bar). It also prints to the serial monitor on boot.

---

## 7. Device web UI

Open `http://<device-ip>` in any browser on the same network.

| Setting | Where |
|---------|-------|
| Background theme | Appearance section |
| Accent and text color | Appearance section |
| Home widget layout | Widget customization |
| Context clock (second timezone) | Context Clock section |
| Location (name, lat, lng) | Location section |
| Timezone | Location section |
| Units (metric / imperial) | Location section |
| Eye break reminder | Reminders section |
| Movement reminder | Reminders section |
| Display orientation | Settings → Display |
| Light-sensor dimming | Settings → Display |
| Focus timer presets | Timer section |
| Nickname | General section |
| Sleep / dim behavior | Display section |
| Home Assistant config | HA section |

In **Settings → Display**, choose **Rotated (180°)** to mount the display the opposite way. Touch coordinates rotate with the screen. To use the light sensor, turn on **Dim automatically in the dark** and set a threshold between the live readings you see in a bright and dark room. Higher readings mean less light. The power button can brighten the screen temporarily while it is dark.

All settings are saved to the device's non-volatile storage (NVS) and survive reboots. No reflashing needed.

### Bluetooth timer audio

Open the **Audio** tab and enter the exact Bluetooth name of your speaker or headphones. Put the device in pairing mode, then select **Apply and restart**. Return to the Audio tab after DeskBuddy reconnects to WiFi. When the status reads **Ready**, select **Play test chime** to check the connection. DeskBuddy also plays this chime when a focus timer or Pomodoro phase ends.

DeskBuddy remembers the speaker and tries to reconnect when it starts. If the connection times out, use **Reconnect** on the LCD's **Info** screen. Put the speaker in pairing mode if it cannot be found. Clear the device name in the web settings and apply to turn Bluetooth audio off.

### Play music on the touchscreen

Put 44.1 kHz, 16-bit stereo PCM `.wav` files anywhere on the microSD card. Open **Audio** on the CYD touchscreen and swipe the file list up or down. Tap a folder to open it or tap the back arrow to go up one level. Select a file and tap the play icon when the speaker is connected. Pause holds your place, play resumes, stop ends playback, and skip starts the next track. Playback advances through the remaining tracks in the same folder and stops at the end. The LCD's **Info** screen shows the speaker name and connection status. Its **Test tone** button plays the same sound as the timer.

The `esp32dev-mp3` build also plays mono and stereo MPEG-1 and MPEG-2 Layer III (`.mp3`) files from the same folder. WAV and MP3 tracks share the same list and advance in sequence.

Use **−** and **+** at the top of the LCD Audio screen to adjust track volume in 10% steps. DeskBuddy remembers the setting after a restart.

### Internet radio

In the `esp32dev-mp3-radio` build, create a plain-text file such as `My Station.ird` anywhere on the SD card. Put one direct HTTP MP3 stream URL on its first line, for example `http://radio.example.org:8000/live.mp3`. Turn on Wi-Fi, select the station file in **Audio**, and tap **Play**. Radio uses the same playback and volume controls as SD tracks.

The radio player accepts direct `http://` MP3 streams with HTTP or ICY responses. HTTPS, redirects, playlists, and other codecs require a different stream URL. A station only starts when you select it or skip to it. Automatic track advance plays local files in the folder.

### Optional features at build time

| PlatformIO command | Features included |
|---|---|
| `pio run` | Standard build with Home Assistant, Habits, and SD WAV playback |
| `pio run -e esp32dev-no-ha` | Habits, weather, and Bluetooth SD WAV playback with an LCD EQ tab, with Home Assistant disabled |
| `pio run -e esp32dev-sd` | SD WAV playback, with Home Assistant and Habits disabled |
| `pio run -e esp32dev-no-wav` | Home Assistant, Habits, SD WAV playback, and Bluetooth disabled |
| `pio run -e esp32dev-no-weather` | Adds all four weather feeds to the features disabled in `esp32dev-no-wav` |
| `pio run -e esp32dev-wav-only` | SD WAV playback and Bluetooth, with Home Assistant, Habits, and all four weather feeds disabled |
| `pio run -e esp32dev-mp3` | The same features as `esp32dev-wav-only` plus SD MP3 playback |
| `pio run -e esp32dev-mp3-no-notes` | The same features as `esp32dev-mp3` with Notes and Quick Note disabled |
| `pio run -e esp32dev-mp3-wifi-core1` | The no-notes audio build with the Wi-Fi driver on core 1 for playback testing |
| `pio run -e esp32dev-mp3-radio` | Adds `.ird` internet radio stations to the Wi-Fi-core-1 audio build |

For a custom build, add the desired flags to the environment's `build_flags` in `platformio.ini`.

- `-DDESKBUDDY_HOME_ASSISTANT=0` removes the HA tab, widgets, settings, and polling.
- `-DDESKBUDDY_HABITS=0` removes the Habits tab, widget, settings, and habit-based accent color shifts.
- `-DDESKBUDDY_NOTES=0` removes the Notes tab, Quick Note widget, web controls, and notes API. Saved notes remain in storage and return when you install a build with Notes enabled.
- `-DDESKBUDDY_SD_WAV=0` removes the LCD Audio tab and SD playback. A custom build can still use Bluetooth for timer chimes.
- `-DDESKBUDDY_SD_MP3=1` adds SD MP3 playback. Start from the `esp32dev-mp3` environment to inherit the decoder dependency and shared SD playback code.
- `-DDESKBUDDY_BLUETOOTH=0` removes speaker pairing, Bluetooth settings, test tones, and timer chimes. Because SD WAV playback uses the Bluetooth speaker, it also defaults to off with this flag. Wi-Fi configuration from `deskbuddy.ini` is available in all builds.
- `-DDESKBUDDY_WIFI_PROFILES=1` enables the LCD Wi-Fi selector and named profiles. The `esp32dev-no-ha` and `esp32dev-sd` profiles enable it, as do builds based on them.
- `-DDESKBUDDY_FORECAST=0` removes Open-Meteo conditions, rain, wind, and UV.
- `-DDESKBUDDY_SUN_TIMES=0` removes sunrise and sunset times.
- `-DDESKBUDDY_KP_INDEX=0` removes NOAA's Kp index.
- `-DDESKBUDDY_NWS_ALERTS=0` removes NWS alerts.
- `-DDESKBUDDY_WEATHER=0` sets all four weather flags to off by default. It leaves the clock and its network time sync available.

The firmware for each build is `.pio/build/<environment>/firmware.bin`. If a Home slot used a disabled widget, that slot shows its default widget until you re-enable the feature or change that slot in settings.

### Manage the SD card and install firmware

Open **SD Card** from the DeskBuddy web settings. You can browse folders and upload, download, rename, or delete files. Use **Rename** next to a file to give it a new name in the same folder. Uploads and renames keep existing files with the same name in place. The Wi-Fi credentials file, `deskbuddy.ini`, is protected from web access.

To update from the touchscreen, put an ESP32 application `firmware.bin` in the root of the card. You can give each build its own `.bin` name. Tap **Info → SD Flash**, select the file, then tap **Flash → Confirm**. This works with Wi-Fi off. You can also use the **Flash** button beside a `.bin` on the web SD Card page.

Stop SD music before using either interface. The LCD shows the percentage written, then shows when DeskBuddy is verifying and restarting. The updater writes to the alternate OTA slot. Use the application's `firmware.bin` file from PlatformIO.

---

## 8. Context clock

The context clock shows a second timezone on the clock card, below the date row. Useful if you work with people in a different timezone.

Configure it in the **Context Clock** section of the device web UI:
- **Label** — short name shown on screen, e.g. `NYC`, `Tokyo`, `London` (max 8 characters)
- **Timezone** — picked from the same list as the primary timezone

Leave the label empty to disable it.

---

## 9. Reminders

Both reminders appear as a full-screen overlay on any page and wake the display if it is dimmed.

**Eye break (20-20-20 rule)** shows “Look 6m away” by default. Auto-close is on by default.

**Movement reminder** shows “Time to stretch” by default. Auto-close is off by default.

In the web UI’s **Reminders** section, edit each message, set its interval from 5 to 120 minutes, and choose whether it closes automatically after 20 seconds. Tap the screen to close either reminder early.

---

## 10. Optional: Arduino IDE (single-file version)

If you prefer Arduino IDE over PlatformIO, use `desk_buddy_github.cpp`. Rename it to a `.ino` file, install the required libraries, and configure `User_Setup.h` for TFT_eSPI.

Required libraries (via Library Manager):
- `TFT_eSPI`
- `ArduinoJson`
- `XPT2046_Touchscreen`

> The Arduino IDE version is a standalone snapshot and does not include all features from the main PlatformIO build (no OTA, no context clock, no reminders).

---

## Troubleshooting

### Display is black or white after flashing

This should not happen with the PlatformIO build. `LGFX_config.hpp` is preconfigured for the ESP32-2432S028. If you modified the display config, double-check the panel and bus settings.

### USB upload fails

- Make sure the board is connected over USB (not a charge-only cable)
- Try holding the **BOOT** button on the board while the upload starts
- Check that the correct port is selected: `pio device list`

### OTA flash fails

- Check the device IP in the configurator settings matches the actual device IP (shown on the Status page)
- Make sure the device is on the same network as your computer
- Make sure you have compiled before trying to Flash OTA — the button sends the last built `firmware.bin`

### WiFi does not connect

- Check your SSID and password in `deskbuddy.ini` on the SD card, or in `secrets.h` if you use compiled settings
- Make sure the network is 2.4 GHz (the ESP32 does not support 5 GHz)
- Reboot after editing `deskbuddy.ini`. Rebuild and reflash after editing `secrets.h`

### Time or weather is wrong

- The timezone is set via the device web UI, not hardcoded
- Weather uses the latitude/longitude from the device web UI — update them if needed
- Make sure the device has internet access

### Touch position is offset

- Do not change `ts.setRotation(2)` in the source. This value is calibrated for the ESP32-2432S028 and must stay at 2.

### I changed `secrets.h` but the device still uses the old values

A valid `deskbuddy.ini` takes precedence over `secrets.h` for WiFi credentials. Changes to `secrets.h` require a rebuild and reflash (USB or OTA).
