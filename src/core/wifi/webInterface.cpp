// WebUI for the phone: files, notes, remote screen. The page itself lives in embedded_resources/web_interface.
//
//   GET  /                      page (login page without a session), /?k=KEY logs in from the QR code
//   POST /login                 username, password (form)
//   GET  /api/info              version, free space, battery
//   GET  /api/list?p=DIR        {"items":[[name, size or -1 for a folder], ...]}
//   GET  /api/file?p=FILE       contents
//   POST /api/upload?p=FILE     raw body. replace=1 overwrites, otherwise a free name is chosen
//   POST /api/op?op=mkdir|move|delete&p=PATH[&to=PATH]
//   GET  /api/job               state of the last delete
//   POST /api/login             username, password (form): changes them
//   GET  /getscreen, POST /cm   remote screen and serial commands
//
// Paths are "/sd/..." for the card and "/littlefs/..." for the internal memory.
#include "webInterface.h"
#include "core/kbd_events.h"
#include "core/sd_functions.h"
#include "core/serialcmds.h"
#include "core/settings.h"
#include "core/utils.h"
#include "core/wifi/wifi_common.h"
#include "modules/pocket/fsops.h"
#include "modules/pocket/logic/utf8.h"
#include "modules/pocket/phone_screen.h"
#include "modules/pocket/plat.h"
#include "modules/pocket/settings_api.h"
#include "modules/pocket/shell.h"
#include "modules/pocket/ui.h"
#include "modules/pocket/web_server.h"
#include "webFiles.h"
#include <AsyncTCP.h>
#include <ESPAsyncWebServer.h>
#include <ESPmDNS.h>
#include <LittleFS.h>
#include <SD.h>
#include <WiFi.h>
#include <dirent.h>
#include <fcntl.h>
#include <ff.h>
#include <globals.h>
#include <atomic>
#include <map>
#include <mutex>
#include <sys/stat.h>
#include <unistd.h>

AsyncWebServer *server = nullptr;

