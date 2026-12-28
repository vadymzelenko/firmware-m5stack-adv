#include "audio_engine.h"
#include "logic/mp3_info.h"
#include "plat.h"
#include <AudioFileSource.h>
#include <AudioGeneratorMP3.h>
#include <AudioOutput.h>
#include <driver/i2s_std.h>
#include <esp_heap_caps.h>
#include <fcntl.h>
#include <globals.h>
#include <memory>
#include <sys/stat.h>
#include <unistd.h>

void _setup_codec_speaker(bool enable);
// Board hooks (interface.cpp). They return false on boards without a codec.
bool _codec_speaker_format16();
bool _codec_speaker_volume(int8_t halfDb); // 0 = full scale
bool _codec_speaker_mute(bool mute);
void _codec_speaker_release();

namespace audio {

namespace {

constexpr size_t FILE_BUFFER = 6144;
constexpr int BLOCK = 576;            // samples handed to the I2S driver at once, 13 ms
constexpr int DMA_BUFFERS = 8;        // 8 x 1000 mono samples = 180 ms at 44.1 kHz: enough to ride out
constexpr int DMA_FRAMES = 1000;      // the pauses SD cards take, and small enough to leave room for others
constexpr uint32_t TASK_STACK = 7168; // 2.4 KB measured, about 4.5 for files with a free bitrate

// Buffered reader over POSIX: libmad asks for ~1.5 KB at a time, the card likes bigger requests.
class FileSource : public AudioFileSource {
public:
    explicit FileSource(uint8_t *buffer) : _buf(buffer) {}
    ~FileSource() override { closeFile(); }
    bool open(const char *path) override {
        closeFile();
        _fd = ::open(path, O_RDONLY);
        if (_fd < 0) return false;
        struct stat st;
        if (fstat(_fd, &st) != 0) return false;
        _size = st.st_size;
        _pos = _bufStart = _bufLen = 0;
        return true;
    }
    void limit(uint32_t size) { _size = size; }
    uint32_t read(void *data, uint32_t len) override {
        uint8_t *out = (uint8_t *)data;
        uint32_t done = 0;
        while (done < len && _pos < _size) {
            if (_pos < _bufStart || _pos >= _bufStart + _bufLen) {
                uint32_t from = _pos & ~511u; // whole sectors go straight to the buffer
                if (lseek(_fd, from, SEEK_SET) < 0) break;
                ssize_t n = ::read(_fd, _buf, FILE_BUFFER);
                if (n <= 0 || from + n <= _pos) {
                    error = n < 0;
                    break;
                }
                _bufStart = from;
                _bufLen = n;
            }
            uint32_t n = min(min(len - done, _bufStart + _bufLen - _pos), _size - _pos);
            memcpy(out + done, _buf + (_pos - _bufStart), n);
            done += n;
            _pos += n;
        }
        return done;
    }
    bool seek(int32_t pos, int dir) override {
        int64_t p = dir == SEEK_SET ? pos : dir == SEEK_CUR ? (int64_t)_pos + pos : (int64_t)_size + pos;
        if (p < 0 || p > _size) return false;
        _pos = p;
        return true;
    }
    bool close() override {
        closeFile();
        return true;
    }
    bool isOpen() override { return _fd >= 0; }
    uint32_t getSize() override { return _size; }
    uint32_t getPos() override { return _pos; }
    bool error = false;

private:
    void closeFile() {
        if (_fd >= 0) ::close(_fd);
        _fd = -1;
        error = false;
    }
    uint8_t *_buf;
    int _fd = -1;
    uint32_t _size = 0, _pos = 0, _bufStart = 0, _bufLen = 0;
};

// Keeps one I2S channel open for the whole session, so changing tracks causes no clicks or allocations.
class I2SOutput : public AudioOutput {
public:
    bool open() {
        const BruceConfigPins::SpeakerPins &p = bruceConfigPins.speaker_bus;
        i2s_chan_config_t chan = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO, I2S_ROLE_MASTER);
        chan.dma_desc_num = DMA_BUFFERS;
        chan.dma_frame_num = DMA_FRAMES;
        chan.auto_clear = true; // silence instead of a stuck buffer when there is nothing to play
        if (i2s_new_channel(&chan, &_tx, nullptr) != ESP_OK) return false;
        // Both headphone channels are fed by a mono codec: send one channel, the driver doubles it.
        i2s_std_config_t cfg = {
            .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(44100),
            .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
            .gpio_cfg = {
                         .mclk = (gpio_num_t)p.mclk,
                         .bclk = (gpio_num_t)p.bclk,
                         .ws = (gpio_num_t)p.ws,
                         .dout = (gpio_num_t)p.dout,
                         .din = I2S_GPIO_UNUSED,
                         .invert_flags = {},
                         },
        };
        cfg.slot_cfg.slot_mask = I2S_STD_SLOT_BOTH;
        if (i2s_channel_init_std_mode(_tx, &cfg) != ESP_OK || i2s_channel_enable(_tx) != ESP_OK) {
            shut();
            return false;
        }
        _rate = 44100;
        return true;
    }
    void shut() {
        if (!_tx) return;
        i2s_channel_disable(_tx);
        i2s_del_channel(_tx);
        _tx = nullptr;
    }
    uint32_t latencyMs() const { return (uint32_t)DMA_BUFFERS * DMA_FRAMES * 1000 / _rate; }
    uint32_t playedMs() const { return (uint32_t)(_written * 1000 / _rate); }
    void resetClock() {
        _written = 0;
        _n = 0;
        _ramp = 0;
    }
    void setSoftGain(int q8) { _gain = q8; }
    void finish() { writeBlock(); }

