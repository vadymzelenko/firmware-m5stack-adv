#include "fsops.h"
#include "logic/utf8.h"
#include "plat.h"
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace fsops {

static constexpr int MAX_DEPTH = 12;
static constexpr size_t MIN_FREE_HEAP = 45 * 1024;

const char *describe(Result r) {
    switch (r) {
        case Result::Ok: return "Done";
        case Result::Cancelled: return "Stopped";
        case Result::IntoItself: return "Cannot put a folder into itself";
        case Result::NoSpace: return "Not enough space";
        default: return "Operation failed";
    }
}

bool exists(const std::string &path) {
    struct stat st;
    return stat(path.c_str(), &st) == 0;
}
bool isDir(const std::string &path) {
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}
int64_t size(const std::string &path) {
    struct stat st;
    return stat(path.c_str(), &st) == 0 ? (int64_t)st.st_size : -1;
}
std::string join(const std::string &dir, const std::string &name) {
    return !dir.empty() && dir.back() == '/' ? dir + name : dir + "/" + name;
}
std::string baseName(const std::string &path) {
    size_t p = path.rfind('/');
    return p == std::string::npos ? path : path.substr(p + 1);
}
std::string dirName(const std::string &path) {
    size_t p = path.rfind('/');
    return p == std::string::npos ? "" : p == 0 ? "/" : path.substr(0, p);
}
std::string extension(const std::string &path) {
    std::string n = baseName(path);
    size_t p = n.rfind('.');
    if (p == std::string::npos || p == 0) return "";
    n = n.substr(p + 1);
    for (char &c : n)
        if (c >= 'A' && c <= 'Z') c += 32;
    return n;
}
bool validName(const std::string &name) {
    if (name.empty() || name == "." || name == ".." || name.size() > 200) return false;
    if (utf8::length(name.data(), name.size()) > 120) return false; // CONFIG_FATFS_MAX_LFN = 128
    for (char c : name)
        if ((uint8_t)c < 0x20 || strchr("\\/:*?\"<>|", c)) return false;
    return name.back() != '.' && name.back() != ' ' && name.front() != ' ';
}
std::string sanitizeName(const std::string &name) {
    std::string out;
    size_t i = 0, chars = 0;
    while (i < name.size() && chars < 120 && out.size() < 196) {
        size_t start = i;
        uint32_t cp = utf8::next(name.data(), name.size(), i);
        if (cp < 0x20 || cp == 0xFFFD || cp > 0xFFFF || (cp < 0x80 && strchr("\\/:*?\"<>|", (int)cp))) out += '_';
        else out.append(name, start, i - start);
        chars++;
    }
    while (!out.empty() && (out.back() == '.' || out.back() == ' ')) out.pop_back();
    while (!out.empty() && out.front() == ' ') out.erase(0, 1);
    return out.empty() ? "file" : out;
}
std::string uniquePath(const std::string &path) {
    if (!exists(path)) return path;
    std::string dir = dirName(path), name = baseName(path), ext;
    size_t p = name.rfind('.');
    if (p != std::string::npos && p > 0 && !isDir(path)) {
        ext = name.substr(p);
        name = name.substr(0, p);
    }
    for (int i = 2; i < 1000; i++) {
        std::string candidate = join(dir, name + " (" + std::to_string(i) + ")" + ext);
        if (!exists(candidate)) return candidate;
    }
    return "";
}

bool makeDirs(const std::string &path) {
    size_t p = path.rfind('/');
    if (p == 0) return true; // a mount point ("/sd") cannot be created anyway
    if (isDir(path)) return true;
    if (p != std::string::npos && !makeDirs(path.substr(0, p))) return false;
    return mkdir(path.c_str(), 0777) == 0 || isDir(path);
}

// Calls fn for every entry of dir. fn may delete the entry.
template <typename F> static Result forEach(const std::string &dir, F fn) {
    DIR *d = opendir(dir.c_str());
    if (!d) return Result::Error;
    Result r = Result::Ok;
    while (struct dirent *e = readdir(d)) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        std::string name = e->d_name;
        r = fn(name, e->d_type == DT_DIR);
        if (r != Result::Ok) break;
    }
    closedir(d);
    return r;
}

