#include "AlarmSettings.h"

#include <Preferences.h>
#include <string.h>

#include "AlarmSchedule.h"
#include "TimeSync.h"

namespace {
Preferences prefs;
// Named storedAlarms, not "alarms" — "alarm" collides with POSIX
// unsigned alarm(unsigned) pulled in transitively via unistd.h.
constexpr const char *kPrefsNamespace = "paperwake";
constexpr const char *kBlobKey = "alarms";
constexpr const char *kCountKey = "alarmCount";

AlarmTime storedAlarms[kMaxAlarms];
String storedAlarmNames[kMaxAlarms];
String storedAlarmSounds[kMaxAlarms];
bool storedAlarmSoundSet[kMaxAlarms] = {};
int alarmCount = 1;
AlarmTime draft = {7, 0, false, kAllDaysMask};

String defaultAlarmName(int index) { return "Alarm " + String(index + 1); }

String alarmNameKey(int index) { return "alarmName" + String(index); }

String alarmSoundKey(int index) { return "alarmSound" + String(index); }

String limitAlarmName(const String &name) {
  constexpr int kMaxCharacters = 20;
  int characters = 0;
  size_t end = name.length();
  for (size_t i = 0; i < name.length(); i++) {
    uint8_t c = static_cast<uint8_t>(name[i]);
    if ((c & 0xC0) == 0x80) continue;
    if (characters == kMaxCharacters) {
      end = i;
      break;
    }
    characters++;
  }
  return name.substring(0, end);
}

void persistAlarmNames() {
  for (int i = 0; i < kMaxAlarms; i++) {
    prefs.putString(alarmNameKey(i).c_str(), storedAlarmNames[i]);
  }
}

void persistAlarmSounds() {
  for (int i = 0; i < kMaxAlarms; i++) {
    String key = alarmSoundKey(i);
    if (storedAlarmSoundSet[i]) {
      prefs.putString(key.c_str(), storedAlarmSounds[i]);
    } else {
      prefs.remove(key.c_str());
    }
  }
}

AlarmTime clampEntry(const AlarmTime &entry) {
  AlarmTime out = entry;
  if (out.hour > 23) out.hour = 23;
  if (out.minute > 59) out.minute = 59;
  out.daysMask &= kAllDaysMask;
  return out;
}

void persist() {
  prefs.putBytes(kBlobKey, storedAlarms, sizeof(storedAlarms));
  prefs.putUChar(kCountKey, (uint8_t)alarmCount);
}

AlarmTime alarmAt(int index) {
  if (index < 0 || index >= alarmCount) index = 0;
  return storedAlarms[index];
}
} // namespace

void initAlarmSettings() {
  prefs.begin(kPrefsNamespace, false);

  for (int i = 0; i < kMaxAlarms; i++) storedAlarms[i] = {7, 0, false, kAllDaysMask};
  alarmCount = 1;

  size_t blobLen = prefs.getBytesLength(kBlobKey);
  if (blobLen == sizeof(storedAlarms)) {
    // Multi-alarm blob already present (or written by a previous boot
    // after migration) — load it as-is.
    prefs.getBytes(kBlobKey, storedAlarms, sizeof(storedAlarms));
    uint8_t count = prefs.getUChar(kCountKey, 1);
    if (count < 1) count = 1;
    if (count > kMaxAlarms) count = kMaxAlarms;
    alarmCount = count;
    // Defensive sanitize of whatever's in flash (partial NVS writes,
    // downgrades/versions with different struct sizes, etc.).
    for (int i = 0; i < alarmCount; i++) storedAlarms[i] = clampEntry(storedAlarms[i]);
  } else {
    // Migration from the pre-multi-alarm single-alarm keys
    // (hour/minute/enabled). One alarm, repeating every day — exactly
    // the old behavior. The old keys are left in place (harmless
    // residue) rather than removed: removing them would make a
    // downgrade to a pre-multi-alarm firmware reset the alarm instead
    // of restoring its last-known value.
    storedAlarms[0].hour = prefs.getUChar("hour", 7);
    storedAlarms[0].minute = prefs.getUChar("minute", 0);
    storedAlarms[0].enabled = prefs.getBool("enabled", false);
    storedAlarms[0].daysMask = kAllDaysMask;
    alarmCount = 1;
    persist();
  }

  for (int i = 0; i < kMaxAlarms; i++) {
    String defaultName = defaultAlarmName(i);
    String storedName = prefs.getString(alarmNameKey(i).c_str(), defaultName);
    storedAlarmNames[i] = storedName.length() ? limitAlarmName(storedName) : defaultName;
    String soundKey = alarmSoundKey(i);
    storedAlarmSoundSet[i] = prefs.isKey(soundKey.c_str());
    storedAlarmSounds[i] = storedAlarmSoundSet[i] ? prefs.getString(soundKey.c_str(), "") : String("");
  }
  draft = storedAlarms[0];
}

