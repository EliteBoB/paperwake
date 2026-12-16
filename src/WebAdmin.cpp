#include "WebAdmin.h"

#include <ESPmDNS.h>
#include <Update.h>
#include <WebServer.h>
#include <WiFi.h>
#include <Preferences.h>
#include <ArduinoJson.h>

#include "AlarmSettings.h"
#include "ConfigBackup.h"
#include "Light.h"
#include "SettingsMenu.h"
#include "Sound.h"
#include "SoundUpload.h"
#include "TimeSync.h"
#include "TimeZone.h"
#include "TimeZoneRules.h"
#include "Version.h"
#include "WebPortalStyle.h"
#include "WifiSetup.h"
#include "secrets.h"

namespace {

WebServer server(80);
bool handlersRegistered = false;
bool serverRunning = false;   // server.begin() succeeded and not suspended
bool suspended = false;       // UPLOAD / WIFI_SETUP own port 80 while active
bool deviceBusy = false;      // true while RINGING — dangerous ops refused
bool mdnsRunning = false;     // MDNS.begin("paperwake") succeeded
bool webAlertPending = false;
String webAlertSound;
String webAlertText;

// OTA/config-import upload state (same pattern as SoundUpload.cpp's
// uploadFile handling): handleClient() processes the entire upload in
// one blocking call, so these are only touched inside the upload
// callback chain.
bool otaActive = false;
bool otaOk = false;
String otaMessage;
bool importActive = false;
String importJson;
bool importResult = false;
String importSummary;

// ---- WiFi network switch (the /wifi page) ----
// The ESP32 has one radio: connecting to the new network necessarily
// drops the current one, so the portal goes offline during the
// attempt. The switch is therefore async: POST /wifi/connect kicks it
// off and answers immediately, and handleWebAdmin() drives the state
// machine on every loop() iteration. On success the new credentials
// are persisted; on timeout the old ones are re-applied (and were
// never overwritten), so the portal comes back on the previous network
// — worst case after maintainWifiAndTime()'s own retry kicks in.
enum class WifiSwitchState { Idle, Trying, Restoring };
WifiSwitchState wifiSwitchState = WifiSwitchState::Idle;
String wifiSwitchNewSsid, wifiSwitchNewPass;
String wifiSwitchOldSsid, wifiSwitchOldPass;
unsigned long wifiSwitchStartMs = 0;
constexpr unsigned long kWifiSwitchTimeoutMs = 30000;
constexpr unsigned long kWifiSwitchRestoreTimeoutMs = 30000;

// Same NVS namespace/keys TimeSync.cpp's saveWifiCredentials() uses —
// reading through here (with secrets.h as the fallback default)
// reflects exactly what the next connectWifi() would use.
Preferences wifiPrefs;

String savedWifiSsid() { return wifiPrefs.getString("wifiSsid", WIFI_SSID); }
String savedWifiPass() { return wifiPrefs.getString("wifiPass", WIFI_PASSWORD); }

const char *kDays[7] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};

String escapeHtml(const String &value) {
  String escaped;
  escaped.reserve(value.length());
  for (size_t i = 0; i < value.length(); i++) {
    switch (value[i]) {
      case '&': escaped += F("&amp;"); break;
      case '<': escaped += F("&lt;"); break;
      case '>': escaped += F("&gt;"); break;
      case '"': escaped += F("&quot;"); break;
      case '\'': escaped += F("&#39;"); break;
      default: escaped += value[i]; break;
    }
  }
  return escaped;
}

void appendSoundOptions(String &html, const String &selected) {
  for (int i = 0; i < getSoundChoiceCount(); i++) {
    String filename = getSoundChoiceFile(i);
    String label = filename.length() ? filename : String("Tone");
    html += "<option value='" + escapeHtml(filename) + "'";
    if (filename == selected) html += " selected";
    html += ">" + escapeHtml(label) + "</option>";
  }
}

String htmlPage(const String &title, const String &body) {
  String html = String("<!doctype html><html lang='en'><head><title>") + escapeHtml(title) + "</title>" +
                kWebPortalHead + "</head><body><div class='shell'><div class='brand'>PaperWake | Device admin</div>"
                "<div class='topbar'><nav aria-label='Main navigation'><a href='/'>Home</a><a href='/alarms'>Alarms</a>"
                "<a href='/settings'>Settings</a><a href='/sounds'>Sounds</a><a href='/wifi'>WiFi</a>"
                "<a href='/system'>System</a></nav><label class='theme-picker' for='theme-mode'>Theme"
                "<select id='theme-mode' aria-label='Color theme'><option value='system'>Follow device</option>"
                "<option value='light'>Light</option><option value='dark'>Dark</option></select></label></div>"
                "<main>" + body + "</main><script>"
                "(function(){var s=document.getElementById('theme-mode');if(!s)return;var m='system';"
                "try{var v=localStorage.getItem('paperwake-theme');if(v==='light'||v==='dark'||v==='system')m=v}catch(e){}"
                "s.value=m;document.documentElement.setAttribute('data-theme',m);"
                "s.addEventListener('change',function(){m=s.value;document.documentElement.setAttribute('data-theme',m);"
                "try{localStorage.setItem('paperwake-theme',m)}catch(e){}})})();"
                "</script></div></body></html>";
  return html;
}

