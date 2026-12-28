#include "playlist.h"
#include "fsops.h"
#include "logic/utf8.h"
#include "plat.h"
#include <algorithm>
#include <cstring>
#include <dirent.h>
#include <memory>
#include <unistd.h>
#include <vector>

static const char MAGIC[8] = {'P', 'O', 'C', 'K', 'I', 'D', 'X', '1'};
static constexpr int MAX_DEPTH = 10;
static constexpr size_t RUN_BYTES = 20 * 1024; // paths sorted in RAM at a time
static constexpr size_t MAX_RUNS = 32;
static constexpr size_t RUN_BUFFER = 512;

static uint32_t hashPath(const std::string &s) {
    uint32_t h = 2166136261u;
    for (char c : s) h = (h ^ (uint8_t)c) * 16777619u;
    return h ^ (h >> 15);
}

// Depth first walk. `found` returns false to abort with an error.
bool Playlist::scan(
    const std::string &root, const Progress &progress, const char *stage,
    const std::function<bool(const std::string &)> &found, bool &cancelled
) {
    uint32_t tracks = 0, seen = 0;
    std::vector<std::string> pending = {""}; // folders still to visit, relative
    while (!pending.empty()) {
        std::string dir = std::move(pending.back());
        pending.pop_back();
        DIR *d = opendir(dir.empty() ? root.c_str() : fsops::join(root, dir).c_str());
        if (!d) {
            if (dir.empty()) return false;
            continue; // unreadable subfolder: skip it, the rest is still playable
        }
        bool ok = true;
        while (struct dirent *e = readdir(d)) {
            // "._name" files are macOS metadata that look like broken MP3s
            if (e->d_name[0] == '.' || !strcmp(e->d_name, "System Volume Information")) continue;
            std::string rel = dir.empty() ? e->d_name : dir + "/" + e->d_name;
            if (e->d_type == DT_DIR) {
                if (std::count(rel.begin(), rel.end(), '/') < MAX_DEPTH) pending.push_back(rel);
            } else if (fsops::isAudio(rel)) {
                tracks++;
                if (!found(rel)) ok = false;
            }
            if (++seen % 32 == 0) {
                plat::idle();
                if (progress && !progress(stage, tracks)) {
                    cancelled = true;
                    ok = false;
                }
            }
            if (!ok) break;
        }
        closedir(d);
        if (!ok) return false;
    }
    return true;
}

void Playlist::close() {
    if (_f) fclose(_f);
    _f = nullptr;
    _head = {};
}

bool Playlist::reopen(const std::string &root) {
    _root = root;
    return readHeader();
}

bool Playlist::readHeader(const uint32_t *count, uint32_t fingerprint) {
    close();
    std::string idx = fsops::join(_root, INDEX_NAME);
    int64_t size = fsops::size(idx);
    if (size < (int64_t)sizeof(Header)) return false;
    _f = fopen(idx.c_str(), "rb");
    if (!_f) return false;
    Header h;
    bool ok = fread(&h, sizeof(h), 1, _f) == 1 && !memcmp(h.magic, MAGIC, sizeof(MAGIC)) && h.count &&
              (!count || (h.count == *count && h.fingerprint == fingerprint)) && h.size == (uint32_t)size &&
              h.tableOffset + h.count * 4ull == (uint64_t)size;
    if (!ok) {
        close();
        return false;
    }
    _head = h;
    return true;
}

Playlist::Status Playlist::open(const std::string &root, bool force, const Progress &progress) {
    close();
    _root = root;
    if (!fsops::makeDirs(root)) return Status::Error;
    if (!force) {
        // The names are cheap to walk compared with sorting them: this notices every change made on a PC.
        uint32_t count = 0, sum = 0;
        bool cancelled = false;
        bool ok = scan(root, progress, "Checking library", [&](const std::string &rel) {
            count++;
            sum += hashPath(rel);
            return true;
        }, cancelled);
        if (cancelled) return Status::Cancelled;
        if (!ok) return Status::Error;
        if (!count) return Status::Empty;
        if (readHeader(&count, sum)) return Status::Ok;
    }
    return build(progress);
}

