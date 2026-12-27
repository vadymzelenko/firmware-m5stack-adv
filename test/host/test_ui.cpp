// Drives the real apps with a scripted keyboard and checks what ends up on the "card".
#include "host.h"
#include "modules/pocket/files.h"
#include "modules/pocket/fsops.h"
#include "modules/pocket/phone_screen.h"
#include "modules/pocket/player.h"
#include "modules/pocket/text_apps.h"
#include "modules/pocket/ui.h"
#include <cstdio>
#include <iostream>

using namespace kbd;

static void write(const std::string &p, const std::string &s) {
    fsops::makeDirs(fsops::dirName(p));
    CHECK(fsops::writeAll(p, s.data(), s.size()));
}
static std::string read(const std::string &p) {
    std::string s;
    return fsops::readAll(p, s, 1 << 20) ? s : "<missing>";
}

static void testNotes(const std::string &sd) {
    // First note: default name, Cyrillic and English text, wrapping, navigation
    key(Enter); // "+ New note"
    shotLater("note-name.png");
    key(Enter); // accept "Note 1"
    typeText("Training plan\n");
    key(Opt);
    typeText("ghbdtn"); // "привет" typed on the same keys
    key(Opt);
    typeText(" 5 km run then stretching and a long enough line to wrap");
    shotLater("editor.png");
    ch(';', FN); // up
    ch(',', CTRL); // line start
    typeText("[X]");
    ch('s', CTRL);
    ch('h', CTRL);
    shotLater("editor-help.png");
    key(Esc);
    key(Esc); // saved: leaves without a question
    shotLater("notes.png");
    // Second note is discarded
    ch('n');
    key(Enter);
    typeText("junk");
    key(Esc);
    shotLater("save-question.png");
    ch('2'); // Don't save
    key(Esc);
    run(notesApp, "notes");
    CHECK_EQ(read(sd + "/notes/Note 1.txt"),
             std::string("Training plan\nпривет 5 km run then [X]stretching and a long enough line to wrap"));
    CHECK(!fsops::exists(sd + "/notes/Note 2.txt"));

    // Rename with an invalid name first, then delete
    ch('.');
    ch('r');
    typeText("/");
    key(Enter); // refused
    key(Enter); // closes the message
    key(Backspace);
    typeText(" old");
    key(Enter);
    at([sd] { CHECK(fsops::exists(sd + "/notes/Note 1 old.txt")); });
    ch('d');
    shotLater("delete.png");
    key(Enter); // Cancel is preselected
    at([sd] { CHECK(fsops::exists(sd + "/notes/Note 1 old.txt")); });
    ch('d');
    key(Tab);
    key(Enter);
    key(Esc);
    run(notesApp, "notes 2");
    CHECK(!fsops::exists(sd + "/notes/Note 1 old.txt"));
}

static void testEditorKeys(const std::string &sd) {
    std::string f = sd + "/e.txt";
    write(f, "one\r\ntwo\r\nthree");
    key(Backspace); // at the end of the text
    ch('k', CTRL);  // delete "thre"
    ch(';', FN);
    ch('/', CTRL);  // end of "two"... the empty last line is below
    key(Backspace);
    ch(',', FN);
    key(Backspace, FN); // deletes to the right
    key(Tab);           // text size
    typeText("!");
    key(Esc);
    key(Enter); // Save
    run([f] { textEditor(f); }, "editor");
    CHECK_EQ(read(f), std::string("one\nt!\n"));
    ui::cyrillic = false;
    key(Tab);
    key(Tab); // back to M
    key(Esc);
    run([f] { textEditor(f); }, "editor sizes");
}

