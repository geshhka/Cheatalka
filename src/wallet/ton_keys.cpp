#include "ton_keys.h"

#if defined(ARDUINO_ARCH_ESP32)
#include <Arduino.h>  // yield() for long PBKDF2 loops
#endif
#include <string.h>

#include "vendor/monocypher.h"
#include "vendor/monocypher-ed25519.h"
#include <mbedtls/md.h>

const uint32_t kTonDerivationPath[TON_DERIVATION_PATH_LEN] = {
    44u | TON_HARDENED_BIT,
    607u | TON_HARDENED_BIT,
    0u | TON_HARDENED_BIT,
    0u | TON_HARDENED_BIT,
    0u | TON_HARDENED_BIT,
};

void ton_secure_wipe(void *ptr, size_t len) {
    if (!ptr) return;
    volatile uint8_t *p = (volatile uint8_t *)ptr;
    for (size_t i = 0; i < len; i++) p[i] = 0;
    __asm__ volatile("" ::: "memory");
}

bool ton_sha256(const uint8_t *data, size_t len, uint8_t out[32]) {
    if (!out || (!data && len > 0)) return false;
    const mbedtls_md_info_t *info =
        mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    if (!info) return false;
    return mbedtls_md(info, data, len, out) == 0;
}

// ---------------------------------------------------------------- PBKDF2

static void hmac_sha512_digest(const uint8_t *key, size_t key_len,
                               const uint8_t *msg, size_t msg_len,
                               uint8_t *out) {
    crypto_sha512_hmac(out, key, key_len, msg, msg_len);
}

static bool hmac_sha256_digest(const uint8_t *key, size_t key_len,
                               const uint8_t *msg, size_t msg_len,
                               uint8_t *out) {
    const mbedtls_md_info_t *info =
        mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    if (!info) return false;
    return mbedtls_md_hmac(info, key, key_len, msg, msg_len, out) == 0;
}

static bool pbkdf2_hmac_once(TonPbkdf2Ctx *ctx, const uint8_t *msg,
                             size_t msg_len) {
    if (ctx->use_sha512) {
        hmac_sha512_digest(ctx->password, ctx->password_len, msg, msg_len,
                           ctx->u);
        return true;
    }
    return hmac_sha256_digest(ctx->password, ctx->password_len, msg, msg_len,
                              ctx->u);
}

bool ton_pbkdf2_init(TonPbkdf2Ctx *ctx, const uint8_t *password,
                     size_t password_len, const uint8_t *salt,
                     size_t salt_len, uint32_t iterations, bool use_sha512,
                     uint8_t *out, size_t out_len) {
    if (!ctx || !password || !salt || !out || iterations == 0 || out_len == 0)
        return false;
    if (salt_len + 4 > sizeof(ctx->block_input)) return false;
    memset(ctx, 0, sizeof(*ctx));
    ctx->use_sha512 = use_sha512;
    ctx->hash_len = use_sha512 ? 64 : 32;
    if (out_len > 0xFFFFFFFFu / ctx->hash_len) return false;
    ctx->password = password;
    ctx->password_len = password_len;
    ctx->iterations = iterations;
    ctx->iter = 0;
    ctx->block_index = 1;
    ctx->total_blocks =
        (uint32_t)((out_len + ctx->hash_len - 1) / ctx->hash_len);
    ctx->out = out;
    ctx->out_len = out_len;
    memcpy(ctx->block_input, salt, salt_len);
    ctx->block_input_len = salt_len;
    return true;
}

