#include <Arduino.h>
#include <SD.h>
#include <WebServer.h>

#include "CydSdFirmware.hpp"
#include "CydSdWeb.hpp"
#include "CydSpi.hpp"

namespace {
constexpr size_t rowsPerPage = 30;
String actionToken;

String parentPath(const String &path) {
  const int slash = path.lastIndexOf('/');
  return slash <= 0 ? String("/") : path.substring(0, slash);
}

String appendName(const String &dir, const String &name) {
  return dir == "/" ? dir + name : dir + "/" + name;
}

bool validName(const String &name) {
  if (name.isEmpty() || name.length() > 255 || name.endsWith(".") || name.endsWith(" ")) return false;
  for (size_t i = 0; i < name.length(); ++i) {
    const unsigned char c = name[i];
    if (c < 32 || c == 127 || strchr("/\\:*?\"<>|", c)) return false;
  }
  return true;
}

bool validPath(const String &path) {
  if (path == "/") return true;
  if (path.isEmpty() || path[0] != '/' || path.length() > 512) return false;
  size_t start = 1;
  for (;;) {
    const int slash = path.indexOf('/', start);
    if (slash < 0) return validName(path.substring(start));
    if (!validName(path.substring(start, slash))) return false;
    start = slash + 1;
  }
}

bool privatePath(const String &path) {
  return path.equalsIgnoreCase("/deskbuddy.ini");
}

String html(const String &value) {
  String out = value;
  out.replace("&", "&amp;");
  out.replace("<", "&lt;");
  out.replace(">", "&gt;");
  out.replace("'", "&#39;");
  out.replace("\"", "&quot;");
  return out;
}

String urlEncode(const String &value) {
  static constexpr char digits[] = "0123456789ABCDEF";
  String out;
  for (size_t i = 0; i < value.length(); ++i) {
    const unsigned char c = value[i];
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
        (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
      out += static_cast<char>(c);
    } else {
      out += '%';
      out += digits[c >> 4];
      out += digits[c & 15];
    }
  }
  return out;
}

void redirectToFolder(WebServer &server, const String &dir) {
  server.sendHeader("Location", "/sd?dir=" + urlEncode(dir));
  server.send(303, "text/plain", "Saved");
}

bool checkCard(WebServer &server, bool busy) {
  if (!busy) return true;
  server.send(409, "text/plain", "Stop SD audio or wait for its file list to finish, then retry.");
  return false;
}

// Match the actual directory entry to avoid access through a FAT short-name alias.
bool isListedFile(const String &path) {
  File dir = SD.open(parentPath(path));
  if (!dir || !dir.isDirectory()) return false;
  for (;;) {
    bool directory = false;
    const String entry = dir.getNextFileName(&directory);
    if (entry.isEmpty()) return false;
    if (!directory && entry.equalsIgnoreCase(path)) return !privatePath(entry);
  }
}

String fileAction(const char *endpoint, const char *label, const char *prompt, const String &escapedPath) {
  return String("<form method='post' action='") + endpoint + "' onsubmit=\"return confirm('" + prompt + "')\">"
         "<input type='hidden' name='key' value='" + actionToken + "'>"
         "<input type='hidden' name='path' value='" + escapedPath + "'>"
         "<button type='submit'>" + label + "</button></form>";
}

void listFiles(WebServer &server) {
  const String dir = server.hasArg("dir") ? server.arg("dir") : String("/");
  const String pageArg = server.arg("page");
  const long page = pageArg.toInt();
  if (!validPath(dir) || page < 0 || page > 100000) {
    server.send(400, "text/plain", "Invalid SD folder or page.");
    return;
  }

  CydSpiLock card(CydSpiDevice::Sd);
  if (!mountCydSdCard(card)) {
    server.send(503, "text/plain", "SD card unavailable.");
    return;
  }
  File folder = SD.open(dir);
  if (!folder || !folder.isDirectory()) {
    server.send(404, "text/plain", "SD folder unavailable.");
    return;
  }

  server.sendHeader("Cache-Control", "no-store");
  server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server.send(200, "text/html; charset=utf-8", "");
  server.sendContent_P(PSTR("<!doctype html><html lang='en'><meta charset='utf-8'>"
      "<meta name='viewport' content='width=device-width,initial-scale=1'><title>SD Card · DeskBuddy</title>"
      "<style>body{font:16px system-ui;color:#edf2f7;background:#101827;max-width:46rem;margin:2rem auto;padding:0 1rem}"
      "a{color:#8bd8fb}h1{margin:.8rem 0 .3rem}p{color:#bccbdd}form{margin:0}"
      "button,input{font:inherit}button{color:#edf2f7;background:#24354b;border:1px solid #475c77;border-radius:.4rem;padding:.35rem .6rem}"
      ".file{display:flex;align-items:center;gap:.5rem;flex-wrap:wrap;min-height:2.4rem;padding:.4rem 0;border-top:1px solid #314259}"
      ".name{flex:1 1 14rem;overflow-wrap:anywhere}.upload{display:flex;gap:.6rem;flex-wrap:wrap;margin:1rem 0}"
      ".rename summary{color:#8bd8fb;cursor:pointer}.rename[open]{flex-basis:100%}"
      ".rename form{display:flex;align-items:end;gap:.5rem;flex-wrap:wrap;margin:.5rem 0}"
      "nav a{margin-right:.8rem}</style><a href='/'>Settings</a><h1>SD Card</h1>"));
  server.sendContent("<p>Folder <strong>" + html(dir) + "</strong></p>");
  const String encodedDir = urlEncode(dir);
  if (dir != "/") server.sendContent("<p><a href='/sd?dir=" + urlEncode(parentPath(dir)) + "'>Parent folder</a></p>");
  server.sendContent("<form class='upload' action='/sd/upload?key=" + actionToken + "&amp;dir=" + encodedDir +
                     "' method='post' enctype='multipart/form-data'><label>File <input type='file' name='file' required></label>"
                     "<button type='submit'>Upload</button></form>");

  size_t index = 0;
  size_t shown = 0;
  bool more = false;
  const size_t first = static_cast<size_t>(page) * rowsPerPage;
  while (server.client().connected()) {
    bool directory = false;
    const String path = folder.getNextFileName(&directory);
    if (path.isEmpty()) break;
    if (!validPath(path) || privatePath(path)) continue;
    if (index++ < first) continue;
    if (shown == rowsPerPage) {
      more = true;
      break;
    }
    const String name = html(path.substring(path.lastIndexOf('/') + 1));
    const String link = urlEncode(path);
    if (directory) {
      server.sendContent("<div class='file'><a class='name' href='/sd?dir=" + link + "'>" + name + "/</a></div>");
    } else {
      server.sendContent("<div class='file'><span class='name'>" + name +
                         "</span><a href='/sd/download?path=" + link + "'>Download</a>");
      const String escaped = html(path);
      server.sendContent("<details class='rename'><summary>Rename</summary><form method='post' action='/sd/rename'>"
                         "<input type='hidden' name='key' value='" + actionToken + "'>"
                         "<input type='hidden' name='path' value='" + escaped + "'>"
                         "<label>New filename <input name='name' required maxlength='255' value='" + name + "'></label>"
                         "<button type='submit'>Save</button></form></details>");
      if (isSdFirmwarePath(path)) {
        server.sendContent(fileAction("/sd/flash", "Flash", "Install this firmware and restart DeskBuddy?", escaped));
      }
      server.sendContent(fileAction("/sd/delete", "Delete", "Delete this file from the SD card?", escaped));
      server.sendContent("</div>");
    }
    ++shown;
  }
  if (!shown) server.sendContent("<p>No files to display.</p>");
  server.sendContent("<nav aria-label='Pages'>");
  const String pageLink = "<a href='/sd?dir=" + encodedDir + "&amp;page=";
  if (page > 0) server.sendContent(pageLink + String(page - 1) + "'>Previous</a>");
  if (more) server.sendContent(pageLink + String(page + 1) + "'>Next</a>");
  server.sendContent("</nav></html>");
  server.sendContent("");
}

enum class FileAction { Download, Rename, Delete, Flash };

void handleFile(WebServer &server, FileAction action, SdFirmwareProgress progress = nullptr) {
  if (action != FileAction::Download && server.arg("key") != actionToken) {
    server.send(403, "text/plain", "Reload the SD Card page and try again.");
    return;
  }
  const String path = server.arg("path");
  if (path == "/" || !validPath(path) || privatePath(path)) {
    server.send(400, "text/plain", "Invalid or protected SD file.");
    return;
  }

  {
    CydSpiLock card(CydSpiDevice::Sd);
    if (!mountCydSdCard(card) || !isListedFile(path)) {
      server.send(404, "text/plain", "SD file unavailable.");
      return;
    }
    if (action == FileAction::Download) {
      File file = SD.open(path, FILE_READ);
      if (!file) {
        server.send(404, "text/plain", "SD file unavailable.");
        return;
      }
      server.sendHeader("Content-Disposition", "attachment; filename*=UTF-8''" + urlEncode(path.substring(path.lastIndexOf('/') + 1)));
      server.sendHeader("Cache-Control", "no-store");
      server.streamFile(file, "application/octet-stream");
      return;
    }
    if (action == FileAction::Rename) {
      const String dir = parentPath(path);
      const String name = server.arg("name");
      const String target = appendName(dir, name);
      if (!validName(name) || !validPath(target) || privatePath(target)) {
        server.send(400, "text/plain", "Invalid or protected filename.");
        return;
      }
      if (path != target) {
        if (!path.equalsIgnoreCase(target) && SD.exists(target)) {
          server.send(409, "text/plain", "A file or folder with that name already exists.");
          return;
        }
        if (!SD.rename(path, target)) {
          server.send(500, "text/plain", "Could not rename the SD file.");
          return;
        }
      }
      redirectToFolder(server, dir);
      return;
    }
    if (action == FileAction::Delete) {
      if (!SD.remove(path)) {
        server.send(500, "text/plain", "Could not delete the SD file.");
        return;
      }
      redirectToFolder(server, parentPath(path));
      return;
    }
  }

  if (const char *error = installSdFirmware(path, progress)) {
    server.send(422, "text/plain", error);
    return;
  }
  server.sendHeader("Connection", "close");
  server.send(200, "text/plain", "Firmware installed. DeskBuddy is restarting.");
  delay(500);
  ESP.restart();
}

class SdUploadHandler : public RequestHandler {
 public:
  explicit SdUploadHandler(bool (*cardBusy)()) : cardBusy(cardBusy) {}

