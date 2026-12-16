#pragma once

// TON wallet key core: BIP39, SLIP-0010 (Ed25519), Ed25519, PBKDF2.
// Pure C logic (no Arduino/UI/storage dependency) so it can be self-tested
// with published vectors. Ed25519 and HMAC-SHA512 come from the vendored
// Monocypher (wallet/vendor, v4.0.3); SHA-256/HMAC-SHA256 from mbedTLS.

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define TON_ENTROPY_LEN        32    // 256-bit entropy -> 24 words
#define TON_BIP39_SEED_LEN     64
#define TON_MNEMONIC_MAX_LEN   256   // 24 words * 8 chars + 23 spaces = 215
#define TON_PRIVKEY_LEN        32
#define TON_PUBKEY_LEN         32
#define TON_CHAINCODE_LEN      32
#define TON_SIGNATURE_LEN      64
#define TON_DERIVATION_PATH_LEN 5
#define TON_HARDENED_BIT       0x80000000u

// User-specified derivation path for this device: m/44'/607'/0'/0'/0'
// NOTE: TON's TEP-0003/documents the 3-level path m/44'/607'/0'; the
// 5-level path above is NOT confirmed by a first-party TON source as
// app-compatible. Re-confirm before address derivation is integrated.
extern const uint32_t kTonDerivationPath[TON_DERIVATION_PATH_LEN];

// Overwrite memory with a volatile loop (not optimised away).
void ton_secure_wipe(void *ptr, size_t len);

// SHA-256(data) -> out[32]. Returns false on library error.
bool ton_sha256(const uint8_t *data, size_t len, uint8_t out[32]);

// PBKDF2 (RFC 2898) over HMAC-SHA512 / HMAC-SHA256. Returns false on bad args.
bool ton_pbkdf2_hmac_sha512(const uint8_t *password, size_t password_len,
                            const uint8_t *salt, size_t salt_len,
                            uint32_t iterations,
                            uint8_t *out, size_t out_len);
bool ton_pbkdf2_hmac_sha256(const uint8_t *password, size_t password_len,
                            const uint8_t *salt, size_t salt_len,
                            uint32_t iterations,
                            uint8_t *out, size_t out_len);

// Resumable PBKDF2 for long derivations (shares the one-shot engine).
// The caller keeps `password` and `out` alive until finished. Progress
// for UI: ((block_index-1)*iterations + iter) / (total_blocks*iterations).
typedef struct {
    bool use_sha512;
    size_t hash_len;
    const uint8_t *password;
    size_t password_len;
    uint8_t block_input[260];  // salt (<=256) + block counter
    size_t block_input_len;
    uint32_t iterations;
    uint32_t iter;        // current block iteration (1-based after U1)
    uint32_t block_index; // 1-based
    uint32_t total_blocks;
    size_t done;
    uint8_t *out;
    size_t out_len;
    uint8_t u[64];
    uint8_t t[64];
    bool block_started;
    bool failed;
} TonPbkdf2Ctx;

bool ton_pbkdf2_init(TonPbkdf2Ctx *ctx, const uint8_t *password,
                     size_t password_len, const uint8_t *salt,
                     size_t salt_len, uint32_t iterations,
                     bool use_sha512, uint8_t *out, size_t out_len);
// Run at most max_iters HMAC iterations; returns true when finished.
bool ton_pbkdf2_step(TonPbkdf2Ctx *ctx, uint32_t max_iters);
void ton_pbkdf2_wipe(TonPbkdf2Ctx *ctx);

// BIP39 / SLIP-0010 are self-test core only (user wallet = TON-native).
#if defined(TON_WALLET_SELFTEST_RUN) && TON_WALLET_SELFTEST_RUN
// BIP39: entropy (16..32 bytes, multiple of 4) -> mnemonic sentence.
// `out` must hold at least TON_MNEMONIC_MAX_LEN bytes for 32-byte entropy.
bool ton_bip39_entropy_to_mnemonic(const uint8_t *entropy, size_t entropy_len,
                                   char *out, size_t out_size);
#endif

// Word `index` (0..2047) of the word list, NUL-terminated (TON-native uses it).
bool ton_bip39_word_by_index(uint16_t index, char *out, size_t out_size);

#if defined(TON_WALLET_SELFTEST_RUN) && TON_WALLET_SELFTEST_RUN
// BIP39 seed: PBKDF2-HMAC-SHA512(mnemonic, "mnemonic" + passphrase, 2048).
// Passphrase may be NULL/"" for the empty passphrase.
bool ton_bip39_mnemonic_to_seed(const char *mnemonic, const char *passphrase,
                                uint8_t out_seed[TON_BIP39_SEED_LEN]);

// SLIP-0010 for Ed25519. Every path element MUST have the hardened bit set;
// non-hardened elements are rejected. path_len == 0 yields the master key.
bool ton_slip10_derive(const uint8_t *seed, size_t seed_len,
                       const uint32_t *path, size_t path_len,
                       uint8_t out_priv[TON_PRIVKEY_LEN],
                       uint8_t out_chain[TON_CHAINCODE_LEN]);

// SLIP-0010 derivation along kTonDerivationPath (see note above).
bool ton_derive_ton_privkey(const uint8_t bip39_seed[TON_BIP39_SEED_LEN],
                            uint8_t out_priv[TON_PRIVKEY_LEN]);
#endif

// Ed25519 from a 32-byte SLIP-0010 private key (seed).
bool ton_ed25519_pubkey(const uint8_t priv_seed[TON_PRIVKEY_LEN],
                        uint8_t out_pub[TON_PUBKEY_LEN]);
bool ton_ed25519_sign(const uint8_t priv_seed[TON_PRIVKEY_LEN],
                      const uint8_t *message, size_t message_len,
                      uint8_t out_sig[TON_SIGNATURE_LEN]);

#ifdef __cplusplus
}
#endif
