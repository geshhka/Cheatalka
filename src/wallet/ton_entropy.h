#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Fill `buf` with true-random bytes from the ESP32-C3 hardware RNG.
//
// Contractual call order (esp_random() is guaranteed true-random only with
// a main entropy source enabled; with Wi-Fi/BLE off it is pseudo-random):
//   bootloader_random_enable() -> esp_fill_random() -> bootloader_random_disable()
// The internal source is SAR-ADC noise, which must not run concurrently
// with ADC reads (button ladder on GPIO0) or RF init. This call is
// synchronous: loop() is inside the caller's state handler for its whole
// duration, so no analogRead() executes in the window, and disable runs
// before any ADC/RF use resumes. Call only with RF off (wallet menu state).
bool ton_fill_true_entropy(uint8_t *buf, size_t len);

#ifdef __cplusplus
}
#endif
