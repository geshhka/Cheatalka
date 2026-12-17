#include "ton_device.h"

#include <Arduino.h>
#include <U8g2lib.h>
#include <string.h>

#include "ton_address.h"
#include "ton_boc.h"
#include "ton_entropy.h"
#include "ton_keys.h"
#include "ton_message.h"
#include "ton_native.h"
#include "ton_wallet.h"

extern U8G2_SSD1306_128X64_NONAME_F_HW_I2C u8g2;

namespace {

enum Sub {
    SUB_MENU,
    SUB_PIN_UNLOCK,
    SUB_PIN_CREATE,
    SUB_LOCKED,
    SUB_GENERATING,
    SUB_MNEMONIC,
    SUB_ADDRESS,
    SUB_WIPE_CONFIRM,
    SUB_MESSAGE,
    SUB_SIGN_REVIEW,
};

enum GenPhase { GEN_ATTEMPTS, GEN_DERIVE };

Sub g_sub = SUB_MENU;
char g_pin[TON_PIN_LENGTH + 1];
uint8_t g_pin_idx[TON_PIN_LENGTH];
uint8_t g_pin_pos = 0;
char g_mnemonic[TON_MNEMONIC_MAX_LEN];
uint8_t g_pending_priv[32];
bool g_pending_priv_ready = false;
uint8_t g_mnemonic_page = 0;
uint8_t g_menu_index = 0;
uint8_t g_addr_page = 0;
TonWalletPublic g_public;
char g_message[48];
unsigned long g_last_lock_sec = 0;
Sub g_last_sub = SUB_MENU;
unsigned long g_sub_enter_ms = 0;
unsigned long g_last_activity_ms = 0;
TonNativeDeriveCtx g_derive_ctx;
uint8_t g_derive_seed[64];
GenPhase g_gen_phase = GEN_ATTEMPTS;
uint32_t g_gen_attempts = 0;
unsigned long g_gen_start_ms = 0;
uint32_t g_last_permille = 0;

// --- Offline signing review state (Etapa B) ---
struct SignPage {
    // Bytes, not chars: UTF-8 "Получатель MAINNET" is 28 bytes + NUL = 29,
    // so a 28-byte buffer truncated the network word on the panel.
    enum { kTitleCap = 32 };
    char title[kTitleCap];
    char line1[40];
    char line2[40];
};
static_assert(SignPage::kTitleCap >= 29,
              "SignPage.title must hold UTF-8 'Получатель MAINNET' + NUL");
TonSignRequest g_sign_req;
TonSignState g_sign_state = TON_SIGN_IDLE;
bool g_sign_parsed = false;
bool g_sign_ns_wtest = false;
bool g_sign_recipient_uninit = false;
uint8_t g_sign_sig[64];
uint8_t g_sign_bodyhash[32];
uint8_t g_unlocked_priv[32];
bool g_unlocked = false;
bool g_unlocked_wtest = false;
unsigned long g_sign_start_ms = 0;
unsigned long g_sign_page_ms = 0;
uint8_t g_sign_page = 0;
uint8_t g_sign_page_count = 0;
SignPage g_sign_pages[12];

void wipe_sign_material(bool keep_result) {
    ton_secure_wipe(g_unlocked_priv, sizeof(g_unlocked_priv));
    g_unlocked = false;
    ton_secure_wipe(&g_sign_req, sizeof(g_sign_req));
    g_sign_parsed = false;
    g_sign_recipient_uninit = false;
    if (!keep_result) {
        ton_secure_wipe(g_sign_sig, sizeof(g_sign_sig));
        ton_secure_wipe(g_sign_bodyhash, sizeof(g_sign_bodyhash));
    }
}

constexpr uint32_t kGenMaxAttempts = 20000;

constexpr unsigned long kHoldConfirmMs = 1500;
constexpr unsigned long kIdleTimeoutMs = 120000;
constexpr unsigned long kMnemonicIdleTimeoutMs = 300000;  // time to write 24 words

void redraw(const TonUiInput &in) {
    if (in.needs_redraw) *in.needs_redraw = true;
}

bool hold_confirmed(const TonUiInput &in) {
    // Physical hold: the press must have started at least 1.5 s ago AND
    // this substate must have been active for at least 1.5 s, so hold
    // time spent on a previous screen earns no credit here.
    if (in.enter_pressed &&
        (in.now_ms - in.enter_press_start_ms) >= kHoldConfirmMs &&
        (in.now_ms - g_sub_enter_ms) >= kHoldConfirmMs)
        return true;
#if defined(TON_WALLET_SELFTEST_RUN) && TON_WALLET_SELFTEST_RUN
    // Test builds only: allow the USB test CLI long-press flag to drive
    // the confirm path without physical buttons. Never flash a selftest
    // build on a device holding a real wallet.
    return in.enter_long;
#else
    return false;
#endif
}

void wipe_pin_state() {
    ton_secure_wipe(g_pin, sizeof(g_pin));
    ton_secure_wipe(g_pin_idx, sizeof(g_pin_idx));
    g_pin_pos = 0;
}

void reset_pin_entry() {
    memset(g_pin_idx, 0, sizeof(g_pin_idx));
    g_pin_pos = 0;
}

void build_pin_string() {
    for (int i = 0; i < TON_PIN_LENGTH; i++)
        g_pin[i] = TON_PIN_CHARSET[g_pin_idx[i]];
    g_pin[TON_PIN_LENGTH] = '\0';
}

enum PinResult { PIN_CONTINUE, PIN_COMPLETE, PIN_CANCELLED };

PinResult handle_pin_entry(const TonUiInput &in, bool *changed) {
    *changed = false;
    if (in.up_short) {
        g_pin_idx[g_pin_pos] = (uint8_t)((g_pin_idx[g_pin_pos] + 1) % 36);
        *changed = true;
    }
    if (in.down_short) {
        g_pin_idx[g_pin_pos] = (uint8_t)((g_pin_idx[g_pin_pos] + 35) % 36);
        *changed = true;
    }
    if (in.enter_short) {
        if (g_pin_pos + 1 < TON_PIN_LENGTH) {
            g_pin_pos++;
            *changed = true;
            return PIN_CONTINUE;
        }
        return PIN_COMPLETE;
    }
    if (in.back_short || in.back_long) {
        if (g_pin_pos > 0) {
            g_pin_pos--;
            *changed = true;
            return PIN_CONTINUE;
        }
        return PIN_CANCELLED;
    }
    return PIN_CONTINUE;
}

void show_message(const char *msg, Sub next) {
    (void)next;
    strncpy(g_message, msg, sizeof(g_message) - 1);
    g_message[sizeof(g_message) - 1] = '\0';
    g_sub = SUB_MESSAGE;
}

void draw_simple(const char *line1, const char *line2) {
    u8g2.firstPage();
    do {
        // 10x20 has a 10 px advance: at x=6 it fits only up to 12 chars
        // (6+12*10=126). Longer messages ("Таймаут запроса", "Не распознано")
        // drop to 6x12 so nothing is clipped on the 128 px display.
        const bool wide = strlen(line1) > 12;
        u8g2.setFont(wide ? u8g2_font_6x12_t_cyrillic
                          : u8g2_font_10x20_t_cyrillic);
        u8g2.setCursor(6, wide ? 30 : 28);
        u8g2.print(line1);
        if (line2) {
            u8g2.setFont(u8g2_font_6x12_t_cyrillic);
            u8g2.setCursor(6, 50);
            u8g2.print(line2);
        }
    } while (u8g2.nextPage());
}

// One rejection-sampling attempt. On acceptance the mnemonic is built
// from the indexes FIRST and only then are the indexes wiped.
enum GenAttemptResult { GEN_REJECT, GEN_ACCEPTED, GEN_ERROR };

GenAttemptResult generate_one_attempt() {
    uint8_t rnd[33];
    if (!ton_fill_true_entropy(rnd, sizeof(rnd))) return GEN_ERROR;
    uint16_t indexes[TON_NATIVE_WORDS];
    for (int w = 0; w < TON_NATIVE_WORDS; w++) {
        uint32_t v = 0;
        for (int b = 0; b < 11; b++) {
            const size_t bp = (size_t)w * 11 + (size_t)b;
            v = (v << 1) | (uint32_t)((rnd[bp >> 3] >> (7 - (bp & 7))) & 1u);
        }
        indexes[w] = (uint16_t)v;
    }
    ton_secure_wipe(rnd, sizeof(rnd));
    const bool acceptable = ton_native_indexes_acceptable(indexes);
    if (!acceptable) {
        ton_secure_wipe(indexes, sizeof(indexes));
        return GEN_REJECT;
    }
    const bool built = ton_native_indexes_to_mnemonic(indexes, g_mnemonic,
                                                      sizeof(g_mnemonic));
    ton_secure_wipe(indexes, sizeof(indexes));
    if (!built) return GEN_ERROR;
    if (!ton_native_derive_begin(g_mnemonic, &g_derive_ctx, g_derive_seed))
        return GEN_ERROR;
    g_gen_phase = GEN_DERIVE;
    g_last_permille = 0;
    return GEN_ACCEPTED;
}

void log_generation_result(bool ok) {
    // Public data only: counters, elapsed time, raw address.
    char raw[80];
    raw[0] = '\0';
    if (ok) {
        uint8_t pub[32];
        uint8_t addr_hash[32];
        bool addr_ok = ton_ed25519_pubkey(g_pending_priv, pub);
#if TON_WALLET_VERSION >= 5
        addr_ok = addr_ok &&
                  ton_wallet_v5r1_address_hash(pub, 0, 0, TON_NETWORK_GLOBAL_ID,
                                               addr_hash);
#else
        addr_ok = addr_ok && ton_wallet_v4r2_address_hash(pub, 0, addr_hash);
#endif
        if (addr_ok) {
            static const char *hexd = "0123456789abcdef";
            raw[0] = '0';
            raw[1] = ':';
            for (int i = 0; i < 32; i++) {
                raw[2 + i * 2] = hexd[addr_hash[i] >> 4];
                raw[3 + i * 2] = hexd[addr_hash[i] & 15];
            }
            raw[66] = '\0';
        }
        ton_secure_wipe(pub, sizeof(pub));
        ton_secure_wipe(addr_hash, sizeof(addr_hash));
    }
    Serial.printf("[wallet-gen] attempts=%lu ms=%lu result=%s address_raw=%s\n",
                  (unsigned long)g_gen_attempts,
                  (unsigned long)(millis() - g_gen_start_ms),
                  ok ? "OK" : "ERR", raw);
}

void wipe_generation_material() {
    ton_native_derive_abort(&g_derive_ctx, g_derive_seed);
    ton_secure_wipe(g_mnemonic, sizeof(g_mnemonic));
    ton_secure_wipe(g_pending_priv, sizeof(g_pending_priv));
    g_pending_priv_ready = false;
    g_gen_attempts = 0;
    g_gen_start_ms = 0;
    g_gen_phase = GEN_ATTEMPTS;
    wipe_pin_state();
}

const char *menu_items(bool exists, int *count) {
    static const char *const with_wallet[] = {"Адрес", "Удалить кошелёк", "Выход"};
    static const char *const no_wallet[] = {"Создать кошелёк", "Выход"};
    if (exists) {
        *count = 3;
        return (const char *)with_wallet;
    }
    *count = 2;
    return (const char *)no_wallet;
}

bool sign_load_pub(bool *is_wtest, TonWalletPublic *pub) {
#if defined(TON_WALLET_SELFTEST_RUN) && TON_WALLET_SELFTEST_RUN
    // Selftest builds: prefer the throwaway wtest wallet for signing tests.
    if (ton_wallet_exists_ns("wtest") &&
        ton_wallet_load_public_ns("wtest", pub)) {
        *is_wtest = true;
        return true;
    }
#endif
    if (ton_wallet_exists() && ton_wallet_load_public(pub)) {
        *is_wtest = false;
        return true;
    }
    return false;
}

bool sign_expected_wid(const TonWalletPublic &pub, uint32_t *wid) {
#if TON_WALLET_VERSION >= 5
    return ton_wallet_v5r1_wallet_id(pub.workchain, 0, TON_NETWORK_GLOBAL_ID, wid);
#else
    return ton_wallet_v4r2_wallet_id(pub.workchain, wid);
#endif
}

bool sign_unlock(const char *pin, uint8_t priv[32]) {
    if (g_sign_ns_wtest) return ton_wallet_unlock_ns("wtest", pin, priv);
    return ton_wallet_unlock(pin, priv);
}

static void sign_amt_dec(const uint8_t be[16], char *out, size_t cap) {
    uint8_t tmp[16];
    memcpy(tmp, be, 16);
    bool zero = true;
    for (int i = 0; i < 16; i++) if (tmp[i]) zero = false;
    if (zero) {
        strncpy(out, "0", cap);
        return;
    }
    char rev[48];
    int n = 0;
    while (!zero) {
        int rem = 0;
        for (int i = 0; i < 16; i++) {
            int cur = rem * 256 + tmp[i];
            tmp[i] = (uint8_t)(cur / 10);
            rem = cur % 10;
        }
        rev[n++] = (char)('0' + rem);
        zero = true;
        for (int i = 0; i < 16; i++) if (tmp[i]) zero = false;
    }
    size_t o = 0;
    for (int i = n - 1; i >= 0 && o + 1 < cap; i--) out[o++] = rev[i];
    out[o] = '\0';
}

static void sign_amt_ton(const uint8_t be[16], char *out, size_t cap) {
    char nano[48];
    sign_amt_dec(be, nano, sizeof(nano));
    size_t len = strlen(nano);
    char intpart[40];
    char frac[16];
    if (len <= 9) {
        strncpy(intpart, "0", sizeof(intpart));
        // frac = 9-len leading zeros + nano
        size_t o = 0;
        for (size_t i = len; i < 9 && o < sizeof(frac) - 1; i++) frac[o++] = '0';
        strncpy(frac + o, nano, sizeof(frac) - o - 1);
        frac[sizeof(frac) - 1] = '\0';
    } else {
        size_t ilen = len - 9;
        if (ilen >= sizeof(intpart)) ilen = sizeof(intpart) - 1;
        memcpy(intpart, nano, ilen);
        intpart[ilen] = '\0';
        strncpy(frac, nano + (len - 9), sizeof(frac) - 1);
        frac[sizeof(frac) - 1] = '\0';
    }
    // trim trailing zeros in frac
    size_t fl = strlen(frac);
    while (fl > 0 && frac[fl - 1] == '0') frac[--fl] = '\0';
    if (fl == 0) {
        snprintf(out, cap, "%s TON", intpart);
    } else {
        snprintf(out, cap, "%s.%s TON", intpart, frac);
    }
}

static bool sign_add_page(const char *title, const char *l1, const char *l2) {
    if (g_sign_page_count >= 12) return false;
    SignPage &pg = g_sign_pages[g_sign_page_count++];
    strncpy(pg.title, title, sizeof(pg.title) - 1);
    pg.title[sizeof(pg.title) - 1] = '\0';
    strncpy(pg.line1, l1 ? l1 : "", sizeof(pg.line1) - 1);
    pg.line1[sizeof(pg.line1) - 1] = '\0';
    strncpy(pg.line2, l2 ? l2 : "", sizeof(pg.line2) - 1);
    pg.line2[sizeof(pg.line2) - 1] = '\0';
    return true;
}

static void sign_raw_addr(int32_t wc, const uint8_t hash[32], char *out, size_t cap) {
    static const char *hexd = "0123456789abcdef";
    int n = snprintf(out, cap, "%d:", (int)wc);
    for (int i = 0; i < 32 && n + 2 < (int)cap; i++) {
        out[n++] = hexd[hash[i] >> 4];
        out[n++] = hexd[hash[i] & 15];
    }
    out[n] = '\0';
}

static bool sign_add_chunked(const char *title, const char *text) {
    size_t len = strlen(text);
    if (len == 0) return sign_add_page(title, "", "");
    for (size_t off = 0; off < len; off += 42) {
        char a[40], b[40];
        size_t n1 = len - off > 21 ? 21 : len - off;
        memcpy(a, text + off, n1);
        a[n1] = '\0';
        size_t rem = len - off - n1;
        size_t n2 = rem > 21 ? 21 : rem;
        memcpy(b, text + off + n1, n2);
        b[n2] = '\0';
        if (!sign_add_page(title, a, b)) return false;
    }
    return true;
}

static bool sign_build_pages(void) {
    static const char *hexd = "0123456789abcdef";
    (void)hexd;
    g_sign_page_count = 0;
    if (g_sign_recipient_uninit) {
        bool any_bounce = false;
        for (uint8_t i = 0; i < g_sign_req.transfer_count; i++)
            if (g_sign_req.transfers[i].bounce) any_bounce = true;
        if (any_bounce &&
            !sign_add_page("ВНИМАНИЕ", "bounce -> uninit", "средства вернутся"))
            return false;
    }
    const bool is_testnet = TON_NETWORK_GLOBAL_ID == -3;
    const char *net = is_testnet ? "TESTNET" : "MAINNET";
    for (uint8_t i = 0; i < g_sign_req.transfer_count; i++) {
        const TonTransfer *t = &g_sign_req.transfers[i];
        if (t->dest_workchain != 0 && t->dest_workchain != -1) return false;
        char raw[80];
        sign_raw_addr(t->dest_workchain, t->dest_hash, raw, sizeof(raw));
        char ptitle[SignPage::kTitleCap];
        snprintf(ptitle, sizeof(ptitle), "Получатель %s", net);
        if (!sign_add_chunked(ptitle, raw)) return false;
        char friendly[TON_ADDRESS_FRIENDLY_LEN + 1];
        char title[28];
        snprintf(title, sizeof(title), "Адрес %s", net);
        if (!ton_address_to_friendly(t->dest_hash, t->dest_workchain, false,
                                     is_testnet, friendly))
            return false;
        if (!sign_add_chunked(title, friendly)) return false;
        char ton[48], nano[48];
        sign_amt_ton(t->amount_be, ton, sizeof(ton));
        sign_amt_dec(t->amount_be, nano, sizeof(nano));
        if (!sign_add_page("Сумма TON", ton, nano)) return false;
        char m1[40], m2[40];
        snprintf(m1, sizeof(m1), "mode:%u bounce:%d", (unsigned)t->mode,
                 (int)t->bounce);
        snprintf(m2, sizeof(m2), "ihr_disabled:%d", (int)t->ihr_disabled);
        if (!sign_add_page("Режим", m1, m2)) return false;
        if (t->has_comment) {
            const char *c = t->comment;
            size_t cl = strlen(c);
            for (size_t off = 0; off < cl; off += 42) {
                char a[40], b[40];
                size_t n1 = cl - off > 21 ? 21 : cl - off;
                memcpy(a, c + off, n1);
                a[n1] = '\0';
                size_t n2 = cl - off - n1 > 21 ? 21 : cl - off - n1;
                memcpy(b, c + off + n1, n2);
                b[n2] = '\0';
                if (!sign_add_page("Комментарий", a, b)) return false;
            }
        }
    }
    for (uint8_t i = 0; i < g_sign_req.ext_actions.count; i++) {
        const TonExtAction *a = &g_sign_req.ext_actions.actions[i];
        const char *tn = a->tag == TON_EXT_SET_PUBKEY_ENABLED
                             ? "setPubkeyEnabled"
                             : (a->tag == TON_EXT_ADD_EXTENSION ? "addExtension"
                                                               : "removeExtension");
        if (a->tag == TON_EXT_SET_PUBKEY_ENABLED) {
            char l2[40];
            snprintf(l2, sizeof(l2), "enabled: %d", (int)a->is_enabled);
            if (!sign_add_page("Extension", tn, l2)) return false;
        } else {
            if (a->dest_workchain != 0 && a->dest_workchain != -1) return false;
            if (!sign_add_page("Extension", tn, "")) return false;
            char raw[80];
            sign_raw_addr(a->dest_workchain, a->dest_hash, raw, sizeof(raw));
            if (!sign_add_chunked("Ext адрес", raw)) return false;
        }
    }
    char s1[40], s2[40];
    snprintf(s1, sizeof(s1), "seqno: %lu", (unsigned long)g_sign_req.seqno);
    if (g_sign_req.seqno == 0) {
        snprintf(s2, sizeof(s2), "valid_until: -");
    } else {
        snprintf(s2, sizeof(s2), "until: %lu",
                 (unsigned long)g_sign_req.valid_until);
    }
    if (!sign_add_page("Seqno", s1, s2)) return false;
    return g_sign_page_count > 0;
}

static void sign_print_page(void) {
    Serial.printf("[sign] PAGE %u/%u %s\n", (unsigned)g_sign_page + 1,
                  (unsigned)g_sign_page_count,
                  g_sign_page_count ? g_sign_pages[g_sign_page].title : "?");
}

}  // namespace