namespace {

// Sorted runs live one after another in a single temporary file (the SD driver has few file slots).
class RunReader {
public:
    RunReader(FILE *f, uint32_t from, uint32_t to) : _f(f), _pos(from), _end(to), _buf(new char[RUN_BUFFER]) {}
    bool next() {
        current.clear();
        while (true) {
            if (_at == _len) {
                if (_pos >= _end) return false;
                size_t want = std::min<size_t>(RUN_BUFFER, _end - _pos);
                if (fseek(_f, _pos, SEEK_SET) != 0) return false;
                _len = fread(_buf.get(), 1, want, _f);
                _at = 0;
                if (!_len) return false;
                _pos += _len;
            }
            char *z = (char *)memchr(_buf.get() + _at, 0, _len - _at);
            size_t n = (z ? z - _buf.get() : _len) - _at;
            current.append(_buf.get() + _at, n);
            _at += n;
            if (z) {
                _at++;
                return true;
            }
        }
    }
    std::string current;

private:
    FILE *_f;
    uint32_t _pos, _end;
    size_t _at = 0, _len = 0;
    std::unique_ptr<char[]> _buf;
};

} // namespace

Playlist::Status Playlist::build(const Progress &progress) {
    const std::string idx = fsops::join(_root, INDEX_NAME), runsPath = idx + ".runs~", outPath = idx + ".new~",
                      tablePath = idx + ".table~";
    FILE *runs = nullptr, *out = nullptr, *table = nullptr;
    auto fail = [&](Status s) {
        if (runs) fclose(runs);
        if (out) fclose(out);
        if (table) fclose(table);
        unlink(runsPath.c_str());
        unlink(outPath.c_str());
        unlink(tablePath.c_str());
        return s;
    };

    // 1. Collect the paths and store them as sorted runs.
    runs = fopen(runsPath.c_str(), "wb");
    if (!runs) return fail(Status::Error);
    std::unique_ptr<char[]> chunk(new char[RUN_BYTES]);
    std::vector<uint16_t> items;
    std::vector<uint32_t> runStart = {0};
    size_t used = 0;
    uint32_t count = 0, sum = 0;
    auto flushRun = [&]() {
        if (items.empty()) return true;
        std::sort(items.begin(), items.end(), [&](uint16_t a, uint16_t b) {
            return utf8::naturalCompare(chunk.get() + a, chunk.get() + b) < 0;
        });
        for (uint16_t i : items) {
            const char *s = chunk.get() + i;
            size_t n = strlen(s) + 1;
            if (fwrite(s, 1, n, runs) != n) return false;
        }
        runStart.push_back(runStart.back() + used);
        items.clear();
        used = 0;
        return true;
    };
    bool cancelled = false;
    bool ok = scan(_root, progress, "Reading library", [&](const std::string &rel) {
        size_t n = rel.size() + 1;
        if (n > RUN_BYTES) return true;
        if (used + n > RUN_BYTES && !flushRun()) return false;
        if (runStart.size() > MAX_RUNS) return true; // far beyond any real card, keep what fits
        memcpy(chunk.get() + used, rel.c_str(), n);
        items.push_back((uint16_t)used);
        used += n;
        count++;
        sum += hashPath(rel);
        return true;
    }, cancelled);
    if (ok) ok = flushRun();
    chunk.reset();
    std::vector<uint16_t>().swap(items);
    if (fclose(runs) != 0) ok = false;
    runs = nullptr;
    if (cancelled) return fail(Status::Cancelled);
    if (!ok) return fail(Status::Error);
    if (!count) {
        unlink(idx.c_str());
        return fail(Status::Empty);
    }

    // 2. Merge the runs into the index.
    runs = fopen(runsPath.c_str(), "rb");
    out = fopen(outPath.c_str(), "wb");
    table = fopen(tablePath.c_str(), "wb");
    if (!runs || !out || !table) return fail(Status::Error);
    setvbuf(runs, nullptr, _IONBF, 0); // RunReader has its own buffers
    Header h = {};
    if (fwrite(&h, sizeof(h), 1, out) != 1) return fail(Status::Error);
    uint32_t offset = sizeof(h), written = 0;
    std::vector<std::unique_ptr<RunReader>> heads;
    for (size_t i = 0; i + 1 < runStart.size(); i++) {
        std::unique_ptr<RunReader> r(new RunReader(runs, runStart[i], runStart[i + 1]));
        if (r->next()) heads.push_back(std::move(r));
    }
    while (!heads.empty()) {
        size_t best = 0;
        for (size_t i = 1; i < heads.size(); i++)
            if (utf8::naturalCompare(heads[i]->current.c_str(), heads[best]->current.c_str()) < 0) best = i;
        const std::string &s = heads[best]->current;
        if (fwrite(&offset, 4, 1, table) != 1 || fwrite(s.c_str(), 1, s.size() + 1, out) != s.size() + 1)
            return fail(Status::Error);
        offset += s.size() + 1;
        if (!heads[best]->next()) heads.erase(heads.begin() + best);
        if (++written % 32 == 0) {
            plat::idle();
            if (progress && !progress("Sorting", written)) return fail(Status::Cancelled);
        }
    }
    heads.clear();
    fclose(runs);
    runs = nullptr;
    if (written != count) return fail(Status::Error);

    // 3. Append the offset table and write the final header.
    bool closed = fclose(table) == 0;
    table = closed ? fopen(tablePath.c_str(), "rb") : nullptr;
    if (!table) return fail(Status::Error);
    char buf[512];
    for (size_t n; (n = fread(buf, 1, sizeof(buf), table)) > 0;)
        if (fwrite(buf, 1, n, out) != n) return fail(Status::Error);
    memcpy(h.magic, MAGIC, sizeof(MAGIC));
    h.count = count;
    h.tableOffset = offset;
    h.fingerprint = sum;
    h.size = offset + count * 4;
    if (fseek(out, 0, SEEK_SET) != 0 || fwrite(&h, sizeof(h), 1, out) != 1) return fail(Status::Error);
    ok = fclose(out) == 0;
    out = nullptr;
    unlink(idx.c_str());
    if (!ok || rename(outPath.c_str(), idx.c_str()) != 0) return fail(Status::Error);
    fail(Status::Ok); // only removes the temporary files
    return readHeader(&count, sum) ? Status::Ok : Status::Error;
}

