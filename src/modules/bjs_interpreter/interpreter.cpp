#if !defined(LITE_VERSION) && !defined(DISABLE_INTERPRETER)
#include "interpreter.h"
#include "core/display.h"
#include "core/kbd_events.h"
#include "core/utils.h"
#include "modules/pocket/gfx.h"
#include "modules/pocket/logic/js_lang.h"
#include "modules/pocket/music.h"
#include "modules/pocket/plat.h"
#include "modules/pocket/shell.h"
#include "modules/pocket/ui.h"

ScriptReport *scriptReport = nullptr;

static volatile bool draws = false, readsKeys = false, gotEsc = false;
static bool consoleOld = false; // there is output the screen does not show yet
static uint32_t consoleAt = 0;

void scriptDraws() {
    if (draws) return;
    draws = true;
    if (consoleAt) tft.fillScreen(TFT_BLACK); // the console was there
}
void scriptReadsKeys() { readsKeys = true; }
void scriptGotEsc() { gotEsc = true; }

static void showConsole(bool now) {
    if (!consoleOld || draws || !scriptReport || shell::leaving() || interpreter_state <= 0) return;
    if (!now && millis() - consoleAt < 150) return; // a loop that prints a lot must not wait for the screen
    ui::console(scriptReport->output, "Running...   Esc = stop");
    consoleOld = false;
    consoleAt = millis();
}

void scriptOutput(const char *text, size_t size) {
    fwrite(text, 1, size, stdout);
    if (!scriptReport) return;
    std::string &out = scriptReport->output;
    out.append(text, size);
    if (out.size() > 4000) { // keep the end, from the start of a line
        size_t cut = out.find('\n', out.size() - 3000);
        out.erase(0, cut == std::string::npos ? out.size() - 3000 : cut + 1);
    }
    consoleOld = true;
    gotEsc = false; // there is something to read after it
    if (size && text[size - 1] == '\n') showConsole(false);
}

bool scriptWait(uint32_t ms) {
    if (consoleOld && ms >= 20) showConsole(true);
    const uint32_t start = millis();
    while (true) {
        if (interpreter_state > 0 && (shell::leaving() || (!readsKeys && check(EscPress)))) return false;
        const uint32_t passed = millis() - start;
        if (passed >= ms || interpreter_state < 0) return true;
        vTaskDelay(pdMS_TO_TICKS(min<uint32_t>(ms - passed, 20)));
    }
}
static void js_log_func(void *opaque, const void *buf, size_t buf_len) { scriptOutput((const char *)buf, buf_len); }

extern "C" {
#include "mqjs_stdlib.h"
}

#include "display_js.h"
#include "globals_js.h"
#include "i2c_js.h"

char *script = NULL;
size_t scriptSize = 0;
char *scriptDirpath = NULL;
char *scriptName = NULL;

TaskHandle_t interpreterTaskHandler = NULL;

static int js_interrupt_handler(JSContext *ctx, void *opaque) {
    (void)ctx;
    (void)opaque;
    return interpreter_state < 0 || shell::leaving() || (interpreter_state == 2 && check(EscPress));
}

static void stopInterpreterTask() {
    interpreter_state = -1;
    interpreterTaskHandler = NULL;
    vTaskDelete(NULL);
}

