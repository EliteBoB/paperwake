#include "SoundUpload.h"

#include <SD.h>
#include <WebServer.h>

#include "AlarmSettings.h"
#include "EpaperDisplay.h"
#include "SdCard.h"
#include "UiStrings.h"
#include "SettingsMenu.h"
#include "Sound.h"
#include "WebAdmin.h"

namespace {

constexpr const char *kSoundsDir = "/sounds";

bool isBuiltinSoundName(const String &name) {
  return name == "Birds" || name == "Brook" || name == "Ocean" || name == "Rain";
}

bool isBuiltinAsset(const String &name) {
  return name.startsWith("_builtin_") && name.endsWith(".pcm");
}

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

WebServer *routeServer = nullptr;
File uploadFile;
String statusLine = strings().uploadWaiting;
bool uploadInProgress = false;
bool handlersRegistered = false;
bool uploadScreenActive = false;
bool uploadRejected = false;
bool uploadFailed = false;
int uploadRejectedStatus = 409;
String uploadRejectedMessage;
unsigned long uploadStartMs = 0;
unsigned long sdWriteTotalMs = 0; // cumulative time spent inside File::write() this upload
String uploadTargetPath; // "/sounds/<name>", decided at UPLOAD_FILE_START
size_t uploadExpectedBytes = 0; // from the request's Content-Length header; 0 = unknown
float uploadProgress = 0.0f; // 0..1, see getSoundUploadProgress()

void updateUploadScreenStatus() {
  if (uploadScreenActive) updateUploadStatusPartial();
}

bool ensureSoundsDirectory() {
  sdLock();
  bool ready = SD.exists(kSoundsDir) || SD.mkdir(kSoundsDir);
  sdUnlock();
  return ready;
}

// Keeps filenames filesystem- and display-safe: only alnum/./-/_,
// anything else becomes '_', capped at a reasonable length (the
// original name is what's shown both here and in the settings menu's
// "Sound" row, which has limited width).
String sanitizeFilename(const String &original) {
  String name = original;
  int lastSlash = name.lastIndexOf('/');
  if (lastSlash >= 0) name = name.substring(lastSlash + 1); // strip any path the browser sent
  if (name.length() > 40) name = name.substring(name.length() - 40); // keep the extension end
  String out;
  for (size_t i = 0; i < name.length(); i++) {
    char c = name[i];
    bool ok = isalnum((unsigned char)c) || c == '.' || c == '-' || c == '_';
    out += ok ? c : '_';
  }
  if (out.length() == 0) out = "sound.wav";
  return out;
}

// Finds a free path under /sounds/ for `sanitizedName`, appending
// "_1", "_2", ... before the extension if that name is already taken
// — never overwrites an existing file. Since this always returns a
// name that doesn't exist yet, nothing existing is ever at risk from
// a new upload, successful or not (a failed/aborted one just cleans
// up its own never-before-existing partial file, same as any other).
String uniqueTargetPath(const String &sanitizedName) {
  sdLock(); // see SdCard.h — shared with Sound.cpp's background preload
  String path = String(kSoundsDir) + "/" + sanitizedName;
  if (SD.exists(path)) {
    int dot = sanitizedName.lastIndexOf('.');
    String base = dot >= 0 ? sanitizedName.substring(0, dot) : sanitizedName;
    String ext = dot >= 0 ? sanitizedName.substring(dot) : "";
    bool found = false;
    for (int n = 1; n < 1000; n++) {
      String candidate = String(kSoundsDir) + "/" + base + "_" + String(n) + ext;
      if (!SD.exists(candidate)) {
        path = candidate;
        found = true;
        break;
      }
    }
    // else: pathological fallback (1000 same-named files) — just overwrite `path` as-is
    (void)found;
  }
  sdUnlock();
  return path;
}

// Renders the sound list as one big radio-button form (selects the
// active alarm sound, POSTs to /select) — "Tone" (the generated-tone
// fallback) is always included as a selectable option, same as in the
// physical Settings menu's Sound picker. Rename/Delete can't be nested
// forms inside that big one (invalid HTML), so each row's Rename/
// Delete buttons are plain type='button's that submit a small,
// separate, hidden form placed after the big form's closing tag,
// referenced by id. Rename asks for the new name via a JS prompt()
// rather than an inline text field, per explicit feedback.
void appendSoundListHtml(String &html) {
  String currentSelection = getSelectedSoundFile();
  String hiddenForms;

  refreshSoundChoices();
  html += "<form method='POST' action='/sounds/select'><ul>";
  int idx = 0;
  for (int choice = 0; choice < getSoundChoiceCount(); choice++) {
    String name = getSoundChoiceFile(choice);
    String label = name.length() ? name : String("Tone");
    String id = String(idx++);
    String safeName = escapeHtml(name);
    String safeLabel = escapeHtml(label);
    html += "<li><span><label class='inline'><input type='radio' name='file' value='" + safeName + "'";
    if (name == currentSelection) html += " checked";
    html += "> " + safeLabel + "</label></span>";
    bool builtin = isBuiltinSoundName(name);
    if (name.length() && !builtin) {
      html += "<span class='actions'><button class='secondary' type='button' data-name='" + safeName +
              "' onclick=\"var n=prompt('New name:',this.dataset.name);"
              "if(n){document.getElementById('rn_" + id + "').value=n;"
              "document.getElementById('rf_" + id + "').submit();}\">Rename</button>"
              "<button class='danger' type='button' onclick=\"if(confirm('Delete this sound?'))"
              "document.getElementById('del_" + id + "').submit()\">Delete</button></span>";
      hiddenForms += "<form id='rf_" + id +
                     "' style='display:none' method='POST' action='/sounds/rename'>"
                     "<input type='hidden' name='oldName' value='" +
                     safeName + "'><input type='hidden' name='newName' id='rn_" + id + "'></form>";
      hiddenForms += "<form id='del_" + id +
                     "' style='display:none' method='POST' action='/sounds/delete'>"
                     "<input type='hidden' name='file' value='" +
                     safeName + "'></form>";
    }
  }
  html += "</ul><button type='submit'>Set as alarm sound</button></form>";
  html += hiddenForms;
}

void handleRoot() {
  if (webAdminIsBusy()) {
    routeServer->send(409, "text/html",
                      webAdminPage("PaperWake sounds",
                                   "<section class='card'><h2 class='warn'>Clock is busy</h2>"
                                   "<p>Sound management is unavailable during an active alert.</p>"
                                   "<a href='/'>Back to home</a></section>"));
    return;
  }
  String html = "<section class='card'><h1>Sounds</h1><p>Manage the sound used for scheduled alarms, or upload audio to the SD card.</p>";
  html += "<h2>Alarm sound</h2>";
  appendSoundListHtml(html);
  html +=
      "</section><section class='card'><h2>Upload audio</h2>"
      "<p>Choose a WAV or MP3 file. Existing files are kept; duplicate names are saved with a number.</p>"
      "<form method='POST' action='/sounds/upload' enctype='multipart/form-data'>"
      "<label for='sound-file'>Audio file</label><input id='sound-file' type='file' name='file' accept='.wav,.mp3,audio/wav,audio/mpeg' "
      "onchange=\"document.getElementById('uploadBtn').disabled = !this.files.length\">"
      "<button type='submit' id='uploadBtn' disabled>Upload audio</button>"
      "</form></section>";
  routeServer->send(200, "text/html", webAdminPage("PaperWake sounds", html));
}

void handleUploadDone() {
  if (uploadRejected) {
    uploadRejected = false;
    routeServer->send(uploadRejectedStatus, "text/html",
                      webAdminPage("PaperWake sounds", String("<section class='card'><h2 class='warn'>Upload failed</h2><p>") +
                                                            escapeHtml(uploadRejectedMessage) +
                                                            "</p><a href='/sounds'>Back to sounds</a></section>"));
    return;
  }
  routeServer->send(200, "text/html",
                    webAdminPage("PaperWake sounds",
                                 "<section class='card'><h2>Upload complete</h2>"
                                 "<p>Your audio is stored on the SD card.</p><a href='/sounds'>Back to sounds</a></section>"));
}

void handleFileUpload() {
  HTTPUpload &upload = routeServer->upload();
  if (upload.status == UPLOAD_FILE_START) {
    if (webAdminIsBusy()) {
      uploadRejected = true;
      uploadRejectedStatus = 409;
      uploadRejectedMessage = "Wait until the current alert is silenced before changing sounds.";
      uploadTargetPath = "";
      return;
    }
    uploadRejected = false;
    uploadFailed = false;
    uploadRejectedMessage = "";
    if (!ensureSoundsDirectory()) {
      uploadRejected = true;
      uploadRejectedStatus = 503;
      uploadRejectedMessage = "The SD card is unavailable or could not create the sounds directory.";
      uploadTargetPath = "";
      return;
    }
    if (upload.filename.length() == 0) {
      // Form submitted with no file actually chosen — previously this
      // still created a file (sanitizeFilename("") falls back to
      // "sound.wav"), a 0-byte placeholder with a misleading name.
      // Skip it entirely instead.
      uploadTargetPath = "";
      uploadRejected = true;
      uploadRejectedStatus = 400;
      uploadRejectedMessage = "Choose an audio file before uploading.";
      statusLine = strings().uploadNoFile;
      updateUploadScreenStatus();
      return;
    }
    uploadTargetPath = uniqueTargetPath(sanitizeFilename(upload.filename));
    sdLock(); // see SdCard.h — shared with Sound.cpp's background preload
    uploadFile = SD.open(uploadTargetPath, FILE_WRITE);
    sdUnlock();
    if (!uploadFile) {
      uploadRejected = true;
      uploadRejectedStatus = 503;
      uploadRejectedMessage = "Could not create the audio file on the SD card.";
      uploadTargetPath = "";
      return;
    }
    statusLine = strings().uploadUploading;
    uploadInProgress = true;
    uploadStartMs = millis();
    sdWriteTotalMs = 0;
    // Content-Length is the whole multipart request body (a little
    // larger than the file itself, due to the multipart boundaries/
    // headers around it) — close enough for a progress estimate.
    // Requires registerSoundUploadRoutes() to collect this header once.
    String contentLength = routeServer->header("Content-Length");
    uploadExpectedBytes = contentLength.length() ? (size_t)contentLength.toInt() : 0;
    uploadProgress = 0.0f;
    // WebServer::handleClient() processes an entire upload inside one
    // blocking call — main.cpp's loop() (and its usual "status changed,
    // redraw" polling) never regains control until the whole transfer
    // finishes, so it can never observe this status on its own. Drawn
    // directly from here instead, the only place with control while a
    // transfer is actually in progress.
    updateUploadScreenStatus();
  } else if (upload.status == UPLOAD_FILE_WRITE) {
    if (uploadTargetPath.length() == 0) return; // no file was selected — see UPLOAD_FILE_START above
    if (uploadFailed) return;
    if (uploadFile) {
      sdLock(); // see SdCard.h — shared with Sound.cpp's background preload
      unsigned long writeStart = millis();
      size_t bytesWritten = uploadFile.write(upload.buf, upload.currentSize);
      sdWriteTotalMs += millis() - writeStart;
      sdUnlock();
      if (bytesWritten != upload.currentSize) {
        uploadFailed = true;
        uploadRejectedMessage = "The SD card could not write the complete audio file.";
      }
    }
    // Logged here (not just once at the end) specifically to answer
    // "is this progressing at all, or truly stuck?" — a fully silent
    // multi-minute upload with nothing printed here would point at
    // handleFileUpload() itself not being called repeatedly, rather
    // than just slow SD writes.
    static uint32_t chunkCount = 0;
    static unsigned long lastProgressLogMs = 0;
    chunkCount++;
    if (uploadExpectedBytes > 0) {
      uploadProgress = (float)upload.totalSize / (float)uploadExpectedBytes;
      if (uploadProgress > 1.0f) uploadProgress = 1.0f; // Content-Length includes multipart overhead the file part won't reach
    }
    if (millis() - lastProgressLogMs >= 1000) {
      lastProgressLogMs = millis();
      Serial.printf("[SoundUpload] ...%u bytes so far (%u chunks, %lums total SD write time, %.0f%%)\n",
                    (unsigned)(upload.totalSize), (unsigned)chunkCount, sdWriteTotalMs, uploadProgress * 100.0f);
      // Throttled to ~1/sec, same as the log above — a partial e-paper
      // refresh takes real time itself, so redrawing on every chunk
      // would slow the transfer down rather than just reflect it.
      updateUploadScreenStatus();
    }
  } else if (upload.status == UPLOAD_FILE_END) {
    if (uploadTargetPath.length() == 0) return; // no file was selected — see UPLOAD_FILE_START above
    if (uploadFile) {
      sdLock(); // see SdCard.h — shared with Sound.cpp's background preload
      uploadFile.close();
      if (uploadFailed && SD.exists(uploadTargetPath)) SD.remove(uploadTargetPath);
      sdUnlock();
    }
    if (uploadFailed) {
      uploadRejected = true;
      uploadRejectedStatus = 500;
      statusLine = strings().uploadFailed;
      uploadInProgress = false;
      updateUploadScreenStatus();
      return;
    }
    statusLine = strings().uploadComplete;
    uploadInProgress = false;
    invalidatePreloadedSound();
    updateUploadScreenStatus();
    unsigned long totalMs = millis() - uploadStartMs;
    Serial.printf("[SoundUpload] Saved %s, %u bytes in %lums (SD write time: %lums, %.1f KB/s overall)\n",
                  uploadTargetPath.c_str(), (unsigned)upload.totalSize, totalMs, sdWriteTotalMs,
                  totalMs > 0 ? (upload.totalSize / 1024.0f) / (totalMs / 1000.0f) : 0.0f);
  } else if (upload.status == UPLOAD_FILE_ABORTED) {
    if (uploadTargetPath.length() == 0) return; // no file was selected — see UPLOAD_FILE_START above
    sdLock(); // see SdCard.h — shared with Sound.cpp's background preload
    if (uploadFile) uploadFile.close();
    // Don't leave a truncated/corrupt file behind — it would otherwise
    // sit in the /sounds/ list as if it were a real, selectable sound.
    if (SD.exists(uploadTargetPath)) SD.remove(uploadTargetPath);
    sdUnlock();
    statusLine = strings().uploadFailed;
    uploadInProgress = false;
    uploadRejected = true;
    uploadRejectedStatus = 400;
    uploadRejectedMessage = "The upload was interrupted.";
    Serial.printf("[SoundUpload] Upload aborted, removed partial %s\n", uploadTargetPath.c_str());
    updateUploadScreenStatus();
  }
}

void handleDelete() {
  if (webAdminIsBusy()) {
    routeServer->send(409, "text/html",
                      webAdminPage("PaperWake sounds",
                                   "<section class='card'><h2 class='warn'>Clock is busy</h2>"
                                   "<p>Wait until the current alert is silenced before changing sounds.</p>"
                                   "<a href='/sounds'>Back to sounds</a></section>"));
    return;
  }
  if (routeServer->hasArg("file")) {
    String filename = sanitizeFilename(routeServer->arg("file"));
    String path = String(kSoundsDir) + "/" + filename;
    bool existed = false;
    if (!isBuiltinAsset(filename)) {
      sdLock(); // see SdCard.h — shared with Sound.cpp's background preload
      existed = SD.exists(path);
      if (existed) SD.remove(path);
      sdUnlock();
    }
    if (existed) {
      if (getSelectedSoundFile() == filename) setSelectedSoundFile("");
      for (int i = 0; i < getAlarmCount(); i++) {
        if (hasAlarmSound(i) && getAlarmSound(i) == filename) clearAlarmSound(i);
      }
      statusLine = String(strings().uploadDeletedPrefix) + filename;
      Serial.printf("[SoundUpload] Deleted %s\n", path.c_str());
      invalidatePreloadedSound();
    }
  }
  routeServer->sendHeader("Location", "/sounds");
  routeServer->send(303);
}

void handleRename() {
  if (webAdminIsBusy()) {
    routeServer->send(409, "text/html",
                      webAdminPage("PaperWake sounds",
                                   "<section class='card'><h2 class='warn'>Clock is busy</h2>"
                                   "<p>Wait until the current alert is silenced before changing sounds.</p>"
                                   "<a href='/sounds'>Back to sounds</a></section>"));
    return;
  }
  if (routeServer->hasArg("oldName") && routeServer->hasArg("newName") && routeServer->arg("newName").length() > 0) {
    String oldName = sanitizeFilename(routeServer->arg("oldName"));
    String oldPath = String(kSoundsDir) + "/" + oldName;
    String sanitizedNew = sanitizeFilename(routeServer->arg("newName"));
    // The user isn't expected to type an extension — keep the
    // original one unless they typed a name that already has one.
    if (sanitizedNew.indexOf('.') < 0) {
      int oldDot = oldName.lastIndexOf('.');
      if (oldDot >= 0) sanitizedNew += oldName.substring(oldDot);
    }
    bool oldExists = false;
    if (!isBuiltinAsset(oldName)) {
      sdLock(); // see SdCard.h — shared with Sound.cpp's background preload; uniqueTargetPath() below re-locks (recursive) safely
      oldExists = SD.exists(oldPath);
      sdUnlock();
    }
    if (!oldExists) {
      statusLine = strings().uploadNotFound; 
    } else if (sanitizedNew == oldName) {
      statusLine = strings().uploadNameUnchanged;
    } else {
      // uniqueTargetPath() avoids colliding with a *different*
      // existing file, same as a fresh upload would — not relevant
      // for a no-op rename to the same name, already handled above.
      String newPath = uniqueTargetPath(sanitizedNew);
      sdLock();
      bool renamed = SD.rename(oldPath, newPath);
      sdUnlock();
      if (renamed) {
        String newName = newPath.substring(strlen(kSoundsDir) + 1);
        statusLine = String(strings().uploadRenamedToPrefix) + newName;
        Serial.printf("[SoundUpload] Renamed %s -> %s\n", oldPath.c_str(), newPath.c_str());
        // Keep the active-alarm-sound selection pointed at the same
        // file if it was the one just renamed — selection is stored
        // by filename (SettingsMenu.h), so without this a rename of
        // the currently-selected sound would silently fall back to
        // "Tone" the next time the alarm rings.
        if (getSelectedSoundFile() == oldName) {
          setSelectedSoundFile(newName);
        }
        for (int i = 0; i < getAlarmCount(); i++) {
          if (hasAlarmSound(i) && getAlarmSound(i) == oldName) setAlarmSound(i, newName);
        }
        invalidatePreloadedSound();
      } else {
        statusLine = strings().uploadRenameFailed;
        Serial.printf("[SoundUpload] Rename failed: %s -> %s\n", oldPath.c_str(), newPath.c_str());
      }
    }
  }
  routeServer->sendHeader("Location", "/sounds");
  routeServer->send(303);
}

void handleSelect() {
  if (webAdminIsBusy()) {
    routeServer->send(409, "text/html",
                      webAdminPage("PaperWake sounds",
                                   "<section class='card'><h2 class='warn'>Clock is busy</h2>"
                                   "<p>Wait until the current alert is silenced before changing sounds.</p>"
                                   "<a href='/sounds'>Back to sounds</a></section>"));
    return;
  }
  if (routeServer->hasArg("file")) {
    String file = routeServer->arg("file");
    refreshSoundChoices();
    bool valid = false;
    for (int i = 0; i < getSoundChoiceCount(); i++) {
      if (getSoundChoiceFile(i) == file) valid = true;
    }
    if (valid) {
      setSelectedSoundFile(file);
      invalidatePreloadedSound();
      statusLine = file.length() ? (String(strings().uploadSelectedPrefix) + file) : String(strings().uploadSelectedTone);
      Serial.printf("[SoundUpload] Selected sound: %s\n", file.length() ? file.c_str() : "(Tone)");
    }
  }
  routeServer->sendHeader("Location", "/sounds");
  routeServer->send(303);
}

} // namespace

