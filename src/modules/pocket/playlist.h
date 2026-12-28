#pragma once
// Music library index: /music/playlist.idx holds the sorted track paths plus a table of offsets, so any
// title is one short read away and no list of paths is ever kept in RAM.
//
//   Header | path\0 path\0 ... (relative to the music folder) | uint32 offset[count]
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>

class Playlist {
public:
    enum class Status : uint8_t { Ok, Empty, Cancelled, Error };
    // Called now and then with the number of tracks found; return false to cancel.
    using Progress = std::function<bool(const char *stage, uint32_t tracks)>;

    ~Playlist() { close(); }

    // Opens the index of `root` and rebuilds it when files were added, removed or renamed.
    Status open(const std::string &root, bool forceRebuild, const Progress &progress);
    // The same without looking for changed files: at once, for music that goes on after an interruption.
    bool reopen(const std::string &root);
    void close();

    uint32_t count() const { return _head.count; }
    std::string path(uint32_t index);   // relative path, empty on a read error
    std::string fullPath(uint32_t index);
    static std::string title(const std::string &path);  // file name without extension
    static std::string folder(const std::string &path); // parent folders, may be empty
    // First track at or after `from` (wrapping) whose path contains the text, -1 when none does.
    int32_t search(const std::string &text, uint32_t from);
    int32_t indexOf(const std::string &path);

    static constexpr const char *INDEX_NAME = "playlist.idx";

private:
    struct Header {
        char magic[8];
        uint32_t count, tableOffset, fingerprint, size;
    };
    static bool scan(
        const std::string &root, const Progress &progress, const char *stage,
        const std::function<bool(const std::string &rel)> &found, bool &cancelled
    );
    Status build(const Progress &progress);
    bool readHeader(const uint32_t *count = nullptr, uint32_t fingerprint = 0); // no count: any index will do
    bool forEach(uint32_t from, const std::function<bool(uint32_t, const std::string &)> &fn);

    std::string _root;
    Header _head = {};
    FILE *_f = nullptr;
};
