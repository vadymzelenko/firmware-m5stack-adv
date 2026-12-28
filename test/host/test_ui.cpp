// Drives the real apps with a scripted keyboard and checks what ends up on the "card".
#include "host.h"
#include "modules/pocket/files.h"
#include "modules/pocket/fsops.h"
#include "modules/pocket/phone_screen.h"
#include "modules/pocket/music.h"
#include "modules/pocket/player.h"
#include "modules/pocket/shell.h"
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
    wait(4000);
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
    CHECK(fake.open); // plays on in the background
    CHECK(fake.status.state == audio::State::Playing);
    music::stop();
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
    ch('x');
    run([] { musicPlayer(); }, "player resume");
    CHECK(!fake.open);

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
    ch('x');
    run([] { musicPlayer("Rock/Song 3.mp3"); }, "player start with");
}

// Something else needs the memory for a while
static void testInterruption() {
    music::stop();
    CHECK(!music::resume()); // stopped by hand: stays off
    at([] { music::toggle(); });
    wait(5000);
    key(Esc);
    run([] { musicPlayer(); }, "interruption");
    CHECK(fake.status.state == audio::State::Playing);
    const std::string track = fake.path, name = music::path();
    const uint32_t at0 = fake.status.positionMs;
    heapFree = 70000;
    music::yieldFor(60000, 0);
    CHECK(fake.open); // there is room for both
    music::yieldFor(90000, 0);
    CHECK(!fake.open);
    CHECK(music::suspended());
    CHECK_EQ(music::path(), name);
    CHECK(!music::resume()); // the memory is still taken
    CHECK(!fake.open);
    heapFree = 150000;
    CHECK(music::resume());
    CHECK(fake.open);
    CHECK_EQ(fake.path, track);
    CHECK(fake.status.state == audio::State::Playing);
    CHECK_EQ(fake.status.positionMs, at0);
    CHECK(!music::suspended());
    // WiFi eats the last bytes: the player leaves by itself, and comes back
    heapFree = 5000;
    delay(100);
    CHECK(fake.open);
    wifiIsOn = true;
    delay(100);
    CHECK(!fake.open);
    CHECK(music::suspended());
    heapFree = 150000;
    wifiIsOn = false;
    CHECK(music::resume());
    CHECK(fake.status.state == audio::State::Playing);
    delay(300000);
    CHECK(fake.path != track); // the service runs again
    // Paused before the interruption: no sound afterwards, and the player opens paused
    music::toggle();
    CHECK(fake.status.state == audio::State::Paused);
    music::suspend();
    CHECK(!music::resume());
    CHECK(music::start("", nullptr) == music::Start::Ok);
    CHECK(fake.status.state == audio::State::Paused);
    // Opening the player by hand during the interruption continues as well
    music::toggle();
    music::suspend();
    CHECK(music::start("", nullptr) == music::Start::Ok);
    CHECK(fake.status.state == audio::State::Playing);
    music::suspend();
    music::stop();
    CHECK(!music::suspended());
}

// The firmware's main loop in small: runs what the desktop or the switcher asks for
static void firmware() {
    std::string id;
    while (true) {
        if (!shell::takeTarget(id)) id = shell::desktop();
        if (shell::leaving()) continue;
        if (id == shell::WINDOWS) id = shell::windowSwitcher();
        if (id == "music") musicPlayer();
        else if (id == "notes") notesApp();
        else if (id == "files") fileManager();
        else if (id == "code") codeApp();
        else if (id == "off") return;
    }
}

static void testDesktop(const std::string &sd) {
    using gfx::Icon;
    shell::setApps({
        {"music", "Music", Icon::Music, music::stop},
        {"files", "Files", Icon::Folder, closeFileManager},
        {"notes", "Notes", Icon::Note, closeNotes},
        {"code", "Code", Icon::Code, closeCode},
        {"phone", "Phone", Icon::Phone},
        {"wifi", "WiFi", Icon::Wifi},
        {"ble", "BLE", Icon::Bluetooth},
        {"rf", "RF", Icon::Antenna},
        {"fm", "FM", Icon::Radio},
        {"ir", "IR", Icon::Remote},
        {"scripts", "Scripts", Icon::Terminal},
        {"clock", "Clock", Icon::Clock},
        {"others", "Tools", Icon::Tools},
        {"wires", "Wires", Icon::Wires},
        {"settings", "Settings", Icon::Gear},
        {"off", "Quit", Icon::Chip},
    });
    write(sd + "/notes/Plan.txt", "first line\nsecond line");
    shotLater("desktop.png");
    key(Down);
    key(Down);
    shotLater("desktop-2.png");
    key(Up);
    key(Up);
    key(Enter); // music
    ch(' ');
    wait(4000);
    at([] { CHECK(fake.status.state == audio::State::Playing); });
    key(Esc); // back to the desktop, the music goes on
    wait(300);
    at([] {
        CHECK(fake.open);
        CHECK(fake.status.state == audio::State::Playing);
        CHECK(screenOn);
    });
    shotLater("desktop-music.png");
    static std::string track;
    at([] { track = fake.path; });
    wait(200000); // the next track starts without the player on the screen
    at([] {
        CHECK(fake.path != track);
        CHECK(screenOn); // pocket mode belongs to the player
    });
    // Notes: leave in the middle of a sentence
    ch('n');
    key(Enter);
    key(Down);
    key(Enter);
    at([] { CHECK_EQ(shell::windows()[0].title, std::string("Plan.txt")); });
    typeText(" and more");
    ch(',', FN);
    ch(',', FN);
    ch(',', FN);
    ch(',', FN);
    ch(' ', ALT); // global media keys work inside of the editor
    at([] { CHECK(fake.status.state == audio::State::Paused); });
    ch(' ', ALT);
    ch(';', ALT);
    ch('/', ALT);
    at([] {
        CHECK(fake.status.state == audio::State::Playing);
        CHECK_EQ(shell::windows().size(), 2u);
        altHeld = true;
    });
    key(Tab, ALT);
    wait(400); // Alt is still down: the windows are shown
    shotLater("windows.png");
    at([sd] {
        CHECK_EQ(read(sd + "/notes/Plan.txt"), std::string("first line\nsecond line and more")); // saved on the way out
        altHeld = false;
    });
    wait(100); // released: the previous window, the player, comes to the front
    wait(500);
    shotLater("player-again.png");
    key(Tab, ALT); // a quick Alt + Tab
    wait(200);
    typeText("X"); // the cursor is where it was
    ch('c', ALT);  // straight to another app
    at([sd] { CHECK_EQ(read(sd + "/notes/Plan.txt"), std::string("first line\nsecond line and Xmore")); });
    // Files with an open document
    ch('f', ALT);
    wait(100);
    typeText("n"); // new folder prompt...
    key(Tab, ALT); // ...is cancelled by leaving
    wait(300);
    at([] { CHECK_EQ(shell::windows().size(), 4u); });
    key(Esc);
    wait(100);
    key(Tab); // windows from the desktop
    shotLater("windows-4.png");
    key(Backspace);
    key(Backspace);
    key(Backspace);
    key(Backspace);
    shotLater("windows-none.png");
    at([] {
        CHECK(!fake.open);
        CHECK(shell::windows().empty());
    });
    ch('n', ALT); // the global keys work here too
    wait(200);
    at([] {
        CHECK_EQ(shell::windows().size(), 1u);
        CHECK_EQ(shell::windows()[0].id, std::string("notes"));
    });
    key(Esc);
    key(Esc);
    ch('q');
    key(Enter);
    run(firmware, "desktop");
}