namespace {

const char *HOST = "bruce";
bool mdnsRunning = false;
bool apMode = false;
bool keepWifi = false; // the network was in use before the WebUI
String qrKey; // new one for every start of the server

// ---------------------------------------------------------------- state shared with the screen
std::mutex stateLock;
web::Activity current;

void setActivity(const std::string &name, int percent) {
    std::lock_guard<std::mutex> l(stateLock);
    if (current.name == name && current.percent == percent) return;
    current.name = name;
    current.percent = percent;
    current.changes++;
}

String randomKey(int length) {
    static const char chars[] = "abcdefghijkmnpqrstuvwxyzABCDEFGHJKLMNPQRSTUVWXYZ23456789";
    String s;
    for (int i = 0; i < length; i++) s += chars[esp_random() % (sizeof(chars) - 1)];
    return s;
}

// ---------------------------------------------------------------- sessions
String sessionToken(AsyncWebServerRequest *r) {
    const AsyncWebHeader *cookie = r->getHeader("Cookie");
    if (!cookie) return "";
    const String &c = cookie->value();
    int i = c.indexOf("BRUCESESSION=");
    if (i < 0) return "";
    i += 13;
    int end = c.indexOf(';', i);
    return c.substring(i, end < 0 ? c.length() : end);
}

bool authorized(AsyncWebServerRequest *r) {
    String token = sessionToken(r);
    return token.length() > 8 && bruceConfig.isValidWebUISession(token);
}

void fail(AsyncWebServerRequest *r, int code, const char *text) { r->send(code, "text/plain", text); }

void redirect(AsyncWebServerRequest *r, const char *to, const String &cookie = "") {
    AsyncWebServerResponse *res = r->beginResponse(302);
    res->addHeader("Location", to);
    // Lax keeps other web pages from sending commands to the device on behalf of the user
    if (cookie.length()) res->addHeader("Set-Cookie", cookie + "; Path=/; HttpOnly; SameSite=Lax");
    r->send(res);
}

void logIn(AsyncWebServerRequest *r) {
    String token = randomKey(24);
    bruceConfig.addWebUISession(token);
    redirect(r, "/", "BRUCESESSION=" + token + "; Max-Age=2592000");
}

void sendPage(AsyncWebServerRequest *r, const uint8_t *data, size_t size) {
    AsyncWebServerResponse *res = r->beginResponse(200, "text/html; charset=utf-8", data, size);
    res->addHeader("Content-Encoding", "gzip");
    res->addHeader("Cache-Control", "no-store");
    r->send(res);
}

// Wraps a handler that needs a session.
ArRequestHandlerFunction guarded(void (*handler)(AsyncWebServerRequest *)) {
    return [handler](AsyncWebServerRequest *r) {
        if (authorized(r)) handler(r);
        else fail(r, 401, "Login required");
    };
}

// ---------------------------------------------------------------- paths
bool startsWith(const std::string &s, const char *prefix) { return s.compare(0, strlen(prefix), prefix) == 0; }

// Reads a path parameter. Empty when it is missing or leaves the two storages.
std::string pathParam(AsyncWebServerRequest *r, const char *name) {
    const AsyncWebParameter *p = r->getParam(name);
    if (!p) return "";
    std::string s = p->value().c_str();
    while (s.size() > 1 && s.back() == '/') s.pop_back();
    if ((s + "/").find("/../") != std::string::npos || s.find('\\') != std::string::npos) return "";
    if (s != "/sd" && s != "/littlefs" && !startsWith(s, "/sd/") && !startsWith(s, "/littlefs/")) return "";
    if (startsWith(s, "/sd") && !setupSdCard()) return "";
    return s;
}
bool isRoot(const std::string &p) { return p == "/sd" || p == "/littlefs"; }

// Every folder of the path that does not exist yet must have a valid name too.
bool validPath(const std::string &path) {
    size_t from = path.find('/', 1);
    while (from != std::string::npos) {
        size_t to = path.find('/', from + 1);
        std::string part = path.substr(from + 1, to == std::string::npos ? to : to - from - 1);
        if (!fsops::validName(part)) return false;
        from = to;
    }
    return true;
}

std::string jsonString(const std::string &s) {
    std::string out = "\"";
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') {
            out += '\\';
            out += c;
        } else if (c < 0x20) {
            char b[8];
            snprintf(b, sizeof(b), "\\u%04x", c);
            out += b;
        } else out += c;
    }
    return out + "\"";
}

// ---------------------------------------------------------------- listing
// Reads folder entries together with their sizes. On the card FatFs returns both at once, while stat()
// per file would search the folder again and again and take minutes in a big one.
class DirReader {
public:
    bool open(const std::string &path) {
        _path = path;
        if (startsWith(path, "/sd")) {
            std::string p = "0:" + (path.size() > 3 ? path.substr(3) : std::string("/"));
            _fat = f_opendir(&_dir, p.c_str()) == FR_OK;
            return _fat;
        }
        _posix = opendir(path.c_str());
        return _posix;
    }
    ~DirReader() {
        if (_fat) f_closedir(&_dir);
        if (_posix) closedir(_posix);
    }
    bool next(std::string &name, int64_t &size) {
        if (_fat) {
            if (f_readdir(&_dir, &_info) != FR_OK || !_info.fname[0]) return false;
            name = _info.fname;
            size = _info.fattrib & AM_DIR ? -1 : (int64_t)_info.fsize;
            return true;
        }
        dirent *e = _posix ? readdir(_posix) : nullptr;
        if (!e) return false;
        name = e->d_name;
        struct stat st;
        size = e->d_type == DT_DIR ? -1 : stat(fsops::join(_path, name).c_str(), &st) == 0 ? st.st_size : 0;
        return true;
    }

private:
    std::string _path;
    bool _fat = false;
    FF_DIR _dir;
    FILINFO _info;
    DIR *_posix = nullptr;
};

