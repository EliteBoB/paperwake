# Changelog

All notable changes to this project are documented in this file.

## [1.0.5] — In development

### Timezones
- Select a region and city on the device or search in the portal, with IANA rules for automatic time changes.
- Skipped alarm times ring at the first valid time; repeated times ring only at the first occurrence. Snooze uses elapsed time.
- Retains the existing RTC timebase for migration and offline operation; fixed offsets remain available.
- IANA 2026f data covers 2020–2100; update the firmware when rules change.

## [1.0.4] — In development

### Display and settings
- Two-column Light and System menus; RTC moved to System and the Power tab was removed.
- Color presets are available on the device, and a 12- or 24-hour clock can be selected on the device or portal.

## [1.0.3] — In development

### Built-in sounds
- Birds, Brook, Ocean and Rain play from the firmware without files on the microSD card.

## [0.4.4] — In development

### Lighting
- The manual nightlight has an independent color choice in the web portal
- Neutral white remains the default and is saved in backups

## [0.4.3] — In development

### Lighting
- Color presets for the wake-up light and frontlight, configurable in the web portal
- The wake-up light color gradually tints the existing sunrise progression
- Color choices are included in backups; RGB white tones are approximate
- The manual nightlight remains neutral white

## [0.4.2] — In development

### Web portal and settings
- Alarm names can be edited using a pencil icon
- Each alarm can save its own sound; renaming or deleting sounds updates the selections

## [0.4.1] — In development

### Web portal
- Light/dark theme with an option to follow the device theme
- Alert messages limited to 60 characters
- Custom alarm names included in backups
- Clearer settings controls with descriptions, named options and compact buttons

## [0.4.0] — In development

### Notice
- This release has not yet been tested on real hardware.
- Some changes were developed with AI assistance.

### mDNS
- Registered `paperwake.local` on WiFi
- Restart mDNS when switching WiFi networks
- Stop mDNS when entering suspension

### RTC DS3231
- New build flag: `-DENABLE_RTC`
- New setting on the System tab: "RTC" (On/Off)
- DS3231 via I2C (GPIO 21=SDA, GPIO 38=SCL, address 0x68)
- NTP synchronizes the RTC when WiFi is available
- RTC used as a fallback when WiFi/NTP is unavailable

### Building
- All 6 PlatformIO environments build successfully

### Fonts with Portuguese accents
- Regenerated all 14 fonts with the Latin-1 range (0x20–0xFF) via `tools/regenerate_fonts.py`
- Portuguese accents now render correctly on the e-paper display (á é ç Ã ã etc.)
- Updated Portuguese strings: "Ajustes", "Contínuo", "Estático", "Ligação", "Página", "Português", "Álbum", etc.
- The web portal retains UTF-8 (unaffected)
- ~100KB of additional flash used for fonts (vs 8.8MB freed in Phase 3.5)

### Multiple alarms
- Up to 8 alarms with weekdays (Sun–Sat bitmask)
- One-shot alarms (daysMask=0) automatically disable after triggering
- "Ring mode" setting: Continuous or Auto-off
- Automatic migration from the old NVS format
- Clock, countdown and light ramp use the next upcoming alarm

### Web admin portal
- Dashboard, alarm CRUD, settings, OTA and JSON backup/restore
- WiFi page (switch networks with automatic fallback)
- OTA (firmware update via browser)
- Responsive layout optimized for phones
- Sound upload, selection, renaming and deletion integrated in `/sounds`
- QR code on the upload screen opens `http://paperwake.local/sounds`
- Dashboard can play a selected sound and display a short message on the e-paper display

### Portuguese localization
- "Language" setting (English/Português), persisted in NVS
- All e-paper display strings translated

### Sounds on SD
- BuiltinSounds.h removed from the build (~8.8MB flash freed)
- 4 ambient sounds now in /sounds/_builtin_*.pcm on the microSD card
- FallbackTone.h retained (~600KB, always available)

## [0.3.x] — Earlier history
- Clock with NTP + AP fallback
- Single alarm with button-based editing
- Sound via SD (upload portal)
- Wake-up light + night light + frontlight
- Wake-up subtitles in English only
- ASCII fonts 0x20–0x5A (no accents)
