#include "Light.h"

#include <Arduino.h>
#include <FastLED.h>
#include <Preferences.h>

#include "AlarmSettings.h"
#include "PinConfig.h"
#include "SettingsMenu.h"

namespace {

constexpr uint16_t kLedCount = 62;
constexpr uint16_t kWakeupSegmentStart = 0;
constexpr uint16_t kWakeupSegmentCount = 40;
constexpr uint16_t kFrontlightSegmentStart = 40;
constexpr uint16_t kFrontlightSegmentCount = 22;

constexpr unsigned long kFrontlightOnMs = 10000;   // full brightness duration after a manual trigger
constexpr unsigned long kFrontlightFadeMs = 5000;  // fade-out duration after that
constexpr unsigned long kNightLightFadeMs = 1000;  // fade duration on each on/off toggle
// Grace period the frontlight stays at full brightness for after
// frontlightKeepAlive (see updateLight()) drops back to false — e.g.
// leaving Settings back to the plain clock face — before it starts
// fading out, same as if it had just been (re)triggered that far in
// advance. Also reused as the interval frontlightKeepAlive re-arms
// itself by while it's true (see updateLight()), which is what keeps
// the light held on for as long as that stays true, however much
// longer than kFrontlightOnMs that ends up being.
constexpr unsigned long kFrontlightGraceMs = 3000;

// The two manual states' brightness are each their own Settings item
// now ("Nightlight intensity"/"Frontlight intensity", 0-100% in 10%
// steps) — see getNightlightIntensityPercent()/
// getFrontlightIntensityPercent() (SettingsMenu.h), independent of the
// wake-up ramp's own Intensity setting.
//
// WS2812B uses GRB wire order. Keep the buffer shared by FastLED and
// both independently controlled strip segments.
CRGB leds[kLedCount];
Preferences lightPrefs;
uint8_t wakeupLightColorPreset = 0;
uint8_t nightlightColorPreset = 2;
uint8_t frontlightColorPreset = 0;

// 0 = inactive (never triggered, or its fade-out fully completed).
// Otherwise the millis() deadline full brightness holds until, after
// which a kFrontlightFadeMs fade to 0 begins — set to
// millis()+kFrontlightOnMs by triggerFrontlight(), and continuously
// pushed kFrontlightGraceMs further into the future for as long as
// frontlightKeepAlive stays true (see updateLight()), which is what
// lets an active UI state hold the light on far longer than
// kFrontlightOnMs while never resurrecting one that's already off.
unsigned long frontlightHoldUntilMs = 0;
// True while "Frontlight mode" (Settings, Light tab) is Manual and a
// short EXIT press has switched the frontlight fully on — stays true,
// ignoring frontlightHoldUntilMs entirely, until endFrontlightManualHold()
// is called (main.cpp's dismissAlarm()). Irrelevant in Auto mode, where
// triggerFrontlight() never sets it.
bool frontlightManualOn = false;
bool nightLightOn = false;
// millis() at the most recent toggleNightLight()/stopWakeupLight() —
// underflowed on purpose so nightLightActive() reads false from boot
// (an un-underflowed 0 would look like "just toggled off" for
// nightLightActive()'s first kNightLightFadeMs after boot, since
// millis() also starts near 0, causing a spurious brief fade-out flash).
unsigned long nightLightToggledAtMs = 0 - kNightLightFadeMs;

// Held at full dismissFadeFromColor for this long after stopWakeupLight()
// is called, before the kDismissFadeMs fade-out itself begins —
// explicit request, to put a little daylight between "screen refresh
// just finished" and "fade starts", independent of whatever exact
// cause made the fade look choppy right up against that refresh.
constexpr unsigned long kDismissHoldMs = 500;
constexpr unsigned long kDismissFadeMs = 1000; // fade-out duration once the hold above ends
// 0 = inactive (never dismissed yet, or the hold+fade fully
// completed). Otherwise the millis() timestamp stopWakeupLight() was
// called at — updateLight() holds dismissFadeFromColor steady for
// kDismissHoldMs, then fades it down to black over the following
// kDismissFadeMs, both measured from that timestamp.
unsigned long dismissFadeStartMs = 0;
CRGB dismissFadeFromColor = CRGB::Black;

// Last-sent state per segment — .Show() is a real RMT transfer, only
// call it when something actually changed, same reasoning as
// EpaperDisplay.cpp only partial-refreshing on an actual change. (Not
// much of a saving while a fade is actively animating — the value
// changes most ticks anyway — but avoids needless Show() calls while
// idle/off or holding steady.)
CRGB lastFrontlightColor(1, 1, 1); // impossible-to-start-at value forces the first show()
CRGB lastWakeupColor(1, 1, 1);

// Same color progression as hw_tests/led_strip_test.cpp's `sunrise`
// command (dark-orange -> deepening orange -> golden amber -> warm
// daylight white), duplicated here rather than shared across the two
// separate PlatformIO envs — re-applied to the main firmware's wake-up
// ramp per explicit request, after an earlier explicit request had
// reverted this same effect back to a plain white brightness fade (see
// git history/project memory) — if this is ever revisited again, that
// prior back-and-forth is worth rereading first.
struct SunriseStage {
  uint8_t r, g, b;
};
constexpr SunriseStage kSunriseStages[] = {
    {25, 8, 0},     // pre-dawn: dark orange, dim
    {70, 20, 0},    // deeper orange
    {150, 45, 0},   // orange, brighter
    {220, 70, 5},   // bright orange
    {255, 90, 10},  // orange-amber
    {255, 115, 20}, // amber
    {255, 150, 45}, // golden amber
    {255, 195, 110}, // warm yellow-white
    {255, 225, 175}, // warm daylight white
};
constexpr int kSunriseStageCount = sizeof(kSunriseStages) / sizeof(kSunriseStages[0]);

struct ColorPreset {
  const char *label;
  const char *swatch;
  uint8_t r, g, b;
  uint8_t blendPercent;
};

constexpr ColorPreset kWakeupColorPresets[] = {
    {"Sunrise (current)", "#ffe1af", 255, 225, 175, 0},
    {"Warm white", "#ffb370", 255, 160, 85, 70},
    {"Neutral white", "#ffe7c2", 255, 235, 205, 65},
    {"Cool white", "#c7dae7", 175, 215, 255, 70},
    {"Amber", "#ff832f", 255, 100, 5, 75},
    {"Red", "#ff3d27", 255, 20, 5, 80},
    {"Green", "#4ff933", 35, 255, 20, 80},
    {"Blue", "#3b59ef", 10, 55, 255, 80},
    {"Purple", "#c341ef", 180, 25, 255, 80},
};
constexpr int kWakeupColorPresetCount = sizeof(kWakeupColorPresets) / sizeof(kWakeupColorPresets[0]);
constexpr const char *kNightlightColorSwatches[] = {
    "#ffe1af", "#ffb370", "#ffffff", "#c7dae7", "#ff832f", "#ff3d27", "#4ff933", "#3b59ef", "#c341ef",
};

constexpr ColorPreset kFrontlightColorPresets[] = {
    {"Warm white (current)", "#ff7823", 255, 120, 35, 100},
    {"Neutral white", "#ffbe82", 255, 190, 130, 100},
    {"Cool white", "#b9dcff", 185, 220, 255, 100},
    {"Amber", "#ff5a05", 255, 90, 5, 100},
    {"Red", "#ff1e0a", 255, 30, 10, 100},
    {"Green", "#23ff19", 35, 255, 25, 100},
    {"Blue", "#0f41ff", 15, 65, 255, 100},
    {"Purple", "#b423ff", 180, 35, 255, 100},
};
constexpr int kFrontlightColorPresetCount = sizeof(kFrontlightColorPresets) / sizeof(kFrontlightColorPresets[0]);

CRGB dimColor(CRGB color, uint8_t amount) {
  color.nscale8(amount);
  return color;
}

// Interpolated color at progress `fraction` (0.0 = pre-dawn start,
// 1.0 = full warm daylight white) through the stage table above —
// same interpolation as led_strip_test.cpp's runSunrise(), just
// evaluated at a single point in time instead of stepped through
// continuously, since here it's driven by how close `now` is to the
// alarm rather than a fixed 20s demo duration.
CRGB sunriseColor(float fraction) {
  if (fraction < 0.0f) fraction = 0.0f;
  if (fraction > 1.0f) fraction = 1.0f;
  float stagePos = fraction * (kSunriseStageCount - 1);
  int stageIndex = (int)stagePos;
  if (stageIndex >= kSunriseStageCount - 1) stageIndex = kSunriseStageCount - 2;
  float stageFraction = stagePos - stageIndex;
  const SunriseStage &a = kSunriseStages[stageIndex];
  const SunriseStage &b = kSunriseStages[stageIndex + 1];
  return CRGB((uint8_t)(a.r + (b.r - a.r) * stageFraction), (uint8_t)(a.g + (b.g - a.g) * stageFraction),
              (uint8_t)(a.b + (b.b - a.b) * stageFraction));
}

CRGB tintSunriseColor(CRGB color, float progress, uint8_t presetIndex) {
  const ColorPreset &preset = kWakeupColorPresets[presetIndex];
  float amount = (float)preset.blendPercent / 100.0f * progress;
  return CRGB((uint8_t)(color.r + (preset.r - color.r) * amount),
              (uint8_t)(color.g + (preset.g - color.g) * amount),
              (uint8_t)(color.b + (preset.b - color.b) * amount));
}

CRGB wakeupSunriseColor(CRGB color, float progress) {
  return tintSunriseColor(color, progress, wakeupLightColorPreset);
}

CRGB nightlightPresetColor() {
  if (nightlightColorPreset == 2) return CRGB::White;
  return tintSunriseColor(sunriseColor(1.0f), 1.0f, nightlightColorPreset);
}

CRGB scaledFrontlightColor(float intensity) {
  const ColorPreset &preset = kFrontlightColorPresets[frontlightColorPreset];
  return CRGB((uint8_t)(preset.r * intensity), (uint8_t)(preset.g * intensity), (uint8_t)(preset.b * intensity));
}

// How often the automatic before-alarm ramp's brightness is
// recomputed — was implicitly once a minute (minutesUntil() only had
// minute resolution), throttled explicitly to this instead now that
// secondsUntil() can update every real second, per explicit request
// for a smoother-looking ramp without recomputing/Show()-ing on every
// single loop() iteration.
constexpr unsigned long kRampUpdateIntervalMs = 10000;
unsigned long lastRampUpdateMs = 0;
CRGB cachedRampColor = CRGB::Black;
// The alarm the ramp is currently building toward, from getNextAlarm()
// (next occurrence of any enabled alarm) — refreshed together with the
// cached color on each kRampUpdateIntervalMs tick.
AlarmTime nextRampAlarm = {7, 0, true, kAllDaysMask};
int nextRampMinutes = 0;

void setSegment(uint16_t start, uint16_t count, const CRGB &color) {
  for (uint16_t i = 0; i < count; i++) leds[start + i] = color;
}

// 1.0 until frontlightHoldUntilMs, then a linear fade to 0 over
// kFrontlightFadeMs, then inactive (0) from then on. Clears its own
// state once the fade fully completes, so triggering later starts a
// clean new cycle rather than resuming a stale one. Returned as a
// 0..1 fraction (rather than a single brightness byte) so it can scale
// all three channels of the warm frontlight color together.
float frontlightFraction() {
  if (frontlightHoldUntilMs == 0) return 0.0f;
  long remaining = (long)(frontlightHoldUntilMs - millis());
  if (remaining > 0) return 1.0f;
  // Below a visibility threshold, skip the fade-out entirely and cut
  // straight to off — a 5s fade that dim reads as a glitch/flicker
  // rather than a smooth transition. Explicit request.
  if (getFrontlightIntensityPercent() < 40) {
    frontlightHoldUntilMs = 0;
    return 0.0f;
  }
  unsigned long fadeElapsed = (unsigned long)(-remaining);
  if (fadeElapsed >= kFrontlightFadeMs) {
    frontlightHoldUntilMs = 0;
    return 0.0f;
  }
  return 1.0f - (float)fadeElapsed / (float)kFrontlightFadeMs;
}

// Linear fade between 0 and the "Nightlight intensity" Settings item
// (0-100% -> 0-255) over kNightLightFadeMs, in whichever direction
// nightLightOn's last toggle set as the target. Toggling again before
// a fade finishes jumps to the new fade's own start point rather than
// continuing smoothly from the interrupted value — a minor edge case,
// not worth tracking the live interrupted value for. Also doesn't
// track a live *intensity setting* change mid-fade — same reasoning.
uint8_t nightLightBrightness() {
  unsigned long elapsed = millis() - nightLightToggledAtMs;
  uint8_t target = (uint8_t)(getNightlightIntensityPercent() / 100.0f * 255.0f);
  uint8_t from = nightLightOn ? 0 : target;
  uint8_t to = nightLightOn ? target : 0;
  // Below a visibility threshold, skip the fade entirely — in *both*
  // directions, symmetrically — and cut straight to the target: a
  // fade that dim reads as a glitch, not a transition, same reasoning
  // as the frontlight's own threshold above. (An earlier version
  // disabled fade-in unconditionally regardless of intensity, which
  // wasn't quite right — corrected per explicit feedback: fade-in
  // should follow the same threshold fade-out already does, not be
  // permanently instant.)
  if (getNightlightIntensityPercent() < 30) return to;
  if (elapsed >= kNightLightFadeMs) return to;
  float fraction = (float)elapsed / (float)kNightLightFadeMs;
  return (uint8_t)(from + (to - from) * fraction);
}

// Whether the night light should still be driving the wake-up segment
// right now — true while it's the target state, and for a further
// kNightLightFadeMs after being turned off (so the fade-out actually
// gets to run before the automatic ramp/off takes back over).
bool nightLightActive() {
  return nightLightOn || (millis() - nightLightToggledAtMs < kNightLightFadeMs);
}

} // namespace