  bool canHandle(HTTPMethod method, String uri) override { return method == HTTP_POST && uri == "/sd/upload"; }
  bool canUpload(String uri) override { return uri == "/sd/upload"; }
  bool canRaw(String uri) override { return uri == "/sd/upload"; }

  void upload(WebServer &server, String, HTTPUpload &upload) override {
    CydSpiLock card(CydSpiDevice::Sd);
    switch (upload.status) {
      case UPLOAD_FILE_START:
        if (seenFile) {
          clear();
          fail(400, "Upload one file per request.");
        } else {
          seenFile = true;
          begin(server, upload, card);
        }
        break;
      case UPLOAD_FILE_WRITE:
        if (file && file.write(upload.buf, upload.currentSize) != upload.currentSize) {
          clear();
          fail(507, "Could not write the SD file. Check available space.");
        }
        break;
      case UPLOAD_FILE_END:
        if (file) {
          file.close();
          File check = SD.open(temp, FILE_READ);
          complete = check && check.size() == upload.totalSize;
          check.close();
          if (!complete) fail(507, "The SD file could not be saved completely.");
        }
        break;
      case UPLOAD_FILE_ABORTED:
        clear();
        resetState();
        break;
    }
  }

  bool handle(WebServer &server, HTTPMethod method, String uri) override {
    if (!canHandle(method, uri)) return false;
    if (complete) {
      CydSpiLock card(CydSpiDevice::Sd);
      if (!SD.exists(destination) && SD.rename(temp, destination)) {
        temp = "";
        redirectToFolder(server, parentPath(destination));
      } else {
        fail(409, "Could not save that name. An existing file was left in place.");
      }
    }
    if (errorCode) server.send(errorCode, "text/plain", errorMessage);
    else if (!complete) server.send(400, "text/plain", "Select a file to upload.");
    cleanUp();
    return true;
  }

