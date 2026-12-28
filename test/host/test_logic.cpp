#include <algorithm>
#include <cstring>
#include "modules/pocket/logic/js_lang.h"
// Unit tests of the hardware independent parts.
#include "host.h"
#include "modules/pocket/fsops.h"
#include "modules/pocket/logic/click_detector.h"
#include "modules/pocket/logic/mp3_info.h"
#include "modules/pocket/logic/play_queue.h"
#include "modules/pocket/logic/text_layout.h"
#include "modules/pocket/playlist.h"
#include "modules/pocket/ui.h"
#include <algorithm>
#include <cstdio>
#include <iostream>
#include <set>
#include <sys/stat.h>
#include <vector>

static void write(const std::string &p, const std::string &s) { CHECK(fsops::writeAll(p, s.data(), s.size())); }
static std::string read(const std::string &p) {
    std::string s;
    return fsops::readAll(p, s, 1 << 20) ? s : "<missing>";
}

static void testUtf8() {
    std::string s = "aЯ€😀\xff";
    std::vector<uint32_t> cps;
    for (size_t i = 0; i < s.size();) cps.push_back(utf8::next(s.data(), s.size(), i));
    CHECK((cps == std::vector<uint32_t>{'a', 0x42F, 0x20AC, 0x1F600, 0xFFFD}));
    CHECK_EQ(utf8::length("привет"), (size_t)6);
    std::vector<std::string> v = {"Track 10", "track 2", "Яблоко", "арбуз", "Track 1", "Album/z", "Album.mp3", "Арка"};
    std::sort(v.begin(), v.end(), [](auto &a, auto &b) { return utf8::naturalCompare(a.c_str(), b.c_str()) < 0; });
    CHECK((v == std::vector<std::string>{"Album/z", "Album.mp3", "Track 1", "track 2", "Track 10", "арбуз", "Арка", "Яблоко"}));
}

static void testShuffle() {
    for (uint32_t n : {1u, 2u, 3u, 7u, 100u, 1000u, 1025u, 4096u}) {
        ShuffleOrder o;
        o.reset(n, 77 + n);
        std::vector<bool> seen(n);
        uint32_t inPlace = 0;
        for (uint32_t i = 0; i < n; i++) {
            uint32_t t = o.at(i);
            CHECK(t < n && !seen[t]);
            seen[t] = true;
            CHECK(o.positionOf(t) == i);
            inPlace += t == i;
        }
        if (n >= 100) CHECK(inPlace < 12); // looks random, not like the original order
    }
}

static void testQueue() {
    const uint32_t N = 1234;
    PlayQueue q;
    q.begin(N, 1);
    q.select(5, 1);
    q.advance(1);
    CHECK_EQ(q.track(), 6u);
    q.previous();
    CHECK_EQ(q.track(), 5u);

    q.setMode(PlayMode::Shuffle, 99);
    CHECK_EQ(q.track(), 5u); // the current track goes on
    std::set<uint32_t> heard = {q.track()};
    std::vector<uint32_t> order = {q.track()};
    for (uint32_t i = 1; i < N; i++) {
        q.advance(i);
        CHECK(heard.insert(q.track()).second);
        order.push_back(q.track());
    }
    CHECK_EQ(heard.size(), (size_t)N); // all of them once
    q.previous();
    CHECK_EQ(q.track(), order[N - 2]);
    q.next(3);
    uint32_t last = q.track();
    // Reboot in the middle of a session
    PlayQueue r;
    CHECK(r.restore(q.state(), N));
    CHECK(!PlayQueue().restore(q.state(), N + 1));
    q.next(4);
    r.next(4);
    CHECK_EQ(q.track(), r.track());
    CHECK(q.track() != last); // a new round never repeats the last track at once

    q.setMode(PlayMode::RepeatOne, 0);
    uint32_t t = q.track();
    q.advance(0);
    CHECK_EQ(q.track(), t);
    q.next(0);
    CHECK_EQ(q.track(), (t + 1) % N);
    PlayQueue one;
    one.begin(1, 5);
    one.setMode(PlayMode::Shuffle, 5);
    one.next(6);
    one.previous();
    CHECK_EQ(one.track(), 0u);
}

