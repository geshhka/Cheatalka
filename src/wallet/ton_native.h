#pragma once

// TON-native mnemonic scheme (ton-crypto mnemonic.ts), used for the
// user wallet so the paper backup imports in Tonkeeper/MyTonWallet:
//   entropy   = HMAC-SHA512(key=words.join(' '), data=password="")
//   basic     = PBKDF2-HMAC-SHA512(entropy, "TON seed version", 390)[0] == 0
//   privkey32 = PBKDF2-HMAC-SHA512(entropy, "TON default seed", 100000)[0..32]
// There is no BIP39 checksum. Generation additionally rejects phrases
// that are BIP39-valid (MyTonWallet practice) for unambiguous import.

#include <stddef.h>
#include <stdint.h>

#include "ton_keys.h"

#ifdef __cplusplus
extern "C" {
#endif

#define TON_NATIVE_WORDS 24
#define TON_NATIVE_PBKDF2_ITERATIONS 100000
#define TON_NATIVE_BASIC_SEED_ITERATIONS 390  // 100000 / 256

bool ton_native_indexes_to_mnemonic(const uint16_t indexes[TON_NATIVE_WORDS],
                                    char *out, size_t out_size);
bool ton_native_word_index(const char *word, uint16_t *out_index);

bool ton_native_is_ton_valid_mnemonic(const char *mnemonic);
bool ton_native_is_bip39_valid_indexes(const uint16_t indexes[TON_NATIVE_WORDS]);
bool ton_native_is_bip39_valid_mnemonic(const char *mnemonic);

// Generation acceptance: TON-valid and NOT BIP39-valid.
bool ton_native_indexes_acceptable(const uint16_t indexes[TON_NATIVE_WORDS]);

bool ton_native_mnemonic_to_privkey(const char *mnemonic,
                                    uint8_t out_priv[32]);

// Staged derivation for UI-driven flows (the 100k-iteration PBKDF2 takes
// tens of seconds on ESP32-C3 and must be sliced across loop ticks).
// The context must not be copied while active (it points at its entropy).
typedef struct {
    TonPbkdf2Ctx pbkdf2;
    uint8_t entropy[64];
} TonNativeDeriveCtx;

bool ton_native_derive_begin(const char *mnemonic, TonNativeDeriveCtx *ctx,
                             uint8_t seed_out[64]);
bool ton_native_derive_step(TonNativeDeriveCtx *ctx, uint32_t max_iters);
uint32_t ton_native_derive_progress_permille(const TonNativeDeriveCtx *ctx);
void ton_native_derive_finish(TonNativeDeriveCtx *ctx, uint8_t seed_out[64],
                              uint8_t out_priv[32]);
void ton_native_derive_abort(TonNativeDeriveCtx *ctx, uint8_t seed_out[64]);

#ifdef __cplusplus
}
#endif