int getAlarmCount() { return alarmCount; }

String getAlarmName(int index) {
  if (index < 0 || index >= alarmCount) return "";
  return storedAlarmNames[index];
}

bool setAlarmName(int index, const String &name) {
  if (index < 0 || index >= alarmCount) return false;
  String normalized = name;
  normalized.trim();
  if (!normalized.length()) return false;
  storedAlarmNames[index] = limitAlarmName(normalized);
  prefs.putString(alarmNameKey(index).c_str(), storedAlarmNames[index]);
  return true;
}

bool hasAlarmSound(int index) {
  return index >= 0 && index < alarmCount && storedAlarmSoundSet[index];
}

String getAlarmSound(int index) {
  if (index < 0 || index >= alarmCount || !storedAlarmSoundSet[index]) return "";
  return storedAlarmSounds[index];
}

bool setAlarmSound(int index, const String &filename) {
  if (index < 0 || index >= alarmCount) return false;
  storedAlarmSounds[index] = filename;
  storedAlarmSoundSet[index] = true;
  prefs.putString(alarmSoundKey(index).c_str(), storedAlarmSounds[index]);
  return true;
}

void clearAlarmSound(int index) {
  if (index < 0 || index >= alarmCount) return;
  storedAlarmSounds[index] = "";
  storedAlarmSoundSet[index] = false;
  prefs.remove(alarmSoundKey(index).c_str());
}

AlarmTime getAlarm() { return alarmAt(0); }

AlarmTime getAlarmAt(int index) { return alarmAt(index); }

void setAlarmEnabled(bool enabled) { setAlarmEnabledAt(0, enabled); }

void setAlarmEnabledAt(int index, bool enabled) {
  if (index < 0 || index >= alarmCount) return;
  storedAlarms[index].enabled = enabled;
  persist();
}

int addAlarm() {
  if (alarmCount >= kMaxAlarms) return -1;
  storedAlarms[alarmCount] = {7, 0, true, kAllDaysMask};
  storedAlarmNames[alarmCount] = defaultAlarmName(alarmCount);
  storedAlarmSounds[alarmCount] = "";
  storedAlarmSoundSet[alarmCount] = false;
  prefs.putString(alarmNameKey(alarmCount).c_str(), storedAlarmNames[alarmCount]);
  prefs.remove(alarmSoundKey(alarmCount).c_str());
  alarmCount++;
  persist();
  return alarmCount - 1;
}

bool removeAlarm(int index) {
  if (index <= 0 || index >= alarmCount) return false; // slot 0 is permanent
  for (int i = index; i < alarmCount - 1; i++) {
    storedAlarms[i] = storedAlarms[i + 1];
    storedAlarmNames[i] = storedAlarmNames[i + 1];
    storedAlarmSounds[i] = storedAlarmSounds[i + 1];
    storedAlarmSoundSet[i] = storedAlarmSoundSet[i + 1];
  }
  alarmCount--;
  // Keep the discarded tail out of the blob so a later count-bump
  // can't resurrect stale data.
  storedAlarms[alarmCount] = {7, 0, false, kAllDaysMask};
  storedAlarmNames[alarmCount] = defaultAlarmName(alarmCount);
  storedAlarmSounds[alarmCount] = "";
  storedAlarmSoundSet[alarmCount] = false;
  persist();
  persistAlarmNames();
  persistAlarmSounds();
  return true;
}

void setAlarmAt(int index, const AlarmTime &entry) {
  if (index < 0 || index >= alarmCount) return;
  storedAlarms[index] = clampEntry(entry);
  persist();
}

bool getNextAlarm(const struct tm &now, AlarmTime &outAlarm, int &minutesUntil) {
  return findNextAlarm(now, getCurrentUtc(), storedAlarms, alarmCount, outAlarm, minutesUntil);
}

void beginAlarmEdit() { draft = storedAlarms[0]; }

void adjustAlarmEditMinutes(int deltaMinutes) {
  int totalMinutes = draft.hour * 60 + draft.minute;
  totalMinutes = ((totalMinutes + deltaMinutes) % 1440 + 1440) % 1440;
  draft.hour = totalMinutes / 60;
  draft.minute = totalMinutes % 60;
}

void cancelAlarmEdit() {
  // Draft simply discarded; persisted alarm is untouched.
}

void commitAlarmEdit() {
  storedAlarms[0].hour = draft.hour;
  storedAlarms[0].minute = draft.minute;
  persist();
}

AlarmTime getAlarmDraft() { return draft; }
