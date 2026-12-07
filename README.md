<div align="center">

<img src="docs/device.jpg" width="340" alt="DeskBuddy ESP32 desk dashboard in a 3D printed stand">

# DeskBuddy

A compact ESP32 desk companion with a touchscreen display, live weather, Home Assistant integration, habit tracking, a focus timer, and a browser-based configurator. Built for the **ESP32-2432S028** ("Cheap Yellow Display").

A CYD firmware fork of [RolfKoenders/Deskbuddy](https://github.com/RolfKoenders/Deskbuddy).

[Fork enhancements](#what-this-fork-adds) · [Features](#features) · [Getting started](#getting-started) · [Device web UI](#device-web-ui) · [Hardware](#hardware) · [Credits](#credits)

</div>

## What this fork adds

- **Bluetooth audio.** Pair a speaker, reconnect from the touchscreen, and play a test tone from **Info**. Focus and Pomodoro timers can play a Bluetooth chime.
- **SD music.** Browse folders by swiping the **Audio** list. The touchscreen has play, pause, stop, skip, back, and saved volume controls. WAV playback is available in audio builds, and the MP3 builds add mono and stereo MP3 playback. Local tracks advance within the current folder. Add **Current track** to Home for the title and playback status, or tap the widget to open Audio.
- **WAV equalizer.** The no-Home-Assistant WAV build has a dedicated LCD **EQ** tab with a live response graph, five adjustable bands, and manual attenuation. Presets **A** and **B** save automatically. **Flat** bypasses the filters and attenuation for playback comparisons.
- **Experimental internet radio.** Save a direct HTTP MP3 stream URL on the first line of an `.ird` file and select it from **Audio**. The radio build shares the SD MP3 decoder and audio buffers. Simultaneous Wi-Fi and Bluetooth playback can still stutter or stop on the original CYD.
- **SD setup and maintenance.** Load Wi-Fi settings from `deskbuddy.ini`, manage SD files from the device web UI, or install a firmware `.bin` from the touchscreen with Wi-Fi off. The web UI reports free heap for troubleshooting.
- **Wi-Fi profiles.** Supported builds read up to five named profiles from `deskbuddy.ini`. Choose a network under **Info → Wi-Fi profiles** on the LCD. DeskBuddy remembers the selection across restarts.
- **Dashboard and display.** Put the latest Quick Note on Home, see hourly rain probability and U.S. NWS alerts, edit reminder messages, and optionally dismiss them after 20 seconds. The CYD light sensor can dim the display, and the screen can rotate 180° for USB-down mounting.

PlatformIO builds let you leave out Home Assistant, Habits, weather, notes, and audio as needed. The [build table](SETUP_GUIDE.md#optional-features-at-build-time) lists the available combinations, including a Wi-Fi core affinity test build and the separate radio build.

## Features

### Pages

| Page | What it shows |
|------|---------------|
| **Home** | Clock, week number, context clock, sunrise/sunset, and 4 configurable widgets |
| **Weather** | Temperature range, rain, wind, UV index, KP index, sun event |
| **Habits** | Daily habit tracker with 6 habits, streaks, and tap-to-check |
| **Home Assistant** | Live values from up to 4 HA sensor entities |
| **Notes** | Sticky note pushed via REST API from any device on your network |
| **Audio** | SD folders, playback controls, volume, and `.ird` stations in the radio build |
| **EQ** | Live response graph, per-band frequency, Q and gain, attenuation, and two presets in the no-Home-Assistant WAV build |
| **Info** | Device IP, Wi-Fi signal, uptime, SD firmware selection, and Bluetooth status |

### Home widgets

Choose any 4 of these to show on your home screen:

| Widget | Description |
|--------|-------------|
| Week number | Current ISO week |
| Focus timer | Configurable countdown with presets |
| Outdoor temp | Current temperature + daily range |
| Rain | Forecast precipitation amount and chance for the current hour |
| Wind | Speed and compass direction |
| UV index | Low / Moderate / High / Very High / Extreme |
| KP index | Geomagnetic activity level |
| Sun event | Next sunrise or sunset, auto-switching |
| Hydration | Water intake counter, resets at midnight |
| Quick Note | Preview of the newest uncleared quick note. Tap to open Notes. |
| Current track | Name and playback status of the current SD track. Tap to open Audio. |
| Habits | Mini habit completion summary |
| HA Sensors 1–4 | Any Home Assistant sensor value with unit |

### Weather sources

| Data | Source |
|---|---|
| Forecast and hourly precipitation chance | [Open-Meteo Forecast API](https://open-meteo.com/en/docs) |
| U.S. watches, warnings, and advisories | [National Weather Service Alerts API](https://www.weather.gov/documentation/services-web-alerts) |
| Sunrise and sunset | [Sunrise-Sunset API](https://sunrise-sunset.org/api) |
| Planetary Kp index | [NOAA Space Weather Prediction Center](https://services.swpc.noaa.gov/products/noaa-planetary-k-index.json) |

Open **Weather → Alerts** on the touchscreen to see active NWS alerts for the configured location. A new Severe or Extreme alert wakes the LCD and opens a popup. A connected Bluetooth speaker can play a chime.

DeskBuddy checks NWS at boot before Bluetooth starts and retries about every two minutes while playback is idle and enough HTTPS memory is available. On the original CYD, low heap can delay alerts and leave sunrise or sunset times blank. NOAA's current Kp feed also uses a format that this build's parser cannot read. [NOAA Kp feed](https://services.swpc.noaa.gov/products/noaa-planetary-k-index.json)

### Themes

**Backgrounds:** Slate · Deep · Nordic · Forest · Coffee · Soft · Midnight · Graphite · Garnet · Ochre

**Accents:** Standard · Cyan · Ice · White · Mint · Green · Blue · Purple · Pink · Orange · Amber · Red

All theme changes apply instantly via the browser UI, no reflashing needed.

### More

- **Context clock** shows a second timezone on the clock card with a separate row for the date.
- **Eye break and movement reminders** use editable messages with a configurable interval and optional auto-close after 20 seconds.
- **Auto-dimming**: sleep modes with touch-to-wake, configurable dim and off intervals
- **Display**: optional light-sensor dimming with a live reading and adjustable threshold, plus a 180° rotation for USB-down mounting
- **NTP time sync**: timezone selection (UTC to UTC+12) with DST support for Europe, US, AU and more
- **Metric / imperial**: switch units and date format without reflashing
- **Nickname**: per-device label shown in the browser title bar
- **OTA updates**: flash new firmware over WiFi from the browser, no USB cable needed after the initial setup

---

## Getting started

See [SETUP_GUIDE.md](SETUP_GUIDE.md) for the full walkthrough. Quick version:

```bash
# 1. Clone
git clone https://github.com/rhenry74/Deskbuddy.git
cd Deskbuddy

# 2. Create your secrets file
cp include/secrets.h.example include/secrets.h
# Edit secrets.h for location defaults and optional fallback WiFi

# 3. Flash over USB
pio run --target upload

# 4. Open the device web UI
# Check serial monitor for the IP, then open it in a browser
```

For WiFi settings you can change without reflashing, put [`deskbuddy.ini` on the SD card](SETUP_GUIDE.md#wifi-from-the-sd-card).

The latest packaged build, [`DB-NoHA-Habits-Wx-WAV.bin`](sd/DB-NoHA-Habits-Wx-WAV.bin), includes Habits, weather, Wi-Fi profiles, and Bluetooth WAV playback with the LCD EQ. The other prebuilt profiles in [`sd/`](sd/) are from an earlier build. The [`music/` folder](sd/music/) contains a WAV tone, a matching MP3, and a Radio Paradise station file.

Copy the firmware and music you want to a FAT32 microSD card. To configure Wi-Fi, copy the bundled `deskbuddy.ini` to the card root and enter your network details in the copy on the card. Use **Info → SD Flash** to select a firmware image on a CYD already running this fork. [Download `deskbuddy.ini`](sd/deskbuddy.ini)

Or use the **Python configurator** (`python configurator.py`) for a browser-based build, flash, and OTA tool. After the initial USB flash, future updates can be pushed wirelessly.

<div align="center">
<img src="docs/configurator_features.png" width="700" alt="Configurator: Features tab">
<img src="docs/configurator_settings.png" width="700" alt="Configurator: Settings tab">
</div>

---

## Flashing

| Method | When to use |
|--------|-------------|
| `pio run --target upload` (USB) | Initial setup, or after changing `secrets.h` |
| Configurator "Flash via USB" (USB) | Same as above, with a browser UI |
| Configurator "Flash OTA" (WiFi) | After initial setup, no USB cable needed |
| **Info → SD Flash** (microSD) | Install a firmware `.bin` from the SD card, including when Wi-Fi is off |

You can also upload a `.bin` manually at `http://<device-ip>/update`.

---

## Device web UI

Open the device's IP address in any browser to change settings live. No reflash required:

- Widget layout (drag and drop which 4 widgets appear on the home screen)
- Theme: background, accent color, text color
- Context clock: second timezone and short label
- Location name, latitude, longitude
- Timezone, units, date format
- Focus timer presets
- Eye break and movement reminder intervals
- Buddy nickname
- Sleep / dim behavior
- Home Assistant connection and sensor entity IDs

<div align="center">
<img src="docs/webui_widgets.png" width="700" alt="Device UI: widget customization and appearance">
</div>

---

## Sticky Notes API

Push a note to the device from anywhere on your network:

```bash
# Set a note
curl -X POST http://<device-ip>/api/note \
  -H "Content-Type: application/json" \
  -d '{"text": "Remember to water the plant"}'

# Clear the note
curl -X POST http://<device-ip>/api/note/clear

# Read the current note
curl http://<device-ip>/api/note
```

Works great with Home Assistant automations or a desktop shortcut.

---

## Home Assistant integration

In the device web UI, configure the HA base URL, bearer token, and up to 4 entity IDs. DeskBuddy polls those entities every 30 seconds over LAN and shows the current state and unit on dedicated home widgets and the HA page.

---

## Hardware

| Part | Link |
|------|------|
| ESP32-2432S028 (2.8" CYD) | [AliExpress](https://www.aliexpress.com/item/1005010525144441.html) |
| 3D printed case | [MakerWorld](https://makerworld.com/en/models/2725262-deskbuddy-your-personal-dashboard) |

---

## Credits

This CYD fork builds on [RolfKoenders/Deskbuddy](https://github.com/RolfKoenders/Deskbuddy), which grew out of [LextZip/Deskbuddy](https://github.com/LextZip/Deskbuddy). The upstream project added the LovyanGFX display driver, widget system, configurator, Home Assistant, habits, hydration, themes, OTA updates, context clock, and reminders.

---

## License

MIT