void sendList(AsyncWebServerRequest *r) {
    std::string path = pathParam(r, "p");
    if (path.empty()) return fail(r, 404, "No such folder. Is the SD card inserted?");
    struct State {
        DirReader dir;
        std::string pending = "{\"items\":[";
        bool first = true, done = false;
    };
    auto st = std::make_shared<State>();
    if (!st->dir.open(path)) {
        // Notes and music folders appear on first use
        if ((path != "/sd/notes" && path != "/littlefs/notes") || !fsops::makeDirs(path) || !st->dir.open(path))
            return fail(r, 404, "No such folder");
    }
    AsyncWebServerResponse *res = r->beginChunkedResponse(
        "application/json",
        [st](uint8_t *buf, size_t max, size_t) -> size_t {
            std::string name;
            int64_t size;
            while (!st->done && st->pending.size() < max) {
                if (!st->dir.next(name, size)) {
                    st->pending += "]}";
                    st->done = true;
                    break;
                }
                if (name == "System Volume Information" || startsWith(name, "._")) continue;
                if (!st->first) st->pending += ',';
                st->first = false;
                st->pending += "[" + jsonString(name) + "," + std::to_string(size) + "]";
            }
            size_t n = std::min(max, st->pending.size());
            memcpy(buf, st->pending.data(), n);
            st->pending.erase(0, n);
            return n;
        }
    );
    res->addHeader("Cache-Control", "no-store");
    r->send(res);
}

// ---------------------------------------------------------------- download
const char *mimeType(const std::string &path) {
    std::string e = fsops::extension(path);
    if (e == "jpg" || e == "jpeg") return "image/jpeg";
    if (e == "png") return "image/png";
    if (e == "gif") return "image/gif";
    if (e == "bmp") return "image/bmp";
    if (e == "mp3") return "audio/mpeg";
    if (e == "txt" || e == "md") return "text/plain; charset=utf-8";
    return "application/octet-stream"; // html and svg on purpose: they must not run as our own page
}

void sendFile(AsyncWebServerRequest *r) {
    std::string path = pathParam(r, "p");
    struct stat st;
    if (path.empty() || stat(path.c_str(), &st) != 0 || S_ISDIR(st.st_mode)) return fail(r, 404, "No such file");
    int fd = open(path.c_str(), O_RDONLY);
    if (fd < 0) return fail(r, 500, "Cannot open the file");
    std::shared_ptr<int> file(new int(fd), [](int *f) {
        close(*f);
        delete f;
    });
    AsyncWebServerResponse *res =
        r->beginResponse(mimeType(path), st.st_size, [file](uint8_t *buf, size_t max, size_t) -> size_t {
            ssize_t n = read(*file, buf, max);
            return n > 0 ? n : 0;
        });
    res->addHeader("Cache-Control", "no-store");
    res->addHeader("X-Content-Type-Options", "nosniff");
    if (r->hasParam("dl")) res->addHeader("Content-Disposition", "attachment");
    r->send(res);
}

// ---------------------------------------------------------------- upload
// The body goes to "name.part" and gets its real name only when complete, so a lost connection never
// leaves a damaged file behind. Data is written in big blocks: that is what makes the card fast.
class Upload {
public:
    int error = 0;
    const char *errorText = "";
    std::string path;

    void setError(int code, const char *text) {
        if (error) return;
        error = code;
        errorText = text;
    }

    void begin(AsyncWebServerRequest *r, size_t total) {
        _total = total;
        if (!authorized(r)) return setError(401, "Login required");
        path = pathParam(r, "p");
        if (path.empty() || isRoot(path) || !validPath(path)) return setError(400, "This file name cannot be used");
        if (utf8::length(fsops::baseName(path).c_str()) > 110) return setError(400, "The file name is too long");
        _replace = r->hasParam("replace");
        if (fsops::isDir(path)) return setError(409, "A folder with this name exists");
        if (!fsops::makeDirs(fsops::dirName(path))) return setError(500, "Cannot create the folder");
        for (_blockSize = 16384; _blockSize >= 2048 && !_block; _blockSize /= 2) {
            _block.reset(new (std::nothrow) uint8_t[_blockSize]);
            if (_block) break;
        }
        if (!_block) return setError(503, "Not enough memory, try again");
        _part = path + ".part~";
        _fd = open(_part.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0666);
        if (_fd < 0) setError(500, "Cannot write to the card");
        else setActivity(fsops::baseName(path), 0);
    }

