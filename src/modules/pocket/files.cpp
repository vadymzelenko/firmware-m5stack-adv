#include "files.h"
#include "fsops.h"
#include "logic/utf8.h"
#include "player.h"
#include "text_apps.h"
#include "ui.h"

using namespace gfx;

namespace {

const char *const INTERNAL_ROOT = "/littlefs";

struct Clipboard {
    std::string path;
    bool cut = false;
};
Clipboard clip; // survives leaving the file manager

fsops::Progress progressBox(const char *title, uint64_t total) {
    ui::progressReset();
    return [title, total](const std::string &name, uint64_t done) {
        return ui::progress(title, name, total ? (int)(done * 100 / total) : -1);
    };
}

std::string fileCount(uint32_t n) { return std::to_string(n) + (n == 1 ? " file" : " files"); }

bool deleteWithConfirm(const std::string &path) {
    std::string name = fsops::baseName(path), detail;
    if (fsops::isDir(path)) {
        uint32_t files = 0;
        uint64_t bytes = fsops::treeSize(path, files, progressBox("Counting files", 0));
        detail = "Folder with " + fileCount(files) + ", " + ui::fileSize(bytes) + ". Cannot be undone";
    } else detail = ui::fileSize(fsops::size(path)) + ". Cannot be undone";
    if (!ui::confirm("Delete \"" + ui::ellipsis(name, 28) + "\"?", detail, "Delete")) return false;
    fsops::Result r = fsops::remove(path, progressBox("Deleting", 0));
    if (r != fsops::Result::Ok) ui::message(fsops::describe(r));
    return true;
}

// Asks for a new name until it is valid and free. Returns the full path or "".
std::string askName(const char *title, const std::string &dir, std::string name, const std::string &defaultExt = "") {
    while (ui::prompt(title, name)) {
        if (!fsops::validName(name)) {
            ui::message("These characters are not allowed: \\ / : * ? \" < > |");
            continue;
        }
        std::string full = name;
        if (!defaultExt.empty() && fsops::extension(full).empty()) full += defaultExt;
        std::string path = fsops::join(dir, full);
        if (fsops::exists(path)) {
            ui::message("This name is already taken");
            continue;
        }
        return path;
    }
    return "";
}

bool rename(const std::string &path) {
    std::string name = fsops::baseName(path);
    while (ui::prompt("Rename", name)) {
        if (name == fsops::baseName(path)) return false;
        if (!fsops::validName(name)) {
            ui::message("These characters are not allowed: \\ / : * ? \" < > |");
            continue;
        }
        std::string to = fsops::join(fsops::dirName(path), name);
        // FAT ignores the case, so "a.txt" -> "A.txt" looks like an existing file
        bool sameFile = strcasecmp(name.c_str(), fsops::baseName(path).c_str()) == 0;
        if (!sameFile && fsops::exists(to)) {
            ui::message("This name is already taken");
            continue;
        }
        if (::rename(path.c_str(), to.c_str()) != 0) ui::message("Cannot rename");
        return true;
    }
    return false;
}

class Manager {
public:
    void run();

private:
    void load(const std::string &select = "");
    void draw();
    std::string path(size_t i) const { return fsops::join(_dir, _items.name(i)); }
    bool atRoot() const { return _dir == _root; }
    void up();
    void open();
    void actions();
    void paste();
    void info();
    void toggleStorage();
    void newFolder();
    void newText();
    void setClip(bool cut);
    void remove();

