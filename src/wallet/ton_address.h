#pragma once

// Wallet V4 R2 / V5 R1 address derivation and friendly format.
// Code cell hashes verified against @ton/ton.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef TON_WALLET_VERSION
#define TON_WALLET_VERSION 5  // default: V5 R1 (V4 R2 only via -DTON_WALLET_VERSION=4)
#endif
#ifndef TON_WALLET_TESTNET
#define TON_WALLET_TESTNET 0
#endif
#define TON_NETWORK_GLOBAL_ID (TON_WALLET_TESTNET ? -3 : -239)

#define TON_ADDRESS_HASH_LEN 32
#define TON_ADDRESS_FRIENDLY_LEN 48  // chars, excluding NUL

extern const uint8_t kTonWalletV4R2CodeHash[TON_ADDRESS_HASH_LEN];
extern const uint8_t kTonWalletV5R1CodeHash[TON_ADDRESS_HASH_LEN];

// V4 R2: wallet_id = 698983191 + workchain (workchain 0 or -1 only).
bool ton_wallet_v4r2_wallet_id(int32_t workchain, uint32_t *out_wallet_id);

// Address hash (state-init cell hash) for Wallet V4 R2, workchain 0/-1.
bool ton_wallet_v4r2_address_hash(const uint8_t public_key[32],
                                  int32_t workchain,
                                  uint8_t out_hash[TON_ADDRESS_HASH_LEN]);

// V5 R1: wallet_id = networkGlobalId ^ contextInt32.
// contextInt32 = (isClientContext << 31) | ((workchain & 0xFF) << 23) |
//                ((walletVersion & 0xFF) << 15) | (subwalletNumber & 0x7FFF)
// networkGlobalId: -239 (mainnet), -3 (testnet)
// walletVersion: 0 for v5r1
bool ton_wallet_v5r1_wallet_id(int32_t workchain, int32_t subwallet,
                               int32_t networkGlobalId, uint32_t *out_wallet_id);

// Address hash (state-init cell hash) for Wallet V5 R1, workchain 0/-1.
// subwallet: 0..32767, networkGlobalId: -239 (mainnet) or -3 (testnet).
bool ton_wallet_v5r1_address_hash(const uint8_t public_key[32],
                                  int32_t workchain, int32_t subwallet,
                                  int32_t networkGlobalId,
                                  uint8_t out_hash[TON_ADDRESS_HASH_LEN]);

// Friendly address: base64url(tag || workchain || hash || crc16), 48 chars.
bool ton_address_to_friendly(const uint8_t hash[TON_ADDRESS_HASH_LEN],
                             int32_t workchain, bool bounceable, bool testnet,
                             char out[TON_ADDRESS_FRIENDLY_LEN + 1]);

#ifdef __cplusplus
}
#endif
