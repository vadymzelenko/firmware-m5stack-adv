#include "core/boot_guard.h"
#include <esp_core_dump.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <globals.h>

namespace {
constexpr uint32_t MAGIC = 0xB007A5E5;
constexpr uint64_t HANG_US = 60ULL * 1000 * 1000; // formatting LittleFS on the first start is slow

struct Saved {
    uint32_t magic;
    uint32_t failures;
    bool booting;
    bool hung;
    char stage[16];
};
RTC_NOINIT_ATTR Saved saved; // survives a reset, not a power cycle

char lastStage[16] = "";
bool crashed = false, hung = false, onScreen = false;
esp_reset_reason_t reason;
esp_timer_handle_t timer = nullptr;

const char *reasonName() {
    if (hung) return "HANG";
    switch (reason) {
        case ESP_RST_PANIC: return "PANIC";
        case ESP_RST_INT_WDT: return "INT WDT";
        case ESP_RST_TASK_WDT: return "TASK WDT";
        case ESP_RST_WDT: return "WDT";
        case ESP_RST_BROWNOUT: return "BROWNOUT (power)";
        default: return "RESET";
    }
}

void onHang(void *) {
    saved.hung = true;
    esp_restart();
}
} // namespace

void bootguard::begin() {
    reason = esp_reset_reason();
    if (saved.magic != MAGIC || reason == ESP_RST_POWERON) saved = {};
    saved.magic = MAGIC;
    saved.stage[sizeof(saved.stage) - 1] = 0;

    hung = saved.hung;
    crashed = hung || reason == ESP_RST_PANIC || reason == ESP_RST_INT_WDT || reason == ESP_RST_TASK_WDT ||
              reason == ESP_RST_WDT || reason == ESP_RST_BROWNOUT;
    strlcpy(lastStage, saved.stage, sizeof(lastStage));
    saved.failures = crashed && saved.booting ? saved.failures + 1 : 0;
    saved.booting = true;
    saved.hung = false;
    stage("start");

    esp_timer_create_args_t args = {};
    args.callback = onHang;
    args.name = "bootguard";
    if (esp_timer_create(&args, &timer) == ESP_OK) esp_timer_start_once(timer, HANG_US);
}

void bootguard::stage(const char *name) {
    strlcpy(saved.stage, name, sizeof(saved.stage));
    Serial.printf("[boot] %s\n", name);
    if (!onScreen) return;
    // A start that gets stuck shows where
    tft.setTextSize(1);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    tft.fillRect(0, tft.height() - 10, tft.width(), 10, TFT_BLACK);
    tft.drawString(name, 4, tft.height() - 9, 1);
}

void bootguard::report() {
    onScreen = true;
    if (!crashed) return;
    tft.fillScreen(TFT_BLACK);
    tft.setTextSize(1);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    tft.setCursor(0, 2);
    tft.printf(" Bruce %s\n Restarted after: %s\n At: %s   Try: %u\n", BRUCE_VERSION, reasonName(), lastStage,
               (unsigned)saved.failures);
    Serial.printf("[boot] crash: %s at %s, try %u\n", reasonName(), lastStage, (unsigned)saved.failures);
#if CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH && CONFIG_ESP_COREDUMP_DATA_FORMAT_ELF
    // Only trust the dump for a panic: other resets leave an older one in the flash
    auto *sum = reason == ESP_RST_PANIC || reason == ESP_RST_INT_WDT || reason == ESP_RST_TASK_WDT
                    ? (esp_core_dump_summary_t *)calloc(1, sizeof(esp_core_dump_summary_t))
                    : nullptr;
    if (sum && esp_core_dump_get_summary(sum) == ESP_OK) {
        tft.printf(
            "\n Task %s\n PC %08lx  cause %lu\n addr %08lx\n", sum->exc_task, (unsigned long)sum->exc_pc,
            (unsigned long)sum->ex_info.exc_cause, (unsigned long)sum->ex_info.exc_vaddr
        );
        Serial.printf("[boot] task %s pc %08lx bt", sum->exc_task, (unsigned long)sum->exc_pc);
        for (uint32_t i = 0; i < sum->exc_bt_info.depth && i < 12; i++) {
            tft.printf("%s%08lx", i % 4 ? " " : "\n ", (unsigned long)sum->exc_bt_info.bt[i]);
            Serial.printf(" %08lx", (unsigned long)sum->exc_bt_info.bt[i]);
        }
        Serial.println();
    }
    free(sum);
#endif
    tft.setCursor(0, 122);
    tft.print(" Take a photo. Continues in 20 s (G0)");
    // The input task does not run yet, so look at the G0 button itself
    for (uint32_t start = millis(); millis() - start < 20000 && digitalRead(0) == HIGH;) delay(20);
    tft.fillScreen(TFT_BLACK);
}

void bootguard::ready() {
    if (timer) esp_timer_stop(timer);
    onScreen = false;
}

void bootguard::done() {
    ready();
    stage("running");
    saved.booting = false;
    saved.failures = 0;
}

int bootguard::failures() { return saved.failures; }