    void write(const uint8_t *data, size_t len) {
        _received += len;
        while (len && !error) {
            size_t n = std::min(len, _blockSize - _used);
            memcpy(_block.get() + _used, data, n);
            _used += n;
            data += n;
            len -= n;
            if (_used == _blockSize) flush();
        }
        if (!error && _total) setActivity(fsops::baseName(path), (uint64_t)_received * 100 / _total);
    }

    void finish() {
        if (!error) flush();
        if (_fd >= 0 && close(_fd) != 0) setError(507, "Cannot write, the card may be full");
        _fd = -1;
        if (!error && _received != _total) setError(400, "The upload is incomplete");
        if (!error) {
            if (_replace) {
                if (!fsops::replaceFile(_part, path)) setError(500, "Cannot replace the file");
            } else {
                path = fsops::uniquePath(path);
                if (rename(_part.c_str(), path.c_str()) != 0) setError(500, "Cannot rename the file");
            }
        }
        cleanUp();
    }

    ~Upload() { cleanUp(); }

private:
    void flush() {
        if (_used && ::write(_fd, _block.get(), _used) != (ssize_t)_used)
            setError(507, "Cannot write, the card may be full");
        _used = 0;
    }
    void cleanUp() {
        if (_fd >= 0) close(_fd);
        _fd = -1;
        if (!_part.empty()) {
            if (fsops::exists(_part)) unlink(_part.c_str());
            setActivity(fsops::baseName(path), -1);
        }
        _part.clear();
        _block.reset();
    }

    std::unique_ptr<uint8_t[]> _block;
    size_t _blockSize = 0, _used = 0, _received = 0, _total = 0;
    int _fd = -1;
    bool _replace = false;
    std::string _part;
};

// Only touched by the network task.
std::map<AsyncWebServerRequest *, std::unique_ptr<Upload>> uploads;

Upload &startUpload(AsyncWebServerRequest *r, size_t total) {
    std::unique_ptr<Upload> &u = uploads[r];
    u.reset(new Upload());
    r->onDisconnect([r]() { uploads.erase(r); });
    if (uploads.size() > 2) u->setError(503, "Too many uploads at once");
    else u->begin(r, total);
    return *u;
}

void uploadBody(AsyncWebServerRequest *r, uint8_t *data, size_t len, size_t index, size_t total) {
    if (index == 0) startUpload(r, total);
    auto it = uploads.find(r);
    if (it != uploads.end()) it->second->write(data, len);
}

void uploadDone(AsyncWebServerRequest *r) {
    auto it = uploads.find(r);
    // An empty file has no body at all
    Upload &u = it != uploads.end() ? *it->second : startUpload(r, r->contentLength());
    u.finish();
    if (u.error) return fail(r, u.error, u.errorText);
    r->send(200, "application/json", ("{\"path\":" + jsonString(u.path) + "}").c_str());
}

// ---------------------------------------------------------------- operations
// Deleting a big folder takes long, so it runs in its own task and the page asks for the result.
struct Job {
    std::string path;
    std::atomic<bool> running{false}, stop{false};
    std::atomic<uint8_t> result{0};
} job;

void deleteTask(void *) {
    job.result = (uint8_t)fsops::remove(job.path, [](const std::string &, uint64_t) { return !job.stop; });
    job.running = false;
    vTaskDelete(nullptr);
}