void interpreterHandler(void *pvParameters) {
    printMemoryUsage("init interpreter");
    if (script == NULL) {
        stopInterpreterTask();
        return;
    }

    while (interpreter_state != 2) { vTaskDelay(pdMS_TO_TICKS(10)); }

    draws = readsKeys = gotEsc = consoleOld = false;
    consoleAt = 0;
    // let, => and `text` for the engine, see js::translate
    if (!JS_IsBytecode((const uint8_t *)script, scriptSize) && ESP.getMaxAllocHeap() > 2 * scriptSize + 4096) {
        std::string modern;
        if (js::translate(script, scriptSize, modern)) {
            free(script);
            script = (char *)malloc(modern.size() + 1);
            if (script) {
                scriptSize = modern.size();
                memcpy(script, modern.c_str(), scriptSize + 1);
            }
        }
        if (!script) {
            print_errorMessage("Not enough memory for the script");
            stopInterpreterTask();
            return;
        }
    }

    tft.fillScreen(TFT_BLACK);
#if defined(HAS_TOUCH)
    // Script drawing uses tftHeight, which excludes the reserved touch footer.
    // Restore its navigation labels after clearing the physical display.
    TouchFooter(TFT_WHITE);
#endif
    tft.setTextSize(FM);
    tft.setTextColor(TFT_WHITE);
    bool psramAvailable = psramFound();

    size_t max_alloc = psramAvailable ? ESP.getMaxAllocPsram() : ESP.getMaxAllocHeap();
    size_t mem_size;
    if (max_alloc < 150000) {
        mem_size = (max_alloc / 2 < 65536) ? max_alloc - 8192 : 65536;
    } else if (psramAvailable && max_alloc > 1000000) {
        // PSRAM available with plenty of space: allocate up to 512KB for large scripts
        mem_size = (max_alloc > 4000000) ? 512000 : 256000;
    } else {
        mem_size = 100000;
    }
    if (music::active() && mem_size > 48000) mem_size = 48000; // the player needs some for the next track
    log_d(
        "JS engine memory: %zu bytes (max_alloc: %zu, psram: %s)",
        mem_size,
        max_alloc,
        psramAvailable ? "yes" : "no"
    );
    if (mem_size < 2000) {
        print_errorMessage("Failed to allocate memory for JS engine, try restarting the device");
        stopInterpreterTask();
        return;
    }

    uint8_t *mem_buf = psramAvailable ? (uint8_t *)ps_malloc(mem_size) : (uint8_t *)malloc(mem_size);
    if (mem_buf == NULL) {
        print_errorMessage("Failed to allocate memory for JS engine, try restarting the device");
        stopInterpreterTask();
        return;
    }

    JSContext *ctx = JS_NewContext(mem_buf, mem_size, &js_stdlib);
    JS_SetLogFunc(ctx, js_log_func);
    JS_SetInterruptHandler(ctx, js_interrupt_handler);

    log_d("Script length: %zu\n", scriptSize);

    // JS_LoadBytecode requires no atoms to have been defined in RAM yet, so bytecode
    // must be loaded before any global variables/functions are registered below.
    bool isBytecode = JS_IsBytecode((const uint8_t *)script, scriptSize);
    JSValue val = JS_UNDEFINED;
    if (isBytecode) {
        if (JS_RelocateBytecode(ctx, (uint8_t *)script, scriptSize) != 0) {
            print_errorMessage("Invalid or incompatible bytecode file");
        } else {
            val = JS_LoadBytecode(ctx, (const uint8_t *)script);
        }
    }

    js_timers_init(ctx);

    // Set global variables
    JSValue global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(
        ctx, global, "__filepath", JS_NewString(ctx, (String(scriptDirpath) + String(scriptName)).c_str())
    );
    JS_SetPropertyStr(ctx, global, "__dirpath", JS_NewString(ctx, scriptDirpath));
    JS_SetPropertyStr(ctx, global, "BRUCE_VERSION", JS_NewString(ctx, BRUCE_VERSION));
    JS_SetPropertyStr(ctx, global, "BRUCE_PRICOLOR", JS_NewInt32(ctx, bruceConfig.priColor));
    JS_SetPropertyStr(ctx, global, "BRUCE_SECCOLOR", JS_NewInt32(ctx, bruceConfig.secColor));
    JS_SetPropertyStr(ctx, global, "BRUCE_BGCOLOR", JS_NewInt32(ctx, bruceConfig.bgColor));

    JS_SetPropertyStr(ctx, global, "HIGH", JS_NewInt32(ctx, HIGH));
    JS_SetPropertyStr(ctx, global, "LOW", JS_NewInt32(ctx, LOW));
    JS_SetPropertyStr(ctx, global, "INPUT", JS_NewInt32(ctx, INPUT));
    JS_SetPropertyStr(ctx, global, "OUTPUT", JS_NewInt32(ctx, OUTPUT));
    JS_SetPropertyStr(ctx, global, "PULLUP", JS_NewInt32(ctx, PULLUP));
    JS_SetPropertyStr(ctx, global, "INPUT_PULLUP", JS_NewInt32(ctx, INPUT_PULLUP));
    JS_SetPropertyStr(ctx, global, "PULLDOWN", JS_NewInt32(ctx, PULLDOWN));
    JS_SetPropertyStr(ctx, global, "INPUT_PULLDOWN", JS_NewInt32(ctx, INPUT_PULLDOWN));

    printMemoryUsage("context created");

    if (isBytecode) {
        if (!JS_IsException(val)) { val = JS_Run(ctx, val); }
    } else {
        val = JS_Eval(ctx, (const char *)script, scriptSize, scriptName, 0);
    }

    run_timers(ctx);

    LongPress = false;
    if (JS_IsException(val)) { js_fatal_error_handler(ctx); }

    // Clean up.
    free((char *)script);
    script = NULL;
    free((char *)scriptDirpath);
    scriptDirpath = NULL;
    free((char *)scriptName);
    scriptName = NULL;

    js_timers_deinit(ctx);
    i2c_js_release(); // frees the i2c_bus pins (or restores sys_i2c clock) taken by i2c.begin()
    JS_FreeContext(ctx);
    free(mem_buf);

    printMemoryUsage("deinit interpreter");

    stopInterpreterTask();
    return;
}

