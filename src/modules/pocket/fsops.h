#pragma once
// File operations over the POSIX layer ("/sd/...", "/littlefs/..."), shared by the file manager,
// the notes and the WebUI. Nothing here ever overwrites an existing file silently.
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace fsops {

// Return false to cancel. `bytes` = processed so far.
using Progress = std::function<bool(const std::string &current, uint64_t bytes)>;

enum class Result : uint8_t { Ok, Cancelled, Error, IntoItself, NoSpace };
const char *describe(Result r);

bool exists(const std::string &path);
bool isDir(const std::string &path);
int64_t size(const std::string &path); // -1 when missing
std::string join(const std::string &dir, const std::string &name);
std::string baseName(const std::string &path);
std::string dirName(const std::string &path);
std::string extension(const std::string &path); // lower case, without the dot
bool validName(const std::string &name);        // FAT rules, no separators
std::string sanitizeName(const std::string &name);
// path itself when free, otherwise "name (2).ext", "name (3).ext"...
std::string uniquePath(const std::string &path);

bool makeDirs(const std::string &path);
Result remove(const std::string &path, const Progress &progress);
Result copy(const std::string &from, const std::string &to, const Progress &progress);
Result move(const std::string &from, const std::string &to, const Progress &progress);
uint64_t treeSize(const std::string &path, uint32_t &files, const Progress &progress);

bool readAll(const std::string &path, std::string &out, size_t maxBytes);
// Writes to a temporary file first, so a power cut never leaves a half written original.
bool writeAll(const std::string &path, const char *data, size_t len);
bool replaceFile(const std::string &tmp, const std::string &path);

bool isText(const std::string &path);
bool isAudio(const std::string &path);

// Directory listing kept in small blocks: a folder with thousands of names needs neither one String
// per file nor a single large allocation.
class Listing {
public:
    bool load(const std::string &dir, const std::function<bool(const std::string &name, bool dir)> &filter = nullptr);
    size_t size() const { return _items.size(); }
    const char *name(size_t i) const { return at(_items[i]) + 1; }
    bool isDir(size_t i) const { return at(_items[i])[0] == 'd'; }
    int find(const std::string &name) const;
    bool truncated() const { return _truncated; }
    void clear();

private:
    static constexpr size_t BLOCK = 4096;
    const char *at(uint32_t ref) const { return _blocks[ref / BLOCK].get() + ref % BLOCK; }
    std::vector<std::unique_ptr<char[]>> _blocks;
    std::vector<uint32_t> _items;
    size_t _used = BLOCK;
    bool _truncated = false;
};

} // namespace fsops