    std::string _root, _dir;
    fsops::Listing _items;
    ui::List _view{0, [this](size_t i, ui::Row &row) {
                       row.text = _items.name(i);
                       if (_items.isDir(i)) row.icon = 'd';
                       else row.icon = fsops::isAudio(row.text) ? 'm' : fsops::isText(row.text) ? 't' : 'f';
                       row.marked = !clip.path.empty() && path(i) == clip.path;
                   }};
    bool _quit = false;
};

void Manager::load(const std::string &select) {
    size_t before = _view.selected;
    // Hide what only the system cares about
    bool ok = _items.load(_dir, [](const std::string &n, bool) {
        return n != "System Volume Information" && n.compare(0, 2, "._") != 0;
    });
    _view.setCount(_items.size());
    int i = select.empty() ? -1 : _items.find(select);
    _view.selected = i >= 0 ? i : std::min(before, _items.size() ? _items.size() - 1 : 0);
    draw();
    if (!ok) ui::message("Cannot read this folder");
    else if (_items.truncated()) ui::message("Too many files, not all of them are shown", 2500);
    else return;
    draw();
}

void Manager::draw() {
    Colors c = colors();
    std::string shown = _dir.substr(_root.size());
    shown = (_root == INTERNAL_ROOT ? "Internal" : "SD") + (shown.empty() ? "" : ":" + shown);
    size_t n = utf8::length(shown.c_str());
    if (n > 20) { // the end of the path matters most
        size_t p = shown.rfind('/');
        shown = "\u2026" + (p == std::string::npos ? shown : shown.substr(p));
    }
    ui::header(shown, std::to_string(_items.size()));
    ui::clearBody();
    if (_items.size()) _view.draw();
    else centered(60, "Empty folder", M, c.dim, c.bg);
    if (clip.path.empty()) ui::footer("Enter=open  Space=menu  Tab=SD/int.");
    else ui::footer(("V=paste " + ui::ellipsis(fsops::baseName(clip.path), 20) + "  Space=menu").c_str());
}

void Manager::up() {
    if (atRoot()) {
        _quit = true;
        return;
    }
    std::string from = fsops::baseName(_dir);
    _dir = fsops::dirName(_dir);
    load(from);
}

void Manager::open() {
    std::string p = path(_view.selected), name = _items.name(_view.selected);
    if (_items.isDir(_view.selected)) {
        _dir = p;
        _view.selected = 0;
        load();
        return;
    }
    std::string music = std::string(plat::SD_ROOT) + "/music/";
    _items.clear(); // the player and the viewers need the memory more
    if (fsops::isAudio(p) && p.compare(0, music.size(), music) == 0) musicPlayer(p.substr(music.size()));
    else if (fsops::isText(p)) textViewer(p);
    else bruceFileActions(p);
    clear(colors().bg);
    load(name);
}

void Manager::setClip(bool cut) {
    clip.path = path(_view.selected);
    clip.cut = cut;
    draw();
}

void Manager::paste() {
    if (clip.path.empty()) return;
    if (!fsops::exists(clip.path)) {
        clip.path.clear();
        ui::message("The copied file is gone");
        return draw();
    }
    std::string target = fsops::join(_dir, fsops::baseName(clip.path));
    fsops::Result r = fsops::Result::Ok;
    if (clip.cut && target == clip.path) {
        clip.path.clear(); // moved to where it already is
        return draw();
    }
    target = fsops::uniquePath(target);
    uint32_t files = 0;
    if (clip.cut) r = fsops::move(clip.path, target, progressBox("Moving", 0));
    else {
        uint64_t total = fsops::treeSize(clip.path, files, progressBox("Counting files", 0));
        r = fsops::copy(clip.path, target, progressBox("Copying", total));
    }
    if (r != fsops::Result::Ok) ui::message(fsops::describe(r));
    else if (clip.cut) clip.path.clear();
    load(fsops::baseName(target));
}

void Manager::info() {
    std::string p = path(_view.selected), text = _items.name(_view.selected);
    uint32_t files = 0;
    if (_items.isDir(_view.selected)) {
        uint64_t bytes = fsops::treeSize(p, files, progressBox("Counting files", 0));
        text += "\n" + fileCount(files) + ", " + ui::fileSize(bytes);
    } else text += "\n" + ui::fileSize(fsops::size(p));
    ui::message(text);
    draw();
}

void Manager::newFolder() {
    std::string p = askName("New folder", _dir, "");
    if (!p.empty() && !fsops::makeDirs(p)) ui::message("Cannot create the folder");
    load(fsops::baseName(p));
}

void Manager::newText() {
    std::string p = askName("New text file", _dir, "", ".txt");
    if (!p.empty()) textEditor(p);
    clear(colors().bg);
    load(fsops::baseName(p));
}

void Manager::remove() {
    std::string p = path(_view.selected);
    if (deleteWithConfirm(p) && clip.path == p) clip.path.clear();
    load();
}

void Manager::toggleStorage() {
    bool toInternal = _root != INTERNAL_ROOT;
    if (!toInternal && !plat::sdReady()) {
        ui::message("No SD card");
        return draw();
    }
    _root = _dir = toInternal ? INTERNAL_ROOT : plat::SD_ROOT;
    _view.selected = 0;
    load();
}

void Manager::actions() {
    enum Id { Open, Edit, With, Copy, Cut, Paste, Rename, Delete, Info, NewFolder, NewText, Storage };
    std::vector<std::string> names;
    std::vector<Id> ids;
    auto add = [&](Id id, const char *n) {
        ids.push_back(id);
        names.push_back(n);
    };
    bool any = _items.size() > 0, dir = any && _items.isDir(_view.selected);
    if (!clip.path.empty()) add(Paste, "Paste here");
    if (any) {
        if (!dir && fsops::isText(_items.name(_view.selected))) add(Edit, "Edit");
        if (!dir) add(With, "Open with...");
        add(Copy, "Copy");
        add(Cut, "Move (cut)");
        add(Rename, "Rename");
        add(Delete, "Delete");
        add(Info, "Info");
    }
    add(NewFolder, "New folder");
    add(NewText, "New text file");
    add(Storage, _root == INTERNAL_ROOT ? "Go to SD card" : "Go to internal memory");
    int pick = ui::menu(any ? _items.name(_view.selected) : "Folder", names);
    if (pick < 0) return draw();
    std::string p = any ? path(_view.selected) : "";
    switch (ids[pick]) {
        case Open: open(); break;
        case Edit:
            textEditor(p);
            clear(colors().bg);
            load(fsops::baseName(p));
            break;
        case With:
            _items.clear();
            bruceFileActions(p);
            clear(colors().bg);
            load(fsops::baseName(p));
            break;
        case Copy: setClip(false); break;
        case Cut: setClip(true); break;
        case Paste: paste(); break;
        case Rename:
            rename(p);
            load();
            break;
        case Delete: remove(); break;
        case Info: info(); break;
        case NewFolder: newFolder(); break;
        case NewText: newText(); break;
        case Storage: toggleStorage(); break;
    }
}

void Manager::run() {
    _root = _dir = plat::sdReady() ? plat::SD_ROOT : INTERNAL_ROOT;
    clear(colors().bg);
    load();
    while (!_quit) {
        kbd::Event ev;
        if (!kbd::read(ev, 100)) {
            if (_items.size()) _view.animate();
            continue;
        }
        if (_view.handle(ev)) continue;
        if (ev.has(kbd::REPEAT)) continue;
        bool any = _items.size() > 0;
        switch (ev.code) {
            case kbd::Enter:
                if (any) open();
                break;
            case kbd::Esc:
            case kbd::Backspace: up(); break;
            case kbd::Tab: toggleStorage(); break;
            case kbd::Opt: actions(); break;
            case kbd::Char:
                if (ev.base == ' ') actions();
                else if (ev.base == 'v') paste();
                else if (ev.base == 'n') newFolder();
                else if (ev.base == 't') newText();
                else if (!any) break;
                else if (ev.base == 'c') setClip(false);
                else if (ev.base == 'x') setClip(true);
                else if (ev.base == 'i') info();
                else if (ev.base == 'd') remove();
                else if (ev.base == 'r') {
                    rename(path(_view.selected));
                    load();
                } else if (ev.base == 'e' && !_items.isDir(_view.selected)) {
                    std::string p = path(_view.selected);
                    if (fsops::isText(p)) textEditor(p);
                    clear(colors().bg);
                    load(fsops::baseName(p));
                }
                break;
            default: break;
        }
    }
}

} // namespace

