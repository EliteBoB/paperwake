#pragma once

#include <time.h>
#include <WString.h>

// Connects to WiFi and starts SNTP. Waits for time only if no RTC time is available.
void beginWifiAndTime();

// Reconnects WiFi if disconnected and re-syncs SNTP. Cheap to call
// often; only does work when needed. Call periodically from loop().
void maintainWifiAndTime();

// Starts or refreshes NTP synchronization.
void syncTime();

bool isTimeSynced();
bool isRtcTimebaseValid();

// Persists WiFi credentials to NVS so future boots (and the normal
// reconnect logic in connectWifi()) use them instead of the
// compiled-in secrets.h defaults. Called by WifiSetup.cpp once a
// manually-entered network connects successfully.
void saveWifiCredentials(const String &ssid, const String &password);

// Live WiFi radio state (WiFi.status() == WL_CONNECTED), independent
// of isTimeSynced() — the clock keeps trusting its last-known time
// while disconnected (see maintainWifiAndTime()), so this is the
// signal EpaperDisplay.cpp uses to show/hide the "no wifi" icon.
bool isWifiConnected();

// Returns the current local time using UTC and the selected timezone.
bool getCurrentTime(struct tm &outTime);
time_t getCurrentUtc();

// Initializes the optional DS3231 RTC.
// Called from setup() after SettingsMenu is ready.
void initRtc();