bool ton_pbkdf2_step(TonPbkdf2Ctx *ctx, uint32_t max_iters) {
    if (!ctx || ctx->failed) return false;
    uint32_t budget = max_iters;
    while (ctx->done < ctx->out_len) {
        if (budget == 0) return false;
        if (!ctx->block_started) {
            ctx->block_input[ctx->block_input_len + 0] =
                (uint8_t)(ctx->block_index >> 24);
            ctx->block_input[ctx->block_input_len + 1] =
                (uint8_t)(ctx->block_index >> 16);
            ctx->block_input[ctx->block_input_len + 2] =
                (uint8_t)(ctx->block_index >> 8);
            ctx->block_input[ctx->block_input_len + 3] =
                (uint8_t)(ctx->block_index);
            if (!pbkdf2_hmac_once(ctx, ctx->block_input,
                                  ctx->block_input_len + 4)) {
                ctx->failed = true;
                return false;
            }
            memcpy(ctx->t, ctx->u, ctx->hash_len);
            ctx->iter = 1;
            ctx->block_started = true;
            if (budget != 0xFFFFFFFFu) budget--;
#if defined(ARDUINO_ARCH_ESP32)
            if ((ctx->iter & 0x3FFu) == 0) yield();
#endif
        } else {
            if (!pbkdf2_hmac_once(ctx, ctx->u, ctx->hash_len)) {
                ctx->failed = true;
                return false;
            }
            for (size_t j = 0; j < ctx->hash_len; j++) ctx->t[j] ^= ctx->u[j];
            ctx->iter++;
            if (budget != 0xFFFFFFFFu) budget--;
#if defined(ARDUINO_ARCH_ESP32)
            if ((ctx->iter & 0x3FFu) == 0) yield();
#endif
        }
        if (ctx->iter >= ctx->iterations) {
            const size_t remaining = ctx->out_len - ctx->done;
            const size_t chunk =
                remaining < ctx->hash_len ? remaining : ctx->hash_len;
            memcpy(ctx->out + ctx->done, ctx->t, chunk);
            ctx->done += chunk;
            ctx->block_index++;
            ctx->iter = 0;
            ctx->block_started = false;
        }
    }
    ton_pbkdf2_wipe(ctx);
    return true;
}

void ton_pbkdf2_wipe(TonPbkdf2Ctx *ctx) {
    if (!ctx) return;
    ton_secure_wipe(ctx->u, sizeof(ctx->u));
    ton_secure_wipe(ctx->t, sizeof(ctx->t));
    ton_secure_wipe(ctx->block_input, sizeof(ctx->block_input));
}

static bool pbkdf2_core(const uint8_t *password, size_t password_len,
                        const uint8_t *salt, size_t salt_len,
                        uint32_t iterations, bool use_sha512,
                        uint8_t *out, size_t out_len) {
    TonPbkdf2Ctx ctx;
    if (!ton_pbkdf2_init(&ctx, password, password_len, salt, salt_len,
                         iterations, use_sha512, out, out_len))
        return false;
    const bool ok = ton_pbkdf2_step(&ctx, 0xFFFFFFFFu);
    ton_pbkdf2_wipe(&ctx);
    return ok;
}

bool ton_pbkdf2_hmac_sha512(const uint8_t *password, size_t password_len,
                            const uint8_t *salt, size_t salt_len,
                            uint32_t iterations,
                            uint8_t *out, size_t out_len) {
    return pbkdf2_core(password, password_len, salt, salt_len, iterations,
                       true, out, out_len);
}

bool ton_pbkdf2_hmac_sha256(const uint8_t *password, size_t password_len,
                            const uint8_t *salt, size_t salt_len,
                            uint32_t iterations,
                            uint8_t *out, size_t out_len) {
    return pbkdf2_core(password, password_len, salt, salt_len, iterations,
                       false, out, out_len);
}

// ------------------------------------------------------------------ BIP39

static const char kBip39Words[] =
#include "bip39_wordlist.inc"
    ;

bool ton_bip39_word_by_index(uint16_t index, char *out, size_t out_size) {
    if (!out || out_size == 0 || index >= 2048) return false;
    size_t word_idx = 0;
    size_t pos = 0;
    while (kBip39Words[pos] != '\0') {
        if (word_idx == index) {
            size_t w = 0;
            while (kBip39Words[pos + w] != '\n' &&
                   kBip39Words[pos + w] != '\0') {
                if (w + 1 >= out_size) return false;
                out[w] = kBip39Words[pos + w];
                w++;
            }
            out[w] = '\0';
            return true;
        }
        if (kBip39Words[pos] == '\n') word_idx++;
        pos++;
    }
    return false;
}

