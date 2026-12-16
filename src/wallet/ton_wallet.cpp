#include "ton_wallet.h"

#include <Arduino.h>
#include <Preferences.h>
#include <string.h>

#include "ton_address.h"
#include "ton_entropy.h"
#include "ton_keys.h"
#include "vendor/monocypher.h"

namespace {

const char *kDefaultNs = "wallet";
const uint8_t kAeadAd[] = "wallet-v1";
uint32_t g_lock_until_ms = 0;
bool g_lock_initialized = false;

uint32_t lock_remaining_ms() {
    const int32_t diff = (int32_t)(g_lock_until_ms - (uint32_t)millis());
    return diff > 0 ? (uint32_t)diff : 0;
}

// On first use per boot, re-apply the persisted failure delay so a
// reboot does not grant an immediate free guess.
uint32_t lock_remaining_ms_for_ns(const char *ns) {
    if (!g_lock_initialized) {
        g_lock_initialized = true;
        const uint32_t fails = ton_wallet_fail_count_ns(ns);
        if (fails > 0)
            g_lock_until_ms =
                (uint32_t)millis() + ton_wallet_lock_delay_ms(fails);
    }
    return lock_remaining_ms();
}

bool set_fails(const char *ns, uint32_t fails) {
    Preferences prefs;
    if (!prefs.begin(ns, false)) return false;
    const size_t written = prefs.putUInt("fails", fails);
    prefs.end();
    return written == sizeof(uint32_t);
}

bool derive_key(const char *pin, const uint8_t salt[TON_PIN_SALT_LEN],
                uint32_t iterations, uint8_t out_key[32]) {
    return ton_pbkdf2_hmac_sha256((const uint8_t *)pin, strlen(pin), salt,
                                  TON_PIN_SALT_LEN, iterations, out_key, 32);
}

uint32_t read_fails(Preferences &prefs) {
    return prefs.getUInt("fails", 0);
}

}  // namespace

bool ton_wallet_pin_valid(const char *pin) {
    if (!pin || strlen(pin) != TON_PIN_LENGTH) return false;
    for (size_t i = 0; i < TON_PIN_LENGTH; i++) {
        bool ok = false;
        for (const char *c = TON_PIN_CHARSET; *c; c++) {
            if (pin[i] == *c) { ok = true; break; }
        }
        if (!ok) return false;
    }
    return true;
}

uint32_t ton_wallet_lock_delay_ms(uint32_t fails) {
    if (fails == 0) return 0;
    uint32_t shift = fails - 1;
    if (shift > 6) shift = 6;
    const uint32_t delay = 1000u << shift;  // 1s, 2s, 4s, ... capped below
    return delay > 60000u ? 60000u : delay;
}

bool ton_wallet_exists_ns(const char *ns) {
    if (!ns) return false;
    Preferences prefs;
    if (!prefs.begin(ns, true)) return false;
    const bool exists = prefs.getUChar("ver", 0) == TON_WALLET_FORMAT_VERSION &&
                        prefs.getBytesLength("blob") == TON_WALLET_BLOB_LEN;
    prefs.end();
    return exists;
}

