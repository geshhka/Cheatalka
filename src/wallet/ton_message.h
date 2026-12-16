#pragma once

// Parser for unsigned Wallet V4 R2 and V5 R1 signing-message cells (BoC) and signer.
// V4 R2 policy: native TON transfers only.
// V5 R1 policy: native TON transfers + extensions (add/remove, pubkey toggle).
// Anything else - extra currencies, state-init, anycast/var addresses,
// non-comment/oversized/binary comments, nonzero bounced flag - rejected.

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define TON_MAX_TRANSFERS 4
#define TON_MAX_EXT_ACTIONS 16
#define TON_COMMENT_MAX   128
#define TON_COINS_MAX_LEN 15  // VarUInteger bytes, value stored in 16 bytes BE

typedef enum {
    TON_PARSE_OK = 0,
    TON_PARSE_ERR_BOC,
    TON_PARSE_ERR_LIMIT,
    TON_PARSE_ERR_TRUNCATED,
    TON_PARSE_ERR_UNSUPPORTED,
    TON_PARSE_ERR_WALLET_ID,
    TON_PARSE_ERR_TRAILING,
    TON_PARSE_ERR_COMMENT,
    TON_PARSE_ERR_EXT_ACTION,
} TonParseError;

typedef enum {
    TON_WALLET_V4R2 = 0,
    TON_WALLET_V5R1 = 1,
} TonWalletVersion;

typedef enum {
    TON_EXT_ADD_EXTENSION = 0x02,
    TON_EXT_REMOVE_EXTENSION = 0x03,
    TON_EXT_SET_PUBKEY_ENABLED = 0x04,
} TonExtActionTag;

typedef struct {
    uint8_t tag;
    uint8_t dest_hash[32];
    int32_t dest_workchain;
    bool is_enabled;  // only for TON_EXT_SET_PUBKEY_ENABLED (tag 0x04)
} TonExtAction;

typedef struct {
    uint8_t mode;
    bool bounce;
    bool ihr_disabled;
    uint64_t created_lt;
    uint32_t created_at;
    int32_t dest_workchain;
    uint8_t dest_hash[32];
    uint8_t amount_be[16];    // nanoTON, big-endian
    uint8_t ihr_fee_be[16];
    uint8_t fwd_fee_be[16];
    bool has_comment;
    uint8_t comment_len;
    char comment[TON_COMMENT_MAX + 1];
} TonTransfer;

typedef struct {
    uint8_t count;
    TonExtAction actions[TON_MAX_EXT_ACTIONS];
} TonExtActionList;

typedef struct {
    uint32_t opcode;  // V5R1 only: 0x7369676e (external) / 0x73696e74 (internal)
    uint32_t wallet_id;
    uint32_t valid_until;
    uint32_t seqno;
    uint8_t transfer_count;
    TonTransfer transfers[TON_MAX_TRANSFERS];
    TonExtActionList ext_actions;
    TonWalletVersion version;
    uint8_t signing_hash[32];     // hash of the reconstructed signing cell
    uint8_t signing_bits[17];     // packed wallet fields + mode bytes
    uint16_t signing_bit_len;
    uint16_t root_index;
} TonSignRequest;

// Parse + fully validate `boc` (one signing-message cell). On success the
// BoC arena stays current until the next ton_boc_parse() call.
// `version` selects the wallet version to parse (V4R2 or V5R1).
bool ton_parse_sign_request(const uint8_t *boc, size_t len,
                            uint32_t expected_wallet_id,
                            TonWalletVersion version,
                            TonSignRequest *out, TonParseError *out_err);

// Sign req->signing_hash. Caller must have parsed with the same arena.
// For V5R1, uses packSignatureToTail (message || signature).
bool ton_sign_request_sign(const TonSignRequest *req,
                           const uint8_t priv_seed[32],
                           uint8_t out_sig[64], TonParseError *out_err);

// Hash of the signed body cell (signature || signing bits for V5R1,
// signing bits || signature for V4R2; refs = transfer cells).
// Arena must still be the parsed one.
bool ton_signed_body_hash(const TonSignRequest *req, const uint8_t sig[64],
                          uint8_t out_hash[32]);

#ifdef __cplusplus
}
#endif