// Read `count` bits (big-endian order) starting at bit offset `bit_pos`.
// BIP39 / SLIP-0010 are self-test core only: the user wallet uses the
// TON-native mnemonic scheme (ton_native). Gated out of production builds.
#if defined(TON_WALLET_SELFTEST_RUN) && TON_WALLET_SELFTEST_RUN

static uint32_t read_bits(const uint8_t *buf, size_t bit_pos, size_t count) {
    uint32_t v = 0;
    for (size_t i = 0; i < count; i++) {
        size_t abs_bit = bit_pos + i;
        v = (v << 1) | (uint32_t)((buf[abs_bit >> 3] >> (7 - (abs_bit & 7))) & 1u);
    }
    return v;
}

bool ton_bip39_entropy_to_mnemonic(const uint8_t *entropy, size_t entropy_len,
                                   char *out, size_t out_size) {
    if (!entropy || !out || out_size == 0) return false;
    if (entropy_len < 16 || entropy_len > 32 || (entropy_len % 4) != 0)
        return false;

    const size_t ent_bits = entropy_len * 8;
    const size_t checksum_bits = ent_bits / 32;
    const size_t word_count = (ent_bits + checksum_bits) / 11;

    uint8_t digest[32];
    uint8_t bits[36];
    memset(bits, 0, sizeof(bits));
    memcpy(bits, entropy, entropy_len);
    if (!ton_sha256(entropy, entropy_len, digest)) return false;
    // Append checksum bits right after the entropy bits.
    size_t total_bits = ent_bits + checksum_bits;
    for (size_t i = 0; i < checksum_bits; i++) {
        size_t abs_bit = ent_bits + i;
        uint32_t b = (digest[i >> 3] >> (7 - (i & 7))) & 1u;
        if (b) bits[abs_bit >> 3] |= (uint8_t)(1u << (7 - (abs_bit & 7)));
    }
    ton_secure_wipe(digest, sizeof(digest));

    size_t used = 0;
    for (size_t w = 0; w < word_count; w++) {
        uint16_t idx = (uint16_t)read_bits(bits, w * 11, 11);
        char word[16];
        if (!ton_bip39_word_by_index(idx, word, sizeof(word))) {
            ton_secure_wipe(bits, sizeof(bits));
            return false;
        }
        size_t wlen = strlen(word);
        size_t need = (w > 0 ? 1 : 0) + wlen;
        if (used + need + 1 > out_size) {
            ton_secure_wipe(bits, sizeof(bits));
            return false;
        }
        if (w > 0) out[used++] = ' ';
        memcpy(out + used, word, wlen);
        used += wlen;
    }
    out[used] = '\0';
    (void)total_bits;
    ton_secure_wipe(bits, sizeof(bits));
    return true;
}

bool ton_bip39_mnemonic_to_seed(const char *mnemonic, const char *passphrase,
                                uint8_t out_seed[TON_BIP39_SEED_LEN]) {
    if (!mnemonic || !out_seed) return false;
    const size_t pass_len = passphrase ? strlen(passphrase) : 0;
    if (pass_len > 128) return false;

    char salt[8 + 128];
    memcpy(salt, "mnemonic", 8);
    if (pass_len > 0) memcpy(salt + 8, passphrase, pass_len);

    bool ok = ton_pbkdf2_hmac_sha512((const uint8_t *)mnemonic,
                                     strlen(mnemonic),
                                     (const uint8_t *)salt, 8 + pass_len,
                                     2048, out_seed, TON_BIP39_SEED_LEN);
    ton_secure_wipe(salt, sizeof(salt));
    return ok;
}

// --------------------------------------------------------------- SLIP-0010

