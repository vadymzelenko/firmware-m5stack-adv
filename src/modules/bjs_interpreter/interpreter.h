#ifndef __BJS_INTERPRETER_H__
#define __BJS_INTERPRETER_H__
#if !defined(LITE_VERSION) && !defined(DISABLE_INTERPRETER)
#include "core/display.h"

#include "modules/pocket/logic/js_parse.h"

extern TaskHandle_t interpreterTaskHandler;

// Filled while the editor runs a script, otherwise errors are shown on the screen.
struct ScriptReport {
    bool failed = false, stopped = false;
    js::ParseError error;
    std::string output; // the end of what the script printed
};
extern ScriptReport *scriptReport;
void scriptOutput(const char *text, size_t size); // print(), console.log()...

// Credits to https://github.com/justinknight93/Doolittle
// This functionality is dedicated to @justinknight93 for providing such a nice example! Consider yourself a
// part of the team!

void interpreterHandler(void *pvParameters);
void run_bjs_script();
bool run_bjs_script_headless(char *code);
bool run_bjs_script_headless(FS &fs, const String &filename);

String getScriptsFolder(FS *&fs);
std::vector<Option> getScriptsOptionsList(
    const String &currentPath = "", bool saveStartupScript = false, int rememberedIndex = 0
);

#endif
#endif