void fileOperation(AsyncWebServerRequest *r) {
    const AsyncWebParameter *op = r->getParam("op");
    std::string path = pathParam(r, "p");
    if (!op || path.empty() || isRoot(path)) return fail(r, 400, "Wrong request");
    const String &what = op->value();

    if (what == "mkdir") {
        if (!validPath(path)) return fail(r, 400, "This name cannot be used");
        if (fsops::exists(path)) return fail(r, 409, "This name is already taken");
        if (!fsops::makeDirs(path)) return fail(r, 500, "Cannot create the folder");
    } else if (what == "move") {
        std::string to = pathParam(r, "to");
        if (to.empty() || isRoot(to) || !validPath(to)) return fail(r, 400, "This name cannot be used");
        if (!fsops::exists(path)) return fail(r, 404, "No such file");
        // Copying between the card and the internal memory is a job for the file manager on the device
        if (startsWith(path, "/sd") != startsWith(to, "/sd")) return fail(r, 400, "Different storages");
        if (startsWith(to, (path + "/").c_str())) return fail(r, 400, "Cannot move a folder into itself");
        if (strcasecmp(path.c_str(), to.c_str()) != 0 && fsops::exists(to))
            return fail(r, 409, "This name is already taken");
        if (rename(path.c_str(), to.c_str()) != 0) return fail(r, 500, "Cannot rename");
    } else if (what == "delete") {
        if (!fsops::exists(path)) return fail(r, 404, "No such file");
        if (job.running) return fail(r, 409, "Still deleting, please wait");
        job.path = path;
        job.stop = false;
        job.running = true;
        if (xTaskCreate(deleteTask, "webDelete", 6144, nullptr, 1, nullptr) != pdPASS) {
            job.running = false;
            return fail(r, 503, "Not enough memory, try again");
        }
        r->send(202, "text/plain", "started");
        return;
    } else return fail(r, 400, "Unknown operation");
    r->send(200, "text/plain", "ok");
}

void jobState(AsyncWebServerRequest *r) {
    if (job.running) return r->send(202, "text/plain", "running");
    if (job.result == (uint8_t)fsops::Result::Ok) return r->send(200, "text/plain", "ok");
    fail(r, 500, fsops::describe((fsops::Result)job.result.load()));
}

// ---------------------------------------------------------------- device
void sendInfo(AsyncWebServerRequest *r) {
    bool sd = setupSdCard();
    uint64_t sdTotal = sd ? SD.totalBytes() : 0, sdUsed = sd ? SD.usedBytes() : 0;
    char b[320];
    snprintf(
        b, sizeof(b),
        "{\"version\":\"%s\",\"battery\":%d,\"heap\":%u,\"sd\":[%llu,%llu],\"littlefs\":[%llu,%llu],\"ap\":%s}",
        BRUCE_VERSION, plat::batteryPercent(), (unsigned)plat::freeHeap(), sdUsed, sdTotal,
        (uint64_t)LittleFS.usedBytes(), (uint64_t)LittleFS.totalBytes(), apMode ? "true" : "false"
    );
    r->send(200, "application/json", b);
}

void sendScreen(AsyncWebServerRequest *r) {
    constexpr size_t MAX = MAX_LOG_ENTRIES * MAX_LOG_SIZE;
    std::shared_ptr<uint8_t> buf((uint8_t *)malloc(MAX), free);
    if (!buf) return fail(r, 503, "Not enough memory");
    size_t size = 0;
    tft.getBinLog(buf.get(), size);
    if (size > MAX) return fail(r, 500, "Screen buffer overflow");
    r->send("application/octet-stream", size, [buf, size](uint8_t *out, size_t max, size_t at) -> size_t {
        size_t n = std::min(max, size - at);
        memcpy(out, buf.get() + at, n);
        return n;
    });
}

// Remote buttons ("nav up", "nav sel 500") and any serial command.
void command(AsyncWebServerRequest *r) {
    if (!r->hasArg("cmnd")) return fail(r, 400, "http request missing required arg: cmnd");
    String cmnd = r->arg("cmnd");
    if (!cmnd.startsWith("nav")) {
        if (parseSerialCommand(cmnd, false)) return r->send(200, "text/plain", "command " + cmnd + " queued");
        return fail(r, 400, "command failed, check the serial log for details");
    }
    volatile bool *var = &SelPress;
    if (cmnd.startsWith("nav esc")) var = &EscPress;
    if (cmnd.startsWith("nav up")) var = &UpPress;
    if (cmnd.startsWith("nav down")) var = &DownPress;
    if (cmnd.startsWith("nav next")) var = &NextPress;
    if (cmnd.startsWith("nav prev")) var = &PrevPress;
    r->send(200, "text/plain", "command " + cmnd + " success");
    int space = cmnd.lastIndexOf(' ');
    int time = space > 3 ? constrain(cmnd.substring(space).toInt(), 10L, 3000L) : 10;
    uint32_t start = millis();
    while (millis() - start < (uint32_t)time) {
        AnyKeyPress = true;
        SerialCmdPress = true;
        *var = true;
        vTaskDelay(pdMS_TO_TICKS(LongPress ? 50 : 190));
    }
}

