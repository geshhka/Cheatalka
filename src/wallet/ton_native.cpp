#include "ton_native.h"

#include <string.h>

#include "ton_keys.h"
#include "vendor/monocypher-ed25519.h"

namespace {

void mnemonic_entropy(const char *mnemonic, uint8_t out_entropy[64]) {
    // ton-crypto: hmac_sha512(words.join(' '), password) with signature
    // hmac_sha512(key, data) - the words are the HMAC key, the empty
    // password is the message.
    crypto_sha512_hmac(out_entropy, (const uint8_t *)mnemonic,
                       strlen(mnemonic), (const uint8_t *)"", 0);
}

uint32_t stream_bit(const uint16_t indexes[TON_NATIVE_WORDS], size_t pos) {
    const uint16_t w = indexes[pos / 11];
    return (w >> (10 - (pos % 11))) & 1u;
}

}  // namespace

bool ton_native_indexes_to_mnemonic(const uint16_t indexes[TON_NATIVE_WORDS],
                                    char *out, size_t out_size) {
    if (!indexes || !out || out_size == 0) return false;
    size_t used = 0;
    for (int i = 0; i < TON_NATIVE_WORDS; i++) {
        char word[16];
        if (!ton_bip39_word_by_index(indexes[i], word, sizeof(word)))
            return false;
        const size_t len = strlen(word);
        const size_t need = (i > 0 ? 1 : 0) + len;
        if (used + need + 1 > out_size) return false;
        if (i > 0) out[used++] = ' ';
        memcpy(out + used, word, len);
        used += len;
    }
    out[used] = '\0';
    return true;
}

bool ton_native_word_index(const char *word, uint16_t *out_index) {
    if (!word || !out_index) return false;
    char candidate[16];
    for (uint16_t i = 0; i < 2048; i++) {
        if (!ton_bip39_word_by_index(i, candidate, sizeof(candidate)))
            return false;
        if (strcmp(candidate, word) == 0) {
            *out_index = i;
            return true;
        }
    }
    return false;
}

bool ton_native_is_ton_valid_mnemonic(const char *mnemonic) {
    if (!mnemonic) return false;
    uint8_t entropy[64];
    uint8_t seed[64];
    mnemonic_entropy(mnemonic, entropy);
    bool ok = ton_pbkdf2_hmac_sha512(
        entropy, 64, (const uint8_t *)"TON seed version", 16,
        TON_NATIVE_BASIC_SEED_ITERATIONS, seed, 64);
    const bool valid = ok && seed[0] == 0;
    ton_secure_wipe(entropy, sizeof(entropy));
    ton_secure_wipe(seed, sizeof(seed));
    return valid;
}

bool ton_native_is_bip39_valid_indexes(
    const uint16_t indexes[TON_NATIVE_WORDS]) {
    if (!indexes) return false;
    uint8_t entropy[32];
    memset(entropy, 0, sizeof(entropy));
    for (size_t p = 0; p < 256; p++) {
        if (stream_bit(indexes, p))
            entropy[p >> 3] |= (uint8_t)(1u << (7 - (p & 7)));
    }
    uint8_t digest[32];
    if (!ton_sha256(entropy, sizeof(entropy), digest)) return false;
    uint32_t actual = 0;
    for (size_t p = 256; p < 264; p++) actual = (actual << 1) | stream_bit(indexes, p);
    ton_secure_wipe(entropy, sizeof(entropy));
    const bool valid = actual == digest[0];
    ton_secure_wipe(digest, sizeof(digest));
    return valid;
}

bool ton_native_is_bip39_valid_mnemonic(const char *mnemonic) {
    if (!mnemonic) return false;
    uint16_t indexes[TON_NATIVE_WORDS];
    size_t count = 0;
    const char *p = mnemonic;
    while (*p) {
        while (*p == ' ') p++;
        if (!*p) break;
        char word[16];
        size_t len = 0;
        while (*p && *p != ' ' && len + 1 < sizeof(word)) word[len++] = *p++;
        word[len] = '\0';
        if (count >= TON_NATIVE_WORDS) return false;
        if (!ton_native_word_index(word, &indexes[count])) return false;
        count++;
    }
    if (count != TON_NATIVE_WORDS) return false;
    return ton_native_is_bip39_valid_indexes(indexes);
}

bool ton_native_indexes_acceptable(const uint16_t indexes[TON_NATIVE_WORDS]) {
    if (!indexes) return false;
    if (ton_native_is_bip39_valid_indexes(indexes)) return false;
    char mnemonic[TON_MNEMONIC_MAX_LEN];
    if (!ton_native_indexes_to_mnemonic(indexes, mnemonic, sizeof(mnemonic))) {
        ton_secure_wipe(mnemonic, sizeof(mnemonic));
        return false;
    }
    const bool valid = ton_native_is_ton_valid_mnemonic(mnemonic);
    ton_secure_wipe(mnemonic, sizeof(mnemonic));
    return valid;
}

bool ton_native_derive_begin(const char *mnemonic, TonNativeDeriveCtx *ctx,
                             uint8_t seed_out[64]) {
    if (!mnemonic || !ctx || !seed_out) return false;
    mnemonic_entropy(mnemonic, ctx->entropy);
    return ton_pbkdf2_init(&ctx->pbkdf2, ctx->entropy, 64,
                           (const uint8_t *)"TON default seed", 16,
                           TON_NATIVE_PBKDF2_ITERATIONS, true, seed_out, 64);
}

bool ton_native_derive_step(TonNativeDeriveCtx *ctx, uint32_t max_iters) {
    if (!ctx) return false;
    return ton_pbkdf2_step(&ctx->pbkdf2, max_iters);
}

uint32_t ton_native_derive_progress_permille(const TonNativeDeriveCtx *ctx) {
    if (!ctx || ctx->pbkdf2.total_blocks == 0 || ctx->pbkdf2.iterations == 0)
        return 0;
    const uint64_t done_iters =
        (uint64_t)(ctx->pbkdf2.block_index - 1) * ctx->pbkdf2.iterations +
        ctx->pbkdf2.iter;
    const uint64_t total_iters =
        (uint64_t)ctx->pbkdf2.total_blocks * ctx->pbkdf2.iterations;
    return (uint32_t)(done_iters * 1000 / total_iters);
}

void ton_native_derive_finish(TonNativeDeriveCtx *ctx, uint8_t seed_out[64],
                              uint8_t out_priv[32]) {
    if (ctx && seed_out && out_priv) memcpy(out_priv, seed_out, 32);
    ton_native_derive_abort(ctx, seed_out);
}

void ton_native_derive_abort(TonNativeDeriveCtx *ctx, uint8_t seed_out[64]) {
    if (ctx) {
        ton_pbkdf2_wipe(&ctx->pbkdf2);
        ton_secure_wipe(ctx->entropy, sizeof(ctx->entropy));
    }
    if (seed_out) ton_secure_wipe(seed_out, 64);
}

bool ton_native_mnemonic_to_privkey(const char *mnemonic, uint8_t out_priv[32]) {
    if (!mnemonic || !out_priv) return false;
    TonNativeDeriveCtx ctx;
    uint8_t seed[64];
    if (!ton_native_derive_begin(mnemonic, &ctx, seed)) return false;
    const bool ok = ton_native_derive_step(&ctx, 0xFFFFFFFFu);
    if (ok) {
        ton_native_derive_finish(&ctx, seed, out_priv);
    } else {
        ton_native_derive_abort(&ctx, seed);
    }
    return ok;
}
