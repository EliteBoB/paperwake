#include "ConfigBackup.h"

#include <ArduinoJson.h>

#include "AlarmSettings.h"
#include "Light.h"
#include "SettingsMenu.h"
#include "Sound.h"
#include "TimeZone.h"
#include "TimeZoneRules.h"

namespace {
constexpr int kConfigSchema = 1;

bool soundChoiceExists(const String &filename) {
  for (int i = 0; i < getSoundChoiceCount(); i++) {
    if (getSoundChoiceFile(i) == filename) return true;
  }
  return false;
}
}

String exportConfigJson() {
  JsonDocument doc;
  doc["schema"] = kConfigSchema;
  doc["type"] = "paperwake-config";

  JsonObject settings = doc["settings"].to<JsonObject>();
  for (int i = 0; i < getSettingsItemCount(); i++) {
    const SettingItem &item = getSettingsItem(i);
    if (item.type != SettingType::FunctionalInt) continue;
    // Keyed by the item's label — the label is the stable human-facing
    // identifier used by both the physical menu and this portal.
    settings[item.label] = getSettingValue(i);
  }
  settings["Timezone"] = getUtcOffsetHours();
  if (getTimeZoneIndex() >= 0) doc["timezone"] = zoneName(getTimeZoneIndex());

  JsonObject lightColors = doc["lightColors"].to<JsonObject>();
  lightColors["wakeup"] = getWakeupLightColor();
  lightColors["nightlight"] = getNightlightColor();
  lightColors["frontlight"] = getFrontlightColor();

  JsonArray alarms = doc["alarms"].to<JsonArray>();
  for (int i = 0; i < getAlarmCount(); i++) {
    AlarmTime a = getAlarmAt(i);
    JsonObject o = alarms.add<JsonObject>();
    o["hour"] = a.hour;
    o["minute"] = a.minute;
    o["enabled"] = a.enabled;
    o["daysMask"] = a.daysMask;
    o["name"] = getAlarmName(i);
    if (hasAlarmSound(i)) o["alarmSound"] = getAlarmSound(i);
  }

  doc["sound"] = getSelectedSoundFile();

  String out;
  serializeJsonPretty(doc, out);
  return out;
}

bool applyConfigJson(const String &json, String &summaryOut) {
  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, json);
  if (err) {
    summaryOut = "Parse error: " + String(err.c_str());
    return false;
  }
  int schema = doc["schema"] | 0;
  const char *type = doc["type"] | "";
  if (strcmp(type, "paperwake-config") != 0 || schema != kConfigSchema) {
    summaryOut = "Not a PaperWake config (or unsupported schema version)";
    return false;
  }
  JsonVariant zoneValue = doc["timezone"];
  int zoneIndex = -1;
  if (!zoneValue.isNull()) {
    if (!zoneValue.is<const char *>() || (zoneIndex = findZone(zoneValue.as<const char *>())) < 0) {
      summaryOut = "Unknown timezone in backup";
      return false;
    }
  }

  int settingsApplied = 0;
  JsonObject settings = doc["settings"];
  if (zoneIndex >= 0) {
    if (!setTimeZone(zoneIndex)) {
      summaryOut = "Unable to save timezone";
      return false;
    }
  } else if (settings["Timezone"].is<int>()) {
    if (!setFixedTimeZone(settings["Timezone"].as<int>())) {
      summaryOut = "Unable to restore fixed timezone";
      return false;
    }
  }
  for (JsonPair kv : settings) {
    // Find the settings item by label so a reordered/reduced menu
    // doesn't silently apply values to the wrong row.
    for (int i = 0; i < getSettingsItemCount(); i++) {
      if (strcmp(getSettingsItem(i).label, kv.key().c_str()) == 0) {
        if (setSettingValue(i, kv.value().as<int>())) settingsApplied++;
        break;
      }
    }
  }

  int lightColorsApplied = 0;
  JsonObject lightColors = doc["lightColors"];
  if (!lightColors.isNull()) {
    JsonVariant wakeupColor = lightColors["wakeup"];
    if (wakeupColor.is<int>() && setWakeupLightColor(wakeupColor.as<int>())) lightColorsApplied++;
    JsonVariant nightlightColor = lightColors["nightlight"];
    if (nightlightColor.is<int>() && setNightlightColor(nightlightColor.as<int>())) lightColorsApplied++;
    JsonVariant frontlightColor = lightColors["frontlight"];
    if (frontlightColor.is<int>() && setFrontlightColor(frontlightColor.as<int>())) lightColorsApplied++;
  }

  int alarmsApplied = 0;
  JsonArray alarms = doc["alarms"];
  if (!alarms.isNull()) {
    refreshSoundChoices();
    // Shrink the live store back down to just slot 0 (never removed),
    // then refill — making the imported set *replace*, not merge.
    while (getAlarmCount() > 1) removeAlarm(getAlarmCount() - 1);
    setAlarmName(0, "Alarm 1");
    bool first = true;
    for (JsonObject o : alarms) {
      AlarmTime a;
      a.hour = o["hour"] | 7;
      a.minute = o["minute"] | 0;
      a.enabled = o["enabled"] | false;
      a.daysMask = o["daysMask"] | kAllDaysMask;
      int index;
      if (first) {
        setAlarmAt(0, a);
        clearAlarmSound(0);
        index = 0;
        first = false;
      } else {
        index = addAlarm();
        if (index < 0) break;
        setAlarmAt(index, a);
      }
      const char *name = o["name"] | "";
      if (name[0]) setAlarmName(index, String(name));
      JsonVariant alarmSound = o["alarmSound"];
      if (alarmSound.is<const char*>()) {
        String filename = alarmSound.as<String>();
        if (soundChoiceExists(filename)) setAlarmSound(index, filename);
      }
      alarmsApplied++;
    }
  }

  const char *sound = doc["sound"] | "";
  setSelectedSoundFile(String(sound));
  invalidatePreloadedSound();

  summaryOut = "Applied " + String(settingsApplied) + " settings, " + String(lightColorsApplied) + " light colors, " +
               String(alarmsApplied) + " alarms";
  return true;
}