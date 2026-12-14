# PaperWake

> **Warning:** This code has not yet been tested on real hardware. The features below were implemented and compile, but need physical validation.
>
> **Note on AI:** Some of the recent changes were developed with AI assistance. The original author maintained the architecture, UI and design decisions; AI was used to generate, debug and iterate code.

PaperWake is a simple, distraction-free E-ink alarm clock. No apps, no subscriptions, just a clock that wakes you up without distractions.

## Features

- **5.79" E-ink screen** - Pleasant for the eyes.
- **Physical controls** - Rotate the knob to change the alarm time. On the clock screen, tap the side button to enable the alarm or hold it to disable it; a tap dismisses a ringing alarm or exits settings.
- **Wake-up light** - Integrated in the base of the enclosure. Also doubles as a nightlight.
- **Custom wake-up sounds** - Select built-in wake-up sounds, or upload your own via WiFi.
- **Frontlight** - Illuminates just the screen in the dark. Stays on when adjusting settings or alarm time.
- **Customizable** - Adjust the settings (volume, snooze duration, alarm sound, brightness levels...) directly on the device. No app required.
- **Web admin portal** - Configure alarmes, settings, firmware (OTA), and backup remotely at `http://paperwake.local/`.
- **Multi-alarm with weekdays** - Up to 8 alarmes, each with custom dias da semana.
- **Portuguese language** - Full UI and wake-up subtitles in PT with accents.
- **3D-printed enclosure** - Designed with repairability in mind, without compromising on an elegant, timeless aesthetic. 
- **Open-source software** - Make it your own!

## Hardware

- **Display + MCU:** Elecrow CrowPanel ESP32-S3 5.79" B/W e-paper HMI Display (GDEY0579T93)
- **Audio:** MAX98357A I2S amplifier  + 3W speaker
- **Lighting:** WS2812B RGB LEDs
- **Inputs:** EC11 rotary encoder + NO-pushbuttons
- **Optional — RTC:** DS3231 module on I2C (GPIO 21=SDA, GPIO 38=SCL), detected automatically by the firmware

