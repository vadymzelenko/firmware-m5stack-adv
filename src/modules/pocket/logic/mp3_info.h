#pragma once
// Minimal MP3 header parser: where the audio starts, average bitrate, duration.
// Works on a small window of the file, handles ID3v2, Xing/Info and VBRI headers.
#include <cstdint>
#include <cstring>

struct Mp3Info {
    uint32_t audioStart = 0;  // first byte after ID3v2
    uint32_t audioBytes = 0;  // up to the end of file (ID3v1 excluded when known)
    uint32_t durationMs = 0;  // 0 when unknown
    uint32_t sampleRate = 0;
    uint16_t bitrateKbps = 0; // average
    bool valid = false;

    uint32_t offsetForMs(uint32_t ms) const {
        if (!durationMs) return audioStart;
        if (ms > durationMs) ms = durationMs;
        return audioStart + (uint32_t)((uint64_t)audioBytes * ms / durationMs);
    }
    uint32_t msForOffset(uint32_t offset) const {
        if (!audioBytes || offset <= audioStart) return 0;
        uint64_t ms = (uint64_t)(offset - audioStart) * durationMs / audioBytes;
        return ms > durationMs ? durationMs : (uint32_t)ms;
    }
};

namespace mp3 {

// Size of the ID3v2 tag at the start of the file, 0 when there is none. Needs 10 bytes.
inline uint32_t id3v2Size(const uint8_t *h) {
    if (memcmp(h, "ID3", 3) != 0 || h[3] == 0xFF || h[4] == 0xFF) return 0;
    uint32_t size =
        ((uint32_t)(h[6] & 0x7F) << 21) | ((uint32_t)(h[7] & 0x7F) << 14) | ((h[8] & 0x7F) << 7) | (h[9] & 0x7F);
    return size + 10 + ((h[5] & 0x10) ? 10 : 0);
}

struct Frame {
    uint32_t size, sampleRate, samples, kbps;
    uint8_t version; // 0 = MPEG 2.5, 2 = MPEG 2, 3 = MPEG 1
    bool mono;
};

inline bool parseFrame(const uint8_t *h, Frame &f) {
    if (h[0] != 0xFF || (h[1] & 0xE0) != 0xE0) return false;
    uint8_t version = (h[1] >> 3) & 3, layer = (h[1] >> 1) & 3, br = h[2] >> 4, sr = (h[2] >> 2) & 3;
    if (version == 1 || layer != 1 || br == 0 || br == 15 || sr == 3) return false; // Layer III only
    static const uint16_t kbpsV1[] = {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320};
    static const uint16_t kbpsV2[] = {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160};
    static const uint16_t rates[] = {44100, 48000, 32000};
    f.version = version;
    f.kbps = version == 3 ? kbpsV1[br] : kbpsV2[br];
    f.sampleRate = rates[sr] >> (version == 3 ? 0 : version == 2 ? 1 : 2);
    f.samples = version == 3 ? 1152 : 576;
    f.size = f.samples / 8 * f.kbps * 1000 / f.sampleRate + ((h[2] >> 1) & 1);
    f.mono = (h[3] >> 6) == 3;
    return true;
}

inline uint32_t be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

// buf/len: bytes of the file starting at audioStart. fileSize: whole file.
inline Mp3Info analyze(const uint8_t *buf, uint32_t len, uint32_t audioStart, uint32_t fileSize) {
    Mp3Info info;
    info.audioStart = audioStart;
    if (fileSize <= audioStart) return info;
    for (uint32_t i = 0; i + 4 <= len; i++) {
        Frame f;
        if (!parseFrame(buf + i, f)) continue;
        // A lone sync pattern may be garbage: the next frame has to line up when it is in the window.
        Frame g;
        if (i + f.size + 4 <= len && !parseFrame(buf + i + f.size, g)) continue;

        info.valid = true;
        info.audioStart = audioStart + i;
        info.audioBytes = fileSize - info.audioStart;
        info.sampleRate = f.sampleRate;
        info.bitrateKbps = f.kbps;

        uint32_t frames = 0;
        uint32_t side = f.version == 3 ? (f.mono ? 17 : 32) : (f.mono ? 9 : 17);
        const uint8_t *x = buf + i + 4 + side;
        if (i + 4 + side + 12 <= len && (!memcmp(x, "Xing", 4) || !memcmp(x, "Info", 4))) {
            if (be32(x + 4) & 1) frames = be32(x + 8);
        } else if (i + 4 + 32 + 18 <= len && !memcmp(buf + i + 36, "VBRI", 4)) {
            frames = be32(buf + i + 36 + 14);
        }
        if (frames) {
            info.durationMs = (uint32_t)((uint64_t)frames * f.samples * 1000 / f.sampleRate);
            if (info.durationMs) info.bitrateKbps = (uint16_t)((uint64_t)info.audioBytes * 8 / info.durationMs);
        } else {
            info.durationMs = (uint32_t)((uint64_t)info.audioBytes * 8 / f.kbps);
        }
        return info;
    }
    return info;
}

} // namespace mp3