static Result removeTree(const std::string &path, bool dir, uint64_t &count, const Progress &progress, int depth) {
    if (progress && !progress(baseName(path), ++count)) return Result::Cancelled;
    if (!dir) return unlink(path.c_str()) == 0 ? Result::Ok : Result::Error;
    if (depth > MAX_DEPTH) return Result::Error;
    Result r = forEach(path, [&](const std::string &name, bool sub) {
        return removeTree(join(path, name), sub, count, progress, depth + 1);
    });
    if (r != Result::Ok) return r;
    return rmdir(path.c_str()) == 0 ? Result::Ok : Result::Error;
}
Result remove(const std::string &path, const Progress &progress) {
    uint64_t count = 0;
    return removeTree(path, isDir(path), count, progress, 0);
}

static Result copyData(const std::string &from, const std::string &to, uint64_t &done, const Progress &progress) {
    int in = open(from.c_str(), O_RDONLY);
    if (in < 0) return Result::Error;
    int out = open(to.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (out < 0) {
        close(in);
        return Result::Error;
    }
    size_t cap = plat::freeHeap() > 80 * 1024 ? 16384 : 4096;
    std::unique_ptr<char, decltype(&free)> buf((char *)malloc(cap), free);
    Result r = buf ? Result::Ok : Result::Error;
    std::string name = baseName(from);
    while (r == Result::Ok) {
        ssize_t n = read(in, buf.get(), cap);
        if (n == 0) break;
        if (n < 0) r = Result::Error;
        else if (write(out, buf.get(), n) != n) r = errno == ENOSPC ? Result::NoSpace : Result::Error;
        else {
            done += n;
            if (progress && !progress(name, done)) r = Result::Cancelled;
            plat::idle();
        }
    }
    close(in);
    if (close(out) != 0 && r == Result::Ok) r = Result::Error;
    if (r != Result::Ok) unlink(to.c_str()); // no half copied files
    return r;
}

static Result
copyTree(const std::string &from, const std::string &to, bool dir, uint64_t &done, const Progress &progress, int depth) {
    if (!dir) return copyData(from, to, done, progress);
    if (depth > MAX_DEPTH) return Result::Error;
    if (mkdir(to.c_str(), 0777) != 0 && !isDir(to)) return Result::Error;
    return forEach(from, [&](const std::string &name, bool sub) {
        return copyTree(join(from, name), join(to, name), sub, done, progress, depth + 1);
    });
}

static bool inside(const std::string &path, const std::string &parent) {
    return path == parent || path.compare(0, parent.size() + 1, parent + "/") == 0;
}

Result copy(const std::string &from, const std::string &to, const Progress &progress) {
    bool dir = isDir(from);
    if (dir && inside(to, from)) return Result::IntoItself;
    if (exists(to)) return Result::Error;
    uint64_t done = 0;
    Result r = copyTree(from, to, dir, done, progress, 0);
    if (r != Result::Ok && dir) {
        uint64_t n = 0;
        removeTree(to, true, n, nullptr, 0); // `to` did not exist before, so this only drops our own copy
    }
    return r;
}

Result move(const std::string &from, const std::string &to, const Progress &progress) {
    if (inside(to, from)) return Result::IntoItself;
    if (exists(to)) return Result::Error;
    if (rename(from.c_str(), to.c_str()) == 0) return Result::Ok; // same volume: instant
    Result r = copy(from, to, progress);
    if (r != Result::Ok) return r;
    return remove(from, nullptr); // only after everything has been copied
}

static bool addTree(const std::string &path, bool dir, uint64_t &bytes, uint32_t &files, const Progress &p, int depth) {
    if (!dir) {
        int64_t s = size(path);
        bytes += s > 0 ? s : 0;
        files++;
        return !p || p(baseName(path), bytes);
    }
    if (depth > MAX_DEPTH) return true;
    return forEach(path, [&](const std::string &name, bool sub) {
               return addTree(join(path, name), sub, bytes, files, p, depth + 1) ? Result::Ok : Result::Cancelled;
           }) != Result::Cancelled;
}
uint64_t treeSize(const std::string &path, uint32_t &files, const Progress &progress) {
    uint64_t bytes = 0;
    files = 0;
    addTree(path, isDir(path), bytes, files, progress, 0);
    return bytes;
}

bool readAll(const std::string &path, std::string &out, size_t maxBytes) {
    int64_t s = size(path);
    if (s < 0 || (uint64_t)s > maxBytes) return false;
    int fd = open(path.c_str(), O_RDONLY);
    if (fd < 0) return false;
    out.resize(s);
    size_t got = 0;
    while (got < out.size()) {
        ssize_t n = read(fd, &out[got], out.size() - got);
        if (n <= 0) break;
        got += n;
    }
    close(fd);
    out.resize(got);
    return got == (size_t)s;
}

bool replaceFile(const std::string &tmp, const std::string &path) {
    if (!exists(path)) return rename(tmp.c_str(), path.c_str()) == 0;
    // FAT cannot rename over an existing file: keep the old one until the new one is in place.
    std::string backup = path + ".bak~";
    unlink(backup.c_str());
    if (rename(path.c_str(), backup.c_str()) != 0) return false;
    if (rename(tmp.c_str(), path.c_str()) != 0) {
        rename(backup.c_str(), path.c_str());
        return false;
    }
    unlink(backup.c_str());
    return true;
}

bool writeAll(const std::string &path, const char *data, size_t len) {
    std::string tmp = path + ".tmp~";
    int fd = open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0) return false;
    bool ok = true;
    for (size_t done = 0; ok && done < len;) {
        ssize_t n = write(fd, data + done, std::min<size_t>(len - done, 4096));
        ok = n > 0;
        if (ok) done += n;
    }
    if (fsync(fd) != 0) ok = false;
    if (close(fd) != 0) ok = false;
    if (ok) ok = replaceFile(tmp, path);
    if (!ok) unlink(tmp.c_str());
    return ok;
}

