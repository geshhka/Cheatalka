#include "ton_address.h"

#include <string.h>

#include "ton_cell.h"
#include "ton_keys.h"

// SHA-256 of the Wallet V4 R2 code cell (ton-core WalletContractV4 code).
const uint8_t kTonWalletV4R2CodeHash[TON_ADDRESS_HASH_LEN] = {
    0xfe, 0xb5, 0xff, 0x68, 0x20, 0xe2, 0xff, 0x0d,
    0x94, 0x83, 0xe7, 0xe0, 0xd6, 0x2c, 0x81, 0x7d,
    0x84, 0x67, 0x89, 0xfb, 0x4a, 0xe5, 0x80, 0xc8,
    0x78, 0x86, 0x6d, 0x95, 0x9d, 0xab, 0xd5, 0xc0,
};

// SHA-256 of the Wallet V5 R1 code cell (ton-core WalletContractV5R1 code).
const uint8_t kTonWalletV5R1CodeHash[TON_ADDRESS_HASH_LEN] = {
    0x20, 0x83, 0x4b, 0x7b, 0x72, 0xb1, 0x12, 0x14,
    0x7e, 0x1b, 0x2f, 0xb4, 0x57, 0xb8, 0x4e, 0x74,
    0xd1, 0xa3, 0x0f, 0x04, 0xf7, 0x37, 0xd4, 0xf6,
    0x2a, 0x66, 0x8e, 0x95, 0x52, 0xd2, 0xb7, 0x2f,
};

static bool valid_workchain(int32_t workchain) {
    return workchain == 0 || workchain == -1;
}

bool ton_wallet_v4r2_wallet_id(int32_t workchain, uint32_t *out_wallet_id) {
    if (!out_wallet_id || !valid_workchain(workchain)) return false;
    *out_wallet_id = (uint32_t)(698983191 + workchain);
    return true;
}

// V5 R1: wallet_id = networkGlobalId ^ contextInt32
// contextInt32 = (isClientContext << 31) | ((workchain & 0xFF) << 23) |
//                ((walletVersion & 0xFF) << 15) | (subwallet & 0x7FFF)
// networkGlobalId: -239 (mainnet), -3 (testnet)
// walletVersion: 0 for v5r1
bool ton_wallet_v5r1_wallet_id(int32_t workchain, int32_t subwallet,
                               int32_t networkGlobalId, uint32_t *out_wallet_id) {
    if (!out_wallet_id || !valid_workchain(workchain)) return false;
    if (subwallet < 0 || subwallet > 0x7FFF) return false;

    // Build contextInt32: isClientContext=1, walletVersion=0 (v5r1)
    uint32_t context = (1u << 31) |
                       ((uint32_t)(workchain & 0xFF) << 23) |
                       ((uint32_t)(0) << 15) |
                       ((uint32_t)subwallet & 0x7FFFu);

    *out_wallet_id = (uint32_t)networkGlobalId ^ context;
    return true;
}

bool ton_wallet_v4r2_address_hash(const uint8_t public_key[32],
                                  int32_t workchain,
                                  uint8_t out_hash[TON_ADDRESS_HASH_LEN]) {
    if (!public_key || !out_hash || !valid_workchain(workchain)) return false;
    uint32_t wallet_id = 0;
    if (!ton_wallet_v4r2_wallet_id(workchain, &wallet_id)) return false;

    // Data cell: seqno u32 || wallet_id u32 || public_key || plugins bit(0).
    uint8_t data_bits[41];
    memset(data_bits, 0, sizeof(data_bits));
    data_bits[4] = (uint8_t)(wallet_id >> 24);
    data_bits[5] = (uint8_t)(wallet_id >> 16);
    data_bits[6] = (uint8_t)(wallet_id >> 8);
    data_bits[7] = (uint8_t)(wallet_id);
    memcpy(data_bits + 8, public_key, 32);
    // Byte 40 bit 320 (plugins dict = none) stays 0. Bit length = 321.

    uint8_t data_hash[TON_CELL_HASH_LEN];
    bool ok = ton_cell_repr_hash(data_bits, 321, nullptr, nullptr, 0, data_hash);
    ton_secure_wipe(data_bits, sizeof(data_bits));
    if (!ok) return false;

    // State-init cell: bits 0,0,1,1,0 (no split depth, no special,
    // code present, data present, libraries empty), refs = [code, data].
    uint8_t refs[2][TON_CELL_HASH_LEN];
    memcpy(refs[0], kTonWalletV4R2CodeHash, TON_CELL_HASH_LEN);
    memcpy(refs[1], data_hash, TON_CELL_HASH_LEN);
    const uint8_t stateinit_byte = 0x30;  // 00110 << 3
    // Ref depths: V4 R2 code cell depth 7 (verified via @ton/core
    // code.depth()), data cell has no refs so depth 0.
    const uint16_t ref_depths[2] = {7, 0};
    ok = ton_cell_repr_hash(&stateinit_byte, 5, refs, ref_depths, 2, out_hash);
    ton_secure_wipe(data_hash, sizeof(data_hash));
    ton_secure_wipe(refs, sizeof(refs));
    return ok;
}