    bool begin() override { return true; }
    bool stop() override { return true; }
    bool SetRate(int hz) override {
        if (hz == (int)_rate || hz < 8000) return true;
        writeBlock();
        vTaskDelay(pdMS_TO_TICKS(latencyMs())); // let the previous track end at its own speed
        i2s_std_clk_config_t clk = I2S_STD_CLK_DEFAULT_CONFIG((uint32_t)hz);
        i2s_channel_disable(_tx);
        i2s_channel_reconfig_std_clock(_tx, &clk);
        i2s_channel_enable(_tx);
        _rate = hz;
        return true;
    }
    bool ConsumeSample(int16_t s[2]) override {
        if (_n == BLOCK) {
            writeBlock();
            return false; // hands control back to the task loop, the sample is offered again
        }
        int32_t v = channels == 1 ? s[0] : (s[0] + s[1]) / 2;
        if (_ramp < RAMP) v = v * _ramp++ / RAMP; // no click when starting in the middle of a wave
        _block[_n++] = (int16_t)((v * _gain) >> 8);
        return true;
    }

private:
    static constexpr int RAMP = 512;
    void writeBlock() {
        size_t left = _n * sizeof(int16_t), sent = 0;
        const uint8_t *p = (const uint8_t *)_block;
        while (left) {
            if (i2s_channel_write(_tx, p, left, &sent, 1000) != ESP_OK && !sent) break;
            p += sent;
            left -= sent;
        }
        _written += _n;
        _n = 0;
    }
    i2s_chan_handle_t _tx = nullptr;
    int16_t _block[BLOCK];
    int _n = 0, _ramp = RAMP, _gain = 256;
    uint32_t _rate = 44100;
    uint64_t _written = 0;
};

struct Command {
    enum Type : uint8_t { Play, Pause, Seek, Volume, Quit } type;
    bool flag;    // paused
    bool gapless; // Play: the previous track ended by itself, let its tail ring out
    uint32_t value;
    char *path;
};

struct Engine {
    uint8_t *fileBuffer = nullptr;
    void *mad[4] = {};
    AudioGeneratorMP3 *mp3 = nullptr;
    FileSource *source = nullptr;
    I2SOutput out;
    QueueHandle_t commands = nullptr;
    volatile TaskHandle_t task = nullptr;
    bool hasCodec = false;