The print files for the enclosure can be found on my [Printables page](https://www.printables.com/model/1829351-paperwake-an-esp32-powered-e-ink-alarm-clock)

## Building

Requires [PlatformIO](https://platformio.org/).

```bash
cp include/secrets.h.example include/secrets.h
# fill in WIFI_SSID and WIFI_PASSWORD in include/secrets.h

pio run -e esp32-s3-devkitc-1 -t upload
```

See [WIRING.md](WIRING.md) for the full GPIO/pinout reference.

## New Features

### mDNS Access
On WiFi, the device registers as `paperwake.local`. Access the web admin at `http://paperwake.local/`. mDNS restarts on WiFi network switch and stops while the admin portal is suspended.

### Web Admin
- Sound upload, rename, delete, and scheduled-alarm sound selection are available at `http://paperwake.local/sounds`.
- Tone, Birds, Brook, Ocean, and Rain are built into the firmware and don't require audio files on the SD card.
- The home page can trigger a selected SD-card or built-in sound and display an optional message of up to 60 characters on the e-paper (wrapped to two lines). Snooze or the side button silences it.
- Each alarm can select its own sound from the available SD-card and built-in sounds. Use the pencil icon to edit an alarm name.
- Choose Follow device, Light, or Dark appearance from the theme control.
- Settings show descriptions and use named controls for language and on/off options.
- Choose preset colors on the device or web portal independently for the wake-up light, manual nightlight, and frontlight. Wake-up colors tint the existing sunrise ramp; RGB white tones are approximate, the nightlight defaults to neutral white, and selections are included in configuration backups.
- Choose 12-hour or 24-hour device time in System settings or the web portal. Alarm times remain stored in 24-hour format.
- Select a timezone by region and city in System settings, or search for it in the web portal. Named zones automatically follow daylight-saving changes; fixed UTC offsets remain available without DST.
- When clocks skip an alarm's scheduled time, it rings at the first valid time. During a repeated hour it rings only at the first occurrence. Snooze measures elapsed time.
- Firmware updates are available from **System → Firmware update** using a project `.bin` file. Keep the clock powered during an update.
- The admin pages use the Arduino `WebServer` already included with ESP32 rather than adding an asynchronous dashboard framework, keeping dependencies and firmware overhead low.

WiFi setup remains available from the device's System menu and as a boot fallback; holding the side button on the clock screen no longer opens it.

### RTC (DS3231)
The default firmware detects the DS3231 at startup and uses it when present; without the module, the clock continues using WiFi time. Connect DS3231 to I2C (GPIO 21=SDA, GPIO 38=SCL). NTP syncs the RTC when available.

On upgrade, the RTC retains its existing fixed-offset timebase rather than being rewritten. The saved offset is used to convert the RTC to UTC, so changing the display timezone does not alter the RTC reference and DST also works offline. Keep the saved settings when moving an existing RTC between devices.

### Timezone data
The firmware includes representative IANA `zone.tab` cities from tzdb 2026f, covering UTC years 2020–2100. Timezone laws can change: update the firmware when rules for your location change. To regenerate `include/TimeZoneData.h`, install a current Python `tzdata` package and run `python tools/generate_timezones.py`, then rebuild and flash.

## Session Changes (2026-09-02)

### mDNS Support
- `paperwake.local` is registered on WiFi connect
- mDNS restarts on WiFi network switch
- mDNS stops while the admin portal is suspended

### DS3231 RTC Support
- New build flag: `-DENABLE_RTC`
- RTC can be enabled or disabled in System settings.
- DS3231 via I2C (GPIO 21=SDA, GPIO 38=SCL, address 0x68)
- NTP syncs RTC when WiFi is available
- RTC used as fallback when WiFi/NTP is unavailable

### Files Added/Modified
- `src/Rtc.h`, `src/Rtc.cpp` — DS3231 driver
- `src/WebAdmin.cpp` — mDNS start/stop/restart
- `src/SettingsMenu.cpp` — RTC settings entry
- `src/SettingsMenu.h` — `getRtcEnabled()`
- `src/main.cpp` — RTC init, clock draw updates
- `src/EpaperDisplay.cpp`, `src/EpaperDisplay.h` — clock face rendering
- `src/TimeSync.cpp`, `src/TimeSync.h` — `initRtc()`, RTC fallback
- `platformio.ini` — RTC build configuration

### Build Verification
All 6 PlatformIO environments build successfully:
- `esp32-s3-devkitc-1`
- `settings-shifted`
- `led_strip_test`
- `rtc`

## Status

This is a personal project and still a work in progress... The first prototype is being tested and refined.

## Future improvements

- **Frontlight placement**: The current enclosure causes the frontlight to cast a shadow over part of the screen, making it difficult to read in the dark.
- **Breakout PCB**: Currently, all external components are wired to the development board's GPIO expander using pin headers. A future breakout PCB could integrate the amplifier and provide JST connectors for each external component.
- **Assembly**: Improve mounting system for the (recessed) physical buttons, which are currently challenging to assemble.

### Implemented

- **WiFi-independent time**: Now handled by the optional RTC module (Fase 6) — DS3231 provides time without WiFi; NTP corrects it when available.
- **Portuguese accents**: Fontes regeneradas com range Latin-1; acentos PT renderizam no e-paper.

## A note on AI

I used Claude quite extensively while developing the firmware for PaperWake. I designed the architecture, UI and overall functionality myself, but relied on AI for a lot of the actual code generation, debugging and iteration.

I’m sharing this because I think it’s useful context when looking at the code. I’m not a professional software developer, and AI made it possible for me to build a GUI and firmware that’s way beyond what I could have written from scratch.

## Credits

Original PaperWake project and firmware created by **bricoleering**.  
Upstream repo: https://github.com/bricoleering/paperwake