void startInterpreterTask() {
    if (interpreterTaskHandler != NULL) {
        log_w("Interpreter task already running");
        interpreter_state = 1;
        return;
    }

    BaseType_t ok = xTaskCreateUniversal(
        interpreterHandler,          // Task function
        "interpreterHandler",        // Task Name
        INTERPRETER_TASK_STACK_SIZE, // Stack size
        NULL,                        // Task parameters
        2,                           // Task priority (0 to 3), loopTask has priority 2.
        &interpreterTaskHandler,     // Task handle
        ARDUINO_RUNNING_CORE         // run on core the same core as loop task
    );
    if (ok == pdPASS) return;
    log_e("Not enough memory for the interpreter task");
    interpreterTaskHandler = NULL;
    interpreter_state = -1;
    free((char *)script);
    free((char *)scriptDirpath);
    free((char *)scriptName);
    script = scriptDirpath = scriptName = NULL;
}

void run_bjs_script() {
    String filename;
    FS *fs = &LittleFS;
    setupSdCard();
    if (sdcardMounted) {
        options = {
            {"SD Card",  [&]() { fs = &SD; }      },
            {"LittleFS", [&]() { fs = &LittleFS; }},
        };
        if (loopOptions(options) < 0) return;
    }
    filename = loopSD(*fs, true, "BJS|JS|BIN");
    vTaskDelay(pdMS_TO_TICKS(200));
    if (filename == "") { return; }
    run_bjs_script_and_wait(*fs, filename);
}

bool run_bjs_script_headless(char *code) {
    script = code;
    if (script == NULL) { return false; }
    scriptSize = strlen(code);
    scriptDirpath = strdup("/scripts");
    scriptName = strdup("index.js");

    returnToMenu = true;
    interpreter_state = 1;
    startInterpreterTask();
    return true;
}

bool run_bjs_script_headless(FS &fs, const String &filename) {
    script = readBigFile(&fs, filename, true, &scriptSize);
    if (script == NULL) { return false; }

    int slash = filename.lastIndexOf('/');
    if (slash < 0) {
        scriptDirpath = strdup("/");
        scriptName = strdup(filename.c_str());
    } else {
        scriptName = strdup(filename.c_str() + slash + 1);
        scriptDirpath = strndup(filename.c_str(), slash == 0 ? 1 : slash);
    }
    returnToMenu = true;
    interpreter_state = 1;
    startInterpreterTask();
    return true;
}

// ---- for the code editor (modules/pocket/plat.h) ----

bool plat::checkScript(const char *text, size_t size, ScriptError &error) {
    // Only what is free without squeezing the rest of the system. Too long scripts are not checked.
    std::string modern;
    if (ESP.getMaxAllocHeap() > size + size / 8 + 24000 && js::translate(text, size, modern)) {
        text = modern.c_str();
        size = modern.size();
    }
    size_t block = ESP.getMaxAllocHeap(), arena = min<size_t>(32768, block > 12000 ? block - 12000 : 0) & ~7u;
    if (arena < 12000) return false;
    std::unique_ptr<uint8_t[]> memory(new (std::nothrow) uint8_t[arena]);
    if (!memory) return false;
    js::ParseError e;
    if (!js::parse(js_stdlib, memory.get(), arena, text, size, e)) return false;
    error.line = e.line;
    error.column = e.column;
    error.text = e.text;
    return true;
}

constexpr uint32_t ENGINE_WITH_MUSIC = 24576; // a list of 100 strings fits into 8 KB
static std::string hungry; // script that needs the memory of the player