static void testFilesApp(const std::string &sd) {
    write(sd + "/docs/readme.md", "# Title\n\nSome *text* with a long line that has to be wrapped on the small screen.\n\n> quote\n");
    std::string big;
    for (int i = 1; i <= 3000; i++) big += "Line number " + std::to_string(i) + " Съешь ещё этих мягких булок\n";
    write(sd + "/docs/big.txt", big);
    write(sd + "/photo.jpg", "x");
    fsops::makeDirs(sd + "/archive");

    shotLater("files.png");
    key(Down); // docs (archive, docs, music?, notes, ...)
    key(Enter);
    key(Enter); // big.txt
    shotLater("viewer.png");
    key(Down, CTRL); // to the end
    shotLater("viewer-end.png");
    key(Up);
    key(Up, CTRL);
    key(Right);
    key(Left);
    shotLater("viewer-top.png");
    key(Esc);
    ch('.');
    key(Enter); // readme.md
    shotLater("markdown.png");
    key(Esc);
    ch('c'); // copy readme.md
    ch('v'); // into the same folder: "readme (2).md"
    at([sd] { CHECK_EQ(read(sd + "/docs/readme (2).md"), read(sd + "/docs/readme.md")); });
    ch('x'); // the copy is selected now: move it to /archive
    key(Esc);
    key(Up);
    key(Enter);
    ch('v');
    at([sd] {
        CHECK(fsops::exists(sd + "/archive/readme (2).md"));
        CHECK(!fsops::exists(sd + "/docs/readme (2).md"));
    });
    ch(' ');
    shotLater("menu.png");
    key(Esc);
    ch('n');
    typeText("sub");
    key(Enter);
    key(Esc); // up
    // archive is selected: delete the whole folder
    ch('d');
    shotLater("delete-folder.png");
    ch('y');
    at([sd] { CHECK(!fsops::exists(sd + "/archive")); });
    key(Esc);
    run(fileManager, "files");
}