static bool oneOf(const std::string &ext, const char *list) {
    if (ext.empty()) return false;
    return strstr(list, (" " + ext + " ").c_str()) != nullptr;
}
bool isText(const std::string &path) {
    return oneOf(
        extension(path), " txt md log csv json conf ini cfg js bjs html htm css xml yml yaml ir sub c cpp h py sh srt lrc "
    );
}
bool isAudio(const std::string &path) { return extension(path) == "mp3"; }

// ---------------------------------------------------------------- Listing

void Listing::clear() {
    _blocks.clear();
    _items.clear();
    _items.shrink_to_fit();
    _used = BLOCK;
    _truncated = false;
}

bool Listing::load(const std::string &dir, const std::function<bool(const std::string &, bool)> &filter) {
    clear();
    Result r = forEach(dir, [&](const std::string &name, bool sub) {
        if (filter && !filter(name, sub)) return Result::Ok;
        size_t need = name.size() + 2;
        if (need > BLOCK) return Result::Ok;
        if (_used + need > BLOCK) {
            if (plat::freeHeap() < MIN_FREE_HEAP) {
                _truncated = true;
                return Result::Cancelled;
            }
            _blocks.emplace_back(new char[BLOCK]);
            _used = 0;
        }
        char *p = _blocks.back().get() + _used;
        p[0] = sub ? 'd' : 'f';
        memcpy(p + 1, name.c_str(), name.size() + 1);
        _items.push_back((uint32_t)((_blocks.size() - 1) * BLOCK + _used));
        _used += need;
        if (_items.size() % 64 == 0) plat::idle();
        return Result::Ok;
    });
    std::sort(_items.begin(), _items.end(), [this](uint32_t a, uint32_t b) {
        const char *x = at(a), *y = at(b);
        if (x[0] != y[0]) return x[0] == 'd';
        return utf8::naturalCompare(x + 1, y + 1) < 0;
    });
    return r != Result::Error;
}

int Listing::find(const std::string &n) const {
    for (size_t i = 0; i < _items.size(); i++)
        if (n == name(i)) return (int)i;
    return -1;
}

} // namespace fsops