bool ton_slip10_derive(const uint8_t *seed, size_t seed_len,
                       const uint32_t *path, size_t path_len,
                       uint8_t out_priv[TON_PRIVKEY_LEN],
                       uint8_t out_chain[TON_CHAINCODE_LEN]) {
    if (!seed || seed_len == 0 || !out_priv || !out_chain) return false;
    if (path_len > 0 && !path) return false;

    uint8_t priv[TON_PRIVKEY_LEN];
    uint8_t chain[TON_CHAINCODE_LEN];
    uint8_t data[1 + TON_PRIVKEY_LEN + 4];
    uint8_t io[64];

    crypto_sha512_hmac(io, (const uint8_t *)"ed25519 seed", 12, seed, seed_len);
    memcpy(priv, io, TON_PRIVKEY_LEN);
    memcpy(chain, io + TON_PRIVKEY_LEN, TON_CHAINCODE_LEN);
    ton_secure_wipe(io, sizeof(io));

    for (size_t i = 0; i < path_len; i++) {
        if ((path[i] & TON_HARDENED_BIT) == 0) {
            ton_secure_wipe(priv, sizeof(priv));
            ton_secure_wipe(chain, sizeof(chain));
            ton_secure_wipe(data, sizeof(data));
            return false;  // Ed25519 SLIP-0010: hardened only
        }
        data[0] = 0x00;
        memcpy(data + 1, priv, TON_PRIVKEY_LEN);
        uint32_t idx = path[i];
        data[33] = (uint8_t)(idx >> 24);
        data[34] = (uint8_t)(idx >> 16);
        data[35] = (uint8_t)(idx >> 8);
        data[36] = (uint8_t)(idx);
        crypto_sha512_hmac(io, chain, TON_CHAINCODE_LEN, data,
                           sizeof(data));
        memcpy(priv, io, TON_PRIVKEY_LEN);
        memcpy(chain, io + TON_PRIVKEY_LEN, TON_CHAINCODE_LEN);
        ton_secure_wipe(io, sizeof(io));
    }

    memcpy(out_priv, priv, TON_PRIVKEY_LEN);
    memcpy(out_chain, chain, TON_CHAINCODE_LEN);
    ton_secure_wipe(priv, sizeof(priv));
    ton_secure_wipe(chain, sizeof(chain));
    ton_secure_wipe(data, sizeof(data));
    return true;
}

bool ton_derive_ton_privkey(const uint8_t bip39_seed[TON_BIP39_SEED_LEN],
                            uint8_t out_priv[TON_PRIVKEY_LEN]) {
    uint8_t chain[TON_CHAINCODE_LEN];
    if (!bip39_seed || !out_priv) return false;
    bool ok = ton_slip10_derive(bip39_seed, TON_BIP39_SEED_LEN,
                                kTonDerivationPath,
                                TON_DERIVATION_PATH_LEN, out_priv, chain);
    ton_secure_wipe(chain, sizeof(chain));
    return ok;
}

#endif  // TON_WALLET_SELFTEST_RUN (BIP39 / SLIP-0010 selftest core)

// ---------------------------------------------------------------- Ed25519

bool ton_ed25519_pubkey(const uint8_t priv_seed[TON_PRIVKEY_LEN],
                        uint8_t out_pub[TON_PUBKEY_LEN]) {
    if (!priv_seed || !out_pub) return false;
    uint8_t secret[64];
    uint8_t seed_copy[TON_PRIVKEY_LEN];
    memcpy(seed_copy, priv_seed, TON_PRIVKEY_LEN);
    // NOTE: crypto_ed25519_key_pair wipes its seed argument; never pass the
    // caller's buffer directly.
    crypto_ed25519_key_pair(secret, out_pub, seed_copy);
    ton_secure_wipe(seed_copy, sizeof(seed_copy));
    ton_secure_wipe(secret, sizeof(secret));
    return true;
}

bool ton_ed25519_sign(const uint8_t priv_seed[TON_PRIVKEY_LEN],
                      const uint8_t *message, size_t message_len,
                      uint8_t out_sig[TON_SIGNATURE_LEN]) {
    if (!priv_seed || !out_sig || (!message && message_len > 0)) return false;
    uint8_t secret[64];
    uint8_t pub[TON_PUBKEY_LEN];
    uint8_t seed_copy[TON_PRIVKEY_LEN];
    memcpy(seed_copy, priv_seed, TON_PRIVKEY_LEN);
    crypto_ed25519_key_pair(secret, pub, seed_copy);
    ton_secure_wipe(seed_copy, sizeof(seed_copy));
    ton_secure_wipe(pub, sizeof(pub));
    crypto_ed25519_sign(out_sig, secret, message, message_len);
    ton_secure_wipe(secret, sizeof(secret));
    return true;
}