bool plat::runScript(const std::string &path, ScriptError &error) {
    ScriptReport report;
    uint32_t started;
    bool background;
    {
        kbd::Release release; // scripts read the classic flags
        const bool sd = path.compare(0, 4, "/sd/") == 0;
        FS &fs = sd ? (FS &)SD : (FS &)LittleFS;
        if (interpreterTaskHandler) {
            error.text = "another script is running";
            return true;
        }
        gfx::clear(0);
        scriptReport = &report;
        // Room for the task (16 KB), the script and an engine that is worth having
        if (music::active()) plat::dropIdleWifi();
        if (hungry == path) music::suspend();
        else music::yieldFor(16384 + ENGINE_WITH_MUSIC + 8000, ENGINE_WITH_MUSIC + 8192);
        if (!run_bjs_script_headless(fs, path.substr(sd ? 3 : 9).c_str()) || !interpreterTaskHandler) {
            scriptReport = nullptr;
            error.text = "not enough memory";
            return true;
        }
        if (music::active()) {
            bool alone = false; // these need the radio or the speaker
            for (const char *word : {"wifi", "ble", "audio", "mic", "subghz", "badusb"}) alone |= strstr(script, word) != nullptr;
            if (alone) music::suspend();
        }
        started = millis();
        interpreter_state = 2;
        while (interpreter_state > 0) delay(10);
        if (interpreter_state == -1) interpreterTaskHandler = NULL;
        background = interpreter_state == 0;
        returnToMenu = false;
        scriptReport = nullptr;
    }
    // Did it fail for want of memory while the music had its share? Then the music waits the next time.
    const bool starved = report.failed && music::active() && report.error.text.find("memory") != std::string::npos;
    hungry = starved || (hungry == path && !report.failed) ? path : "";
    if (starved) report.error.text += ". Run it again: the music will wait";
    if (!background) music::resume();
    if (report.failed) {
        error.line = report.error.line;
        error.column = report.error.column;
        error.text = report.error.text;
        if (report.output.empty() || shell::leaving()) return true;
        report.output += "\n" + (error.line ? "Line " + std::to_string(error.line) + ": " : "Error: ") + error.text;
        kbd::Capture capture;
        ui::consolePage(report.output, "The script has failed   any key = back");
        return true;
    }
    if (report.stopped || gotEsc || background || shell::leaving()) return false;
    // A key was pressed right before the end: that is how the script was closed. The key that started it
    // does not count.
    const uint32_t key = previousMillis;
    if (millis() - key < 500 && (int32_t)(key - started) > 600) return false;
    kbd::Capture capture;
    const char *hints = "The script has ended   any key = back";
    if (draws) { // the picture stays until a key is pressed
        ui::footer(hints);
        kbd::Event ev = ui::waitKey();
        if (report.output.empty() || ev.code == kbd::Esc || ev.code == kbd::Leave) return false;
    }
    if (report.output.empty()) report.output = "The script printed nothing.\n\nconsole.log(2 + 3) shows a result here.";
    ui::consolePage(report.output, hints);
    return false;
}

void run_bjs_script_and_wait(FS &fs, const String &filename) {
    plat::ScriptError error;
    const std::string path = std::string(&fs == (FS *)&SD ? "/sd" : "/littlefs") + filename.c_str();
    returnToMenu = false;
    if (!plat::runScript(path, error)) return;
    displayError((error.line ? "Line " + String(error.line) + ": " : String()) + error.text.c_str(), true);
}

String getScriptsFolder(FS *&fs) {
    String folder;
    String possibleFolders[] = {"/scripts", "/BruceScripts", "/BruceJS"};
    int listSize = sizeof(possibleFolders) / sizeof(possibleFolders[0]);

    for (int i = 0; i < listSize; i++) {
        if (SD.exists(possibleFolders[i])) {
            fs = &SD;
            return possibleFolders[i];
        }
        if (LittleFS.exists(possibleFolders[i])) {
            fs = &LittleFS;
            return possibleFolders[i];
        }
    }
    return "";
}