static void testClicks() {
    auto play = [](std::vector<std::pair<bool, int>> parts) {
        ClickDetector d;
        std::string out;
        uint32_t t = 0xFFFFFF00u; // across the millis() overflow
        parts.push_back({false, 800});
        for (auto &p : parts)
            for (int i = 0; i < p.second; i += 10, t += 10) {
                Click c = d.update(p.first, t);
                if (c != Click::None) out += c == Click::Single ? 'S' : c == Click::Double ? 'D' : 'H';
            }
        return out;
    };
    CHECK_EQ(play({{true, 80}}), std::string("S"));
    CHECK_EQ(play({{true, 80}, {false, 120}, {true, 80}}), std::string("D"));
    CHECK_EQ(play({{true, 80}, {false, 600}, {true, 80}}), std::string("SS"));
    CHECK_EQ(play({{true, 1200}}), std::string("H"));
    CHECK_EQ(play({{true, 5000}}), std::string("H"));            // holding does not repeat
    CHECK_EQ(play({{true, 10}, {false, 300}}), std::string("")); // bounce
    CHECK_EQ(play({{true, 60}, {false, 10}, {true, 60}}), std::string("S"));
    CHECK_EQ(play({{true, 80}, {false, 100}, {true, 80}, {false, 100}, {true, 80}}), std::string("DS"));
}

static void testMp3() {
    // MPEG1 layer III, 128 kbps, 44.1 kHz, stereo: 417 bytes per frame
    std::vector<uint8_t> f(417 * 3 + 50);
    for (int i = 0; i < 3; i++) {
        uint8_t h[4] = {0xFF, 0xFB, 0x90, 0x00};
        memcpy(&f[50 + i * 417], h, 4);
    }
    Mp3Info i = mp3::analyze(f.data(), f.size(), 1000, 1000 + 50 + 16000 * 60);
    CHECK(i.valid);
    CHECK_EQ(i.audioStart, 1050u);
    CHECK_EQ(i.durationMs, 60000u); // 16000 bytes per second
    CHECK_EQ(i.offsetForMs(30000), 1050u + 480000u);
    CHECK_EQ(i.msForOffset(1050u + 480000u), 30000u);
    // VBR with a Xing header
    uint8_t x[] = {'X', 'i', 'n', 'g', 0, 0, 0, 1, 0, 0, 0x27, 0x10}; // 10000 frames
    memcpy(&f[50 + 36], x, sizeof(x));
    i = mp3::analyze(f.data(), f.size(), 0, 5000000);
    CHECK_EQ(i.durationMs, (uint32_t)(10000ull * 1152 * 1000 / 44100));
    uint8_t id3[10] = {'I', 'D', '3', 4, 0, 0, 0, 1, 2, 3};
    CHECK_EQ(mp3::id3v2Size(id3), 10u + (1 << 14) + (2 << 7) + 3);
    std::vector<uint8_t> junk(2000, 0x55);
    CHECK(!mp3::analyze(junk.data(), junk.size(), 0, 2000).valid);
}

static std::vector<std::string> wrapAll(const std::string &s, int cols) {
    std::vector<std::string> out;
    layout::Line l{0, 0, 0, false};
    do {
        l = layout::wrapLine(s.data(), s.size(), l.next, cols);
        out.push_back(s.substr(l.start, l.end - l.start));
    } while (!l.last);
    return out;
}