void ton_wallet_ui_enter(void) {
    wipe_pin_state();
    wipe_generation_material();
    wipe_sign_material(false);
    g_sign_state = TON_SIGN_IDLE;
    memset(&g_public, 0, sizeof(g_public));
    g_menu_index = 0;
    g_addr_page = 0;
    g_mnemonic_page = 0;
    g_last_lock_sec = 0;
    g_last_activity_ms = millis();
    g_sub_enter_ms = millis();
    g_sub = ton_wallet_exists() ? SUB_PIN_UNLOCK : SUB_MENU;
    g_last_sub = g_sub;
    if (g_sub == SUB_PIN_UNLOCK && ton_wallet_lock_remaining_ms() > 0)
        g_sub = SUB_LOCKED;
#if defined(TON_WALLET_SELFTEST_RUN) && TON_WALLET_SELFTEST_RUN
    Serial.printf("[wallet-ui] enter sub=%d\n", (int)g_sub);
#endif
}

bool ton_wallet_ui_tick(const TonUiInput &in) {
    if (g_sub != g_last_sub) {
        g_last_sub = g_sub;
#if defined(TON_WALLET_SELFTEST_RUN) && TON_WALLET_SELFTEST_RUN
        Serial.printf("[wallet-ui] sub=%d\n", (int)g_sub);
#endif
        g_sub_enter_ms = in.now_ms;
        // Generation takes ~1-2 min; its duration must not consume the
        // mnemonic display window (the idle wipe used to fire right
        // after generation, before the user could confirm the backup).
        if (g_sub == SUB_MNEMONIC) g_last_activity_ms = in.now_ms;
    }
    const bool any_input = in.up_short || in.down_short || in.enter_short ||
                           in.back_short || in.enter_pressed;
    if (any_input || g_sub == SUB_GENERATING)
        g_last_activity_ms = in.now_ms;
    const unsigned long idle_limit = g_sub == SUB_MNEMONIC
                                         ? kMnemonicIdleTimeoutMs
                                         : kIdleTimeoutMs;
    if ((g_sub == SUB_PIN_UNLOCK || g_sub == SUB_PIN_CREATE ||
         g_sub == SUB_MNEMONIC) &&
        in.now_ms >= g_last_activity_ms &&
        in.now_ms - g_last_activity_ms >= idle_limit) {
        Serial.printf("[wallet] idle_wipe sub=%d now=%lu act=%lu\n", (int)g_sub,
                      (unsigned long)in.now_ms,
                      (unsigned long)g_last_activity_ms);
        if (g_sign_state == TON_SIGN_PENDING) g_sign_state = TON_SIGN_REJECTED;
        wipe_sign_material(false);
        wipe_generation_material();
        return true;
    }
    switch (g_sub) {
        case SUB_LOCKED: {
            const uint32_t rem = ton_wallet_lock_remaining_ms();
            if (rem == 0) {
                if (!ton_wallet_exists() && !g_sign_parsed) {
                    wipe_pin_state();
                    return true;
                }
                reset_pin_entry();
                g_sub = SUB_PIN_UNLOCK;
                redraw(in);
                break;
            }
            const unsigned long sec = (rem + 999) / 1000;
            if (sec != g_last_lock_sec) {
                g_last_lock_sec = sec;
                redraw(in);
            }
            if (in.back_short) {
                if (g_sign_state == TON_SIGN_PENDING)
                    g_sign_state = TON_SIGN_REJECTED;
                wipe_sign_material(false);
                wipe_pin_state();
                return true;
            }
            break;
        }
        case SUB_PIN_UNLOCK: {
            bool changed = false;
            const PinResult r = handle_pin_entry(in, &changed);
            if (changed) redraw(in);
            if (r == PIN_CANCELLED) {
                if (g_sign_state == TON_SIGN_PENDING)
                    g_sign_state = TON_SIGN_REJECTED;
                wipe_sign_material(false);
                wipe_pin_state();
                return true;
            }
            if (r == PIN_COMPLETE) {
                build_pin_string();
                uint8_t priv[32];
                const bool ok = g_sign_parsed ? sign_unlock(g_pin, priv)
                                              : ton_wallet_unlock(g_pin, priv);
                Serial.printf("[wallet] unlock=%s\n", ok ? "OK" : "FAIL");
                if (ok) {
                    memcpy(g_unlocked_priv, priv, sizeof(g_unlocked_priv));
                    g_unlocked = true;
                    g_unlocked_wtest = g_sign_parsed && g_sign_ns_wtest;
                }
                ton_secure_wipe(priv, sizeof(priv));
                wipe_pin_state();
                if (ok) {
                    if (g_sign_parsed && g_sign_state == TON_SIGN_PENDING) {
                        g_sign_page = 0;
                        g_sign_start_ms = in.now_ms;
                        g_sign_page_ms = in.now_ms;
                        g_sub = SUB_SIGN_REVIEW;
                        sign_print_page();
                    } else {
                        g_menu_index = 0;
                        g_sub = SUB_MENU;
                    }
                } else {
                    if (g_sign_state == TON_SIGN_PENDING)
                        g_sign_state = TON_SIGN_REJECTED;
                    wipe_sign_material(false);
                    g_sub = SUB_LOCKED;
                    g_last_lock_sec = 0;
                }
                redraw(in);
            }
            break;
        }
        case SUB_PIN_CREATE: {
            bool changed = false;
            const PinResult r = handle_pin_entry(in, &changed);
            if (changed) redraw(in);
            if (r == PIN_CANCELLED) {
                wipe_pin_state();
                return true;
            }
            if (r == PIN_COMPLETE) {
                build_pin_string();
                if (ton_wallet_pin_valid(g_pin)) {
                    ton_secure_wipe(g_mnemonic, sizeof(g_mnemonic));
                    ton_secure_wipe(g_pending_priv, sizeof(g_pending_priv));
                    g_pending_priv_ready = false;
                    ton_native_derive_abort(&g_derive_ctx, g_derive_seed);
                    g_gen_phase = GEN_ATTEMPTS;
                    g_gen_attempts = 0;
                    g_gen_start_ms = in.now_ms;
                    g_last_activity_ms = in.now_ms;
                    g_sub = SUB_GENERATING;
                } else {
                    wipe_generation_material();
                    show_message("Ошибка генерации", SUB_MENU);
                }
                redraw(in);
            }
            break;
        }
        case SUB_GENERATING: {
            if (in.back_short) {
                log_generation_result(false);
                wipe_generation_material();
                return true;
            }
            if (g_gen_phase == GEN_ATTEMPTS) {
                if (g_gen_attempts >= kGenMaxAttempts) {
                    log_generation_result(false);
                    wipe_generation_material();
                    show_message("Ошибка генерации", SUB_MENU);
                    redraw(in);
                    break;
                }
                const GenAttemptResult result = generate_one_attempt();
                g_gen_attempts++;
                if (result == GEN_ERROR) {
                    log_generation_result(false);
                    wipe_generation_material();
                    show_message("Ошибка генерации", SUB_MENU);
                }
                redraw(in);
            } else {
                bool finished = false;
                const unsigned long budget_t0 = micros();
                while ((unsigned long)(micros() - budget_t0) < 20000) {
                    if (ton_native_derive_step(&g_derive_ctx, 8)) {
                        finished = true;
                        break;
                    }
                    if (g_derive_ctx.pbkdf2.failed) break;
                }
                if (g_derive_ctx.pbkdf2.failed) {
                    log_generation_result(false);
                    wipe_generation_material();
                    show_message("Ошибка генерации", SUB_MENU);
                    redraw(in);
                    break;
                }
                if (finished) {
                    ton_native_derive_finish(&g_derive_ctx, g_derive_seed,
                                             g_pending_priv);
                    g_pending_priv_ready = true;
                    log_generation_result(true);
                    g_mnemonic_page = 0;
                    g_sub = SUB_MNEMONIC;
                    redraw(in);  // leave the "Генерация..." frame behind
                } else {
                    const uint32_t permille =
                        ton_native_derive_progress_permille(&g_derive_ctx);
                    if (permille >= g_last_permille + 10) {
                        g_last_permille = permille;
                        redraw(in);
                    }
                }
            }
            break;
        }
        case SUB_MNEMONIC: {
            if (in.down_short && g_mnemonic_page < 5) {
                g_mnemonic_page++;
                redraw(in);
            }
            if (in.up_short && g_mnemonic_page > 0) {
                g_mnemonic_page--;
                redraw(in);
            }
            if (in.back_short && g_mnemonic_page > 0) {
                g_mnemonic_page--;
                redraw(in);
            }
            if (g_mnemonic_page == 5 && hold_confirmed(in)) {
                const bool stored = g_pending_priv_ready &&
                                    ton_wallet_create(g_pin, g_pending_priv, 0);
                Serial.printf("[wallet] store=%s\n", stored ? "OK" : "FAIL");
#if defined(TON_WALLET_DEBUG_PRINT_SEED) && TON_WALLET_DEBUG_PRINT_SEED
                if (stored) {
                    Serial.printf("[wallet-debug-seed] %s [WARNING: NEVER SHARE THIS]\n", g_mnemonic);
                }
#endif
                wipe_generation_material();
                g_menu_index = 0;
                g_sub = stored ? SUB_MENU : SUB_MESSAGE;
                if (!stored) show_message("Ошибка записи", SUB_MENU);
                redraw(in);
            }
            break;
        }
        case SUB_MENU: {
            const bool exists = ton_wallet_exists();
            int count = 0;
            menu_items(exists, &count);
            if (in.up_short) {
                g_menu_index = (uint8_t)((g_menu_index + count - 1) % count);
                redraw(in);
            }
            if (in.down_short) {
                g_menu_index = (uint8_t)((g_menu_index + 1) % count);
                redraw(in);
            }
            if (in.back_short) {
                if (g_sign_state == TON_SIGN_PENDING)
                    g_sign_state = TON_SIGN_REJECTED;
                wipe_sign_material(false);
                wipe_generation_material();
                return true;
            }
            if (in.enter_short) {
                if (!exists) {
                    if (g_menu_index == 0) {
                        reset_pin_entry();
                        g_sub = SUB_PIN_CREATE;
                    } else {
                        wipe_generation_material();
                        return true;
                    }
                } else if (g_menu_index == 0) {
                    if (ton_wallet_load_public(&g_public)) {
                        g_addr_page = 0;
                        g_sub = SUB_ADDRESS;
                        Serial.printf("[wallet] address=%s\n",
                                      g_public.address);
                    } else {
                        show_message("Нет данных", SUB_MENU);
                    }
                } else if (g_menu_index == 1) {
                    g_sub = SUB_WIPE_CONFIRM;
                } else {
                    wipe_sign_material(false);
                    wipe_generation_material();
                    return true;
                }
                redraw(in);
            }
            break;
        }
        case SUB_ADDRESS: {
            if ((in.up_short || in.down_short)) {
                g_addr_page ^= 1;
                redraw(in);
            }
            if (in.back_short) {
                g_sub = SUB_MENU;
                redraw(in);
            }
            break;
        }
        case SUB_WIPE_CONFIRM: {
            if (in.back_short) {
                g_sub = SUB_MENU;
                redraw(in);
                break;
            }
            if (hold_confirmed(in)) {
                ton_wallet_wipe_all();
                Serial.printf("[wallet] wipe exists=%d\n",
                              ton_wallet_exists() ? 1 : 0);
                g_sign_state = TON_SIGN_IDLE;
                wipe_sign_material(false);
                wipe_generation_material();
                return true;
            }
            break;
        }
        case SUB_SIGN_REVIEW: {
            if (in.now_ms >= g_sign_start_ms &&
                in.now_ms - g_sign_start_ms > 60000) {
                g_sign_state = TON_SIGN_TIMEOUT;
                wipe_sign_material(false);
                show_message("Таймаут запроса", SUB_MENU);
                redraw(in);
                break;
            }
            if (in.back_short) {
                g_sign_state = TON_SIGN_REJECTED;
                wipe_sign_material(false);
                show_message("Отменено", SUB_MENU);
                redraw(in);
                break;
            }
            if (in.down_short && g_sign_page + 1 < g_sign_page_count) {
                g_sign_page++;
                g_sign_page_ms = in.now_ms;
                sign_print_page();
                redraw(in);
            }
            if (in.up_short && g_sign_page > 0) {
                g_sign_page--;
                g_sign_page_ms = in.now_ms;
                sign_print_page();
                redraw(in);
            }
            if (g_sign_page + 1 >= g_sign_page_count &&
                in.now_ms >= g_sign_page_ms &&
                in.now_ms - g_sign_page_ms >= 1500 && hold_confirmed(in)) {
                uint8_t sig[64];
                TonParseError serr = TON_PARSE_OK;
                bool ok = ton_sign_request_sign(&g_sign_req, g_unlocked_priv,
                                                sig, &serr) &&
                          ton_signed_body_hash(&g_sign_req, sig, g_sign_bodyhash);
                if (ok) memcpy(g_sign_sig, sig, sizeof(g_sign_sig));
                ton_secure_wipe(sig, sizeof(sig));
                g_sign_state = ok ? TON_SIGN_DONE : TON_SIGN_REJECTED;
                wipe_sign_material(ok);
                return true;
            }
            break;
        }
        case SUB_MESSAGE: {
            if (in.back_short || in.enter_short || in.up_short || in.down_short) {
                g_sub = ton_wallet_exists() ? SUB_MENU : SUB_MENU;
                g_menu_index = 0;
                redraw(in);
            }
            break;
        }
    }
    return false;
}