const char *settingDescription(const char *label) {
  if (!strcmp(label, "Snooze duration")) return "How long the alarm pauses after Snooze before ringing resumes.";
  if (!strcmp(label, "Auto-off")) return "When Ring mode is Auto-off, stop ringing after this many minutes of actual ringing.";
  if (!strcmp(label, "Ring mode")) return "Auto-off stops after the Auto-off duration. Continuous keeps ringing until dismissed; Snooze still works.";
  if (!strcmp(label, "Volume")) return "Maximum playback volume for alarm sounds.";
  if (!strcmp(label, "Fade-in")) return "Time taken to ramp from silence to the selected volume when ringing starts or resumes.";
  if (!strcmp(label, "Wake-up")) return "Maximum brightness of the automatic light ramp before an alarm. Off disables the ramp.";
  if (!strcmp(label, "Duration")) return "How many minutes before an alarm the automatic light ramp begins.";
  if (!strcmp(label, "Nightlight")) return "Brightness used by the manual nightlight.";
  if (!strcmp(label, "Frontlight")) return "Brightness used by the manual frontlight.";
  if (!strcmp(label, "Timezone")) return "Your local UTC offset in whole hours; used to display local time.";
  if (!strcmp(label, "12/24 hour")) return "Choose 12-hour or 24-hour time on the device display.";
  if (!strcmp(label, "Frontlight mode")) return "Auto turns the frontlight off after its timer. Manual keeps it on until the next alarm is dismissed.";
  if (!strcmp(label, "Language")) return "Language used for the on-device settings menu.";
  if (!strcmp(label, "RTC")) return "Enable the optional DS3231 clock so time is available at startup without WiFi.";
  return "";
}

void appendSelectOption(String &html, int value, int selected, const char *label) {
  html += String("<option value='") + value + "'";
  if (value == selected) html += " selected";
  html += ">" + String(label) + "</option>";
}

void appendRadioOption(String &html, int value, int selected, const char *label) {
  html += String("<label class='radio-option'><input type='radio' name='value' value='") + value + "'";
  if (value == selected) html += " checked";
  html += ">" + String(label) + "</label>";
}

void appendLightColorForm(String &body, const char *segment, const char *label, int selected, int count,
                          const char *(*labelForPreset)(int), const char *(*swatchForPreset)(int)) {
  String selectId = String(segment) + "-color";
  const char *selectedSwatch = swatchForPreset(selected);

  body += String("<form class='stat light-color-form' method='POST' action='/light-color/set'>"
                 "<input type='hidden' name='segment' value='") +
          segment + "'><label for='" + selectId + "'>" + label + "</label><div class='light-color-control'>";
  body += String("<select id='") + selectId +
          "' name='preset' onchange=\"this.nextElementSibling.style.backgroundColor="
          "this.options[this.selectedIndex].dataset.swatch\">";
  for (int i = 0; i < count; i++) {
    const char *optionLabel = labelForPreset(i);
    const char *swatch = swatchForPreset(i);
    body += String("<option value='") + i + "' data-swatch='" + swatch + "'";
    if (i == selected) body += " selected";
    body += ">" + escapeHtml(String(optionLabel)) + "</option>";
  }
  body += String("</select><span class='light-color-swatch' aria-hidden='true' style='background-color:") +
          selectedSwatch + "'></span></div><button type='submit'>Save color</button></form>";
}

// ---------------- Dashboard ----------------

void handleDashboard() {
  String body = String("<section class='hero'><div class='brand'>PaperWake</div><h1>Good to see you.</h1>"
                       "<p>Control your clock and send a sound or message to its display.</p>"
                       "<span>Firmware v") + kFirmwareVersion + "</span></section>";
  body += "<section class='card'><h2>Clock status</h2><div class='grid'>";
  struct tm now = {};
  bool timeAvailable = getCurrentTime(now);
  if (timeAvailable) {
    char buf[24];
    snprintf(buf, sizeof(buf), "%02d:%02d:%02d", now.tm_hour, now.tm_min, now.tm_sec);
    body += String("<div class='stat'><small>Local time</small><strong>") + buf + "</strong></div>";
  } else {
    body += "<div class='stat'><small>Local time</small><strong class='warn'>Not synced</strong></div>";
  }
  body += String("<div class='stat'><small>WiFi</small><strong>") +
          (isWifiConnected() ? "Connected" : "Disconnected") + "</strong></div>";

  AlarmTime next;
  int minutesUntil;
  if (timeAvailable && getNextAlarm(now, next, minutesUntil)) {
    char buf[64];
    snprintf(buf, sizeof(buf), "%02d:%02d in %dh%02dm (%s)", next.hour, next.minute, minutesUntil / 60,
             minutesUntil % 60, next.enabled ? "on" : "off");
    body += String("<div class='stat'><small>Next alarm</small><strong>") + buf + "</strong></div>";
  } else {
    body += timeAvailable
        ? "<div class='stat'><small>Next alarm</small><strong>None enabled</strong></div>"
        : "<div class='stat'><small>Next alarm</small><strong>Time unavailable</strong></div>";
  }
  body += "</div></section>";
  body += "<section class='card'><h2>Send an alert</h2>"
          "<p>Play a sound on the clock. Press Snooze or the side button to silence it.</p>"
          "<form method='POST' action='/alert'>"
          "<label for='sound'>Sound</label><select id='sound' name='sound'";
  if (webAdminIsBusy()) {
    body += " disabled><option>Unavailable during an active alert</option>";
  } else {
    refreshSoundChoices();
    body += ">";
    appendSoundOptions(body, getSelectedSoundFile());
  }
  body += "</select><label for='message'>Message <span class='muted'>(optional)</span></label>"
          "<textarea id='message' name='message' maxlength='60' "
          "placeholder='Up to 60 characters; shown on two lines'></textarea>"
          "<button type='submit'";
  if (webAdminIsBusy()) body += " disabled";
  body += ">Play on device</button></form></section>";
  server.send(200, "text/html", htmlPage("PaperWake", body));
}

