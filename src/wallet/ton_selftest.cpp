#include "ton_selftest.h"

#include <string.h>

#include <Arduino.h>
#include <U8g2lib.h>

#include "ton_address.h"
#include "ton_boc.h"
#include "ton_entropy.h"
#include "ton_fixtures.h"
#include "ton_keys.h"
#include "ton_message.h"
#include "ton_native.h"
#include "ton_wallet.h"
#include "vendor/monocypher-ed25519.h"

extern U8G2_SSD1306_128X64_NONAME_F_HW_I2C u8g2;

// The whole self-test TU is test-core only: in production builds it
// compiles to nothing (BIP39/SLIP-0010 helpers are gated as well).
#if defined(TON_WALLET_SELFTEST_RUN) && TON_WALLET_SELFTEST_RUN

namespace {

TonSelftestReportFn g_report = nullptr;
TonSelftestResult g_result = {0, 0};

void check(const char *name, bool pass) {
    if (pass) g_result.passed++; else g_result.failed++;
    if (g_report) g_report(name, pass);
}

uint8_t hexval(char c) {
    if (c >= '0' && c <= '9') return (uint8_t)(c - '0');
    if (c >= 'a' && c <= 'f') return (uint8_t)(c - 'a' + 10);
    if (c >= 'A' && c <= 'F') return (uint8_t)(c - 'A' + 10);
    return 0;
}

bool equal_hex(const uint8_t *data, const char *hex) {
    size_t n = strlen(hex) / 2;
    for (size_t i = 0; i < n; i++) {
        uint8_t b = (uint8_t)((hexval(hex[2 * i]) << 4) | hexval(hex[2 * i + 1]));
        if (data[i] != b) return false;
    }
    return true;
}

bool test_sha256() {
    uint8_t out[32];
    bool ok = ton_sha256((const uint8_t *)"abc", 3, out) &&
              equal_hex(out, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    ton_secure_wipe(out, sizeof(out));
    return ok;
}

bool test_pbkdf2_sha256_1() {
    uint8_t out[32];
    bool ok = ton_pbkdf2_hmac_sha256((const uint8_t *)"password", 8,
                                     (const uint8_t *)"salt", 4, 1, out, 32) &&
              equal_hex(out, "120fb6cffcf8b32c43e7225256c4f837a86548c92ccc35480805987cb70be17b");
    ton_secure_wipe(out, sizeof(out));
    return ok;
}

bool test_pbkdf2_sha256_4096() {
    uint8_t out[32];
    bool ok = ton_pbkdf2_hmac_sha256((const uint8_t *)"password", 8,
                                     (const uint8_t *)"salt", 4, 4096, out, 32) &&
              equal_hex(out, "c5e478d59288c841aa530db6845c4c8d962893a001ce4e11a4963873aa98134a");
    ton_secure_wipe(out, sizeof(out));
    return ok;
}

bool test_bip39_entropy_128() {
    uint8_t entropy[16];
    memset(entropy, 0, sizeof(entropy));
    char mnemonic[256];
    bool ok = ton_bip39_entropy_to_mnemonic(
                  entropy, sizeof(entropy), mnemonic, sizeof(mnemonic)) &&
              strcmp(mnemonic,
                     "abandon abandon abandon abandon abandon abandon abandon "
                     "abandon abandon abandon abandon about") == 0;
    ton_secure_wipe(mnemonic, sizeof(mnemonic));
    return ok;
}

bool test_bip39_entropy_256() {
    uint8_t entropy[32];
    memset(entropy, 0x7f, sizeof(entropy));
    char mnemonic[256];
    bool ok = ton_bip39_entropy_to_mnemonic(
                  entropy, sizeof(entropy), mnemonic, sizeof(mnemonic)) &&
              strcmp(mnemonic,
                     "legal winner thank year wave sausage worth useful legal "
                     "winner thank year wave sausage worth useful legal winner "
                     "thank year wave sausage worth title") == 0;
    ton_secure_wipe(mnemonic, sizeof(mnemonic));
    ton_secure_wipe(entropy, sizeof(entropy));
    return ok;
}

bool test_bip39_seed_128() {
    uint8_t seed[TON_BIP39_SEED_LEN];
    bool ok = ton_bip39_mnemonic_to_seed(
                  "abandon abandon abandon abandon abandon abandon abandon "
                  "abandon abandon abandon abandon about",
                  "TREZOR", seed) &&
              equal_hex(seed,
                        "c55257c360c07c72029aebc1b53c05ed0362ada38ead3e3e9efa3708e534955"
                        "31f09a6987599d18264c1e1c92f2cf141630c7a3c4ab7c81b2f001698e7463b04");
    ton_secure_wipe(seed, sizeof(seed));
    return ok;
}

bool test_bip39_seed_256() {
    uint8_t seed[TON_BIP39_SEED_LEN];
    bool ok = ton_bip39_mnemonic_to_seed(
                  "legal winner thank year wave sausage worth useful legal "
                  "winner thank year wave sausage worth useful legal winner "
                  "thank year wave sausage worth title",
                  "TREZOR", seed) &&
              equal_hex(seed,
                        "bc09fca1804f7e69da93c2f2028eb238c227f2e9dda30cd63699232578480a4"
                        "02" "1b146ad717fbb7e451ce9eb835f43620bf5c514db0f8add49f5d121449d3e87");
    ton_secure_wipe(seed, sizeof(seed));
    return ok;
}

// SLIP-0010 Ed25519 test vector 1 (seed is 16 bytes upstream).
bool test_slip10_master() {
    uint8_t seed[16];
    for (int i = 0; i < 16; i++) seed[i] = (uint8_t)i;
    uint8_t priv[32];
    uint8_t chain[32];
    bool ok = ton_slip10_derive(seed, sizeof(seed), nullptr, 0, priv, chain) &&
              equal_hex(priv, "2b4be7f19ee27bbf30c667b642d5f4aa69fd169872f8fc3059c08ebae2eb19e7") &&
              equal_hex(chain, "90046a93de5380a72b5e45010748567d5ea02bbf6522f979e05c0d8d8ca9fffb");
    ton_secure_wipe(seed, sizeof(seed));
    ton_secure_wipe(priv, sizeof(priv));
    ton_secure_wipe(chain, sizeof(chain));
    return ok;
}

bool test_slip10_child() {
    uint8_t seed[16];
    for (int i = 0; i < 16; i++) seed[i] = (uint8_t)i;
    const uint32_t path[1] = {0u | TON_HARDENED_BIT};
    uint8_t priv[32];
    uint8_t chain[32];
    bool ok = ton_slip10_derive(seed, sizeof(seed), path, 1, priv, chain) &&
              equal_hex(priv, "68e0fe46dfb67e368c75379acec591dad19df3cde26e63b93a8e704f1dade7a3") &&
              equal_hex(chain, "8b59aa11380b624e81507a27fedda59fea6d0b779a778918a2fd3590e16e9c69");
    // Non-hardened elements must be rejected.
    const uint32_t bad_path[1] = {0u};
    uint8_t priv2[32];
    uint8_t chain2[32];
    bool rejected = !ton_slip10_derive(seed, sizeof(seed), bad_path, 1, priv2, chain2);
    ton_secure_wipe(seed, sizeof(seed));
    ton_secure_wipe(priv, sizeof(priv));
    ton_secure_wipe(chain, sizeof(chain));
    ton_secure_wipe(priv2, sizeof(priv2));
    ton_secure_wipe(chain2, sizeof(chain2));
    return ok && rejected;
}

// RFC 8032 Ed25519 TEST 1 (empty message).
const char kRfc8032SeedHex[] =
    "9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60";
const char kRfc8032PubHex[] =
    "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a";
const char kRfc8032SigHex[] =
    "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e065224901555fb8821590a33bacc61e39701cf9"
    "b46bd25bf5f0595bbe24655141438e7a100b";

void decode_hex(const char *hex, uint8_t *out, size_t out_len) {
    for (size_t i = 0; i < out_len; i++)
        out[i] = (uint8_t)((hexval(hex[2 * i]) << 4) | hexval(hex[2 * i + 1]));
}

bool test_ed25519_rfc8032() {
    uint8_t seed[32];
    uint8_t pub[32];
    uint8_t sig[64];
    decode_hex(kRfc8032SeedHex, seed, sizeof(seed));
    bool ok = ton_ed25519_pubkey(seed, pub) &&
              equal_hex(pub, kRfc8032PubHex) &&
              ton_ed25519_sign(seed, (const uint8_t *)"", 0, sig) &&
              equal_hex(sig, kRfc8032SigHex) &&
              crypto_ed25519_check(sig, pub, (const uint8_t *)"", 0) == 0;
    ton_secure_wipe(seed, sizeof(seed));
    ton_secure_wipe(pub, sizeof(pub));
    ton_secure_wipe(sig, sizeof(sig));
    return ok;
}

// Determinism/consistency only: no published vector exists for the
// user-specified 5-level TON path, so no absolute value is asserted here.
bool test_ton_path_deterministic() {
    uint8_t bip39_seed[TON_BIP39_SEED_LEN];
    uint8_t priv1[32];
    uint8_t priv2[32];
    uint8_t pub[32];
    bool ok = ton_bip39_mnemonic_to_seed(
                  "legal winner thank year wave sausage worth useful legal "
                  "winner thank year wave sausage worth useful legal winner "
                  "thank year wave sausage worth title",
                  "TREZOR", bip39_seed) &&
              ton_derive_ton_privkey(bip39_seed, priv1) &&
              ton_derive_ton_privkey(bip39_seed, priv2) &&
              memcmp(priv1, priv2, 32) == 0 &&
              ton_ed25519_pubkey(priv1, pub);
    ton_secure_wipe(bip39_seed, sizeof(bip39_seed));
    ton_secure_wipe(priv1, sizeof(priv1));
    ton_secure_wipe(priv2, sizeof(priv2));
    ton_secure_wipe(pub, sizeof(pub));
    return ok;
}

// Wallet V4 R2 address vectors, computed with @ton/ton 15.4.0
// (WalletContractV4.create) from the public key below.
const char kV4R2TestPubHex[] =
    "f6c450a16bb1c514e22f1977e390a3025599aa1e7b00068a6aacf2119484c1bd";

bool test_v4r2_code_hash() {
    return equal_hex(kTonWalletV4R2CodeHash,
                     "feb5ff6820e2ff0d9483e7e0d62c817d846789fb4ae580c878866d959dabd5c0");
}

bool check_friendly(const uint8_t hash[32], int32_t wc, bool bounce,
                    bool testnet, const char *expected) {
    char out[TON_ADDRESS_FRIENDLY_LEN + 1];
    bool ok = ton_address_to_friendly(hash, wc, bounce, testnet, out) &&
              strcmp(out, expected) == 0;
    ton_secure_wipe(out, sizeof(out));
    return ok;
}

bool test_v4r2_address_wc0() {
    uint8_t pub[32];
    uint8_t hash[32];
    decode_hex(kV4R2TestPubHex, pub, sizeof(pub));
    bool ok = ton_wallet_v4r2_address_hash(pub, 0, hash) &&
              equal_hex(hash,
                        "1867eadc85b6872b8214902bdcca5dd5f2ca5c0273bc20144236f4b76ab7be09") &&
              check_friendly(hash, 0, true, false,
                             "EQAYZ-rchbaHK4IUkCvcyl3V8spcAnO8IBRCNvS3are-CeFV") &&
              check_friendly(hash, 0, false, false,
                             "UQAYZ-rchbaHK4IUkCvcyl3V8spcAnO8IBRCNvS3are-CbyQ") &&
              check_friendly(hash, 0, true, true,
                             "kQAYZ-rchbaHK4IUkCvcyl3V8spcAnO8IBRCNvS3are-CVrf") &&
              check_friendly(hash, 0, false, true,
                             "0QAYZ-rchbaHK4IUkCvcyl3V8spcAnO8IBRCNvS3are-CQca");
    ton_secure_wipe(pub, sizeof(pub));
    ton_secure_wipe(hash, sizeof(hash));
    return ok;
}

bool test_v4r2_address_wcm1() {
    uint8_t pub[32];
    uint8_t hash[32];
    decode_hex(kV4R2TestPubHex, pub, sizeof(pub));
    bool ok = ton_wallet_v4r2_address_hash(pub, -1, hash) &&
              equal_hex(hash,
                        "72fc2b865423201d94eb56f0be70d4aec67bb037028edd8166a45078111b5e27") &&
              check_friendly(hash, -1, true, false,
                             "Ef9y_CuGVCMgHZTrVvC-cNSuxnuwNwKO3YFmpFB4ERteJ_1t") &&
              check_friendly(hash, -1, true, true,
                             "kf9y_CuGVCMgHZTrVvC-cNSuxnuwNwKO3YFmpFB4ERteJ0bn") &&
              check_friendly(hash, -1, false, false,
                             "Uf9y_CuGVCMgHZTrVvC-cNSuxnuwNwKO3YFmpFB4ERteJ6Co");
    ton_secure_wipe(pub, sizeof(pub));
    ton_secure_wipe(hash, sizeof(hash));
    return ok;
}

// V5 R1 test vectors (computed with @ton/ton 15.4.0)
const char kV5R1TestPubHex[] =
    "0101010101010101010101010101010101010101010101010101010101010101";

bool test_v5r1_code_hash() {
    return equal_hex(kTonWalletV5R1CodeHash,
                     "20834b7b72b112147e1b2fb457b84e74d1a30f04f737d4f62a668e9552d2b72f");
}

bool test_v5r1_wallet_id() {
    uint32_t wallet_id = 0;
    // mainnet, workchain 0, subwallet 0
    bool ok = ton_wallet_v5r1_wallet_id(0, 0, -239, &wallet_id);
    if (!ok) return false;
    if (wallet_id != 2147483409u) return false;  // 0x80000000 ^ (-239)

    // testnet, workchain 0, subwallet 0
    ok = ton_wallet_v5r1_wallet_id(0, 0, -3, &wallet_id);
    if (!ok) return false;
    if (wallet_id != 2147483645u) return false;  // 0x80000000 ^ (-3)

    // mainnet, workchain 0, subwallet 42
    ok = ton_wallet_v5r1_wallet_id(0, 42, -239, &wallet_id);
    if (!ok) return false;
    if (wallet_id != 2147483451u) return false;  // 0x80000000 ^ (-239) ^ 42

    // testnet, workchain -1, subwallet 0
    ok = ton_wallet_v5r1_wallet_id(-1, 0, -3, &wallet_id);
    if (!ok) return false;
    if (wallet_id != 8388605u) return false;  // 0x80000000 ^ (-3) ^ (0xFF << 23) = 8388605

    return true;
}

bool test_v5r1_address_mainnet() {
    uint8_t pub[32];
    uint8_t hash[32];
    decode_hex(kV5R1TestPubHex, pub, sizeof(pub));
    bool ok = ton_wallet_v5r1_address_hash(pub, 0, 0, -239, hash) &&
              equal_hex(hash,
                        "34e353fe68e7874cf5a8124af5cba7540cd306169f4ad4039151e318174a76c9") &&
              check_friendly(hash, 0, true, false,
                             "EQA041P-aOeHTPWoEkr1y6dUDNMGFp9K1AORUeMYF0p2yZ16") &&
              check_friendly(hash, 0, false, false,
                             "UQA041P-aOeHTPWoEkr1y6dUDNMGFp9K1AORUeMYF0p2ycC_");
    ton_secure_wipe(pub, sizeof(pub));
    ton_secure_wipe(hash, sizeof(hash));
    return ok;
}

bool test_v5r1_address_testnet() {
    uint8_t pub[32];
    uint8_t hash[32];
    decode_hex(kV5R1TestPubHex, pub, sizeof(pub));
    bool ok = ton_wallet_v5r1_address_hash(pub, 0, 0, -3, hash) &&
              equal_hex(hash,
                        "debd442a01d7562dfa3f37c44d9d420e39aa2ef4f9f7a402ed1e3b9c0e389287") &&
              check_friendly(hash, 0, true, true,
                             "kQDevUQqAddWLfo_N8RNnUIOOaou9Pn3pALtHjucDjiShyzd") &&
              check_friendly(hash, 0, false, true,
                             "0QDevUQqAddWLfo_N8RNnUIOOaou9Pn3pALtHjucDjiSh3EY");
    ton_secure_wipe(pub, sizeof(pub));
    ton_secure_wipe(hash, sizeof(hash));
    return ok;
}

bool test_v5r1_address_wc_minus1() {
    uint8_t pub[32];
    uint8_t hash[32];
    decode_hex(kV5R1TestPubHex, pub, sizeof(pub));
    bool ok = ton_wallet_v5r1_address_hash(pub, -1, 0, -239, hash) &&
              equal_hex(hash,
                        "a4abc42a8e541af5f3c0590f99000ae86842ba0a0355d57592301f9e6abbac2f") &&
              check_friendly(hash, -1, true, false,
                             "Ef-kq8QqjlQa9fPAWQ-ZAAroaEK6CgNV1XWSMB-earusLwko") &&
              check_friendly(hash, -1, false, false,
                             "Uf-kq8QqjlQa9fPAWQ-ZAAroaEK6CgNV1XWSMB-earusL1Tt");
    ton_secure_wipe(pub, sizeof(pub));
    ton_secure_wipe(hash, sizeof(hash));
    return ok;
}

bool test_v5r1_address_subwallet() {
    uint8_t pub[32];
    uint8_t hash[32];
    decode_hex(kV5R1TestPubHex, pub, sizeof(pub));
    bool ok = ton_wallet_v5r1_address_hash(pub, 0, 42, -239, hash) &&
              equal_hex(hash,
                        "e006b40ad337f513b6f8fb9cdc64575fef5b3e3dbef08b82848b776595027e9b") &&
              check_friendly(hash, 0, true, false,
                             "EQDgBrQK0zf1E7b4-5zcZFdf71s-Pb7wi4KEi3dllQJ-m1eX") &&
              check_friendly(hash, 0, false, false,
                             "UQDgBrQK0zf1E7b4-5zcZFdf71s-Pb7wi4KEi3dllQJ-mwpS");
    ton_secure_wipe(pub, sizeof(pub));
    ton_secure_wipe(hash, sizeof(hash));
    return ok;
}

bool be128_equals_u64(const uint8_t be[16], uint64_t expected) {
    if (expected == 0) {
        for (int i = 0; i < 16; i++) if (be[i] != 0) return false;
        return true;
    }
    uint8_t exp_be[16];
    memset(exp_be, 0, sizeof(exp_be));
    for (int i = 0; i < 8; i++)
        exp_be[15 - i] = (uint8_t)(expected >> (8 * i));
    return memcmp(be, exp_be, 16) == 0;
}

bool test_parse_fixture_fields() {
    TonSignRequest req;
    TonParseError err = TON_PARSE_OK;
    bool ok = ton_parse_sign_request(kFixtureSigningBoc,
                                     sizeof(kFixtureSigningBoc),
                                     kFixtureWalletId, TON_WALLET_V4R2, &req, &err) &&
              err == TON_PARSE_OK && req.wallet_id == kFixtureWalletId &&
              req.valid_until == kFixtureValidUntil &&
              req.seqno == kFixtureSeqno && req.transfer_count == 2 &&
              memcmp(req.signing_hash, kFixtureSigningHash, 32) == 0;
    if (ok) {
        const TonTransfer *t0 = &req.transfers[0];
        const TonTransfer *t1 = &req.transfers[1];
        // Fixture generated with @ton/ton 15.4 (fork default sendMode = 0).
        ok = t0->mode == 0 && t0->bounce && t0->dest_workchain == 0 &&
             memcmp(t0->dest_hash, kFixtureDestHash, 32) == 0 &&
             be128_equals_u64(t0->amount_be, 1500000000ULL) &&
             be128_equals_u64(t0->ihr_fee_be, 0) &&
             be128_equals_u64(t0->fwd_fee_be, 0) && t0->has_comment &&
             strcmp(t0->comment, "Stage3 fixture payment") == 0 &&
             t1->mode == 0 && !t1->bounce &&
             be128_equals_u64(t1->amount_be, 42) && !t1->has_comment;
    }
    ton_secure_wipe(&req, sizeof(req));
    return ok;
}

bool test_parse_fixture_crc_variant() {
    TonSignRequest req;
    TonParseError err = TON_PARSE_OK;
    bool ok = ton_parse_sign_request(kFixtureSigningBocCrc,
                                     sizeof(kFixtureSigningBocCrc),
                                     kFixtureWalletId, TON_WALLET_V4R2, &req, &err) &&
              err == TON_PARSE_OK &&
              memcmp(req.signing_hash, kFixtureSigningHash, 32) == 0 &&
              ton_parse_sign_request(kFixtureSigningBocIdx,
                                     sizeof(kFixtureSigningBocIdx),
                                     kFixtureWalletId, TON_WALLET_V4R2, &req, &err) &&
              err == TON_PARSE_OK &&
              memcmp(req.signing_hash, kFixtureSigningHash, 32) == 0;
    ton_secure_wipe(&req, sizeof(req));
    return ok;
}

bool test_sign_fixture_matches_ton_core() {
    TonSignRequest req;
    TonParseError err = TON_PARSE_OK;
    uint8_t sig[64];
    uint8_t body_hash[32];
    bool ok = ton_parse_sign_request(kFixtureSigningBoc,
                                     sizeof(kFixtureSigningBoc),
                                     kFixtureWalletId, TON_WALLET_V4R2, &req, &err) &&
              ton_sign_request_sign(&req, kFixturePrivSeed, sig, &err) &&
              memcmp(sig, kFixtureSignature, 64) == 0 &&
              ton_ed25519_pubkey(kFixturePrivSeed, body_hash) &&
              memcmp(body_hash, kFixturePubkey, 32) == 0 &&
              ton_signed_body_hash(&req, sig, body_hash) &&
              memcmp(body_hash, kFixtureSignedBodyHash, 32) == 0;
    ton_secure_wipe(&req, sizeof(req));
    ton_secure_wipe(sig, sizeof(sig));
    ton_secure_wipe(body_hash, sizeof(body_hash));
    return ok;
}

// The only difference between kV5FixtureSigningBoc (testnet wallet_id word)
// and kV5FixtureMainnetNetBoC (mainnet wallet_id word) is the network in the
// wallet_id context: a testnet firmware must reject the mainnet-net message
// with TON_PARSE_ERR_WALLET_ID, and accept it when the expected word matches.
bool test_v5r1_wallet_id_network_mismatch() {
    TonSignRequest req;
    TonParseError err = TON_PARSE_OK;
    bool rejected = !ton_parse_sign_request(kV5FixtureMainnetNetBoC,
                                            sizeof(kV5FixtureMainnetNetBoC),
                                            kV5FixtureWalletId, TON_WALLET_V5R1,
                                            &req, &err);
    if (!rejected || err != TON_PARSE_ERR_WALLET_ID) {
        Serial.printf("[v5fix] mismatch reject fail ok=%d err=%d\n",
                      (int)rejected, (int)err);
        return false;
    }
    err = TON_PARSE_OK;
    bool accepted = ton_parse_sign_request(kV5FixtureMainnetNetBoC,
                                           sizeof(kV5FixtureMainnetNetBoC),
                                           kV5FixtureMainnetWalletId,
                                           TON_WALLET_V5R1, &req, &err);
    if (!accepted || err != TON_PARSE_OK ||
        req.wallet_id != kV5FixtureMainnetWalletId) {
        Serial.printf("[v5fix] mismatch accept fail ok=%d err=%d\n",
                      (int)accepted, (int)err);
        return false;
    }
    return true;
}

bool test_v5r1_parse_sign_fixture() {
    TonSignRequest req;
    TonParseError err = TON_PARSE_OK;
    uint8_t sig[64];
    uint8_t body_hash[32];
    bool parsed = ton_parse_sign_request(kV5FixtureSigningBoc,
                                         sizeof(kV5FixtureSigningBoc),
                                         kV5FixtureWalletId, TON_WALLET_V5R1,
                                         &req, &err);
    if (!parsed) {
        Serial.printf("[v5fix] parse fail err=%d\n", (int)err);
    }
    bool ok = parsed &&
              err == TON_PARSE_OK && req.opcode == 0x7369676eu &&
              req.wallet_id == kV5FixtureWalletId && req.seqno == 0 &&
              req.transfer_count == 1 && req.ext_actions.count == 0 &&
              memcmp(req.signing_hash, kV5FixtureSigningHashArr, 32) == 0;
    if (!ok) {
        Serial.printf("[v5fix] fields mismatch op=%lx wid=%lu seq=%lu tc=%u ext=%u\n",
                      (unsigned long)req.opcode, (unsigned long)req.wallet_id,
                      (unsigned long)req.seqno, (unsigned)req.transfer_count,
                      (unsigned)req.ext_actions.count);
    }
    if (ok) {
        const TonTransfer *t0 = &req.transfers[0];
        ok = t0->bounce && t0->dest_workchain == 0 &&
             memcmp(t0->dest_hash, kFixtureDestHash, 32) == 0 &&
             be128_equals_u64(t0->amount_be, 1500000000ULL) &&
             t0->has_comment &&
             strcmp(t0->comment, "Stage5 fixture payment") == 0 &&
             (t0->mode & 2u) != 0;
    }
    if (!ok) {
        const TonTransfer *t0 = &req.transfers[0];
        char dhex[65];
        static const char *hd = "0123456789abcdef";
        for (int i = 0; i < 32; i++) {
            dhex[i * 2] = hd[t0->dest_hash[i] >> 4];
            dhex[i * 2 + 1] = hd[t0->dest_hash[i] & 15];
        }
        dhex[64] = '\0';
        uint64_t amt = 0;
        for (int i = 8; i < 16; i++) amt = (amt << 8) | t0->amount_be[i];
        Serial.printf("[v5fix] transfer mismatch mode=%u bounce=%d wc=%d dest=%s amt=%llu comment=%s hasc=%d destok=%d amtok=%d strcm=%d\n",
                      (unsigned)t0->mode, (int)t0->bounce,
                      (int)t0->dest_workchain, dhex,
                      (unsigned long long)amt, t0->comment,
                      (int)t0->has_comment,
                      (int)(memcmp(t0->dest_hash, kFixtureDestHash, 32) == 0),
                      (int)be128_equals_u64(t0->amount_be, 1500000000ULL),
                      (int)strcmp(t0->comment, "Stage5 fixture payment"));
    }
    if (ok) {
        ok = ton_sign_request_sign(&req, kFixturePrivSeed, sig, &err) &&
             memcmp(sig, kV5FixtureSignature, 64) == 0 &&
             ton_signed_body_hash(&req, sig, body_hash) &&
             memcmp(body_hash, kV5FixtureSignedBodyHashArr, 32) == 0;
    }
    ton_secure_wipe(&req, sizeof(req));
    ton_secure_wipe(sig, sizeof(sig));
    ton_secure_wipe(body_hash, sizeof(body_hash));
    return ok;
}

bool test_jetton_fixture_rejected() {
    TonSignRequest req;
    TonParseError err = TON_PARSE_OK;
    bool rejected = !ton_parse_sign_request(kFixtureJettonSigningBoc,
                                            sizeof(kFixtureJettonSigningBoc),
                                            kFixtureWalletId, TON_WALLET_V4R2, &req, &err) &&
                    err == TON_PARSE_ERR_UNSUPPORTED;
    ton_secure_wipe(&req, sizeof(req));
    return rejected;
}

bool test_parse_rejects_bad_inputs() {
    TonSignRequest req;
    TonParseError err = TON_PARSE_OK;
    bool truncated = !ton_parse_sign_request(
        kFixtureSigningBoc, sizeof(kFixtureSigningBoc) - 1,
        kFixtureWalletId, TON_WALLET_V4R2, &req, &err);
    bool wrong_wallet = !ton_parse_sign_request(
        kFixtureSigningBoc, sizeof(kFixtureSigningBoc),
        kFixtureWalletId ^ 1u, TON_WALLET_V4R2, &req, &err) &&
        err == TON_PARSE_ERR_WALLET_ID;
    static uint8_t oversized[TON_BOC_MAX_LEN + 1];
    memset(oversized, 0, sizeof(oversized));
    memcpy(oversized, kFixtureSigningBoc, sizeof(kFixtureSigningBoc));
    bool too_large = !ton_parse_sign_request(
        oversized, sizeof(oversized), kFixtureWalletId, TON_WALLET_V4R2, &req, &err);
    ton_secure_wipe(&req, sizeof(req));
    return truncated && wrong_wallet && too_large;
}

const char kTonCryptoVectorMnemonic[] =
    "hospital stove relief fringe tongue always charge angry urge sentence "
    "again match nerve inquiry senior coconut label tumble carry category "
    "beauty bean road solution";

bool test_ton_native_vector() {
    uint8_t priv[32];
    uint8_t pub[32];
    bool ok = ton_native_is_ton_valid_mnemonic(kTonCryptoVectorMnemonic) &&
              !ton_native_is_bip39_valid_mnemonic(kTonCryptoVectorMnemonic) &&
              ton_native_mnemonic_to_privkey(kTonCryptoVectorMnemonic, priv) &&
              memcmp(priv, kFixturePrivSeed, 32) == 0 &&
              ton_ed25519_pubkey(priv, pub) &&
              memcmp(pub, kFixturePubkey, 32) == 0;
    ton_secure_wipe(priv, sizeof(priv));
    ton_secure_wipe(pub, sizeof(pub));
    return ok;
}

bool test_ton_native_indexes_acceptable() {
    uint16_t indexes[TON_NATIVE_WORDS];
    size_t count = 0;
    const char *p = kTonCryptoVectorMnemonic;
    while (*p && count < TON_NATIVE_WORDS) {
        char word[16];
        size_t len = 0;
        while (*p && *p != ' ' && len + 1 < sizeof(word)) word[len++] = *p++;
        word[len] = '\0';
        if (*p == ' ') p++;
        if (!ton_native_word_index(word, &indexes[count])) return false;
        count++;
    }
    return count == TON_NATIVE_WORDS &&
           ton_native_indexes_acceptable(indexes) &&
           !ton_native_is_bip39_valid_indexes(indexes);
}

bool test_ton_native_address() {
    uint8_t priv[32];
    uint8_t pub[32];
    uint8_t addr_hash[32];
    char raw[80];
    raw[0] = '0';
    raw[1] = ':';
    static const char *hexd = "0123456789abcdef";
    bool ok = ton_native_mnemonic_to_privkey(kTonCryptoVectorMnemonic, priv) &&
              ton_ed25519_pubkey(priv, pub) &&
              ton_wallet_v4r2_address_hash(pub, 0, addr_hash);
    if (ok) {
        for (int i = 0; i < 32; i++) {
            raw[2 + i * 2] = hexd[addr_hash[i] >> 4];
            raw[3 + i * 2] = hexd[addr_hash[i] & 15];
        }
        raw[66] = '\0';
    }
    char name[96];
    snprintf(name, sizeof(name), "ton_native_addr=%s", ok ? raw : "?");
    const bool match =
        ok && equal_hex(addr_hash,
                        "1867eadc85b6872b8214902bdcca5dd5"
                        "f2ca5c0273bc20144236f4b76ab7be09");
    ton_secure_wipe(priv, sizeof(priv));
    ton_secure_wipe(pub, sizeof(pub));
    ton_secure_wipe(addr_hash, sizeof(addr_hash));
    check(name, match);
    return true;  // counted via check() above
}

bool test_rng_generation_properties() {
    uint16_t indexes[TON_NATIVE_WORDS];
    char mnemonic[TON_MNEMONIC_MAX_LEN];
    uint32_t attempts = 0;
    bool found = false;
    for (uint32_t attempt = 0; attempt < 2000 && !found; attempt++) {
        attempts++;
        uint8_t rnd[33];
        if (!ton_fill_true_entropy(rnd, sizeof(rnd))) break;
        for (int w = 0; w < TON_NATIVE_WORDS; w++) {
            uint32_t v = 0;
            for (int b = 0; b < 11; b++) {
                const size_t bp = (size_t)w * 11 + (size_t)b;
                v = (v << 1) |
                    (uint32_t)((rnd[bp >> 3] >> (7 - (bp & 7))) & 1u);
            }
            indexes[w] = (uint16_t)v;
        }
        ton_secure_wipe(rnd, sizeof(rnd));
        if (ton_native_indexes_acceptable(indexes)) found = true;
    }
    bool props_ok = false;
    if (found) {
        props_ok = ton_native_indexes_to_mnemonic(indexes, mnemonic,
                                                  sizeof(mnemonic)) &&
                   ton_native_is_ton_valid_mnemonic(mnemonic) &&
                   !ton_native_is_bip39_valid_mnemonic(mnemonic);
    }
    char name[48];
    snprintf(name, sizeof(name), "rng_gen_attempts=%lu",
             (unsigned long)attempts);
    ton_secure_wipe(indexes, sizeof(indexes));
    ton_secure_wipe(mnemonic, sizeof(mnemonic));
    check(name, found && props_ok);
    return true;  // counted via check() above
}

bool test_font_metrics() {
    // Measurement only (reported via the test name): U8g2 ascent/descent
    // relative to the setCursor baseline, plus candidate hint widths.
    u8g2.setFont(u8g2_font_5x8_t_cyrillic);
    char name[160];
    snprintf(name, sizeof(name),
             "font5x8 h=%u a=%d d=%d wBoth=%u wDown=%u wBack=%u wOk=%u "
             "wAddrHint=%u",
             u8g2.getMaxCharHeight(), (int)u8g2.getAscent(),
             (int)u8g2.getDescent(),
             u8g2.getUTF8Width("Down далее Back назад"),
             u8g2.getUTF8Width("Down далее"),
             u8g2.getUTF8Width("Back назад"),
             u8g2.getUTF8Width("OK удерж. - записал"),
             u8g2.getUTF8Width("Up/Dn страница Back-назад"));
    check(name, true);
    u8g2.setFont(u8g2_font_6x12_t_cyrillic);
    char name2[96];
    snprintf(name2, sizeof(name2), "font6x12 h=%u a=%d d=%d wAddrHead=%u",
             u8g2.getMaxCharHeight(), (int)u8g2.getAscent(),
             (int)u8g2.getDescent(),
             u8g2.getUTF8Width("TON адрес (mainnet)"));
    check(name2, true);
    // Review titles are drawn at x=2 in 6x12: the whole title must fit in
    // 128 - 2 px, otherwise the network word gets clipped on the panel.
    const uint32_t wRecv = u8g2.getUTF8Width("Получатель TESTNET");
    const uint32_t wMain = u8g2.getUTF8Width("Получатель MAINNET");
    char name3[128];
    snprintf(name3, sizeof(name3),
             "font6x12 wRecvTitle=%u wMainTitle=%u limit=%u",
             (unsigned)wRecv, (unsigned)wMain, (unsigned)(128u - 2u));
    check(name3, wRecv <= 128u - 2u && wMain <= 128u - 2u);
    return true;  // counted via check() calls above
}

bool test_pin_charset() {
    return ton_wallet_pin_valid("a1b2c3") && ton_wallet_pin_valid("000000") &&
           ton_wallet_pin_valid("zzzzzz") &&
           !ton_wallet_pin_valid("A1B2C3") && !ton_wallet_pin_valid("a1b2c") &&
           !ton_wallet_pin_valid("a1b2c!") && !ton_wallet_pin_valid("");
}

bool test_pin_pbkdf2_timing() {
    uint8_t salt[TON_PIN_SALT_LEN];
    uint8_t key[32];
    for (int i = 0; i < TON_PIN_SALT_LEN; i++) salt[i] = (uint8_t)i;
    const unsigned long t0 = millis();
    const bool ok = ton_pbkdf2_hmac_sha256(
        (const uint8_t *)"a1b2c3", 6, salt, sizeof(salt),
        TON_PIN_PBKDF2_ITERATIONS, key, sizeof(key));
    const unsigned long elapsed = millis() - t0;
    char name[48];
    snprintf(name, sizeof(name), "pin_pbkdf2_ms=%lu", elapsed);
    ton_secure_wipe(key, sizeof(key));
    ton_secure_wipe(salt, sizeof(salt));
    // Reported by name; band is deliberately wide, value is calibrated
    // from the printed number in the stage report.
    check(name, ok && elapsed >= 200 && elapsed <= 5000);
    return true;  // counted via check() above
}

bool test_wallet_storage_roundtrip() {
    const char *ns = "wtest";
    ton_wallet_wipe_ns(ns);
    uint8_t priv[32];
    TonWalletPublic pubrec;
    uint8_t exp_hash[32];
    char exp_addr[TON_ADDRESS_FRIENDLY_LEN + 1];
#if TON_WALLET_VERSION >= 5
    bool exp_ok =
        ton_wallet_v5r1_address_hash(kFixturePubkey, 0, 0, TON_NETWORK_GLOBAL_ID,
                                     exp_hash) &&
        ton_address_to_friendly(exp_hash, 0, false, TON_WALLET_TESTNET != 0,
                                exp_addr);
#else
    bool exp_ok = ton_wallet_v4r2_address_hash(kFixturePubkey, 0, exp_hash) &&
                  ton_address_to_friendly(exp_hash, 0, false, false, exp_addr);
#endif
    bool ok = exp_ok &&
              ton_wallet_create_ns(ns, "a1b2c3", kFixturePrivSeed, 0) &&
              ton_wallet_exists_ns(ns) &&
              ton_wallet_load_public_ns(ns, &pubrec) && pubrec.exists &&
              memcmp(pubrec.pubkey, kFixturePubkey, 32) == 0 &&
              strcmp(pubrec.address, exp_addr) == 0 &&
              !ton_wallet_unlock_ns(ns, "a1b2c4", priv);
    if (ok) {
        delay(1100);  // first-failure lockout is 1 s
        ok = ton_wallet_unlock_ns(ns, "a1b2c3", priv) &&
             memcmp(priv, kFixturePrivSeed, 32) == 0 &&
             ton_wallet_fail_count_ns(ns) == 0;
    }
    ton_wallet_wipe_ns(ns);
    const bool gone = !ton_wallet_exists_ns(ns);
    ton_secure_wipe(priv, sizeof(priv));
    ton_secure_wipe(&pubrec, sizeof(pubrec));
    return ok && gone;
}

}  // namespace

#if defined(TON_WALLET_SELFTEST_RUN) && TON_WALLET_SELFTEST_RUN
TonSelftestResult ton_wallet_selftest_run(TonSelftestReportFn report) {
    g_report = report;
    g_result = {0, 0};

    check("sha256_abc", test_sha256());
    check("pbkdf2_hmac_sha256_iter1", test_pbkdf2_sha256_1());
    check("pbkdf2_hmac_sha256_iter4096", test_pbkdf2_sha256_4096());
    check("bip39_entropy_to_mnemonic_128", test_bip39_entropy_128());
    check("bip39_entropy_to_mnemonic_256", test_bip39_entropy_256());
    check("bip39_mnemonic_to_seed_128_trezor", test_bip39_seed_128());
    check("bip39_mnemonic_to_seed_256_trezor", test_bip39_seed_256());
    check("slip0010_vector1_master", test_slip10_master());
    check("slip0010_vector1_child_hardened", test_slip10_child());
    check("ed25519_rfc8032_test1", test_ed25519_rfc8032());
    check("slip0010_ton_path5_deterministic", test_ton_path_deterministic());
    check("v4r2_code_hash", test_v4r2_code_hash());
    check("v4r2_address_wc0_all_friendly", test_v4r2_address_wc0());
    check("v4r2_address_wcm1_friendly", test_v4r2_address_wcm1());
    check("v5r1_code_hash", test_v5r1_code_hash());
    check("v5r1_wallet_id", test_v5r1_wallet_id());
    check("v5r1_address_mainnet", test_v5r1_address_mainnet());
    check("v5r1_address_testnet", test_v5r1_address_testnet());
    check("v5r1_address_wc_minus1", test_v5r1_address_wc_minus1());
    check("v5r1_address_subwallet", test_v5r1_address_subwallet());
    check("parse_fixture_fields", test_parse_fixture_fields());
    check("parse_fixture_crc_variant", test_parse_fixture_crc_variant());
    check("sign_fixture_matches_ton_core", test_sign_fixture_matches_ton_core());
    check("v5r1_parse_sign_fixture", test_v5r1_parse_sign_fixture());
    check("v5r1_wallet_id_network_mismatch", test_v5r1_wallet_id_network_mismatch());
    check("jetton_fixture_rejected", test_jetton_fixture_rejected());
    check("parse_rejects_bad_inputs", test_parse_rejects_bad_inputs());
    check("ton_native_vector", test_ton_native_vector());
    test_ton_native_address();  // reports pass/fail + public raw address itself
    check("ton_native_indexes_acceptable", test_ton_native_indexes_acceptable());
    check("pin_charset", test_pin_charset());
    test_font_metrics();  // reports font metrics/widths itself
    test_pin_pbkdf2_timing();  // reports pass/fail + elapsed via check() itself
    check("wallet_storage_roundtrip_wtest", test_wallet_storage_roundtrip());
    test_rng_generation_properties();  // long on purpose; reports attempts itself

    g_report = nullptr;
    return g_result;
}

void ton_wallet_test_create_path(void) {
    // Throwaway namespace only; the real "wallet" namespace is untouched.
    const char *ns = "wtest";
    const char test_pin[] = "a1b2c3";  // internal test credential, never printed
    char mnemonic[TON_MNEMONIC_MAX_LEN];
    uint8_t priv[32];
    uint8_t unlocked[32];
    memset(mnemonic, 0, sizeof(mnemonic));
    memset(priv, 0, sizeof(priv));
    memset(unlocked, 0, sizeof(unlocked));

    Serial.println("[wallet-test] phase=wipe_before");
    ton_wallet_wipe_ns(ns);
    Serial.printf("[wallet-test] exists_after_wipe=%d\n",
                  ton_wallet_exists_ns(ns) ? 1 : 0);

    Serial.println("[wallet-test] phase=gen_start");
    const unsigned long gen_t0 = millis();
    uint32_t attempts = 0;
    bool found = false;
    for (uint32_t attempt = 0; attempt < 20000 && !found; attempt++) {
        attempts++;
        uint8_t rnd[33];
        if (!ton_fill_true_entropy(rnd, sizeof(rnd))) break;
        uint16_t indexes[TON_NATIVE_WORDS];
        for (int w = 0; w < TON_NATIVE_WORDS; w++) {
            uint32_t v = 0;
            for (int b = 0; b < 11; b++) {
                const size_t bp = (size_t)w * 11 + (size_t)b;
                v = (v << 1) |
                    (uint32_t)((rnd[bp >> 3] >> (7 - (bp & 7))) & 1u);
            }
            indexes[w] = (uint16_t)v;
        }
        ton_secure_wipe(rnd, sizeof(rnd));
        if (ton_native_indexes_acceptable(indexes)) {
            found = ton_native_indexes_to_mnemonic(indexes, mnemonic,
                                                   sizeof(mnemonic));
        }
        ton_secure_wipe(indexes, sizeof(indexes));
    }
    Serial.printf("[wallet-test] phase=gen_done attempts=%lu ms=%lu result=%s\n",
                  (unsigned long)attempts,
                  (unsigned long)(millis() - gen_t0), found ? "OK" : "ERR");

    if (found) {
        const unsigned long derive_t0 = millis();
        const bool derived =
            ton_native_mnemonic_to_privkey(mnemonic, priv);
        Serial.printf("[wallet-test] phase=derive_done ms=%lu result=%s\n",
                      (unsigned long)(millis() - derive_t0),
                      derived ? "OK" : "ERR");
        const bool created = derived &&
                             ton_wallet_create_ns(ns, test_pin, priv, 0);
        Serial.printf("[wallet-test] phase=save result=%s exists=%d\n",
                      created ? "OK" : "FAIL",
                      ton_wallet_exists_ns(ns) ? 1 : 0);

        TonWalletPublic pubrec;
        const bool loaded = created &&
                            ton_wallet_load_public_ns(ns, &pubrec);
        Serial.printf("[wallet-test] phase=readback result=%s",
                      loaded ? "OK" : "FAIL");
        if (loaded) {
            char raw[80];
            raw[0] = '0';
            raw[1] = ':';
            static const char *hexd = "0123456789abcdef";
            for (int i = 0; i < 32; i++) {
                raw[2 + i * 2] = hexd[pubrec.addr_hash[i] >> 4];
                raw[3 + i * 2] = hexd[pubrec.addr_hash[i] & 15];
            }
            raw[66] = '\0';
            Serial.printf(" address_raw=%s fails=%lu", raw,
                          (unsigned long)ton_wallet_fail_count_ns(ns));
        }
        Serial.println();

        const bool wrong_ok = ton_wallet_unlock_ns(ns, "a1b2c4", unlocked);
        Serial.printf("[wallet-test] phase=unlock_wrong result=%s fails=%lu\n",
                      wrong_ok ? "UNEXPECTED_OK" : "FAIL",
                      (unsigned long)ton_wallet_fail_count_ns(ns));
        delay(1100);  // first-failure lockout is 1 s
        const bool right_ok = ton_wallet_unlock_ns(ns, test_pin, unlocked);
        const bool priv_match =
            right_ok && memcmp(unlocked, priv, 32) == 0;
        Serial.printf(
            "[wallet-test] phase=unlock_correct result=%s priv_match=%d "
            "fails=%lu\n",
            right_ok ? "OK" : "FAIL", priv_match ? 1 : 0,
            (unsigned long)ton_wallet_fail_count_ns(ns));

        const bool overwrite_blocked =
            !ton_wallet_create_ns(ns, test_pin, priv, 0);
        Serial.printf("[wallet-test] phase=overwrite_guard result=%s\n",
                      overwrite_blocked ? "OK" : "FAIL");

        ton_wallet_wipe_ns(ns);
        Serial.printf("[wallet-test] phase=wipe_after exists=%d\n",
                      ton_wallet_exists_ns(ns) ? 1 : 0);
        ton_secure_wipe(&pubrec, sizeof(pubrec));
    }

    ton_secure_wipe(mnemonic, sizeof(mnemonic));
    ton_secure_wipe(priv, sizeof(priv));
    ton_secure_wipe(unlocked, sizeof(unlocked));
    Serial.println("[wallet-test] phase=done");
}

void ton_wallet_test_keep_path(void) {
    // Keep-variant for the signing test path: creates the wtest wallet
    // and leaves it in NVS (no wipe at the end).
    const char *ns = "wtest";
    const char test_pin[] = "a1b2c3";  // internal test credential, never printed
    char mnemonic[TON_MNEMONIC_MAX_LEN];
    uint8_t priv[32];
    memset(mnemonic, 0, sizeof(mnemonic));
    memset(priv, 0, sizeof(priv));

    Serial.println("[wallet-keep] phase=wipe_before");
    ton_wallet_wipe_ns(ns);
    Serial.printf("[wallet-keep] exists_after_wipe=%d\n",
                  ton_wallet_exists_ns(ns) ? 1 : 0);

    Serial.println("[wallet-keep] phase=gen_start");
    const unsigned long gen_t0 = millis();
    uint32_t attempts = 0;
    bool found = false;
    for (uint32_t attempt = 0; attempt < 20000 && !found; attempt++) {
        attempts++;
        uint8_t rnd[33];
        if (!ton_fill_true_entropy(rnd, sizeof(rnd))) break;
        uint16_t indexes[TON_NATIVE_WORDS];
        for (int w = 0; w < TON_NATIVE_WORDS; w++) {
            uint32_t v = 0;
            for (int b = 0; b < 11; b++) {
                const size_t bp = (size_t)w * 11 + (size_t)b;
                v = (v << 1) |
                    (uint32_t)((rnd[bp >> 3] >> (7 - (bp & 7))) & 1u);
            }
            indexes[w] = (uint16_t)v;
        }
        ton_secure_wipe(rnd, sizeof(rnd));
        if (ton_native_indexes_acceptable(indexes)) {
            found = ton_native_indexes_to_mnemonic(indexes, mnemonic,
                                                   sizeof(mnemonic));
        }
        ton_secure_wipe(indexes, sizeof(indexes));
    }
    Serial.printf("[wallet-keep] phase=gen_done attempts=%lu ms=%lu result=%s\n",
                  (unsigned long)attempts,
                  (unsigned long)(millis() - gen_t0), found ? "OK" : "ERR");

    if (found) {
        const bool created =
            ton_native_mnemonic_to_privkey(mnemonic, priv) &&
            ton_wallet_create_ns(ns, test_pin, priv, 0);
        Serial.printf("[wallet-keep] phase=save result=%s exists=%d\n",
                      created ? "OK" : "FAIL",
                      ton_wallet_exists_ns(ns) ? 1 : 0);
        TonWalletPublic pubrec;
        const bool loaded = created &&
                            ton_wallet_load_public_ns(ns, &pubrec);
        Serial.printf("[wallet-keep] phase=readback result=%s", loaded ? "OK" : "FAIL");
        if (loaded) {
            char raw[80];
            raw[0] = '0';
            raw[1] = ':';
            static const char *hexd = "0123456789abcdef";
            for (int i = 0; i < 32; i++) {
                raw[2 + i * 2] = hexd[pubrec.addr_hash[i] >> 4];
                raw[3 + i * 2] = hexd[pubrec.addr_hash[i] & 15];
            }
            raw[66] = '\0';
            Serial.printf(" address_raw=%s", raw);
        }
        Serial.println();
        ton_secure_wipe(&pubrec, sizeof(pubrec));
    }

    ton_secure_wipe(mnemonic, sizeof(mnemonic));
    ton_secure_wipe(priv, sizeof(priv));
    Serial.println("[wallet-keep] phase=done");
}
#endif  // TON_WALLET_SELFTEST_RUN

#endif  // TON_WALLET_SELFTEST_RUN (whole self-test TU)
