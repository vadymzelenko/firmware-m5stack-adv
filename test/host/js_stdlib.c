// The standard library of the engine for the PC. The parser needs its tables, nothing here is ever called.
#include <stddef.h>
#include "mquickjs.h"
#define STUB(name)                                                                                          \
    static JSValue name(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {                        \
        (void)ctx, (void)this_val, (void)argc, (void)argv;                                                   \
        return JS_UNDEFINED;                                                                                 \
    }
STUB(js_print)
STUB(js_gc)
STUB(js_date_now)
STUB(js_performance_now)
STUB(js_load)
STUB(js_setTimeout)
STUB(js_clearTimeout)
#include "mqjs_stdlib.h"