std::vector<Option>
getScriptsOptionsList(const String &currentPath, bool saveStartupScript, int rememberedIndex) {
    std::vector<Option> opt = {};
#if !defined(LITE_VERSION) && !defined(DISABLE_INTERPRETER)
    FS *fs;
    String folder;

    if (currentPath == "") {
        folder = getScriptsFolder(fs);
        if (folder == "") return opt; // did not find
    } else {
        folder = currentPath;
        // Determine filesystem based on path
        if (currentPath.startsWith("/")) {
            fs = &LittleFS;
            if (SD.exists(currentPath)) { fs = &SD; }
        }
    }

    File root = fs->open(folder);
    if (!root || !root.isDirectory()) return opt; // not a dir

    while (true) {
        bool isDir;
        String fullPath = root.getNextFileName(&isDir);
        String nameOnly = fullPath.substring(fullPath.lastIndexOf("/") + 1);
        if (fullPath == "") { break; }
        // Serial.printf("Path: %s (isDir: %d)\n", fullPath.c_str(), isDir);

        if (isDir) {
            // Skip hidden folders (starting with .)
            if (nameOnly.startsWith(".")) continue;

            // Add folder option
            String folderTitle = "[ " + nameOnly + " ]";
            opt.push_back({folderTitle.c_str(), [=]() {
                               auto subOptions = getScriptsOptionsList(fullPath, saveStartupScript);
                               if (subOptions.size() > 0) {
                                   String displayPath = fullPath;
                                   int secondSlash = displayPath.indexOf('/', 1);
                                   if (secondSlash >= 0) {
                                       displayPath = displayPath.substring(secondSlash + 1);
                                   }
                                   loopOptions(subOptions, MENU_TYPE_SUBMENU, displayPath.c_str());
                               }
                           }});
        } else {
            // Handle files
            int dotIndex = nameOnly.lastIndexOf(".");
            String ext = dotIndex >= 0 ? nameOnly.substring(dotIndex + 1) : "";
            ext.toUpperCase();
            if (ext != "JS" && ext != "BJS" && ext != "BIN") continue;

            String entry_title = nameOnly.substring(0, nameOnly.lastIndexOf(".")); // remove the extension
            opt.push_back({entry_title.c_str(), [=]() {
                               if (saveStartupScript) {
                                   bruceConfig.startupAppJSInterpreterFile = fullPath;
                                   bruceConfig.saveFile();
                               } else {
                                   Serial.printf("Running script: %s\n", fullPath.c_str());
                                   run_bjs_script_and_wait(*fs, fullPath);
                               }
                           }});
        }
    }

    root.close();

    // Sort options
    auto sortStart = opt.begin();
    std::sort(sortStart, opt.end(), [](const Option &a, const Option &b) {
        // Check if items start with '[' (folders)
        bool aIsFolder = a.label[0] == '[';
        bool bIsFolder = b.label[0] == '[';

        // If one is a folder and the other isn't, folder comes first
        if (aIsFolder != bIsFolder) {
            return aIsFolder; // true if a is folder, false if b is folder
        }

        // If both are the same type, sort alphabetically
        return strcasecmp(a.label.c_str(), b.label.c_str()) < 0;
    });

    // Add back navigation if we're in a subdirectory
    if (currentPath != "" && currentPath != getScriptsFolder(fs)) {
        opt.push_back(
            {"< Back", [=]() {
                 // Calculate parent directory
                 String parentPath = currentPath;
                 int lastSlash = parentPath.lastIndexOf('/');
                 if (lastSlash > 0) {
                     parentPath = parentPath.substring(0, lastSlash);
                 } else {
                     // If we can't go up, go to scripts root
                     FS *parentFs;
                     parentPath = getScriptsFolder(parentFs);
                 }

                 auto parentOptions = getScriptsOptionsList(parentPath, saveStartupScript);
                 if (parentOptions.size() > 0) {
                     String displayPath = parentPath;
                     int secondSlash = displayPath.indexOf('/', 1);
                     if (secondSlash >= 0) { displayPath = displayPath.substring(secondSlash + 1); }

                     // Find the folder we just came from to restore selection
                     int restoreIndex = 0;
                     String currentFolderName = currentPath.substring(currentPath.lastIndexOf('/') + 1);
                     String searchTitle = "[ " + currentFolderName + " ]";

                     for (int i = 0; i < parentOptions.size(); i++) {
                         if (parentOptions[i].label == searchTitle) {
                             restoreIndex = i;
                             break;
                         }
                     }

                     loopOptions(parentOptions, MENU_TYPE_SUBMENU, displayPath.c_str(), restoreIndex);
                 }
             }}
        );
    }

#endif
    return opt;
}

#endif