bool soundChoiceExists(const String &filename) {
  refreshSoundChoices();
  for (int i = 0; i < getSoundChoiceCount(); i++) {
    if (getSoundChoiceFile(i) == filename) return true;
  }
  return false;
}

void handleAlert() {
  if (webAdminIsBusy()) {
    server.send(409, "text/html", htmlPage("PaperWake alert",
        "<section class='card'><h2 class='warn'>Clock is busy</h2>"
        "<p>Finish the current alert before sending another one.</p><a href='/'>Back to home</a></section>"));
    return;
  }
  struct tm currentTime = {};
  if (!getCurrentTime(currentTime)) {
    server.send(503, "text/html", htmlPage("PaperWake alert",
        "<section class='card'><h2 class='warn'>Clock time is not ready</h2>"
        "<p>Wait for the clock to synchronize, then send the alert again.</p>"
        "<a href='/'>Back to home</a></section>"));
    return;
  }
  String sound = server.arg("sound");
  if (!soundChoiceExists(sound)) {
    server.send(400, "text/html", htmlPage("PaperWake alert",
        "<section class='card'><h2 class='warn'>Sound unavailable</h2>"
        "<p>Choose an available sound and try again.</p><a href='/'>Back to home</a></section>"));
    return;
  }
  String message = server.arg("message");
  if (message.length() > 60) message.remove(60);
  String displayMessage;
  for (size_t i = 0; i < message.length(); i++) {
    uint8_t c = static_cast<uint8_t>(message[i]);
    if (c == '\n' || c == '\r') {
      displayMessage += ' ';
    } else if (c >= 32 && c <= 126) {
      displayMessage += static_cast<char>(c);
    } else if ((c == 0xC2 || c == 0xC3) && i + 1 < message.length()) {
      uint8_t next = static_cast<uint8_t>(message[i + 1]);
      if ((next & 0xC0) == 0x80) {
        uint8_t latin1 = static_cast<uint8_t>(((c & 0x1F) << 6) | (next & 0x3F));
        if (latin1 >= 0xA0) displayMessage += static_cast<char>(latin1);
        i++;
      }
    }
  }
  webAlertSound = sound;
  webAlertText = displayMessage;
  webAlertPending = true;
  server.send(200, "text/html", htmlPage("PaperWake alert",
      "<section class='card'><h2>Alert sent</h2><p>The clock is playing your selected sound now.</p>"
      "<a href='/'>Return to home</a></section>"));
}

// ---------------- Alarms ----------------

// Shared alarm-card renderer: each form keeps its fields easy to use
// on narrow screens without horizontal table scrolling.
void appendAlarmRows(String &html, int from, int to) {
  html += "<div class='grid'>";
  for (int i = from; i < to && i < getAlarmCount(); i++) {
    AlarmTime a = getAlarmAt(i);
    String alarmName = getAlarmName(i);
    String selectedSound = hasAlarmSound(i) ? getAlarmSound(i) : getSelectedSoundFile();
    html += String("<section class='stat'><h3 class='alarm-heading'><span class='alarm-name' title='") +
            escapeHtml(alarmName) + "'>" + escapeHtml(alarmName) +
            "</span><button class='icon-button' type='button' aria-label='Edit alarm name' "
            "aria-expanded='false' aria-controls='alarm-rename-" +
            i + "' onclick=\"var f=document.getElementById('alarm-rename-" + i +
            "');var o=f.hidden;f.hidden=!o;this.setAttribute('aria-expanded',o?'true':'false');"
            "if(o)f.querySelector('input[name=name]').focus()\">&#9998;</button></h3>"
            "<form method='POST' action='/alarm/save'>"
            "<input type='hidden' name='id' value='" + i + "'>"
            "<label>Time</label><div class='actions'>"
            "<input aria-label='Hour' type='number' name='hour' min='0' max='23' value='" + a.hour +
            "' style='width:88px'><input aria-label='Minute' type='number' name='minute' min='0' max='59' value='" +
            a.minute + "' style='width:88px'></div>"
            "<label class='check-label'><input type='checkbox' name='enabled' value='1'";
    if (a.enabled) html += " checked";
    html += ">Enabled</label><label>Repeat</label><div class='actions'>";
    for (int d = 0; d < 7; d++) {
      html += String("<label class='check-label'><input type='checkbox' name='d") + d + "' value='1'";
      if (a.daysMask & (1 << d)) html += " checked";
      html += ">" + String(kDays[d]) + "</label>";
    }
    html += "</div><label for='alarm-sound-" + String(i) + "'>Sound</label><select id='alarm-sound-" + String(i) +
            "' name='sound'>";
    appendSoundOptions(html, selectedSound);
    html += "</select><button type='submit'>Save alarm</button></form>";
    html += String("<form id='alarm-rename-") + i + "' class='alarm-rename' method='POST' action='/alarm/rename' hidden>"
            "<input type='hidden' name='id' value='" + i + "'><label for='alarm-name-" + i +
            "'>Alarm name</label><div class='setting-control'><input id='alarm-name-" + i +
            "' type='text' name='name' maxlength='20' required value='" + escapeHtml(alarmName) +
            "'><button type='submit'>Rename</button></div></form>";
    if (i > 0) {
      html += String("<form method='POST' action='/alarm/delete'><input type='hidden' name='id' value='") + i +
              "'><button class='danger' type='submit'>Delete alarm</button></form>";
    }
    html += "</section>";
  }
  html += "</div>";
}