static void testLayout() {
    using V = std::vector<std::string>;
    CHECK((wrapAll("", 10) == V{""}));
    CHECK((wrapAll("a\n", 10) == V{"a", ""}));
    CHECK((wrapAll("hello big world", 9) == V{"hello big ", "world"}));
    CHECK((wrapAll("hello big world", 8) == V{"hello ", "big ", "world"}));
    CHECK((wrapAll("abcdefghij", 4) == V{"abcd", "efgh", "ij"}));
    CHECK((wrapAll("привет мир", 6) == V{"привет ", "мир"}));
    CHECK((wrapAll("abcd\nef", 4) == V{"abcd", "ef"}));
    CHECK((wrapAll("abcd \nef", 4) == V{"abcd ", "ef"}));

    // Property test: nothing is lost, every line fits, walking up mirrors walking down.
    uint32_t r = 7;
    auto rnd = [&](int n) { return (r = r * 1103515245 + 12345, (r >> 16) % n); };
    for (int round = 0; round < 300; round++) {
        std::string s;
        for (int i = rnd(200); i > 0; i--) {
            static const char *parts[] = {" ", "\n", "a", "bc", "я", "жук", "word", "  ", "x"};
            s += parts[rnd(9)];
        }
        int cols = 1 + rnd(12);
        std::vector<size_t> starts;
        layout::Line l{0, 0, 0, false};
        std::string joined;
        do {
            l = layout::wrapLine(s.data(), s.size(), l.next, cols);
            starts.push_back(l.start);
            joined += s.substr(l.start, l.next - l.start);
            CHECK(utf8::length(s.data() + l.start, l.end - l.start) <= (size_t)cols + 1);
            CHECK(l.last || l.next > l.start);
        } while (!l.last && starts.size() < 1000);
        CHECK_EQ(joined, s);
        for (size_t i = starts.size() - 1; i > 0; i--)
            CHECK_EQ(layout::previousLine(s.data(), s.size(), starts[i], cols), starts[i - 1]);
    }
    TextBuffer b(20);
    CHECK(b.insert("привет", 12));
    b.cursor = b.before(b.cursor);
    CHECK(b.backspace());
    CHECK_EQ(std::string(b.data()), std::string("привт"));
    CHECK(b.del());
    CHECK_EQ(std::string(b.data()), std::string("прив"));
    CHECK(!b.insert("01234567890123", 14)); // over the limit: refused, nothing changes
    CHECK_EQ(b.size(), (size_t)8);
}

static void testFiles(const std::string &root) {
    std::string d = root + "/fs";
    CHECK(fsops::makeDirs(d + "/a/b/c"));
    write(d + "/a/one.txt", "1");
    write(d + "/a/b/c/два.txt", "22");
    CHECK_EQ(fsops::uniquePath(d + "/a/one.txt"), d + "/a/one (2).txt");
    uint32_t files = 0;
    CHECK_EQ(fsops::treeSize(d + "/a", files, nullptr), (uint64_t)3);
    CHECK_EQ(files, 2u);
    CHECK(fsops::copy(d + "/a", d + "/a/b/x", nullptr) == fsops::Result::IntoItself);
    CHECK(fsops::move(d + "/a", d + "/a/y", nullptr) == fsops::Result::IntoItself);
    CHECK(fsops::copy(d + "/a", d + "/ab", nullptr) == fsops::Result::Ok); // "ab" is not inside "a"
    CHECK_EQ(read(d + "/ab/b/c/два.txt"), std::string("22"));
    CHECK(fsops::copy(d + "/a/one.txt", d + "/ab/one.txt", nullptr) == fsops::Result::Error); // never overwrites
    // Cancelling a copy leaves neither half a file nor half a folder
    int calls = 0;
    auto cancel = [&](const std::string &, uint64_t) { return ++calls < 2; };
    CHECK(fsops::copy(d + "/a", d + "/part", cancel) == fsops::Result::Cancelled);
    CHECK(!fsops::exists(d + "/part"));
    CHECK(fsops::move(d + "/ab/one.txt", d + "/moved.txt", nullptr) == fsops::Result::Ok);
    CHECK(!fsops::exists(d + "/ab/one.txt") && read(d + "/moved.txt") == "1");
    write(d + "/moved.txt", "new"); // replaces through a temporary file
    CHECK_EQ(read(d + "/moved.txt"), std::string("new"));
    CHECK(!fsops::exists(d + "/moved.txt.bak~") && !fsops::exists(d + "/moved.txt.tmp~"));
    CHECK(fsops::remove(d + "/a", nullptr) == fsops::Result::Ok);
    CHECK(!fsops::exists(d + "/a"));

    CHECK(fsops::validName("Заметка 1.txt") && !fsops::validName("a/b") && !fsops::validName("..") && !fsops::validName("x."));
    CHECK_EQ(fsops::sanitizeName("a/b:c?.txt"), std::string("a_b_c_.txt"));
    CHECK_EQ(fsops::sanitizeName("../../etc"), std::string(".._.._etc"));
    CHECK_EQ(fsops::sanitizeName(" . "), std::string("file"));

    std::string many = root + "/many";
    fsops::makeDirs(many + "/zdir");
    for (int i = 0; i < 1500; i++) write(many + "/file " + std::to_string(i) + ".txt", "");
    fsops::Listing l;
    CHECK(l.load(many));
    CHECK_EQ(l.size(), (size_t)1501);
    CHECK(l.isDir(0));
    CHECK_EQ(std::string(l.name(3)), std::string("file 2.txt"));
    CHECK_EQ(std::string(l.name(1500)), std::string("file 1499.txt"));
}