void initLight() {
  if (!lightPrefs.begin("paperwake", false)) Serial.println("[Light] Failed to open preferences");
  wakeupLightColorPreset = lightPrefs.getUChar("wakeLightColor", 0);
  if (wakeupLightColorPreset >= kWakeupColorPresetCount) wakeupLightColorPreset = 0;
  nightlightColorPreset = lightPrefs.getUChar("nightColor", 2);
  if (nightlightColorPreset >= kWakeupColorPresetCount) nightlightColorPreset = 2;
  frontlightColorPreset = lightPrefs.getUChar("frontColor", 0);
  if (frontlightColorPreset >= kFrontlightColorPresetCount) frontlightColorPreset = 0;
  FastLED.addLeds<WS2812B, LED_STRIP_DATA, GRB>(leds, kLedCount);
  FastLED.clear(true);
}

int getWakeupLightColor() { return wakeupLightColorPreset; }

bool setWakeupLightColor(int preset) {
  if (preset < 0 || preset >= kWakeupColorPresetCount) return false;
  uint8_t value = (uint8_t)preset;
  if (lightPrefs.putUChar("wakeLightColor", value) != sizeof(value)) {
    Serial.println("[Light] Failed to save wake-up light color preset");
    return false;
  }
  wakeupLightColorPreset = value;
  lastRampUpdateMs = millis() - kRampUpdateIntervalMs;
  return true;
}