static void testConsole() {
    shotLater("code-output.png");
    key(Esc);
    run([] { ui::consolePage("558\n", "The script has ended   any key = back"); }, "console");
    std::string text;
    for (int i = 1; i <= 60; i++) text += "line " + std::to_string(i) + (i % 10 ? "\n" : " is much longer than the screen, so it goes on below\n");
    for (int i = 0; i < 5; i++) ch(';');
    key(Left);
    shotLater("code-output-long.png");
    ch('.');
    key(Esc);
    run([text] { ui::consolePage(text, ""); }, "long console");
}

static void testCode(const std::string &sd) {
    std::string f = sd + "/scripts/t.js";
    write(f, "");
    typeText("displ");
    shotLater("code-complete.png");
    key(Tab);
    ch('.');
    typeText("drawfillr");
    shotLater("code-member.png");
    key(Tab); // display.drawFillRect(|)
    typeText("1, 2, 3, 4, 5");
    ch('0', SHIFT_KEY); // ")" is there already
    ch(';');
    key(Enter);
    typeText("fo");
    key(Down);
    key(Up);
    key(Enter); // the arrows were used: accepts the snippet
    typeText("3");
    ch('s', CTRL);
    at([f] {
        CHECK_EQ(read(f), std::string("display.drawFillRect(1, 2, 3, 4, 5);\nfor (var i = 0; i < 3; i++) {\n  \n}"));
    });
    key(Down);
    typeText("conts x = [1, 2;");
    wait(1200);
    shotLater("code-error.png");
    ch('z', CTRL);
    for (int i = 0; i < 3; i++) ch('z', CTRL);
    ch('a', CTRL);
    key(Backspace);
    typeText("var a = 1;\nif (a) {");
    key(Enter);
    typeText("a = b;");
    key(Esc, CTRL); // types `
    key(Backspace);
    ch('s', CTRL);
    at([f] { CHECK_EQ(read(f), std::string("var a = 1;\nif (a) {\n  a = b;\n}")); });
    ch('e', CTRL); // jumps to the unknown name
    shotLater("code-unknown.png");
    key(Right, SHIFT_KEY);
    typeText("a");
    ch('s', CTRL);
    at([f] { CHECK_EQ(read(f), std::string("var a = 1;\nif (a) {\n  a = a;\n}")); });
    ch('c', CTRL); // the whole line
    ch('v', CTRL);
    ch('s', CTRL);
    at([f] { CHECK(read(f).find("a = a;\n") != std::string::npos); });
    at([] {
        scriptResult.line = 2;
        scriptResult.column = 5;
        scriptResult.text = "boom";
    });
    ch('r', CTRL);
    at([f] { CHECK_EQ(ranScript, f); });
    shotLater("code-run-error.png");
    ch('h', CTRL);
    shotLater("code-help.png");
    key(Esc);
    key(Esc);
    run([f] { codeEditor(f); }, "code");

    write(f, "// A small game\nvar x = 20, speed = 1.5;\nfunction step(dt) {\n  x += speed * dt;\n  if (x > display.width()) x = 0;\n"
             "  display.fill(0);\n  display.drawText(\"go!\", x, 40);\n}\nwhile (!keyboard.getEscPress()) {\n  step(1);\n  delay(20);\n}\n");
    wait(1200);
    shotLater("code.png");
    ch('t', CTRL);
    ch('t', CTRL);
    shotLater("code-small.png");
    ch('t', CTRL);
    key(Esc);
    run([f] { codeEditor(f); }, "code look");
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
    testInterruption();
    testConsole();
    testCode(sd);
    testDesktop(sd);
    testPhoneScreen();
    printf(failures ? "ui: %d FAILED\n" : "ui: all passed\n", failures);
    return failures != 0;
}