static void testPlaylist(const std::string &root) {
    std::string m = root + "/lib";
    Playlist p;
    CHECK(p.open(m, false, nullptr) == Playlist::Status::Empty);
    std::vector<std::string> expected;
    for (int a = 0; a < 40; a++) {
        std::string dir = "Исполнитель " + std::to_string(a) + "/Альбом с довольно длинным названием";
        fsops::makeDirs(m + "/" + dir);
        for (int t = 1; t <= 50; t++) {
            std::string rel = dir + "/" + std::to_string(t) + " - Песня номер " + std::to_string(t) + ".mp3";
            write(m + "/" + rel, "");
            expected.push_back(rel);
        }
    }
    write(m + "/._hidden.mp3", "");
    write(m + "/cover.jpg", "");
    write(m + "/Zed.MP3", "");
    expected.push_back("Zed.MP3");
    std::sort(expected.begin(), expected.end(), [](auto &a, auto &b) { return utf8::naturalCompare(a.c_str(), b.c_str()) < 0; });

    CHECK(p.open(m, false, nullptr) == Playlist::Status::Ok); // ~230 KB of paths: needs the external merge
    CHECK_EQ(p.count(), (uint32_t)expected.size());
    bool same = true;
    for (size_t i = 0; i < expected.size(); i++) same &= p.path(i) == expected[i];
    CHECK(same);
    CHECK(p.path(p.count()).empty());
    CHECK_EQ(p.indexOf(expected[777]), 777);
    CHECK_EQ(p.indexOf("nope"), -1);
    CHECK_EQ(p.search("исполнитель 7/", 0), p.indexOf("Исполнитель 7/Альбом с довольно длинным названием/1 - Песня номер 1.mp3"));
    CHECK_EQ(p.search("ZED", 100), p.indexOf("Zed.MP3"));
    CHECK_EQ(p.search("нет такого", 5), -1);
    CHECK_EQ(Playlist::title("a/b/01. Song.v2.mp3"), std::string("01. Song.v2"));
    CHECK_EQ(Playlist::folder("a/b/x.mp3"), std::string("a/b"));

    // Unchanged library: the index is reused. Any change: rebuilt.
    int sorting = 0;
    auto count = [&](const char *stage, uint32_t) { return sorting += !strcmp(stage, "Sorting"), true; };
    CHECK(p.open(m, false, count) == Playlist::Status::Ok);
    CHECK_EQ(sorting, 0);
    rename((m + "/Zed.MP3").c_str(), (m + "/Zeb.MP3").c_str());
    CHECK(p.open(m, false, count) == Playlist::Status::Ok);
    CHECK(sorting > 0);
    CHECK(p.indexOf("Zeb.MP3") >= 0 && p.indexOf("Zed.MP3") < 0);
    // A damaged index is noticed
    p.close();
    FILE *f = fopen((m + "/playlist.idx").c_str(), "ab");
    fputs("junk", f);
    fclose(f);
    sorting = 0;
    CHECK(p.open(m, false, count) == Playlist::Status::Ok);
    CHECK(sorting > 0);
    CHECK(p.open(m, true, [](const char *, uint32_t) { return false; }) == Playlist::Status::Cancelled);
    CHECK(!fsops::exists(m + "/playlist.idx.runs~") && !fsops::exists(m + "/playlist.idx.new~"));
}

