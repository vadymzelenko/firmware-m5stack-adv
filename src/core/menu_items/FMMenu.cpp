#include "FMMenu.h"
#include "core/display.h"
#include "core/utils.h"
#include "modules/fm/fm.h"

void FMMenu::optionsMenu() {
    options = {
#if !defined(LITE_VERSION)
        {"Brdcast std", lambdaHelper(fm_live_run, false)},
        {"Brdcast rsvd", lambdaHelper(fm_live_run, true)},
        {"Brdcast stop", fm_stop},
        {"FM Spectrum", fm_spectrum},
        {"Hijack TA", fm_ta_run},
#endif
    };
    addOptionToMainMenu();

    loopOptions(options, MENU_TYPE_SUBMENU, "FM");
}