static void testPlayer(const std::string &sd) {
    fake.trackMs = 200000;
    // Empty library
    key(Enter);
    run([] { musicPlayer(); }, "player empty");
    CHECK(radiosFreed);
    for (int i = 1; i <= 30; i++) write(sd + "/music/Rock/Song " + std::to_string(i) + ".mp3", "");
    write(sd + "/music/Кино/Группа крови на рукаве, мой порядковый номер на рукаве.mp3", "");
    auto playing = [sd] { return fake.path.substr(sd.size() + 7); };

    at([=] {
        CHECK(fake.status.state == audio::State::Paused); // never starts loud on its own
        CHECK_EQ(playing(), std::string("Rock/Song 1.mp3"));
    });
    ch(' ');
    wait(5000);
    shotLater("player.png");
    at([] { CHECK(fake.status.state == audio::State::Playing); });
    ch('/');
    at([=] { CHECK_EQ(playing(), std::string("Rock/Song 2.mp3")); });
    ch(';');
    at([] { CHECK_EQ(fake.volume, 11); });
    ch(']');
    at([] { CHECK(fake.status.positionMs >= 10000 && fake.status.positionMs < 10500); });
    ch('h');
    shotLater("player-help.png");
    key(Esc);
    // natural end -> next track
    ch('l');
    wait(3000);
    shotLater("library.png");
    ch('f');
    typeText("song 30");
    key(Enter);
    key(Enter);
    at([=] { CHECK_EQ(playing(), std::string("Rock/Song 30.mp3")); });
    ch('/');
    shotLater("player-long.png");
    at([=] { CHECK(playing().find("Группа крови") != std::string::npos); });
    ch('/'); // wraps around
    at([=] { CHECK_EQ(playing(), std::string("Rock/Song 1.mp3")); });
    ch('m');
    shotLater("player-shuffle.png");

    // Pocket mode after 15 s without keys
    at([] { CHECK(screenOn); });
    wait(14000);
    at([] { CHECK(screenOn); });
    wait(1500);
    shotLater("locked.png");
    wait(2000);
    at([] {
        CHECK(!screenOn);
        fake.plays = 0;
    });
    ch(' '); // keys are dead
    ch('/');
    key(Esc);
    at([] {
        CHECK_EQ(fake.plays, 0);
        CHECK(fake.status.state == audio::State::Playing);
        CHECK(!screenOn);
    });
    g0(100); // one click: pause
    wait(500);
    at([] { CHECK(fake.status.state == audio::State::Paused); });
    g0(100);
    wait(500);
    at([] { CHECK(fake.status.state == audio::State::Playing); });
    static std::string first, second;
    at([=] { first = playing(); });
    g0(80); // double click: next
    g0(80);
    wait(500);
    at([=] {
        second = playing();
        CHECK(second != first);
        CHECK(fake.status.state == audio::State::Playing);
    });
    g0(1100); // hold: previous
    wait(500);
    at([=] { CHECK_EQ(playing(), first); });
    // The track ends while locked
    wait(200000);
    at([=] {
        CHECK_EQ(playing(), second);
        CHECK(!screenOn);
    });
    ch(' ', FN);
    at([] { CHECK(screenOn); });
    wait(100);
    ch(' ', FN); // lock by hand
    wait(100);
    at([] { CHECK(!screenOn); });
    ch(' ', FN);
    wait(1000);
    static uint32_t position;
    at([] { position = fake.status.positionMs; });
    key(Esc);
    run([] { musicPlayer(); }, "player");
    CHECK(!fake.open);

    // Continue where it stopped, in the same mode and with the same volume
    at([=] {
        CHECK_EQ(playing(), second);
        CHECK(fake.status.positionMs >= position && fake.status.positionMs < position + 200);
        CHECK(fake.status.state == audio::State::Paused);
        CHECK_EQ(fake.volume, 11);
    });
    // Broken files are skipped
    at([] { fake.failOn = "Song"; });
    ch('m');
    ch('m'); // back to "in order"
    ch('/');
    wait(3000);
    at([=] { fake.failOn = ""; });
    key(Esc);
    run([] { musicPlayer(); }, "player resume");

    // A card full of broken files must not hang
    fake.failOn = ".mp3";
    fake.plays = 0;
    ch(' ');
    wait(3000);
    shotLater("player-broken.png");
    at([] { CHECK(fake.plays < 30); });
    key(Esc);
    run([] { musicPlayer(); }, "player broken");
    fake.failOn = "";

    // The library has changed: the last track is found again by its name
    nvs["track"] = "Rock/Song 7.mp3";
    write(sd + "/music/AAA first.mp3", "");
    at([=] { CHECK_EQ(playing(), std::string("Rock/Song 7.mp3")); });
    key(Esc);
    run([] { musicPlayer(); }, "player changed library");

    // Started from the file manager: plays at once
    at([=] {
        CHECK_EQ(playing(), std::string("Rock/Song 3.mp3"));
        CHECK(fake.status.state == audio::State::Playing);
    });
    key(Esc);
    run([] { musicPlayer("Rock/Song 3.mp3"); }, "player start with");
}

static void testPhoneScreen() {
    CHECK_EQ(wifiQrText("My;Net", "a\\b:c"), std::string("WIFI:T:WPA;S:My\\;Net;P:a\\\\b\\:c;;"));
    PhoneInfo i;
    i.ap = i.showWifiQr = true;
    i.ssid = "BruceNet";
    i.wifiPassword = "brucenet";
    i.ip = "172.0.0.1";
    i.user = "admin";
    i.password = "bruce";
    i.key = "k7Hs9PqLx2";
    drawPhoneScreen(i);
    shot("phone-wifi-qr.png");
    i.showWifiQr = false;
    i.clients = 1;
    i.activity = "Группа крови на рукаве.mp3";
    i.percent = 42;
    drawPhoneScreen(i);
    shot("phone-page-qr.png");
    i.ap = false;
    i.ip = "192.168.100.123";
    i.ssid = "Home network 5G";
    i.percent = -1;
    drawPhoneScreen(i);
    shot("phone-router.png");
    CHECK(!drawQr(0, 0, 100, std::string(300, 'x')));
}

int main(int, char **argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    std::string sd = argv[1];
    plat::SD_ROOT = strdup(sd.c_str());
    testNotes(sd);
    testEditorKeys(sd);
    testFilesApp(sd);
    testPlayer(sd);
    testPhoneScreen();
    printf(failures ? "ui: %d FAILED\n" : "ui: all passed\n", failures);
    return failures != 0;
}