void fileManager() {
    kbd::Capture capture;
    std::unique_ptr<Manager> m(new Manager());
    m->run();
}

// ---------------------------------------------------------------- notes

std::string notesFolder() {
    std::string dir = std::string(plat::sdReady() ? plat::SD_ROOT : INTERNAL_ROOT) + "/notes";
    fsops::makeDirs(dir);
    return dir;
}

void notesApp() {
    kbd::Capture capture;
    const std::string dir = notesFolder();
    fsops::Listing items;
    ui::List view(1, [&](size_t i, ui::Row &row) {
        if (i == 0) {
            row.text = "New note";
            row.icon = '+';
            return;
        }
        std::string n = items.name(i - 1);
        row.icon = 't';
        row.text = fsops::extension(n) == "txt" ? n.substr(0, n.size() - 4) : n;
    });
    auto load = [&](const std::string &select) {
        items.load(dir, [](const std::string &n, bool isDir) {
            std::string e = fsops::extension(n);
            return !isDir && n[0] != '.' && (e == "txt" || e == "md");
        });
        view.setCount(items.size() + 1);
        int i = select.empty() ? -1 : items.find(select);
        if (i >= 0) view.selected = i + 1;
        clear(colors().bg);
        ui::header("Notes", std::to_string(items.size()));
        view.draw();
        ui::footer("Enter=open  N=new  R=rename  D=delete");
    };
    auto create = [&]() {
        std::string name;
        for (int i = 1; i < 1000; i++) {
            name = "Note " + std::to_string(i);
            if (!fsops::exists(fsops::join(dir, name + ".txt"))) break;
        }
        std::string p = askName("Note name", dir, name, ".txt");
        if (!p.empty()) textEditor(p);
        load(fsops::baseName(p));
    };
    load("");
    while (true) {
        kbd::Event ev;
        if (!kbd::read(ev, 100)) {
            view.animate();
            continue;
        }
        if (view.handle(ev) || ev.has(kbd::REPEAT)) continue;
        std::string name = view.selected ? items.name(view.selected - 1) : "", p = fsops::join(dir, name);
        switch (ev.code) {
            case kbd::Esc:
            case kbd::Backspace: return;
            case kbd::Enter:
                if (name.empty()) create();
                else {
                    textEditor(p);
                    load(name);
                }
                break;
            case kbd::Char:
                if (ev.base == 'n') create();
                else if (name.empty()) break;
                else if (ev.base == 'v') {
                    textViewer(p);
                    load(name);
                } else if (ev.base == 'r') {
                    rename(p);
                    load("");
                } else if (ev.base == 'd') {
                    deleteWithConfirm(p);
                    load("");
                }
                break;
            default: break;
        }
    }
}
