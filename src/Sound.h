#pragma once

#include <WString.h>

// Alarm sound via the MAX98357A I2S amp (Stap 2). Plays an uploaded
// /sounds/<file> (WAV/MP3), an embedded ambient loop, or the embedded
// Tone (also used if the selected file is missing). See "Volume" for
// the amplitude control.
//
// The actual decode/feed work runs on its own dedicated FreeRTOS task
// (Sound.cpp's audioTaskFn(), same core as Arduino's loopTask, one
// priority level above it — see the comment at its
// xTaskCreatePinnedToCore() call for the full reasoning), independent
// of main.cpp's loop() — this is what lets alarm audio keep playing
// smoothly even while loop() is stuck inside a blocking e-paper
// refresh. That same task keeps the global/default sound preloaded and
// paused in the background whenever nothing's ringing — see
// invalidatePreloadedSound() below. Alarms with a different
// per-alarm choice load that sound when they start.

void initSound();

// Call on every loop() iteration, regardless of mode. Just flips a
// flag the audio task reads (cheap, non-blocking, near-instant) —
// actual playback start/stop happens on that task within a couple ms.
void updateAlarmSound(bool playing);

// Requests an immediate stop and waits briefly until the dedicated audio
// task has torn down playback. Used by alert dismissal/snooze before a
// potentially blocking display refresh, so old I2S samples cannot keep
// playing while the screen updates.
void stopAlarmSoundNow();

// Temporarily use a selected sound for a web alert or scheduled alarm
// without changing the global/default sound setting.
void setSoundOverride(const String &filename);
void clearSoundOverride();

// True once the currently-starting/current playback session has real
// decoded audio in the I2S DMA queue (not just "a session object
// exists") — see Sound.cpp's audioTaskFn for why this distinction
// matters. Used by main.cpp's enterRinging() to avoid starting its own
// CPU-heavy screen refresh before sound has actually, audibly started.
bool isAudioAudible();

// Call whenever the selected sound (Settings' "Sound" item) or the set
// of files on the SD card (upload/delete) may have changed. Tells the
// background preload (see initSound()) to reload on its next idle
// cycle rather than keep serving a now-stale preloaded session.
void invalidatePreloadedSound();