static void testTyping() {
    auto t = [](char base, char c, uint8_t mods = 0) {
        kbd::Event e;
        e.code = kbd::Char;
        e.base = base;
        e.ch = c;
        e.mods = mods;
        return ui::typed(e);
    };
    ui::cyrillic = false;
    CHECK_EQ(t('q', 'Q', kbd::SHIFT_KEY), std::string("Q"));
    CHECK_EQ(t('s', 's', kbd::CTRL), std::string(""));
    ui::cyrillic = true;
    CHECK_EQ(t('q', 'q'), std::string("й"));
    CHECK_EQ(t('.', '>', kbd::SHIFT_KEY), std::string("Ю"));
    CHECK_EQ(t('z', 'z'), std::string("я"));
    CHECK_EQ(t('t', 't', kbd::FN), std::string("ё"));
    CHECK_EQ(t(']', '}', kbd::FN | kbd::SHIFT_KEY), std::string("Ї"));
    CHECK_EQ(t('/', '/'), std::string("."));
    CHECK_EQ(t('/', '?', kbd::SHIFT_KEY), std::string(","));
    CHECK_EQ(t('5', '5'), std::string("5"));
    ui::cyrillic = false;
}

static std::string translated(const std::string &s) {
    std::string out;
    return js::translate(s.data(), s.size(), out) ? out : "(same)";
}
static void testModernJs() {
    CHECK_EQ(translated("var a = 1; // let `x` => 2\nconsole.log(\"let\");"), std::string("(same)"));
    CHECK_EQ(translated("let a = 1;"), std::string("var a = 1;"));
    CHECK_EQ(translated("a.map(x => x * 2);"), std::string("a.map(function(x ){return ( x * 2)});"));
    CHECK_EQ(translated("let f = (a, b) => { return a; }"), std::string("var f = function(a, b)  { return a; }"));
    CHECK_EQ(translated("`a${b}\"`"), std::string("(\"a\"+(b)+\"\\\"\")"));
    const char *const good[] = {
        "let n = 2;\nconst add = a => b => a + b\nconsole.log(`sum ${add(n)(3)} ${n > 1 ? `many ${n}` : \"one\"}`);",
        "const o = () => ({ a: 1, f: (x) => x + 1 });\nconsole.error(o().f(2));",
        "for (let i of [1, 2]) {\n  let q = i;\n  setTimeout(() => console.log(q), 10);\n}",
        "let t = `two\nlines`;\nprint(t);",
    };
    for (const char *s : good) {
        std::string text = s, out = translated(text);
        CHECK_EQ(std::count(out.begin(), out.end(), '\n'), std::count(text.begin(), text.end(), '\n')); // errors keep their line
        plat::ScriptError e;
        bool failed = plat::checkScript(text.c_str(), text.size(), e);
        CHECK_EQ(failed ? e.text : std::string(), std::string());
        auto issues = js::lint(text.data(), text.size());
        CHECK_EQ(issues.empty() ? std::string() : issues[0].text, std::string());
    }
    // Cut anywhere, also inside of quotes and holes: nothing may be read past the end (run under ASan)
    for (const char *s : good)
        for (size_t n = 0; n <= strlen(s); n++) {
            std::vector<char> part(s, s + n);
            std::string out;
            js::translate(part.data(), n, out);
            js::lint(part.data(), n);
        }
}

int main(int, char **argv) {
    testModernJs();
    std::string root = argv[1];
    testUtf8();
    testShuffle();
    testQueue();
    testClicks();
    testMp3();
    testLayout();
    testTyping();
    testFiles(root);
    testPlaylist(root);
    printf(failures ? "logic: %d FAILED\n" : "logic: all passed\n", failures);
    return failures != 0;
}
