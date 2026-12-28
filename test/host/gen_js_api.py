#!/usr/bin/env python3
"""Writes src/modules/pocket/logic/js_api.h: what the code editor completes and checks against.
The names come from the interpreter's own table, so run this again after changing mqjs_stdlib.c."""
import os
import re

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
SRC = open(os.path.join(ROOT, "src/modules/bjs_interpreter/mqjs_stdlib.c")).read()

# Argument names shown while typing; others get none.
ARGS = {
    "display": """color(r,g,b) fill(color) setCursor(x,y) print(text) println(text) setTextColor(color) setTextSize(n)
        setTextAlign(h,v) drawText(text,x,y) drawString(text,x,y) drawPixel(x,y,color) drawLine(x1,y1,x2,y2,color)
        drawWideLine(x1,y1,x2,y2,w,color) drawFastVLine(x,y,h,color) drawFastHLine(x,y,w,color) drawRect(x,y,w,h,color)
        drawFillRect(x,y,w,h,color) drawFillRectGradient(x,y,w,h,c1,c2,dir) drawRoundRect(x,y,w,h,r,color)
        drawFillRoundRect(x,y,w,h,r,color) drawTriangle(x1,y1,x2,y2,x3,y3,color) drawFillTriangle(x1,y1,x2,y2,x3,y3,color)
        drawCircle(x,y,r,color) drawFillCircle(x,y,r,color) drawJpg(file,x,y,center) drawGif(file,x,y,center,ms)
        gifOpen(file) createSprite(w,h) setBrightness(percent)""",
    "keyboard": "keyboard(text,max,title) numKeyboard(text,max,title) hexKeyboard(text,max,title) setLongPress(on)",
    "dialog": """message(text,wait) info(text,wait) success(text,wait) warning(text,wait) error(text,wait) choice(items)
        prompt(title,max,text) pickFile(path,ext) viewFile(path) viewText(text,title) createTextViewer(text)""",
    "storage": """read(path) write(path,text,mode) readdir(path) rename(from,to) remove(path) mkdir(path) rmdir(path)""",
    "gpio": """pinMode(pin,mode) digitalRead(pin) digitalWrite(pin,level) analogRead(pin) analogWrite(pin,value) touchRead(pin)
        ledcAttach(pin,freq,bits) ledcWrite(pin,duty) ledcWriteTone(pin,freq) ledcDetach(pin)""",
    "wifi": "connect(ssid,sec,password) httpFetch(url,options)",
    "audio": "playFile(path) tone(freq,ms)",
    "led": "setColor(r,g,b) setBrightness(n) blink(ms)",
    "serial": "print(text) println(text) readln(ms) cmd(command) write(text)",
    "ir": "read(seconds) readRaw(seconds) transmitFile(path)",
    "subghz": "read(seconds) readRaw(seconds) setFrequency(mhz) transmitFile(path)",
    "badusb": "print(text) println(text) press(key) hold(key) release(key) runFile(path)",
    "mic": "recordWav(path,ms) captureSamples(n)",
    "i2c": "begin(sda,scl,hz) write(addr,data) read(addr,n) writeRead(addr,data,n)",
    "uart": "begin(baud,rx,tx) write(data) read(n)",
    "ble": "scan(seconds) advertise(name)",
    "menu": "show(title,items)",
    "Math": "min(a,b) max(a,b) abs(x) floor(x) ceil(x) round(x) sqrt(x) sin(x) cos(x) tan(x) atan2(y,x) pow(x,y) log(x)",
    "JSON": "parse(text) stringify(value)",
    "Object": "keys(obj) create(proto)",
    "console": "log(value) info(value) warn(value) error(value) debug(value)",
    "": """parseInt(text) parseFloat(text) isNaN(x) isFinite(x) setTimeout(fn,ms) setInterval(fn,ms) clearTimeout(id)
        clearInterval(id) require(name) print(value) delay(ms) random(min,max) assert(ok,text) load(path)
        parse_int(text) to_string(x) to_hex_string(x) atob(text) btoa(text)""",
}
# Set by interpreter.cpp for every script
VARIABLES = """BRUCE_VERSION BRUCE_PRICOLOR BRUCE_SECCOLOR BRUCE_BGCOLOR __filepath __dirpath HIGH LOW INPUT OUTPUT PULLUP
    INPUT_PULLUP PULLDOWN INPUT_PULLDOWN arguments""".split()

tables = {m[1]: m[2] for m in re.finditer(r"PropDef (\w+)\[\] = \{(.*?)(?:JS_PROP_END|\};)", SRC, re.S)}
objects = dict(re.findall(r"(\w+) =\s*JS_OBJECT_DEF\(\"\w+\", (\w+)\)", SRC))
for m in re.finditer(r"(\w+) =\s*JS_CLASS_DEF\(\s*([^;]*?)\);", SRC, re.S):
    args = [a.strip() for a in m[2].split(",")]
    objects[m[1]] = args[4]


def members(table, module):
    known = dict(re.findall(r"(\w+)(\([^)]*\))", ARGS.get(module, "")))
    found = []
    for kind, name, count in re.findall(r"JS_(\w+)_DEF\(\s*\"(\w+)\"(?:,\s*(\w+))?", tables.get(table, "")):
        if name.startswith("__") or name in found:
            continue
        if kind.startswith("CFUNC"):
            name += known.pop(name, "()" if count == "0" else "(\u2026)".replace("\u2026", ".."))
        found.append(name)
    assert not known, f"{module or 'globals'}: unknown functions {list(known)}"
    return sorted(dict.fromkeys(found), key=str.lower)


root = "js_global_object"
modules = []
for name, obj in re.findall(r"JS_PROP_CLASS_DEF\(\"(\w+)\", &(\w+)\)", tables[root]):
    table = objects.get(obj)
    if name.startswith("__") or name == "TimersState" or name.endswith("Error") or not table or table == "NULL":
        continue
    modules.append((name, members(table, name)))
missing = [m for m in ARGS if m and m not in dict(modules)]
assert not missing, missing
values = set()
for t in ("js_string_proto", "js_array_proto", "js_sprite_proto", "js_textviewer_proto", "js_number_proto", "js_gif_proto"):
    if t in tables:
        values |= set(members(t, "-"))
names = [n for n in members(root, "") if not re.fullmatch(r"__.*|TimersState", n)] + VARIABLES


def text(items):
    lines, line = [], ""
    for i in items:
        if len(line) + len(i) > 95:
            lines.append(line)
            line = ""
        line += i + " "
    return "\n".join('     "%s"' % l for l in lines + [line.rstrip()])


out = """#pragma once
// Generated by test/host/gen_js_api.py from the interpreter's function table. Do not edit.

namespace js {

struct Module {
    const char *name, *members; // members are separated by spaces, functions carry their arguments
};

constexpr const char *GLOBALS =
%s;

// Methods of strings, arrays, numbers and sprites, offered when the type is not known
constexpr const char *VALUE_MEMBERS =
%s;

constexpr Module MODULES[] = {
%s
};

} // namespace js
""" % (text(names), text(sorted(values, key=str.lower)), "\n".join('    {"%s",\n%s},' % (n, text(m)) for n, m in modules))
path = os.path.join(ROOT, "src/modules/pocket/logic/js_api.h")
if not os.path.exists(path) or open(path).read() != out:
    open(path, "w").write(out)
    print("js_api.h updated")