void ton_wallet_ui_draw(void) {
    switch (g_sub) {
        case SUB_PIN_UNLOCK:
        case SUB_PIN_CREATE: {
            u8g2.firstPage();
            do {
                u8g2.setFont(u8g2_font_10x20_t_cyrillic);
                u8g2.setCursor(20, 20);
                u8g2.print(g_sub == SUB_PIN_CREATE ? "Новый PIN:" : "PIN:");
                for (int i = 0; i < TON_PIN_LENGTH; i++) {
                    const int x = 8 + i * 20;
                    if (i == g_pin_pos) {
                        u8g2.drawBox(x - 2, 28, 18, 22);
                        u8g2.setDrawColor(0);
                        u8g2.setCursor(x + 2, 46);
                        u8g2.print(TON_PIN_CHARSET[g_pin_idx[i]]);
                        u8g2.setDrawColor(1);
                    } else {
                        u8g2.setCursor(x + 2, 46);
                        u8g2.print('*');  // entered positions stay masked
                    }
                }
                u8g2.setFont(u8g2_font_6x12_t_cyrillic);
                u8g2.setCursor(2, 60);
                u8g2.print("Up/Dn-символ Enter-дал.");
            } while (u8g2.nextPage());
            break;
        }
        case SUB_LOCKED: {
            const uint32_t rem = ton_wallet_lock_remaining_ms();
            u8g2.firstPage();
            do {
                u8g2.setFont(u8g2_font_10x20_t_cyrillic);
                u8g2.setCursor(10, 28);
                u8g2.print("Подождите");
                u8g2.setFont(u8g2_font_6x12_t_cyrillic);
                u8g2.setCursor(10, 48);
                u8g2.print("Секунд: ");
                u8g2.print((rem + 999) / 1000);
            } while (u8g2.nextPage());
            break;
        }
        case SUB_GENERATING: {
            u8g2.firstPage();
            do {
                u8g2.setFont(u8g2_font_10x20_t_cyrillic);
                u8g2.setCursor(6, 28);
                u8g2.print("Генерация...");
                u8g2.setFont(u8g2_font_6x12_t_cyrillic);
                u8g2.setCursor(6, 50);
                if (g_gen_phase == GEN_ATTEMPTS) {
                    u8g2.print("Попытка ");
                    u8g2.print(g_gen_attempts);
                } else {
                    u8g2.print("Ключ: ");
                    u8g2.print(ton_native_derive_progress_permille(&g_derive_ctx) / 10);
                    u8g2.print("%");
                }
            } while (u8g2.nextPage());
            break;
        }
        case SUB_MNEMONIC: {
            // Layout (128x64): words in the larger 6x12 font, 4 words per
            // page over 6 pages. Word baselines 14,26,38,50 (12px pitch,
            // ascent 7 / descent 2 -> occupies 7..52); hint line in 5x8 at
            // baseline 60 (occupies 54..62) -- no overlap, nothing past 63.
            u8g2.firstPage();
            do {
                u8g2.setFont(u8g2_font_6x12_t_cyrillic);
                const char *p = g_mnemonic;
                int word_no = 0;
                int on_page = 0;
                while (*p && word_no < 24) {
                    char word[16];
                    size_t len = 0;
                    while (*p && *p != ' ' && len + 1 < sizeof(word))
                        word[len++] = *p++;
                    word[len] = '\0';
                    if (*p == ' ') p++;
                    if (word_no >= (int)g_mnemonic_page * 4 &&
                        word_no < (int)g_mnemonic_page * 4 + 4) {
                        u8g2.setCursor(2, 14 + on_page * 12);
                        u8g2.print(word_no + 1);
                        u8g2.print(". ");
                        u8g2.print(word);
                        on_page++;
                    }
                    word_no++;
                }
                u8g2.setFont(u8g2_font_5x8_t_cyrillic);
                u8g2.setCursor(0, 60);
                if (g_mnemonic_page == 5)
                    u8g2.print("OK удерж. - записал");  // measured 94px, fits before page no.
                else
                    u8g2.print("Down далее Back назад");  // measured 104px < 112px page-no. x
                u8g2.setCursor(112, 60);
                u8g2.print((int)g_mnemonic_page + 1);
                u8g2.print("/6");
            } while (u8g2.nextPage());
            break;
        }
        case SUB_MENU: {
            const bool exists = ton_wallet_exists();
            int count = 0;
            const char *const *items = (const char *const *)menu_items(exists, &count);
            u8g2.firstPage();
            do {
                u8g2.setFont(u8g2_font_10x20_t_cyrillic);
                u8g2.setCursor(10, 18);
                u8g2.print("TON кошелёк");
                u8g2.setFont(u8g2_font_6x12_t_cyrillic);
                // Items at baselines 34/46/58: all three fit the 64px height.
                for (int i = 0; i < count; i++) {
                    u8g2.setCursor(8, 34 + i * 12);
                    if (i == g_menu_index) u8g2.print("> ");
                    else u8g2.print("  ");
                    u8g2.print(items[i]);
                }
            } while (u8g2.nextPage());
            break;
        }
        case SUB_ADDRESS: {
            u8g2.firstPage();
            do {
                u8g2.setFont(u8g2_font_6x12_t_cyrillic);
                u8g2.setCursor(2, 11);
                u8g2.print(TON_NETWORK_GLOBAL_ID == -3 ? "TON адрес (testnet)"
                                                    : "TON адрес (mainnet)");
                if (g_addr_page == 0) {
                    for (int line = 0; line < 3; line++) {
                        char chunk[17];
                        memcpy(chunk, g_public.address + line * 16, 16);
                        chunk[16] = '\0';
                        u8g2.setCursor(2, 26 + line * 12);
                        u8g2.print(chunk);
                    }
                } else {
                    char raw[80];
                    raw[0] = '0';
                    raw[1] = ':';
                    static const char *hexd = "0123456789abcdef";
                    for (int i = 0; i < 32; i++) {
                        raw[2 + i * 2] = hexd[g_public.addr_hash[i] >> 4];
                        raw[3 + i * 2] = hexd[g_public.addr_hash[i] & 15];
                    }
                    raw[66] = '\0';
                    // 66 chars over 4 lines: 17+17+17+15 (all must show).
                    for (int line = 0; line < 4; line++) {
                        char chunk[18];
                        const size_t off = (size_t)line * 17;
                        size_t len = 66 - off;
                        if (len > 17) len = 17;
                        memcpy(chunk, raw + off, len);
                        chunk[len] = '\0';
                        // 22/32/42/52: keeps a 1px gap to the 5x8 hint at 62
                        // (no touching rows on the raw page).
                        u8g2.setCursor(2, 22 + line * 10);
                        u8g2.print(chunk);
                    }
                }
                u8g2.setFont(u8g2_font_5x8_t_cyrillic);
                u8g2.setCursor(2, 62);
                u8g2.print("Up/Dn страница Back-назад");
            } while (u8g2.nextPage());
            break;
        }
        case SUB_WIPE_CONFIRM: {
            draw_simple("Стереть кошелёк?", "OK удерж. - стереть");
            break;
        }
        case SUB_SIGN_REVIEW: {
            // 6x12 throughout: title b=14 [7,16], lines b=32 [25,34] and
            // b=48 [41,50]; hint 5x8: b=62 [56,63] on non-last pages,
            // b=57 [51,58] on the last page; counter 5x8 b=62 [56,63].
            // No overlaps, all boxes <= 63.
            const SignPage &pg = g_sign_pages[g_sign_page < g_sign_page_count
                                                  ? g_sign_page
                                                  : 0];
            u8g2.firstPage();
            do {
                u8g2.setFont(u8g2_font_6x12_t_cyrillic);
                u8g2.setCursor(2, 14);
                u8g2.print(pg.title);
                u8g2.setCursor(2, 32);
                u8g2.print(pg.line1);
                u8g2.setCursor(2, 48);
                u8g2.print(pg.line2);
                u8g2.setFont(u8g2_font_5x8_t_cyrillic);
                // Last page: the sign hint gets its own line (b57, box
                // [51,58]) so it neither touches the counter at b62 nor
                // crowds it; other pages keep the hint at b62.
                if (g_sign_page + 1 >= g_sign_page_count) {
                    u8g2.setCursor(0, 57);
                    u8g2.print("OK удерж. - подпись");
                } else {
                    u8g2.setCursor(0, 62);
                    u8g2.print("Down далее");
                }
                u8g2.setCursor(100, 62);
                u8g2.print((int)g_sign_page + 1);
                u8g2.print("/");
                u8g2.print((int)g_sign_page_count);
            } while (u8g2.nextPage());
            break;
        }
        case SUB_MESSAGE: {
            draw_simple(g_message, "Back - меню");
            break;
        }
    }
}

