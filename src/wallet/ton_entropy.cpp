#include "ton_entropy.h"

#include <bootloader_random.h>
#include <esp_random.h>

namespace {
// RAII: bootloader_random_disable() runs on every exit path of the fill.
struct EntropyWindow {
    EntropyWindow() { bootloader_random_enable(); }
    ~EntropyWindow() { bootloader_random_disable(); }
};
}  // namespace

bool ton_fill_true_entropy(uint8_t *buf, size_t len) {
    if (!buf || len == 0) return false;
    EntropyWindow window;
    esp_fill_random(buf, len);
    return true;
}