void registerSoundUploadRoutes(WebServer &server) {
  if (handlersRegistered) return;
  routeServer = &server;
  server.on("/sounds", HTTP_GET, handleRoot);
  server.on("/sounds/upload", HTTP_POST, handleUploadDone, handleFileUpload);
  server.on("/sounds/delete", HTTP_POST, handleDelete);
  server.on("/sounds/rename", HTTP_POST, handleRename);
  server.on("/sounds/select", HTTP_POST, handleSelect);
  static const char *kHeadersToCollect[] = {"Content-Length"};
  server.collectHeaders(kHeadersToCollect, 1);
  handlersRegistered = true;
}

void beginSoundUpload() {
  statusLine = "Waiting for a file...";
  uploadScreenActive = true;
  uploadInProgress = false;
  uploadProgress = 0.0f;
  if (!ensureSoundsDirectory()) {
    statusLine = "SD card unavailable";
    Serial.println("[SoundUpload] Could not create /sounds on the SD card");
  }
}

void endSoundUpload() { uploadScreenActive = false; }

String getSoundUploadUrl() {
  String base = getWebAdminUrl();
  if (!base.length()) base = "http://paperwake.local/";
  return base + "sounds";
}

String getSoundUploadStatusLine() { return statusLine; }

bool isSoundUploadInProgress() { return uploadInProgress; }

float getSoundUploadProgress() { return uploadProgress; }
