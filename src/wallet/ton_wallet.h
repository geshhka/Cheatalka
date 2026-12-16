#pragma once

// Wallet storage in NVS namespace "wallet" (via Preferences).
// Stored: format version, KDF salt + iterations, AEAD blob of the
// 32-byte private key (nonce||cipher||mac), public key, address hash,
// workchain, friendly address, PIN failure counter. The mnemonic is
// NEVER stored. The PIN itself is never stored; it only derives the
// AEAD key via PBKDF2-HMAC-SHA256 (the AEAD tag verifies the PIN).
//
// Offline flash-dump brute force is bounded only by PIN entropy
// (36^6 ~= 2.2e9) times the KDF cost - a usability compromise, not
// secure-element protection. The failure counter/delay protects only
// against online guessing on the device (it also lives in flash).

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define TON_PIN_LENGTH 6
#define TON_PIN_CHARSET "0123456789abcdefghijklmnopqrstuvwxyz"  // 36 symbols
#define TON_PIN_SALT_LEN 16
#define TON_PIN_PBKDF2_ITERATIONS 14000u  // ~1.5 s on ESP32-C3 (60000 measured 6443 ms)
#define TON_WALLET_FORMAT_VERSION 1u
#define TON_WALLET_BLOB_LEN (24 + 32 + 16)  // nonce || cipher || mac (XChaCha20-Poly1305)

#ifndef TON_WALLET_PIN_WIPE_AFTER
#define TON_WALLET_PIN_WIPE_AFTER 0u  // 0 = disabled (default)
#endif

typedef struct {
    bool exists;
    uint8_t pubkey[32];
    uint8_t addr_hash[32];
    int32_t workchain;
    char address[49];  // friendly, non-bounceable, mainnet format
} TonWalletPublic;

bool ton_wallet_pin_valid(const char *pin);
uint32_t ton_wallet_lock_delay_ms(uint32_t fails);

// Namespace-parameterised core (self-test uses a throwaway namespace).
bool ton_wallet_exists_ns(const char *ns);
bool ton_wallet_create_ns(const char *ns, const char *pin,
                          const uint8_t priv[32], int32_t workchain);
bool ton_wallet_unlock_ns(const char *ns, const char *pin,
                          uint8_t out_priv[32]);
bool ton_wallet_load_public_ns(const char *ns, TonWalletPublic *out);
void ton_wallet_wipe_ns(const char *ns);
uint32_t ton_wallet_fail_count_ns(const char *ns);
uint32_t ton_wallet_lock_remaining_ms_ns(const char *ns);

// Default namespace "wallet".
bool ton_wallet_exists(void);
bool ton_wallet_create(const char *pin, const uint8_t priv[32],
                       int32_t workchain);
bool ton_wallet_unlock(const char *pin, uint8_t out_priv[32]);
bool ton_wallet_load_public(TonWalletPublic *out);
void ton_wallet_wipe_all(void);
uint32_t ton_wallet_fail_count(void);
uint32_t ton_wallet_lock_remaining_ms(void);

#ifdef __cplusplus
}
#endif
