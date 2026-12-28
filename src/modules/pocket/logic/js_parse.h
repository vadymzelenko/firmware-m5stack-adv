#pragma once
// Runs only the parser of the JavaScript engine over a text.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
extern "C" {
#include "mquickjs.h"
}

namespace js {

struct ParseError {
    int line = 0, column = 0;
    std::string text;
};

// "    at name.js:12:5" -> 12 and 5. The first position in the text wins, the innermost one of a stack.
inline bool position(const char *stack, int &line, int &column) {
    for (const char *p = stack; (p = strchr(p, ':')); p++) {
        int l = 0, c = 0, n = sscanf(p, ":%d:%d", &l, &c);
        if (n >= 1 && l > 0) {
            line = l;
            column = n == 2 ? c : 1;
            return true;
        }
    }
    return false;
}

// Reads the pending exception of the context.
inline void takeError(JSContext *ctx, ParseError &e) {
    JSCStringBuf buf;
    JSValue ex = JS_GetException(ctx);
    if (!JS_IsError(ctx, ex)) { // throw "text"
        const char *s = JS_ToCString(ctx, ex, &buf);
        e.text = s ? s : "error";
        return;
    }
    JSGCRef ref;
    JSValue *error = JS_AddGCRef(ctx, &ref);
    *error = ex;
    JSValue v = JS_GetPropertyStr(ctx, *error, "message");
    const char *s = JS_IsString(ctx, v) ? JS_ToCString(ctx, v, &buf) : nullptr;
    e.text = s && *s ? s : "error";
    v = JS_GetPropertyStr(ctx, *error, "stack");
    s = JS_IsString(ctx, v) ? JS_ToCString(ctx, v, &buf) : nullptr;
    if (s) position(s, e.line, e.column);
    JS_DeleteGCRef(ctx, &ref);
}

// True when there is an error. text[size] must be 0.
inline bool parse(const JSSTDLibraryDef &lib, void *memory, size_t memorySize, const char *text, size_t size, ParseError &e) {
    JSContext *ctx = JS_NewContext(memory, memorySize, &lib);
    if (!ctx) return false;
    bool failed = JS_IsException(JS_Parse(ctx, text, size, "script", 0));
    if (failed) takeError(ctx, e);
    JS_FreeContext(ctx);
    if (failed && e.text.find("memory") != std::string::npos) return false; // too long to check, not wrong
    return failed;
}

} // namespace js