int getWakeupLightColorCount() { return kWakeupColorPresetCount; }

const char *getWakeupLightColorLabel(int preset) {
  return preset >= 0 && preset < kWakeupColorPresetCount ? kWakeupColorPresets[preset].label : "";
}

const char *getWakeupLightColorSwatch(int preset) {
  return preset >= 0 && preset < kWakeupColorPresetCount ? kWakeupColorPresets[preset].swatch : "";
}

int getNightlightColor() { return nightlightColorPreset; }

bool setNightlightColor(int preset) {
  if (preset < 0 || preset >= kWakeupColorPresetCount) return false;
  uint8_t value = (uint8_t)preset;
  if (lightPrefs.putUChar("nightColor", value) != sizeof(value)) {
    Serial.println("[Light] Failed to save nightlight color preset");
    return false;
  }
  nightlightColorPreset = value;
  return true;
}

int getNightlightColorCount() { return kWakeupColorPresetCount; }

const char *getNightlightColorLabel(int preset) {
  return preset >= 0 && preset < kWakeupColorPresetCount ? kWakeupColorPresets[preset].label : "";
}

const char *getNightlightColorSwatch(int preset) {
  return preset >= 0 && preset < kWakeupColorPresetCount ? kNightlightColorSwatches[preset] : "";
}