    volatile State state = State::Idle;
    volatile uint32_t position = 0, duration = 0;
    volatile uint16_t kbps = 0;

    Mp3Info info;
    uint32_t baseMs = 0;
    bool muted = false;
    uint32_t unmuteAt = 0;

    ~Engine() {
        delete mp3;
        delete source;
        free(fileBuffer);
        for (void *p : mad) free(p);
        if (commands) vQueueDelete(commands);
    }

    void mute() {
        if (hasCodec && !muted) _codec_speaker_mute(true);
        muted = true;
    }
    void unmute() {
        if (hasCodec && muted) _codec_speaker_mute(false);
        muted = false;
    }

    bool openTrack(const char *path) {
        uint8_t *probe = (uint8_t *)mad[3]; // the synth buffer is free between tracks
        const uint32_t probeSize = min<uint32_t>(4096, AudioGeneratorMP3::preAllocSynthSize());
        if (!source->open(path)) return false;
        if (source->read(probe, 10) != 10) return false;
        uint32_t start = mp3::id3v2Size(probe), size = source->getSize();
        if (start >= size) start = 0;
        uint8_t tag[3] = {};
        if (size > 128 && source->seek(size - 128, SEEK_SET) && source->read(tag, 3) == 3 && !memcmp(tag, "TAG", 3))
            size -= 128;
        // Some files have padding or a second tag in front of the audio: look a bit further before giving up.
        info = Mp3Info();
        for (int i = 0; i < 16 && !info.valid && start < size; i++, start += probeSize - 1500) {
            if (!source->seek(start, SEEK_SET)) break;
            uint32_t n = source->read(probe, probeSize);
            info = mp3::analyze(probe, n, start, size);
        }
        if (!info.valid) return false;
        source->limit(size);
        duration = info.durationMs;
        kbps = info.bitrateKbps;
        return true;
    }
    void startAt(uint32_t ms) {
        if (info.durationMs && ms + 1500 > info.durationMs) ms = 0;
        source->seek(info.offsetForMs(ms), SEEK_SET);
        baseMs = ms;
        position = ms;
        out.resetClock();
    }

    void handle(Command &c) {
        switch (c.type) {
            case Command::Play: {
                if (!c.gapless) mute();
                if (mp3->isRunning()) mp3->stop();
                bool ok = openTrack(c.path);
                free(c.path);
                if (ok) {
                    startAt(c.value);
                    ok = mp3->begin(source, &out);
                }
                if (!ok) {
                    source->close();
                    state = State::Failed;
                    break;
                }
                unmuteAt = millis() + out.latencyMs();
                state = c.flag ? State::Paused : State::Playing;
                break;
            }
            case Command::Pause:
                if (c.flag && state == State::Playing) {
                    mute();
                    state = State::Paused;
                } else if (!c.flag && state == State::Paused) {
                    unmuteAt = millis();
                    state = State::Playing;
                }
                break;
            case Command::Seek:
                if (state != State::Playing && state != State::Paused) break;
                mute();
                unmuteAt = millis() + out.latencyMs();
                startAt(c.value);
                mp3->desync();
                break;
            case Command::Volume: {
                int step = c.value;
                // 2.5 dB per step, 0 is silent
                if (hasCodec) _codec_speaker_volume(step ? (int8_t)((step - VOLUME_STEPS) * 5) : INT8_MIN);
                else out.setSoftGain(step ? (int)(256 * powf(10.0f, (step - VOLUME_STEPS) * 2.5f / 20)) : 0);
                break;
            }
            case Command::Quit: break;
        }
    }