  void cleanUp() {
    if (!seenFile) return;
    if (file || !temp.isEmpty()) {
      CydSpiLock card(CydSpiDevice::Sd);
      clear();
    }
    resetState();
  }

 private:
  bool (*cardBusy)();
  File file;
  String temp;
  String destination;
  bool seenFile = false;
  bool complete = false;
  int errorCode = 0;
  const char *errorMessage = nullptr;

  void fail(int code, const char *message) {
    errorCode = code;
    errorMessage = message;
  }

  void begin(WebServer &server, const HTTPUpload &upload, CydSpiLock &card) {
    if (server.arg("key") != actionToken) return fail(403, "Reload the SD Card page and try again.");
    if (cardBusy()) return fail(409, "Stop SD audio or wait for its file list to finish, then retry.");
    const String dir = server.arg("dir");
    if (!validPath(dir) || !validName(upload.filename)) return fail(400, "Invalid SD file name or folder.");
    destination = appendName(dir, upload.filename);
    if (!validPath(destination) || privatePath(destination)) return fail(400, "Invalid or protected SD file.");
    if (!mountCydSdCard(card)) return fail(503, "SD card unavailable.");
    if (SD.exists(destination)) return fail(409, "A file with that name already exists.");
    File folder = SD.open(dir);
    const bool validFolder = folder && folder.isDirectory();
    folder.close();
    if (!validFolder) return fail(404, "SD folder unavailable.");
    char scratch[24];
    snprintf(scratch, sizeof(scratch), "/.db%08lx.tmp", static_cast<unsigned long>(esp_random()));
    if (SD.exists(scratch)) return fail(409, "Could not reserve an upload file. Retry the upload.");
    temp = scratch;
    file = SD.open(temp, FILE_WRITE);
    if (!file) fail(507, "Could not create an upload file on the SD card.");
  }