int getFrontlightColor() { return frontlightColorPreset; }

bool setFrontlightColor(int preset) {
  if (preset < 0 || preset >= kFrontlightColorPresetCount) return false;
  uint8_t value = (uint8_t)preset;
  if (lightPrefs.putUChar("frontColor", value) != sizeof(value)) {
    Serial.println("[Light] Failed to save frontlight color preset");
    return false;
  }
  frontlightColorPreset = value;
  return true;
}

int getFrontlightColorCount() { return kFrontlightColorPresetCount; }

const char *getFrontlightColorLabel(int preset) {
  return preset >= 0 && preset < kFrontlightColorPresetCount ? kFrontlightColorPresets[preset].label : "";
}

const char *getFrontlightColorSwatch(int preset) {
  return preset >= 0 && preset < kFrontlightColorPresetCount ? kFrontlightColorPresets[preset].swatch : "";
}

void triggerFrontlight() {
  if (getFrontlightManualMode()) {
    frontlightManualOn = true;
  } else {
    frontlightHoldUntilMs = millis() + kFrontlightOnMs;
  }
}

void endFrontlightManualHold() {
  if (!frontlightManualOn) return;
  frontlightManualOn = false;
  frontlightHoldUntilMs = millis(); // frontlightFraction() starts its normal fade-out from here
}