void handleAlarms() {
  String body = "<section class='card'><h1>Alarms</h1><p>Set times, active days, and enable each alarm.</p>";
  refreshSoundChoices();
  appendAlarmRows(body, 0, getAlarmCount());
  if (getAlarmCount() < kMaxAlarms) {
    body += "<form method='POST' action='/alarm/add'><button type='submit'>Add alarm</button></form>";
  } else {
    body += "<p>(maximum of 8 alarms reached)</p>";
  }
  body += "</section>";
  server.send(200, "text/html", htmlPage("PaperWake alarms", body));
}

void handleAlarmAdd() {
  addAlarm();
  server.sendHeader("Location", "/alarms");
  server.send(303);
}

void handleAlarmDelete() {
  int id = server.arg("id").toInt();
  removeAlarm(id);
  server.sendHeader("Location", "/alarms");
  server.send(303);
}

void handleAlarmRename() {
  String idValue = server.arg("id");
  bool validId = idValue.length() > 0;
  for (size_t i = 0; i < idValue.length(); i++) {
    if (!isDigit(idValue[i])) validId = false;
  }
  int id = idValue.toInt();
  if (!validId || !setAlarmName(id, server.arg("name"))) {
    server.send(400, "text/html", htmlPage("PaperWake alarms",
        "<section class='card'><h2 class='warn'>Invalid alarm name</h2>"
        "<p>Enter a name of 1 to 20 characters.</p><a href='/alarms'>Back to alarms</a></section>"));
    return;
  }
  server.sendHeader("Location", "/alarms");
  server.send(303);
}

void handleAlarmSave() {
  int id = server.arg("id").toInt();
  String sound = server.arg("sound");
  if (id < 0 || id >= getAlarmCount() || !soundChoiceExists(sound)) {
    server.send(400, "text/html", htmlPage("PaperWake alarms",
        "<section class='card'><h2 class='warn'>Alarm could not be saved</h2>"
        "<p>Choose an available sound and try again.</p><a href='/alarms'>Back to alarms</a></section>"));
    return;
  }
  AlarmTime a;
  a.hour = server.arg("hour").toInt();
  a.minute = server.arg("minute").toInt();
  a.enabled = server.arg("enabled") == "1";
  a.daysMask = 0;
  for (int d = 0; d < 7; d++) {
    if (server.arg("d" + String(d)) == "1") a.daysMask |= (1 << d);
  }
  setAlarmAt(id, a);
  setAlarmSound(id, sound);
  server.sendHeader("Location", "/alarms");
  server.send(303);
}

// ---------------- Settings ----------------