  void clear() {
    file.close();
    if (!temp.isEmpty()) SD.remove(temp);
    temp = "";
    complete = false;
  }

  void resetState() {
    destination = "";
    seenFile = false;
    complete = false;
    errorCode = 0;
    errorMessage = nullptr;
  }
};
SdUploadHandler *sdUpload = nullptr;
}  // namespace

void setupSdWeb(WebServer &server, bool (*cardBusy)(), SdFirmwareProgress progress) {
  actionToken = String(esp_random(), HEX);
  server.on("/sd", HTTP_GET, [&server, cardBusy]() {
    if (checkCard(server, cardBusy())) listFiles(server);
  });
  sdUpload = new SdUploadHandler(cardBusy);
  server.addHandler(sdUpload);
  server.on("/sd/download", HTTP_GET, [&server, cardBusy]() {
    if (checkCard(server, cardBusy())) handleFile(server, FileAction::Download);
  });
  server.on("/sd/rename", HTTP_POST, [&server, cardBusy]() {
    if (checkCard(server, cardBusy())) handleFile(server, FileAction::Rename);
  });
  server.on("/sd/delete", HTTP_POST, [&server, cardBusy]() {
    if (checkCard(server, cardBusy())) handleFile(server, FileAction::Delete);
  });
  server.on("/sd/flash", HTTP_POST, [&server, cardBusy, progress]() {
    if (checkCard(server, cardBusy())) handleFile(server, FileAction::Flash, progress);
  });
}

void cleanUpSdUpload() {
  if (sdUpload) sdUpload->cleanUp();
}