void toggleNightLight() {
  nightLightOn = !nightLightOn;
  nightLightToggledAtMs = millis();
}

void stopWakeupLight() {
  // Backdating the toggle timestamp makes nightLightActive()
  // immediately report false (in case a manual night light happened to
  // be on).
  nightLightOn = false;
  nightLightToggledAtMs = millis() - kNightLightFadeMs;
  // Fade out from whatever was last actually showing (typically the
  // ringing color) over kDismissFadeMs, rather than cutting instantly
  // — explicit request. (An earlier version of this function cut
  // instantly on purpose; that decision is now superseded.)
  dismissFadeFromColor = lastWakeupColor;
  dismissFadeStartMs = millis();
}

void updateLight(const struct tm &now, bool ringing, bool frontlightKeepAlive) {
  bool changed = false;

  // Frontlight segment: independent on-timer + fade-out, no priority
  // list — except frontlightKeepAlive, which (only while the light is
  // already active — see frontlightHoldUntilMs's comment) keeps
  // re-arming a fresh kFrontlightGraceMs window so it can't dim out
  // while e.g. Settings is open, however much longer than the normal
  // kFrontlightOnMs that ends up taking. The moment it goes false
  // again, whatever window was most recently armed (this, or a plain
  // triggerFrontlight()) plays out normally.
  if (frontlightKeepAlive && frontlightHoldUntilMs != 0) {
    frontlightHoldUntilMs = millis() + kFrontlightGraceMs;
  }
  CRGB frontlightColor;
  if (isEditingFrontlightIntensity()) {
    // Live preview: full "on" (ignore the on/off timer/fraction
    // entirely) at whatever intensity is currently being dialed in,
    // using the *draft* value, not the committed one — same idea as
    // the wake-up-light previews below.
    float previewFrac = getFrontlightIntensityPreviewPercent() / 100.0f;
    frontlightColor = scaledFrontlightColor(previewFrac);
  } else if (ringing) {
    // Full "on" for the whole ringing session, through any number of
    // snoozes (mode stays Mode::RINGING the whole time — see
    // main.cpp's isSnoozing comment — so `ringing` alone already covers
    // that), until dismissed. Explicit request: the frontlight should
    // always be lit while the alarm is going off, independent of
    // whether/when it was last manually triggered. Ignores
    // frontlightHoldUntilMs entirely on purpose, same as the
    // wake-up-light segment's own ringing branch below — whatever timer
    // state it's in resumes normally once ringing ends.
    float frontlightIntensityFrac = getFrontlightIntensityPercent() / 100.0f;
    frontlightColor = scaledFrontlightColor(frontlightIntensityFrac);
  } else if (frontlightManualOn) {
    // Manual mode's hold — full "on", no timer, until
    // endFrontlightManualHold() is called at the next dismiss.
    float frontlightIntensityFrac = getFrontlightIntensityPercent() / 100.0f;
    frontlightColor = scaledFrontlightColor(frontlightIntensityFrac);
  } else {
    float frontlightFrac = frontlightFraction();
    float frontlightIntensityFrac = getFrontlightIntensityPercent() / 100.0f;
    frontlightColor = scaledFrontlightColor(frontlightIntensityFrac * frontlightFrac);
  }
  if (!(frontlightColor == lastFrontlightColor)) {
    setSegment(kFrontlightSegmentStart, kFrontlightSegmentCount, frontlightColor);
    lastFrontlightColor = frontlightColor;
    changed = true;
  }

  // Wake-up-light segment: ringing > Settings live-preview (Wake-up
  // intensity or Nightlight intensity, whichever is actively being
  // edited) > dismiss fade-out (incl. its own 1s tail, see
  // stopWakeupLight()) > manual night light (incl. its own fade-out
  // tail) > automatic before-alarm ramp > off, in that priority order.
  // Uses the same color-changing sunrise progression
  // as hw_tests/led_strip_test.cpp's `sunrise` command (sunriseColor()
  // above) — re-added per explicit request, after an earlier explicit
  // request had reverted this same effect back to a plain white
  // brightness fade (see sunriseColor()'s comment).
  //
  // Both the ringing-brightness and the ramp are gated on
  // getLightEnabled() — that setting means "the automatic wake-up
  // light is off," full stop, not just "don't start the ramp early."
  // The manual night light stays independent of it on purpose: it's a
  // deliberate manual override, not part of the automatic behavior the
  // setting controls.
  CRGB wakeupColor = CRGB::Black;
  if (ringing && getLightEnabled()) {
    // Capped by Intensity, same as the ramp — the ramp's own last
    // color (at fraction=1.0, right as the alarm fires) is already
    // exactly sunriseColor(1.0f) dimmed by the same intensityByte, so
    // this keeps ringing perfectly continuous with wherever the ramp
    // left off instead of jumping to full brightness regardless of
    // Intensity.
    uint8_t intensityByte = (uint8_t)(getLightIntensityPercent() / 100.0f * 255.0f);
    wakeupColor = dimColor(wakeupSunriseColor(sunriseColor(1.0f), 1.0f), intensityByte);
    dismissFadeStartMs = 0; // cancel any pending dismiss hold/fade-out if ringing resumes
  } else if (isEditingLightIntensity()) {
    // Live preview of the final (fully-ramped, right-as-the-alarm-
    // fires) wake-up light color at whatever intensity is currently
    // being dialed in on the Settings row — explicit request, so the
    // result is visible directly instead of having to guess from the
    // percentage alone. Takes priority over everything below (dismiss
    // fade/night light/ramp) while actively editing this one item.
    uint8_t previewByte = (uint8_t)(getLightIntensityPreviewPercent() / 100.0f * 255.0f);
    wakeupColor = dimColor(wakeupSunriseColor(sunriseColor(1.0f), 1.0f), previewByte);
  } else if (isEditingNightlightIntensity()) {
    // Live preview of the manual night light's brightness at whatever
    // intensity is currently being dialed in. The manual nightlight
    // uses its own selected color and is shown full-on for preview.
    uint8_t previewByte = (uint8_t)(getNightlightIntensityPreviewPercent() / 100.0f * 255.0f);
    wakeupColor = dimColor(nightlightPresetColor(), previewByte);
  } else if (dismissFadeStartMs != 0 && millis() - dismissFadeStartMs < kDismissHoldMs + kDismissFadeMs) {
    unsigned long elapsed = millis() - dismissFadeStartMs;
    if (elapsed < kDismissHoldMs) {
      wakeupColor = dismissFadeFromColor; // hold steady, fade hasn't started yet
    } else {
      float fadeFraction = (float)(elapsed - kDismissHoldMs) / (float)kDismissFadeMs;
      wakeupColor = dimColor(dismissFadeFromColor, (uint8_t)(255.0f * (1.0f - fadeFraction)));
    }
  } else if (nightLightActive()) {
    wakeupColor = dimColor(nightlightPresetColor(), nightLightBrightness());
  } else if (getLightEnabled() && getNextAlarm(now, nextRampAlarm, nextRampMinutes)) {
    // getNextAlarm(), not just getLightEnabled() ("Wake-up" > 0%)
    // — aborts the ramp (not faded, cuts on the very next frame) the
    // moment there's no enabled alarm left to build toward, since the
    // ramp builds toward a specific alarm that, disabled, is no longer
    // going to fire. Explicit request.
    // Targets the *next occurrence* of any enabled alarm (honoring its
    // daysMask) rather than fixed alarm 0 — multi-alarm rework.
    int durationMin = getLightDurationMinutes();
    if (durationMin > 0) {
      // Recomputed at most every kRampUpdateIntervalMs, not every
      // loop() iteration/every real second — plenty smooth (see its
      // comment) without needlessly recalculating and re-sending to
      // the strip far more often than the eye can tell apart.
      if (millis() - lastRampUpdateMs >= kRampUpdateIntervalMs) {
        lastRampUpdateMs = millis();
        long secondsUntilAlarm = (long)nextRampMinutes * 60L - now.tm_sec;
        long durationSec = (long)durationMin * 60L;
        Serial.printf("[Light] ramp check: secondsUntilAlarm=%ld durationSec=%ld alarm=%02d:%02d now=%02d:%02d:%02d\n",
                      secondsUntilAlarm, durationSec, nextRampAlarm.hour, nextRampAlarm.minute, now.tm_hour, now.tm_min,
                      now.tm_sec);
        if (secondsUntilAlarm <= durationSec) {
          float elapsedFraction = 1.0f - (float)secondsUntilAlarm / (float)durationSec;
          if (elapsedFraction < 0.0f) elapsedFraction = 0.0f;
          uint8_t intensityByte = (uint8_t)(getLightIntensityPercent() / 100.0f * 255.0f);
          cachedRampColor = dimColor(wakeupSunriseColor(sunriseColor(elapsedFraction), elapsedFraction), intensityByte);
        } else {
          cachedRampColor = CRGB::Black;
        }
      }
      wakeupColor = cachedRampColor;
    }
  }
  if (!(wakeupColor == lastWakeupColor)) {
    setSegment(kWakeupSegmentStart, kWakeupSegmentCount, wakeupColor);
    lastWakeupColor = wakeupColor;
    changed = true;
  }

  if (changed) FastLED.show();
}