bool ton_wallet_create_ns(const char *ns, const char *pin,
                          const uint8_t priv[32], int32_t workchain) {
    if (!ns || !priv || !ton_wallet_pin_valid(pin)) return false;
    if (workchain != 0 && workchain != -1) return false;
    if (ton_wallet_exists_ns(ns)) return false;  // never silently replace

    uint8_t pub[32];
    uint8_t addr_hash[32];
    char friendly[49];
    if (!ton_ed25519_pubkey(priv, pub)) return false;
#if TON_WALLET_VERSION >= 5
    if (!ton_wallet_v5r1_address_hash(pub, workchain, 0, TON_NETWORK_GLOBAL_ID,
                                      addr_hash))
        return false;
#else
    if (!ton_wallet_v4r2_address_hash(pub, workchain, addr_hash)) return false;
#endif
    if (!ton_address_to_friendly(addr_hash, workchain, false,
                                 TON_WALLET_TESTNET != 0, friendly))
        return false;

    uint8_t salt[TON_PIN_SALT_LEN];
    uint8_t nonce[24];
    uint8_t kek[32];
    uint8_t cipher[32];
    uint8_t mac[16];
    if (!ton_fill_true_entropy(salt, sizeof(salt)) ||
        !ton_fill_true_entropy(nonce, sizeof(nonce))) {
        ton_secure_wipe(pub, sizeof(pub));
        ton_secure_wipe(friendly, sizeof(friendly));
        return false;
    }
    uint8_t blob[TON_WALLET_BLOB_LEN];
    memset(blob, 0, sizeof(blob));
    bool ok = derive_key(pin, salt, TON_PIN_PBKDF2_ITERATIONS, kek);
    if (ok) {
        crypto_aead_lock(cipher, mac, kek, nonce, kAeadAd, sizeof(kAeadAd) - 1,
                         priv, 32);
        memcpy(blob, nonce, 24);
        memcpy(blob + 24, cipher, 32);
        memcpy(blob + 56, mac, 16);

        // "ver" is the commit marker written last: existence implies every
        // other key was written first. Every put is checked, and the
        // result is verified by read-back before reporting success.
        Preferences prefs;
        ok = prefs.begin(ns, false);
        if (ok) {
            ok = prefs.putBytes("salt", salt, TON_PIN_SALT_LEN) == TON_PIN_SALT_LEN &&
                 prefs.putUInt("iter", TON_PIN_PBKDF2_ITERATIONS) == sizeof(uint32_t) &&
                 prefs.putBytes("pubkey", pub, 32) == 32 &&
                 prefs.putBytes("addrhash", addr_hash, 32) == 32 &&
                 prefs.putInt("wc", workchain) == sizeof(int32_t) &&
                 prefs.putString("addr", friendly) == strlen(friendly) &&
                 prefs.putUInt("fails", 0) == sizeof(uint32_t) &&
                 prefs.putBytes("blob", blob, TON_WALLET_BLOB_LEN) == TON_WALLET_BLOB_LEN &&
                 prefs.putUChar("ver", TON_WALLET_FORMAT_VERSION) == 1;
            prefs.end();
        }
        if (ok) {
            TonWalletPublic verify;
            ok = ton_wallet_load_public_ns(ns, &verify) &&
                 memcmp(verify.pubkey, pub, 32) == 0;
            ton_secure_wipe(&verify, sizeof(verify));
        }
        if (!ok) ton_wallet_wipe_ns(ns);
    }
    ton_secure_wipe(salt, sizeof(salt));
    ton_secure_wipe(nonce, sizeof(nonce));
    ton_secure_wipe(kek, sizeof(kek));
    ton_secure_wipe(cipher, sizeof(cipher));
    ton_secure_wipe(mac, sizeof(mac));
    ton_secure_wipe(blob, sizeof(blob));
    ton_secure_wipe(pub, sizeof(pub));
    ton_secure_wipe(addr_hash, sizeof(addr_hash));
    ton_secure_wipe(friendly, sizeof(friendly));
    return ok;
}