void configureServer() {
    server->onNotFound([](AsyncWebServerRequest *r) { fail(r, 404, "Not found"); });
    server->on("/", HTTP_GET, [](AsyncWebServerRequest *r) {
        const AsyncWebParameter *k = r->getParam("k");
        if (authorized(r)) {
            if (k) redirect(r, "/");
            else sendPage(r, index_html, index_html_size);
        } else if (k && k->value() == qrKey) logIn(r);
        else sendPage(r, login_html, login_html_size);
    });
    server->on("/login", HTTP_POST, [](AsyncWebServerRequest *r) {
        const AsyncWebParameter *user = r->getParam("username", true), *pwd = r->getParam("password", true);
        if (user && pwd && user->value() == bruceConfig.webUI.user && pwd->value() == bruceConfig.webUI.pwd) logIn(r);
        else redirect(r, "/?failed");
    });
    server->on("/logout", HTTP_POST, [](AsyncWebServerRequest *r) {
        String token = sessionToken(r);
        if (token.length()) bruceConfig.removeWebUISession(token);
        redirect(r, "/", "BRUCESESSION=0; Max-Age=0");
    });
    server->on("/api/info", HTTP_GET, guarded(sendInfo));
    server->on("/api/list", HTTP_GET, guarded(sendList));
    server->on("/api/file", HTTP_GET, guarded(sendFile));
    server->on("/api/upload", HTTP_POST, uploadDone, nullptr, uploadBody);
    server->on("/api/op", HTTP_POST, guarded(fileOperation));
    server->on("/api/job", HTTP_GET, guarded(jobState));
    server->on("/api/login", HTTP_POST, guarded([](AsyncWebServerRequest *r) {
        const AsyncWebParameter *user = r->getParam("username", true), *pwd = r->getParam("password", true);
        if (!user || !pwd || user->value().isEmpty() || pwd->value().length() < 4)
            return fail(r, 400, "The password needs at least 4 characters");
        bruceConfig.setWebUICreds(user->value(), pwd->value());
        r->send(200, "text/plain", "ok");
    }));
    server->on("/api/settings", HTTP_GET, guarded([](AsyncWebServerRequest *r) {
        r->send(200, "application/json", settings::json().c_str());
    }));
    server->on("/api/settings", HTTP_POST, guarded([](AsyncWebServerRequest *r) {
        const AsyncWebParameter *k = r->getParam("k", true), *v = r->getParam("v", true);
        std::string error;
        if (k && v && settings::apply(k->value().c_str(), v->value().c_str(), error)) r->send(200, "text/plain", "ok");
        else fail(r, 400, error.empty() ? "Bad request" : error.c_str());
    }));
    server->on("/getscreen", HTTP_GET, guarded(sendScreen));
    server->on("/cm", HTTP_POST, guarded(command));
    server->on("/reboot", HTTP_POST, guarded([](AsyncWebServerRequest *r) {
        r->send(200, "text/plain", "ok");
        r->onDisconnect([]() { ESP.restart(); });
    }));
}

PhoneInfo phoneInfo() {
    PhoneInfo i;
    i.ap = apMode;
    i.ssid = apMode ? bruceConfig.wifiAp.ssid.c_str() : WiFi.SSID().c_str();
    i.wifiPassword = bruceConfig.wifiAp.pwd.c_str();
    i.ip = (apMode ? WiFi.softAPIP() : WiFi.localIP()).toString().c_str();
    i.user = bruceConfig.webUI.user.c_str();
    i.password = bruceConfig.webUI.pwd.c_str();
    i.key = qrKey.c_str();
    i.clients = apMode ? WiFi.softAPgetStationNum() : 0;
    web::Activity a = web::activity();
    i.activity = a.name;
    i.percent = a.percent;
    return i;
}