// --- Offline signing API (Etapa B) ---

// Diagnostic names for TonParseError (serial log only, no secrets).
static const char *ton_parse_err_name(TonParseError e) {
    switch (e) {
        case TON_PARSE_OK: return "OK";
        case TON_PARSE_ERR_BOC: return "BOC";
        case TON_PARSE_ERR_LIMIT: return "LIMIT";
        case TON_PARSE_ERR_TRUNCATED: return "TRUNCATED";
        case TON_PARSE_ERR_UNSUPPORTED: return "UNSUPPORTED";
        case TON_PARSE_ERR_WALLET_ID: return "WALLET_ID";
        case TON_PARSE_ERR_TRAILING: return "TRAILING";
        case TON_PARSE_ERR_COMMENT: return "COMMENT";
        case TON_PARSE_ERR_EXT_ACTION: return "EXT_ACTION";
    }
    return "?";
}

bool ton_wallet_sign_begin(const uint8_t *boc, size_t len,
                           bool recipient_uninitialized) {
    if (!boc || len == 0 || len > TON_BOC_MAX_LEN) {
        Serial.println("[sign] fail reason=len");
        return false;
    }
    if (g_sign_state == TON_SIGN_PENDING) {
        Serial.println("[sign] fail reason=pending");
        return false;
    }

    TonWalletPublic pub;
    bool is_wtest = false;
    if (!sign_load_pub(&is_wtest, &pub)) {
        Serial.println("[sign] fail reason=no_wallet");
        return false;
    }
    uint32_t wid = 0;
    if (!sign_expected_wid(pub, &wid)) {
        ton_secure_wipe(&pub, sizeof(pub));
        Serial.println("[sign] fail reason=wid");
        return false;
    }
    ton_secure_wipe(&pub, sizeof(pub));

#if TON_WALLET_VERSION >= 5
    const TonWalletVersion ver = TON_WALLET_V5R1;
#else
    const TonWalletVersion ver = TON_WALLET_V4R2;
#endif
    TonParseError err = TON_PARSE_OK;
    memset(&g_sign_req, 0, sizeof(g_sign_req));
    if (!ton_parse_sign_request(boc, len, wid, ver, &g_sign_req, &err)) {
        ton_secure_wipe(&g_sign_req, sizeof(g_sign_req));
        Serial.printf("[sign] fail reason=parse err=%u(%s)\n",
                      (unsigned)err, ton_parse_err_name(err));
        return false;
    }
    g_sign_ns_wtest = is_wtest;
    g_sign_recipient_uninit = recipient_uninitialized;
    g_sign_parsed = true;
    if (!sign_build_pages()) {
        g_sign_state = TON_SIGN_IDLE;  // defence-in-depth: never leave PENDING
        wipe_sign_material(false);
        Serial.println("[sign] fail reason=pages");
        return false;
    }
    g_sign_state = TON_SIGN_PENDING;
    g_sign_page = 0;
    g_sign_start_ms = millis();
    g_last_activity_ms = millis();
    if (g_unlocked && g_unlocked_wtest == is_wtest) {
        g_sign_page_ms = millis();
        g_sub = SUB_SIGN_REVIEW;
        sign_print_page();
    } else {
        // Keep the parsed request intact; only drop any stale unlocked
        // key (wrong namespace) and go to PIN entry.
        ton_secure_wipe(g_unlocked_priv, sizeof(g_unlocked_priv));
        g_unlocked = false;
        g_unlocked_wtest = false;
        reset_pin_entry();
        const uint32_t lock_rem =
            is_wtest ? ton_wallet_lock_remaining_ms_ns("wtest")
                     : ton_wallet_lock_remaining_ms();
        g_sub = lock_rem > 0 ? SUB_LOCKED : SUB_PIN_UNLOCK;
        if (lock_rem > 0) {
            Serial.printf("[sign] LOCKED ns=%s lock_rem=%lu\n",
                          is_wtest ? "wtest" : "wallet",
                          (unsigned long)lock_rem);
        } else {
            Serial.printf("[sign] PIN_REQUIRED ns=%s lock_rem=%lu t=%lu act=%lu\n",
                          is_wtest ? "wtest" : "wallet",
                          (unsigned long)lock_rem,
                          (unsigned long)millis(),
                          (unsigned long)g_last_activity_ms);
        }
    }
    return true;
}

TonSignState ton_wallet_sign_state(void) {
    return g_sign_state;
}

bool ton_wallet_sign_take_result(uint8_t sig_out[64], uint8_t bodyhash_out[32]) {
    if (!sig_out || !bodyhash_out || g_sign_state != TON_SIGN_DONE) return false;
    memcpy(sig_out, g_sign_sig, 64);
    memcpy(bodyhash_out, g_sign_bodyhash, 32);
    wipe_sign_material(false);
    g_sign_state = TON_SIGN_IDLE;
    return true;
}

void ton_wallet_sign_ack(void) {
    wipe_sign_material(false);
    g_sign_state = TON_SIGN_IDLE;
}
void ton_wallet_ui_notice(const char *msg) {
    if (!msg) return;
    strncpy(g_message, msg, sizeof(g_message) - 1);
    g_message[sizeof(g_message) - 1] = '\0';
    g_sub = SUB_MESSAGE;
}