    void run() {
        Command c;
        while (true) {
            if (xQueueReceive(commands, &c, state == State::Playing ? 0 : portMAX_DELAY) == pdTRUE) {
                if (c.type == Command::Quit) break;
                handle(c);
                continue;
            }
            if (state != State::Playing) continue;
            if (muted && (int32_t)(millis() - unmuteAt) >= 0) unmute();
            bool more = mp3->loop();
            uint32_t played = out.playedMs(), latency = out.latencyMs();
            position = baseMs + (played > latency ? played - latency : 0);
            if (!more) {
                bool broken = source->error;
                out.finish();
                if (mp3->isRunning()) mp3->stop();
                state = broken ? State::Failed : State::Ended;
            }
        }
        mute();
        if (mp3->isRunning()) mp3->stop();
        source->close();
        task = nullptr;
        vTaskDelete(nullptr);
    }
};

Engine *engine = nullptr;

void send(Command::Type type, uint32_t value, bool flag = false, char *path = nullptr, bool gapless = false) {
    Command c{type, flag, gapless, value, path};
    if (!engine || xQueueSend(engine->commands, &c, pdMS_TO_TICKS(1000)) != pdTRUE) free(path);
}

} // namespace

bool begin() {
    if (engine) return true;
    Engine *e = new Engine();
    const size_t sizes[4] = {
        (size_t)AudioGeneratorMP3::preAllocBuffSize(),
        (size_t)AudioGeneratorMP3::preAllocStreamSize(),
        (size_t)AudioGeneratorMP3::preAllocFrameSize(),
        (size_t)AudioGeneratorMP3::preAllocSynthSize(),
    };
    bool ok = true;
    for (int i = 0; i < 4; i++) ok = (e->mad[i] = heap_caps_calloc(1, sizes[i], MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)) && ok;
    e->fileBuffer = (uint8_t *)heap_caps_malloc(FILE_BUFFER, MALLOC_CAP_DMA);
    e->commands = xQueueCreate(8, sizeof(Command));
    ok = ok && e->fileBuffer && e->commands;
    if (ok) {
        e->mp3 = new AudioGeneratorMP3(
            e->mad[0], sizes[0], e->mad[1], sizes[1], e->mad[2], sizes[2], e->mad[3], sizes[3]
        );
        e->source = new FileSource(e->fileBuffer);
        ok = e->out.open();
    }
    if (!ok) {
        delete e;
        return false;
    }
    _setup_codec_speaker(true);
    e->hasCodec = _codec_speaker_format16();
    e->mute();
    engine = e;
    // Core 0 is free once the radio is off; the user interface runs on core 1.
    TaskHandle_t handle = nullptr;
    if (xTaskCreatePinnedToCore([](void *p) { ((Engine *)p)->run(); }, "mp3", TASK_STACK, e, 5, &handle, 0) != pdPASS) {
        e->out.shut();
        engine = nullptr;
        delete e;
        return false;
    }
    e->task = handle;
    return true;
}

void end() {
    if (!engine) return;
    send(Command::Quit, 0);
    for (int i = 0; i < 300 && engine->task; i++) vTaskDelay(pdMS_TO_TICKS(10));
    _codec_speaker_mute(false);
    _codec_speaker_release();
    engine->out.shut();
    Engine *e = engine;
    engine = nullptr;
    delete e;
}

void play(const std::string &path, uint32_t fromMs, bool paused) {
    if (!engine) return;
    bool gapless = engine->state == State::Ended;
    engine->state = paused ? State::Paused : State::Playing; // the old result must not be read again
    engine->position = fromMs;
    send(Command::Play, fromMs, paused, strdup(path.c_str()), gapless);
}
void pause(bool paused) { send(Command::Pause, 0, paused); }
void seek(uint32_t ms) { send(Command::Seek, ms); }
void setVolume(int step) { send(Command::Volume, constrain(step, 0, VOLUME_STEPS)); }
Status status() {
    if (!engine) return {State::Idle, 0, 0, 0};
    return {engine->state, engine->position, engine->duration, engine->kbps};
}

} // namespace audio