// Shows the QR codes until Esc. Returns true when the server has to stop.
bool phoneScreen() {
    kbd::Capture capture;
    PhoneInfo info = phoneInfo();
    shell::opened("phone", info.ip.c_str());
    info.showWifiQr = info.clients == 0;
    gfx::clear(gfx::colors().bg);
    drawPhoneScreen(info);
    unsigned seen = web::activity().changes;
    while (true) {
        kbd::Event ev;
        if (kbd::read(ev, 250)) {
            if (ev.code == kbd::Tab || ev.code == kbd::Left || ev.code == kbd::Right) {
                info.showWifiQr = !info.showWifiQr;
                drawPhoneScreen(info);
            } else if (ev.code == kbd::Leave) {
                return false; // goes on in the background
            } else if (ev.code == kbd::Esc || ev.code == kbd::Backspace) {
                int pick = ui::menu("Phone", {"Stop", "Keep in background", "Back"});
                if (pick == 0 || pick == 1) return pick == 0;
                drawPhoneScreen(info);
            }
            continue;
        }
        if (!server) return false; // stopped by something else
        plat::keepAwake();
        PhoneInfo now = phoneInfo();
        now.showWifiQr = info.showWifiQr;
        if (now.clients != info.clients) now.showWifiQr = now.clients == 0; // joined: show the page code next
        bool changed = now.clients != info.clients || now.ip != info.ip;
        info = now;
        unsigned n = web::activity().changes;
        if (settings::takeLookChanged()) {
            gfx::clear(gfx::colors().bg);
            changed = true;
        }
        if (changed) drawPhoneScreen(info);
        else if (n != seen) drawPhoneActivity(info);
        seen = n;
    }
}

} // namespace

web::Activity web::activity() {
    std::lock_guard<std::mutex> l(stateLock);
    return current;
}

void stopWebUi() {
    tft.setLogging(false);
    isWebUIActive = false;
    job.stop = true;
    if (!server) return;
    server->end();
    vTaskDelay(pdMS_TO_TICKS(50)); // lets the network task close its connections
    delete server;
    server = nullptr;
    shell::closed("phone");
    if (mdnsRunning) MDNS.end();
    mdnsRunning = false;
}

// Stops the server and the access point before a feature that needs the radio (or the memory) for itself.
void cleanlyStopWebUiForWiFiFeature() {
    if (!isWebUIActive && !server) return;
    stopWebUi();
    vTaskDelay(pdMS_TO_TICKS(100));
    wifi_mode_t mode = WiFi.getMode();
    if (mode == WIFI_MODE_AP || mode == WIFI_MODE_APSTA) {
        wifiDisconnect();
        vTaskDelay(pdMS_TO_TICKS(250));
    }
}

void closePhone() {
    if (!server) return;
    stopWebUi();
    if (!keepWifi) wifiDisconnect();
}

void loopOptionsWebUi() {
    int pick;
    if (server) return startWebUi(apMode);
    {
        kbd::Capture capture;
        gfx::clear(gfx::colors().bg);
        ui::header("Phone");
        pick = ui::menu("Connect the phone via", {"Wi-Fi network (router)", "Hotspot of this device"});
    }
    if (pick >= 0) startWebUi(pick == 1);
}

void startWebUi(bool mode_ap) {
    if (!server) {
        bool wasConnected = WiFi.isConnected();
        if (mode_ap && wasConnected) wifiDisconnect(); // the menu refuses to switch a live connection
        if (mode_ap || !wasConnected) wifiConnectMenu(mode_ap ? WIFI_AP : WIFI_STA);
        if (!mode_ap && !WiFi.isConnected()) return; // cancelled or a wrong password
        apMode = mode_ap;
        keepWifi = !mode_ap && wasConnected;

        options.clear();
        options.shrink_to_fit();
        WiFi.setSleep(false); // power saving makes uploads several times slower
        // The first call counts the free clusters, slow on big cards. Better here than in the network task.
        if (setupSdCard()) SD.usedBytes();
        qrKey = randomKey(10);
        server = new (std::nothrow) AsyncWebServer(80);
        if (!server) return;
        configureServer();
        server->begin();
        mdnsRunning = MDNS.begin(HOST);
        isWebUIActive = true;
    }
    tft.setLogging();
    if (phoneScreen()) {
        stopWebUi();
        vTaskDelay(pdMS_TO_TICKS(100));
        if (!keepWifi) wifiDisconnect();
    }
}