std::string Playlist::path(uint32_t index) {
    uint32_t offset;
    char buf[520];
    if (!_f || index >= _head.count || fseek(_f, _head.tableOffset + index * 4, SEEK_SET) != 0 ||
        fread(&offset, 4, 1, _f) != 1 || offset >= _head.tableOffset || fseek(_f, offset, SEEK_SET) != 0)
        return "";
    std::string s;
    while (s.size() < 1024) {
        size_t n = fread(buf, 1, sizeof(buf), _f);
        if (!n) break;
        const char *z = (const char *)memchr(buf, 0, n);
        s.append(buf, z ? z - buf : n);
        if (z) return s;
    }
    return "";
}
std::string Playlist::fullPath(uint32_t index) {
    std::string p = path(index);
    return p.empty() ? p : fsops::join(_root, p);
}
std::string Playlist::title(const std::string &path) {
    std::string n = fsops::baseName(path);
    size_t dot = n.rfind('.');
    return dot == std::string::npos || dot == 0 ? n : n.substr(0, dot);
}
std::string Playlist::folder(const std::string &path) {
    size_t p = path.rfind('/');
    return p == std::string::npos ? "" : path.substr(0, p);
}

bool Playlist::forEach(uint32_t from, const std::function<bool(uint32_t, const std::string &)> &fn) {
    uint32_t offset;
    if (!_f || from >= _head.count || fseek(_f, _head.tableOffset + from * 4, SEEK_SET) != 0 ||
        fread(&offset, 4, 1, _f) != 1 || fseek(_f, offset, SEEK_SET) != 0)
        return false;
    std::string s;
    char buf[512];
    uint32_t index = from;
    while (index < _head.count) {
        size_t n = fread(buf, 1, sizeof(buf), _f), i = 0;
        if (!n) return false;
        while (i < n && index < _head.count) {
            const char *z = (const char *)memchr(buf + i, 0, n - i);
            size_t part = (z ? z - buf : n) - i;
            s.append(buf + i, part);
            i += part;
            if (!z) break;
            i++;
            if (!fn(index++, s)) return true;
            s.clear();
        }
        plat::idle();
    }
    return true;
}

static std::string lowerCase(const std::string &s) {
    std::string out;
    char b[4];
    for (size_t i = 0; i < s.size();) out.append(b, utf8::encode(utf8::lower(utf8::next(s.data(), s.size(), i)), b));
    return out;
}

int32_t Playlist::search(const std::string &text, uint32_t from) {
    if (text.empty() || !_head.count) return -1;
    std::string needle = lowerCase(text);
    int32_t found = -1;
    from %= _head.count;
    auto look = [&](uint32_t stopAt) {
        return [&, stopAt](uint32_t i, const std::string &s) {
            if (i >= stopAt) return false;
            if (lowerCase(s).find(needle) == std::string::npos) return true;
            found = (int32_t)i;
            return false;
        };
    };
    forEach(from, look(_head.count));
    if (found < 0 && from) forEach(0, look(from));
    return found;
}

int32_t Playlist::indexOf(const std::string &path) {
    int32_t found = -1;
    forEach(0, [&](uint32_t i, const std::string &s) {
        if (s != path) return true;
        found = (int32_t)i;
        return false;
    });
    return found;
}