// V5 R1 address hash: state-init cell hash for Wallet V5 R1.
// Data cell layout: auth_allowed(1) | seqno(32) | wallet_id(32) | pubkey(256) | plugins_bit(1) = 322 bits.
// State-init: code ref + data ref.
bool ton_wallet_v5r1_address_hash(const uint8_t public_key[32],
                                  int32_t workchain, int32_t subwallet,
                                  int32_t networkGlobalId,
                                  uint8_t out_hash[TON_ADDRESS_HASH_LEN]) {
    if (!public_key || !out_hash || !valid_workchain(workchain)) return false;
    if (subwallet < 0 || subwallet > 0x7FFF) return false;

    uint32_t wallet_id = 0;
    if (!ton_wallet_v5r1_wallet_id(workchain, subwallet, networkGlobalId, &wallet_id)) {
        return false;
    }

    // Data cell: auth_allowed(1) | seqno(32) | wallet_id(32) | pubkey(256) | plugins_bit(1) = 322 bits.
    // Bits layout:
    //   bit 0: auth_allowed = 1
    //   bits 1-32: seqno = 0 (32 bits)
    //   bits 33-64: wallet_id (32 bits, big-endian)
    //   bits 65-320: public_key (256 bits)
    //   bit 321: plugins dict empty = 0
    // Total: 322 bits
    uint8_t data_bits[41];  // 322 bits = 40.25 bytes -> 41 bytes
    memset(data_bits, 0, sizeof(data_bits));

    // Bit 0: auth_allowed = 1 (the leading bit shifts every following
    // field by one, so wallet_id/public_key are NOT byte-aligned --
    // pack them bit by bit).
    data_bits[0] = 0x80;  // bit 7 of byte 0 (MSB first)

    // Bits 1-32: seqno = 0 (already zero)

    // Bits 33-64: wallet_id (32 bits, big-endian)
    for (int i = 0; i < 32; i++) {
        if ((wallet_id >> (31 - i)) & 1u) {
            const size_t bp = 33 + (size_t)i;
            data_bits[bp >> 3] |= (uint8_t)(1u << (7 - (bp & 7)));
        }
    }

    // Bits 65-320: public_key (256 bits)
    for (int i = 0; i < 256; i++) {
        const uint32_t b =
            (public_key[i >> 3] >> (7 - (i & 7))) & 1u;
        if (b) {
            const size_t bp = 65 + (size_t)i;
            data_bits[bp >> 3] |= (uint8_t)(1u << (7 - (bp & 7)));
        }
    }

    // Bit 321: plugins bit = 0 (already zero in data_bits[40])

    uint8_t data_hash[TON_CELL_HASH_LEN];
    bool ok = ton_cell_repr_hash(data_bits, 322, nullptr, nullptr, 0, data_hash);
    ton_secure_wipe(data_bits, sizeof(data_bits));
    if (!ok) return false;

    // State-init cell: bits 0,0,1,1,0 (no split depth, no special,
    // code present, data present, libraries empty), refs = [code, data].
    uint8_t refs[2][TON_CELL_HASH_LEN];
    memcpy(refs[0], kTonWalletV5R1CodeHash, TON_CELL_HASH_LEN);
    memcpy(refs[1], data_hash, TON_CELL_HASH_LEN);
    const uint8_t stateinit_byte = 0x30;  // 00110 << 3

    // Ref depths: V5 R1 code cell depth 6 (from @ton/core), data cell has no refs so depth 0.
    const uint16_t ref_depths[2] = {6, 0};
    ok = ton_cell_repr_hash(&stateinit_byte, 5, refs, ref_depths, 2, out_hash);
    ton_secure_wipe(data_hash, sizeof(data_hash));
    ton_secure_wipe(refs, sizeof(refs));
    return ok;
}

static uint16_t crc16_ton(const uint8_t *data, size_t len) {
    uint16_t crc = 0;
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint16_t)((uint16_t)data[i] << 8);
        for (int b = 0; b < 8; b++) {
            crc = (crc & 0x8000u) ? (uint16_t)((crc << 1) ^ 0x1021u)
                                  : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

bool ton_address_to_friendly(const uint8_t hash[TON_ADDRESS_HASH_LEN],
                             int32_t workchain, bool bounceable, bool testnet,
                             char out[TON_ADDRESS_FRIENDLY_LEN + 1]) {
    if (!hash || !out || !valid_workchain(workchain)) return false;
    uint8_t payload[36];
    uint8_t tag = bounceable ? 0x11 : 0x51;
    if (testnet) tag |= 0x80;
    payload[0] = tag;
    payload[1] = (uint8_t)(int8_t)workchain;
    memcpy(payload + 2, hash, TON_ADDRESS_HASH_LEN);
    uint16_t crc = crc16_ton(payload, 34);
    payload[34] = (uint8_t)(crc >> 8);
    payload[35] = (uint8_t)(crc);

    static const char kB64[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t o = 0;
    for (size_t i = 0; i < 36; i += 3) {
        uint32_t v = ((uint32_t)payload[i] << 16) |
                     ((uint32_t)payload[i + 1] << 8) | payload[i + 2];
        out[o++] = kB64[(v >> 18) & 63];
        out[o++] = kB64[(v >> 12) & 63];
        out[o++] = kB64[(v >> 6) & 63];
        out[o++] = kB64[v & 63];
    }
    out[o] = '\0';
    for (size_t i = 0; i < o; i++) {
        if (out[i] == '+') out[i] = '-';
        else if (out[i] == '/') out[i] = '_';
    }
    ton_secure_wipe(payload, sizeof(payload));
    return true;
}
