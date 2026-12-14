#pragma once

#include <Arduino.h>

#include <WebServer.h>

// Registers sound-management endpoints on the main admin server.
void registerSoundUploadRoutes(WebServer &server);

// Ensures the SD-card sound directory exists when entering upload mode.
void beginSoundUpload();
void endSoundUpload();

// For the upload screen: the URL to browse to, and a short status
// line ("Waiting for a file..." / "Uploading" / "Upload complete").
String getSoundUploadUrl();
String getSoundUploadStatusLine();

// True from the moment a file starts uploading until it finishes (or
// fails) — drives the progress bar shown under the status line on the
// upload screen (EpaperDisplay.cpp).
bool isSoundUploadInProgress();

// 0..1 — how far the current upload has progressed, estimated from the
// request's Content-Length header vs. bytes received so far. 0 if
// unknown (e.g. the browser didn't send Content-Length).
float getSoundUploadProgress();