void handleSettings() {
  String body = "<section class='card mobile-stack'><h1>Settings</h1><p>These values match the on-device menu. "
                "Manage stored audio on the <a href='/sounds'>Sounds</a> page.</p><table>";
  int timeFormatIndex = -1;
  for (int i = 0; i < getSettingsItemCount(); ++i) {
    if (getSettingsItem(i).timeFormatStyle) timeFormatIndex = i;
  }
  for (int position = -1; position < getSettingsItemCount(); position++) {
    int i = position < 0 ? timeFormatIndex : position;
    if (i < 0 || (position >= 0 && i == timeFormatIndex)) continue;
    if (!isSettingsItemVisible(i)) continue;
    const SettingItem &item = getSettingsItem(i);
    if (item.type != SettingType::FunctionalInt) continue;
    String description = settingDescription(item.label);
    int value = getSettingValue(i);
    body += String("<tr><td><div class='setting-name'><span title='") + escapeHtml(description) + "'>" +
            item.label + "</span><details class='setting-info'><summary aria-label='About " + item.label +
            "' title='" + escapeHtml(description) + "'>i</summary><div class='setting-tip'>" +
            escapeHtml(description) + "</div></details></div></td><td>"
                    "<form class='setting-form' method='POST' action='/setting/set'>"
                    "<input type='hidden' name='index' value='" +
            i + "'><div class='setting-control'>";

    if (item.languageStyle) {
      body += "<select name='value' aria-label='Language'>";
      appendSelectOption(body, 0, value, "English");
      appendSelectOption(body, 1, value, "Português");
      body += "</select>";
    } else if (item.minValue == 0 && item.maxValue == 1) {
      const char *offLabel = "Off";
      const char *onLabel = "On";
      if (item.timeFormatStyle) {
        offLabel = "24 hour";
        onLabel = "12 hour";
      } else if (item.ringModeStyle) {
        offLabel = "Auto-off";
        onLabel = "Continuous";
      } else if (item.autoManualStyle) {
        offLabel = "Auto";
        onLabel = "Manual";
      }
      body += "<div class='setting-options'>";
      appendRadioOption(body, 0, value, offLabel);
      appendRadioOption(body, 1, value, onLabel);
      body += "</div>";
    } else {
      body += String("<input type='number' name='value' min='") + item.minValue + "' max='" + item.maxValue +
              "' step='" + item.step + "' value='" + value + "' aria-label='" + item.label + "'>";
      if (item.unit[0] != '\0') body += String("<span class='setting-unit'>") + item.unit + "</span>";
    }
    body += "<button type='submit'>Set</button></div></form></td></tr>";
    if (item.timeFormatStyle) {
      String selected = getTimeZoneIndex() < 0
          ? String("UTC") + (getUtcOffsetHours() >= 0 ? "+" : "") + getUtcOffsetHours()
          : String(zoneName(getTimeZoneIndex()));
      body += "<tr><td><div class='setting-name'>Timezone</div></td><td>"
              "<form class='setting-form' method='POST' action='/timezone/set'>"
              "<div class='setting-control'><input name='timezone' list='timezones' required "
              "aria-label='Search timezone' placeholder='Region/City' value='" + escapeHtml(selected) +
              "'><datalist id='timezones'>";
      for (int zone = 0; zone < zoneCount(); ++zone) {
        body += "<option value='" + escapeHtml(zoneName(zone)) + "'></option>";
      }
      for (int offset = -12; offset <= 12; ++offset) {
        body += String("<option value='UTC") + (offset >= 0 ? "+" : "") + offset + "'></option>";
      }
      body += "</datalist><button type='submit'>Set</button></div></form>";
      if (getTimeZoneIndex() < 0) {
        body += String("<small>Current fixed offset: UTC") + (getUtcOffsetHours() >= 0 ? "+" : "") +
                getUtcOffsetHours() + ". Choose a city for automatic DST.</small>";
      }
      body += "</td></tr>";
    }
  }
  body += "</table></section><section class='card'><h2>Light colors</h2>"
          "<p>Choose presets independently for the wake-up light, manual nightlight, and frontlight. "
          "The wake-up preset tints the existing sunrise ramp. RGB white tones are approximate.</p><div class='grid'>";
  appendLightColorForm(body, "wakeup", "Wake-up light", getWakeupLightColor(), getWakeupLightColorCount(),
                       getWakeupLightColorLabel, getWakeupLightColorSwatch);
  appendLightColorForm(body, "nightlight", "Manual nightlight", getNightlightColor(), getNightlightColorCount(),
                       getNightlightColorLabel, getNightlightColorSwatch);
  appendLightColorForm(body, "frontlight", "Frontlight", getFrontlightColor(), getFrontlightColorCount(),
                       getFrontlightColorLabel, getFrontlightColorSwatch);
  body += "</div></section>";
  server.send(200, "text/html", htmlPage("PaperWake settings", body));
}

void handleTimeZoneSet() {
  String name = server.arg("timezone");
  int index = findZone(name.c_str());
  int fixedOffset = 0;
  bool fixed = false;
  for (int offset = -12; offset <= 12; ++offset) {
    if (name == String("UTC") + (offset >= 0 ? "+" : "") + offset) {
      fixed = true;
      fixedOffset = offset;
      break;
    }
  }
  if (index < 0 && !fixed) {
    server.send(400, "text/plain", "Choose a timezone from the list.");
    return;
  }
  if (!(fixed ? setFixedTimeZone(fixedOffset) : setTimeZone(index))) {
    server.send(500, "text/plain", "Unable to save timezone.");
    return;
  }
  server.sendHeader("Location", "/settings");
  server.send(303);
}

void handleSettingSet() {
  int index = server.arg("index").toInt();
  int value = server.arg("value").toInt();
  if (setSettingValue(index, value)) {
    // Same side effects the physical menu's commit path triggers.
    invalidatePreloadedSound(); // in case Volume/Fade-in were it (stale preload parameters)
  }
  server.sendHeader("Location", "/settings");
  server.send(303);
}

void handleLightColorSet() {
  String segment = server.arg("segment");
  String rawPreset = server.arg("preset");
  bool numericPreset = rawPreset.length() > 0;
  for (size_t i = 0; i < rawPreset.length(); i++) {
    if (rawPreset[i] < '0' || rawPreset[i] > '9') numericPreset = false;
  }

  bool validRequest = false;
  bool saved = false;
  if (numericPreset) {
    int preset = rawPreset.toInt();
    if (segment == "wakeup" && preset >= 0 && preset < getWakeupLightColorCount()) {
      validRequest = true;
      saved = setWakeupLightColor(preset);
    } else if (segment == "nightlight" && preset >= 0 && preset < getNightlightColorCount()) {
      validRequest = true;
      saved = setNightlightColor(preset);
    } else if (segment == "frontlight" && preset >= 0 && preset < getFrontlightColorCount()) {
      validRequest = true;
      saved = setFrontlightColor(preset);
    }
  }
  if (!validRequest) {
    server.send(400, "text/plain", "Invalid light color preset.");
    return;
  }
  if (!saved) {
    server.send(500, "text/plain", "Unable to save light color preset.");
    return;
  }
  server.sendHeader("Location", "/settings");
  server.send(303);
}

