#pragma once

#include <stdbool.h>

// On-device self-test against published vectors (BIP39, SLIP-0010, RFC 8032,
// PBKDF2). Reports only test names + pass/fail via the callback; it never
// outputs derived key material.

struct TonSelftestResult {
    int passed;
    int failed;
};

typedef void (*TonSelftestReportFn)(const char *name, bool pass);

TonSelftestResult ton_wallet_selftest_run(TonSelftestReportFn report);

// TEST BUILD ONLY (invoked by serial CLI 'w' when
// TON_WALLET_SELFTEST_RUN=1): runs the full create/derive/save/unlock
// path against the throwaway "wtest" NVS namespace, printing only
// phase results (booleans, counts, timings, public address).
void ton_wallet_test_create_path(void);

// TEST BUILD ONLY (serial CLI 'W'): like create_path but KEEPS the wtest
// wallet (no final wipe), so the offline-signing path has a persistent
// test wallet to sign with. Prints only public address/phase lines.
void ton_wallet_test_keep_path(void);
