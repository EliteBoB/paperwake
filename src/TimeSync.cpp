#include "TimeSync.h"

#include <Preferences.h>
#include <WiFi.h>
#include <atomic>
#include <esp_sntp.h>
#include <sys/time.h>
#include "SettingsMenu.h"
#include "TimeZone.h"
#include "secrets.h"
#include "Rtc.h"

namespace {

constexpr const char *kNtpServer = "pool.ntp.org";

// Same NVS namespace SettingsMenu.cpp already uses for its own keys —
// no collision (distinct key names), just shared storage.
Preferences prefs;

constexpr unsigned long kWifiConnectTimeoutMs = 15000;
constexpr unsigned long kResyncIntervalMs = 60UL * 60UL * 1000UL; // 1 hour

// Retry cadence once a drop is detected mid-run — deliberately shorter/
// less aggressive than the initial boot connect: kWifiRetryTimeoutMs
// keeps each blocking retry attempt brief, and kWifiRetryIntervalMs
// stops loop() from re-attempting (and re-blocking) every single tick
// while the network stays down.
constexpr unsigned long kWifiRetryTimeoutMs = 5000;
constexpr unsigned long kWifiRetryIntervalMs = 60UL * 1000UL;

bool timeSynced = false;
bool clockValid = false;
int rtcOffsetSeconds = 0;
bool rtcBaseValid = false;
std::atomic<bool> ntpUpdatePending{false};
bool syncStarted = false;
unsigned long lastResyncMillis = 0;
// Underflows on purpose so the very first retry after boot isn't
// delayed by kWifiRetryIntervalMs.
unsigned long lastWifiRetryMillis = 0 - kWifiRetryIntervalMs;
// Only used to log the disconnect/reconnect edges once, instead of
// spamming every retry attempt.
bool wasConnected = true;

void onNtpSync(struct timeval *) {
  ntpUpdatePending.store(true);
}

void processNtpUpdate() {
  if (!ntpUpdatePending.exchange(false)) return;
  timeSynced = true;
  clockValid = true;
  if (rtcBaseValid && isRtcPresent() && !writeRtcEpoch(rtcOffsetSeconds, time(nullptr))) {
    Serial.println("[RTC] Failed to save synchronized time");
  }
  Serial.println("[TimeSync] Time synced");
}

bool connectWifi(unsigned long timeoutMs) {
  if (WiFi.status() == WL_CONNECTED) return true;

  // Credentials saved via the "Connect to wifi" portal (WifiSetup.cpp)
  // take priority once they exist — secrets.h is only the fallback for
  // a fresh flash that's never been provisioned through the portal.
  String ssid = prefs.getString("wifiSsid", WIFI_SSID);
  String password = prefs.getString("wifiPass", WIFI_PASSWORD);

  WiFi.mode(WIFI_STA);
  // Clears any lingering state from a previous attempt (this boot's or
  // a prior retry's) before starting a fresh one — a well-known
  // mitigation for the ESP32 WiFi driver's intermittent connect
  // failures (measured live: ~40-50% of boots failed to connect within
  // kWifiConnectTimeoutMs, with no other distinguishing factor in the
  // log between a boot that succeeded and one that didn't).
  WiFi.disconnect(true);
  delay(100);
  WiFi.begin(ssid.c_str(), password.c_str());

  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < timeoutMs) {
    delay(250);
  }
  return WiFi.status() == WL_CONNECTED;
}

} // namespace

void syncTime() {
  sntp_set_time_sync_notification_cb(onNtpSync);
  configTime(0, 0, kNtpServer);
  syncStarted = true;
  lastResyncMillis = millis();
  if (!clockValid) {
    unsigned long start = millis();
    while (!ntpUpdatePending.load() && millis() - start < kWifiConnectTimeoutMs) delay(50);
    processNtpUpdate();
    if (!timeSynced) Serial.println("[TimeSync] Time sync pending");
  }
}

void beginWifiAndTime() {
  prefs.begin("paperwake", false);
  if (setenv("TZ", "UTC0", 1) != 0) {
    Serial.println("[TimeSync] Failed to configure UTC");
    return;
  }
  tzset();
  // Keep the RTC on its original fixed-offset timebase. This permits
  // migration without rewriting the RTC or needing network access.
  if (!prefs.isKey("rtcBaseOffset")) {
    int8_t oldOffset = getUtcOffsetHours();
    if (prefs.putChar("rtcBaseOffset", oldOffset) != sizeof(oldOffset)) {
      Serial.println("[RTC] Failed to save RTC timebase; offline RTC unavailable");
    }
  }
  rtcBaseValid = prefs.isKey("rtcBaseOffset");
  rtcOffsetSeconds = prefs.getChar("rtcBaseOffset", 0) * 3600;
  time_t rtcUtc;
  if (rtcBaseValid && isRtcPresent() && readRtcEpoch(rtcOffsetSeconds, rtcUtc)) {
    timeval tv = {rtcUtc, 0};
    settimeofday(&tv, nullptr);
    clockValid = true;
  } else if (isRtcPresent()) {
    Serial.println("[RTC] Invalid or unavailable RTC date/time");
  }
  if (!connectWifi(kWifiConnectTimeoutMs)) {
    Serial.println("[TimeSync] WiFi connect failed, will keep retrying");
    return;
  }
  Serial.println("[TimeSync] WiFi connected, syncing time...");
  syncTime();
}

void maintainWifiAndTime() {
  processNtpUpdate();
  if (WiFi.status() != WL_CONNECTED) {
    // Deliberately NOT clearing timeSynced here: the ESP32's system
    // clock keeps ticking on its own hardware timer once set, WiFi/NTP
    // only corrects drift periodically. So a dropped connection no
    // longer freezes the clock face or blocks alarm checks (loop()
    // bails out early whenever getCurrentTime() fails) — it just runs
    // on the last-known time until the next successful resync.
    if (wasConnected) {
      Serial.println("[TimeSync] WiFi lost, keeping last-known time");
      wasConnected = false;
    }
    if (millis() - lastWifiRetryMillis < kWifiRetryIntervalMs) return;
    lastWifiRetryMillis = millis();
    if (!connectWifi(kWifiRetryTimeoutMs)) {
      Serial.println("[TimeSync] WiFi reconnect attempt failed, will retry");
      return;
    }
    Serial.println("[TimeSync] WiFi reconnected");
    wasConnected = true;
  }

  if (!syncStarted || millis() - lastResyncMillis >= (timeSynced ? kResyncIntervalMs : kWifiRetryIntervalMs)) {
    syncTime();
  }
}

bool isTimeSynced() { return timeSynced; }
bool isRtcTimebaseValid() { return rtcBaseValid; }

bool isWifiConnected() { return WiFi.status() == WL_CONNECTED; }

void saveWifiCredentials(const String &ssid, const String &password) {
  prefs.putString("wifiSsid", ssid);
  prefs.putString("wifiPass", password);
}

bool getCurrentTime(struct tm &outTime) {
  return clockValid && localTimeFromUtc(time(nullptr), outTime);
}

time_t getCurrentUtc() { return time(nullptr); }