// ---------------- System / OTA / backup ----------------

void handleSystem() {
  String body = String("<section class='card'><h1>System</h1><p>Installed firmware: <b>") +
                kFirmwareVersion + "</b></section>";

  body += "<section class='card'><h2>Firmware update</h2>"
          "<p>Upload a <code>firmware.bin</code> built for this device.</p>"
          "<form method='POST' action='/ota' enctype='multipart/form-data'>"
          "<label for='firmware'>Firmware file</label><input id='firmware' type='file' name='firmware' accept='.bin' required>"
          "<button type='submit'>Install update</button></form>"
          "<p class='warn'>Do not power off the clock while updating.</p></section>";

  body += "<section class='card'><h2>Configuration backup</h2>"
          "<p><a href='/config/export'>Download configuration</a> as JSON.</p>"
          "<form method='POST' action='/config/import' enctype='multipart/form-data'>"
          "<label for='config'>Restore a backup</label><input id='config' type='file' name='config' accept='.json' required>"
          "<button type='submit'>Restore configuration</button></form></section>";

  body += "<section class='card'><h2>Network</h2>"
          "<p>Connected to: <b>" + escapeHtml(WiFi.SSID()) + "</b></p>"
          "<a href='/wifi'>Switch WiFi network</a></section>";

  body += "<section class='card'><h2>Restart</h2>"
          "<form method='POST' action='/restart'><button type='submit'>Restart clock</button></form></section>";

  body += "<section class='card'><h2>Factory reset</h2>"
          "<form method='POST' action='/factory-reset' "
          "onsubmit=\"return confirm('Are you sure that you want to perform a factory reset?')\">"
          "<button class='danger' type='submit'>Factory reset</button></form></section>";

  server.send(200, "text/html", htmlPage("PaperWake system", body));
}

void handleOtaUpload() {
  HTTPUpload &upload = server.upload();
  if (upload.status == UPLOAD_FILE_START) {
    otaActive = true;
    otaOk = false;
    otaMessage = "";
    // The upload happens inside one blocking handleClient() call, so
    // deviceBusy can't change under us mid-transfer — checked once here.
    if (webAdminIsBusy()) {
      otaMessage = "Device is busy (alarm ringing)";
      otaActive = false;
      return;
    }
    if (!Update.begin(UPDATE_SIZE_UNKNOWN)) {
      otaMessage = "Not enough space: " + String(Update.errorString());
      otaActive = false;
    }
  } else if (otaActive && upload.status == UPLOAD_FILE_WRITE) {
    if (Update.write(upload.buf, upload.currentSize) != upload.currentSize) {
      otaMessage = "Write failed: " + String(Update.errorString());
      otaActive = false;
      Update.abort();
    }
  } else if (otaActive && upload.status == UPLOAD_FILE_END) {
    if (Update.end(true)) {
      otaOk = true;
      otaMessage = "Update complete, restarting...";
    } else {
      otaMessage = "Update failed: " + String(Update.errorString());
    }
    otaActive = false;
  } else if (upload.status == UPLOAD_FILE_ABORTED) {
    if (otaActive) Update.abort();
    otaActive = false;
    otaMessage = "Upload aborted";
  }
}

void handleOtaDone() {
  if (otaOk) {
    server.send(200, "text/html", htmlPage("PaperWake OTA", "<h3>" + otaMessage + "</h3>"));
    delay(1000); // let the response drain before the reset
    ESP.restart();
  } else {
    server.send(500, "text/html",
                htmlPage("PaperWake OTA", String("<h3 class='warn'>OTA failed</h3><p>") + otaMessage + "</p>"));
  }
}

void handleConfigExport() {
  server.sendHeader("Content-Disposition", "attachment; filename=paperwake-config.json");
  server.send(200, "application/json", exportConfigJson());
}

void handleConfigImportUpload() {
  HTTPUpload &upload = server.upload();
  if (upload.status == UPLOAD_FILE_START) {
    if (webAdminIsBusy()) {
      importActive = false;
      importResult = false;
      importSummary = "Clock is busy (an alert is active)";
      return;
    }
    importActive = true;
    importResult = false;
    importSummary = "";
    importJson = "";
  } else if (importActive && upload.status == UPLOAD_FILE_WRITE) {
    importJson.concat((const char *)upload.buf, upload.currentSize);
  } else if (importActive && upload.status == UPLOAD_FILE_END) {
    importResult = applyConfigJson(importJson, importSummary);
    importActive = false;
  } else if (upload.status == UPLOAD_FILE_ABORTED) {
    importActive = false;
    importSummary = "Upload aborted";
  }
}

void handleConfigImportDone() {
  int code = importResult ? 200 : 400;
  server.send(code, "text/html",
              htmlPage("PaperWake config", String("<h3>Restore ") + (importResult ? "ok" : "failed") + "</h3><p>" +
                                               importSummary + "</p><p><a href='/alarms'>Alarms</a> &middot; "
                                               "<a href='/settings'>Settings</a></p>"));
}

void handleRestart() {
  server.send(200, "text/html",
              htmlPage("PaperWake", "<h3>Restarting...</h3><p>The clock will be back in a few seconds.</p>"));
  delay(500);
  ESP.restart();
}