bool ton_wallet_unlock_ns(const char *ns, const char *pin,
                          uint8_t out_priv[32]) {
    if (!ns || !out_priv || !ton_wallet_pin_valid(pin)) return false;
    if (lock_remaining_ms_for_ns(ns) > 0) return false;

    uint8_t salt[TON_PIN_SALT_LEN];
    uint8_t blob[TON_WALLET_BLOB_LEN];
    uint32_t iterations = 0;
    uint32_t fails = 0;
    {
        Preferences prefs;
        if (!prefs.begin(ns, true)) return false;
        const bool have = prefs.getUChar("ver", 0) == TON_WALLET_FORMAT_VERSION &&
                          prefs.getBytes("salt", salt, sizeof(salt)) == sizeof(salt) &&
                          prefs.getBytes("blob", blob, sizeof(blob)) == sizeof(blob);
        iterations = prefs.getUInt("iter", 0);
        fails = read_fails(prefs);
        prefs.end();
        if (!have || iterations < 1000 || iterations > 100000) {
            ton_secure_wipe(salt, sizeof(salt));
            ton_secure_wipe(blob, sizeof(blob));
            return false;
        }
    }

    uint8_t kek[32];
    uint8_t plain[32];
    bool ok = derive_key(pin, salt, iterations, kek) &&
              crypto_aead_unlock(plain, blob + 56, kek, blob, kAeadAd,
                                 sizeof(kAeadAd) - 1, blob + 24, 32) == 0;
    ton_secure_wipe(salt, sizeof(salt));
    ton_secure_wipe(blob, sizeof(blob));
    ton_secure_wipe(kek, sizeof(kek));

    if (ok) {
        memcpy(out_priv, plain, 32);
        g_lock_until_ms = 0;
        set_fails(ns, 0);  // if this write fails, boot-init re-imposes delay
    } else {
        fails++;
        g_lock_until_ms = (uint32_t)millis() + ton_wallet_lock_delay_ms(fails);
        set_fails(ns, fails);
        if (TON_WALLET_PIN_WIPE_AFTER > 0 &&
            fails >= TON_WALLET_PIN_WIPE_AFTER) {
            ton_wallet_wipe_ns(ns);
            if (ton_wallet_exists_ns(ns)) {
                // Wipe did not take effect; keep the lockout running.
                g_lock_until_ms =
                    (uint32_t)millis() + ton_wallet_lock_delay_ms(fails);
            }
        }
    }
    ton_secure_wipe(plain, sizeof(plain));
    return ok;
}

bool ton_wallet_load_public_ns(const char *ns, TonWalletPublic *out) {
    if (!ns || !out) return false;
    memset(out, 0, sizeof(*out));
    Preferences prefs;
    if (!prefs.begin(ns, true)) return false;
    const bool have =
        prefs.getUChar("ver", 0) == TON_WALLET_FORMAT_VERSION &&
        prefs.getBytes("pubkey", out->pubkey, 32) == 32 &&
        prefs.getBytes("addrhash", out->addr_hash, 32) == 32;
    out->workchain = prefs.getInt("wc", 0);
    prefs.end();
    if (!have) {
        ton_secure_wipe(out, sizeof(*out));
        return false;
    }
    out->exists = true;
    if (!ton_address_to_friendly(out->addr_hash, out->workchain, false,
                                 TON_WALLET_TESTNET != 0, out->address)) {
        ton_secure_wipe(out, sizeof(*out));
        return false;
    }
    return true;
}

void ton_wallet_wipe_ns(const char *ns) {
    if (!ns) return;
    Preferences prefs;
    if (!prefs.begin(ns, false)) return;
    prefs.clear();
    prefs.end();
    if (!ton_wallet_exists_ns(ns)) g_lock_until_ms = 0;
    // NOTE: clear() is logical; stale records may survive in raw flash
    // until page erase/reuse. See README "TON wallet".
}

uint32_t ton_wallet_fail_count_ns(const char *ns) {
    if (!ns) return 0;
    Preferences prefs;
    if (!prefs.begin(ns, true)) return 0;
    const uint32_t fails = read_fails(prefs);
    prefs.end();
    return fails;
}

uint32_t ton_wallet_lock_remaining_ms_ns(const char *ns) {
    if (!ns) return lock_remaining_ms();
    return lock_remaining_ms_for_ns(ns);
}

bool ton_wallet_exists(void) { return ton_wallet_exists_ns(kDefaultNs); }
bool ton_wallet_create(const char *pin, const uint8_t priv[32],
                       int32_t workchain) {
    return ton_wallet_create_ns(kDefaultNs, pin, priv, workchain);
}
bool ton_wallet_unlock(const char *pin, uint8_t out_priv[32]) {
    return ton_wallet_unlock_ns(kDefaultNs, pin, out_priv);
}
bool ton_wallet_load_public(TonWalletPublic *out) {
    return ton_wallet_load_public_ns(kDefaultNs, out);
}
void ton_wallet_wipe_all(void) { ton_wallet_wipe_ns(kDefaultNs); }
uint32_t ton_wallet_fail_count(void) {
    return ton_wallet_fail_count_ns(kDefaultNs);
}
uint32_t ton_wallet_lock_remaining_ms(void) {
    return lock_remaining_ms_for_ns(kDefaultNs);
}
