#pragma once

#include <Arduino.h>

// Web admin portal — the device's complete HTTP surface.
// Serves, over the existing home-WiFi connection:
//   /               dashboard (status and on-device sound/message alert)
//   /alarms         multi-alarm CRUD (time, on/off, days-of-week)
//   /settings       the same values the physical Settings menu edits
//   /sounds         upload/manage/select SD-card sounds
//   /system         firmware version, OTA update, config export/import, restart
// Runs in the background whenever WiFi is up — not tied to a display
// mode — but is *suspended* while a mode needs port 80 for itself
// (WifiSetup's captive portal), and refuses dangerous operations while
// the device is busy (alarm ringing).

void initWebAdmin();   // registers all handlers once; begin() is deferred to loop()
void handleWebAdmin(); // call every loop() iteration; no-op when suspended/disconnected

// Port 80 is exclusive: hand it over before entering a mode with its
// own server (UPLOAD / WIFI_SETUP), take it back when leaving.
void webAdminSuspend();
void webAdminResume();

// True while the device shouldn't accept dangerous operations
// (currently only RINGING).
void webAdminSetBusy(bool busy);

// "http://<ip>/" while WiFi is connected and the portal is running,
// "" otherwise — for a future status-line/icon on the clock face.
String getWebAdminUrl();

// Render a page within the shared admin layout.
String webAdminPage(const String &title, const String &body);

// A submitted dashboard alert is consumed by main.cpp on its next loop.
bool takeWebAlertRequest(String &sound, String &message);
bool webAdminIsBusy();