void handleFactoryReset() {
  Preferences resetPrefs;
  resetPrefs.begin("paperwake", false);
  bool cleared = resetPrefs.clear();
  resetPrefs.end();

  markFactoryResetPending();
  WiFi.disconnect(true);

  server.send(200, "text/html",
              htmlPage("PaperWake", "<h3>Factory reset complete</h3>"
                                    "<p>The clock is restarting into WiFi setup.</p>"));
  delay(500);
  if (!cleared) Serial.println("[WebAdmin] Factory reset NVS clear failed");
  ESP.restart();
}

void handleUploadPortalRedirect() {
  server.sendHeader("Location", "/sounds");
  server.send(302);
}

// ---------------- WiFi network switch ----------------

String wifiScanOptionsHtml() {
  // Synchronous scan (~2-3s while connected — the radio hops channels).
  // One-off per page load, acceptable; results feed a datalist so the
  // user can still type a hidden SSID by hand.
  String options;
  int n = WiFi.scanNetworks();
  for (int i = 0; i < n; i++) {
    String ssid = escapeHtml(WiFi.SSID(i));
    options += String("<option value='") + ssid + "'>";
  }
  WiFi.scanDelete();
  return options;
}

void handleWifiPage() {
  String currentSsid = escapeHtml(WiFi.SSID());
  String savedSsid = escapeHtml(savedWifiSsid());
  String body = "<section class='card'><h1>WiFi</h1><div class='grid'>"
                "<div class='stat'><small>Currently connected</small><strong>" + currentSsid + "</strong></div>"
                "<div class='stat'><small>Saved network</small><strong>" + savedSsid + "</strong></div></div></section>"
                "<section class='card'><h2>Switch network</h2>"
                "<p>The clock has a single WiFi radio: while it tries the new network, this portal goes offline. "
                "If the new network doesn't work, the clock automatically falls back to <b>" +
                savedSsid + "</b> within ~30 seconds and this portal comes back on the old address.</p>"
                "<form method='POST' action='/wifi/connect'>"
                "<label for='network'>Network</label><input id='network' list='nets' name='ssid' required><datalist id='nets'>" +
                wifiScanOptionsHtml() + "</datalist><br>"
                "<label for='password'>Password</label><input id='password' type='password' name='pass'>"
                "<button type='submit'>Connect</button></form></section>";
  server.send(200, "text/html", htmlPage("PaperWake wifi", body));
}

void handleWifiConnect() {
  if (wifiSwitchState != WifiSwitchState::Idle) {
    server.send(409, "text/html",
                htmlPage("PaperWake wifi", "<h3>Switch already in progress</h3>"
                                           "<p>Wait for the current attempt to finish (it falls back automatically).</p>"));
    return;
  }
  wifiSwitchNewSsid = server.arg("ssid");
  wifiSwitchNewPass = server.arg("pass");
  if (wifiSwitchNewSsid.length() == 0) {
    server.send(400, "text/html", htmlPage("PaperWake wifi", "<h3>Missing network name</h3>"));
    return;
  }
  wifiSwitchOldSsid = savedWifiSsid();
  wifiSwitchOldPass = savedWifiPass();
  wifiSwitchStartMs = millis();
  wifiSwitchState = WifiSwitchState::Trying;
  // Single-radio reality: this drops the current connection (and this
  // very response's TCP session — that's why the answer below is best-
  // effort and the state machine is async).
  WiFi.begin(wifiSwitchNewSsid.c_str(), wifiSwitchNewPass.c_str());
  server.send(200, "text/html",
              htmlPage("PaperWake wifi",
                       "<h3>Trying \"" + wifiSwitchNewSsid + "\"...</h3>"
                       "<p>The portal will be unreachable for up to ~30 seconds. If the new network works, "
                       "the clock reconnects there and <a href='/'>this portal</a> comes back on the new address. "
                       "If not, the clock falls back to <b>" +
                       wifiSwitchOldSsid + "</b> automatically — just reload this page in a minute.</p>"));
}

void startMdns() {
  if (mdnsRunning) return;
  if (!WiFi.isConnected()) return;
  if (MDNS.begin("paperwake")) {
    mdnsRunning = true;
    Serial.println("[WebAdmin] mDNS started: http://paperwake.local/");
  } else {
    Serial.println("[WebAdmin] mDNS begin failed");
  }
}

void stopMdns() {
  if (!mdnsRunning) return;
  MDNS.end();
  mdnsRunning = false;
}

