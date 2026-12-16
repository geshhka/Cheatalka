#pragma once

// OLED/button UI for the TON wallet. Button state is passed in as a
// snapshot from main.cpp (the existing Button globals), so this module
// does not duplicate the button structs.

#include <stddef.h>
#include <stdint.h>

typedef enum {
    TON_SIGN_IDLE = 0,
    TON_SIGN_PENDING,
    TON_SIGN_DONE,
    TON_SIGN_REJECTED,
    TON_SIGN_TIMEOUT,
} TonSignState;

struct TonUiInput {
    bool up_short;
    bool down_short;
    bool enter_short;
    bool enter_long;
    bool enter_pressed;
    unsigned long enter_press_start_ms;
    bool back_short;
    bool back_long;
    unsigned long now_ms;
    bool *needs_redraw;
};

void ton_wallet_ui_enter(void);
// Returns true when the wallet UI is done and main should go to ST_MENU.
bool ton_wallet_ui_tick(const TonUiInput &in);
void ton_wallet_ui_draw(void);

// Show a short non-secret status message on the wallet UI (e.g. parse
// failure). Safe to call while the wallet UI is active.
void ton_wallet_ui_notice(const char *msg);

// Offline signing (Etapa B). Parse+validate an unsigned signing-message
// BoC against the loaded wallet and show the review pages on OLED.
// Requires the wallet UI to be active (ST_WALLET). Returns false on
// parse/no-wallet errors (transport maps this to ERR_PARSE). On true
// the state is TON_SIGN_PENDING until hold-confirm / Back / 60 s timeout.
bool ton_wallet_sign_begin(const uint8_t *boc, size_t len,
                           bool recipient_uninitialized);
TonSignState ton_wallet_sign_state(void);
// On TON_SIGN_DONE: copies signature+bodyhash, resets to IDLE.
bool ton_wallet_sign_take_result(uint8_t sig_out[64], uint8_t bodyhash_out[32]);
// On REJECTED/TIMEOUT: resets to IDLE (buffers already wiped).
void ton_wallet_sign_ack(void);