// Drives the async network switch; runs on every handleWebAdmin()
// call, BEFORE the connectivity/server bookkeeping (while Trying or
// Restoring, the radio is intentionally disconnected and the portal is
// down, but the state machine must keep running).
void handleWifiSwitchPoll() {
  if (wifiSwitchState == WifiSwitchState::Idle) return;

  if (wifiSwitchState == WifiSwitchState::Trying) {
    if (WiFi.status() == WL_CONNECTED && WiFi.SSID() == wifiSwitchNewSsid) {
      // Success: persist the new credentials (TimeSync.cpp's
      // saveWifiCredentials uses the same NVS keys, so its connectWifi()
      // retries pick them up from here on).
      saveWifiCredentials(wifiSwitchNewSsid, wifiSwitchNewPass);
      wifiSwitchState = WifiSwitchState::Idle;
      stopMdns();
      startMdns();
      Serial.printf("[WebAdmin] WiFi switched to '%s'\n", wifiSwitchNewSsid.c_str());
    } else if (millis() - wifiSwitchStartMs >= kWifiSwitchTimeoutMs) {
      // Failure: restore the previous network. The old credentials were
      // never overwritten, so even if this immediate re-begin fails,
      // maintainWifiAndTime()'s retry loop re-establishes them.
      Serial.printf("[WebAdmin] WiFi switch to '%s' failed, restoring '%s'\n", wifiSwitchNewSsid.c_str(),
                    wifiSwitchOldSsid.c_str());
      WiFi.disconnect(true);
      delay(100);
      WiFi.begin(wifiSwitchOldSsid.c_str(), wifiSwitchOldPass.c_str());
      wifiSwitchStartMs = millis();
      wifiSwitchState = WifiSwitchState::Restoring;
    }
    return;
  }

  // Restoring: wait for the old network (or give up and let
  // maintainWifiAndTime()'s periodic retry finish the job).
  if (WiFi.status() == WL_CONNECTED || millis() - wifiSwitchStartMs >= kWifiSwitchRestoreTimeoutMs) {
    wifiSwitchState = WifiSwitchState::Idle;
  }
}

} // namespace

// ---------------- Lifecycle ----------------

void initWebAdmin() {
  if (handlersRegistered) return;
  wifiPrefs.begin("paperwake", true); // read-only: writes go through TimeSync's saveWifiCredentials()
  server.on("/", HTTP_GET, handleDashboard);
  server.on("/alarms", HTTP_GET, handleAlarms);
  server.on("/alarm/add", HTTP_POST, handleAlarmAdd);
  server.on("/alarm/delete", HTTP_POST, handleAlarmDelete);
  server.on("/alarm/rename", HTTP_POST, handleAlarmRename);
  server.on("/alarm/save", HTTP_POST, handleAlarmSave);
  server.on("/settings", HTTP_GET, handleSettings);
  server.on("/setting/set", HTTP_POST, handleSettingSet);
  server.on("/timezone/set", HTTP_POST, handleTimeZoneSet);
  server.on("/light-color/set", HTTP_POST, handleLightColorSet);
  server.on("/alert", HTTP_POST, handleAlert);
  server.on("/wifi", HTTP_GET, handleWifiPage);
  server.on("/wifi/connect", HTTP_POST, handleWifiConnect);
  server.on("/system", HTTP_GET, handleSystem);
  server.on("/ota", HTTP_POST, handleOtaDone, handleOtaUpload);
  server.on("/config/export", HTTP_GET, handleConfigExport);
  server.on("/config/import", HTTP_POST, handleConfigImportDone, handleConfigImportUpload);
  server.on("/restart", HTTP_POST, handleRestart);
  server.on("/factory-reset", HTTP_POST, handleFactoryReset);
  server.on("/upload-portal", HTTP_GET, handleUploadPortalRedirect);
  registerSoundUploadRoutes(server);
  handlersRegistered = true;
}

void handleWebAdmin() {
  if (suspended || !handlersRegistered) return;
  // The WiFi-switch state machine runs unconditionally: while Trying/
  // Restoring, the radio is intentionally off the current network and
  // everything below (server bookkeeping) is a no-op until it lands
  // somewhere.
  handleWifiSwitchPoll();
  bool connected = isWifiConnected();
  // Self-healing begin(): a reconnecting WiFi invalidates the old
  // listening socket, so re-begin whenever the radio is up and the
  // server isn't (and stop while it's down so we don't hold stale
  // sockets).
  if (connected && !serverRunning) {
    // ESP32's WebServer::begin() returns void (it re-listens lazily
    // per-connection), so "running" just tracks our own bookkeeping.
    server.begin();
    serverRunning = true;
    startMdns();
  } else if (!connected && serverRunning) {
    server.stop();
    serverRunning = false;
    stopMdns();
  } else if (connected && serverRunning && !mdnsRunning) {
    // WiFi came back but mDNS didn't restart (e.g. after a transient
    // disconnection where the server socket survived).
    startMdns();
  }
  if (!serverRunning) return;
  server.handleClient();
}

void webAdminSuspend() {
  suspended = true;
  if (serverRunning) {
    server.stop();
    serverRunning = false;
  }
  stopMdns();
}

void webAdminResume() {
  suspended = false;
  // mDNS will be restarted by handleWebAdmin() on the next loop()
  // iteration once WiFi is up and the server is re-started.
}

void webAdminSetBusy(bool busy) { deviceBusy = busy; }

String getWebAdminUrl() {
  if (suspended || !serverRunning || !isWifiConnected()) return "";
  if (mdnsRunning) return "http://paperwake.local/";
  return "http://" + WiFi.localIP().toString() + "/";
}

String webAdminPage(const String &title, const String &body) { return htmlPage(title, body); }

bool takeWebAlertRequest(String &sound, String &message) {
  if (!webAlertPending) return false;
  sound = webAlertSound;
  message = webAlertText;
  webAlertSound = "";
  webAlertText = "";
  webAlertPending = false;
  return true;
}

bool webAdminIsBusy() { return deviceBusy || webAlertPending; }