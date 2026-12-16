#include "ton_cell.h"

#include <string.h>

#include "ton_keys.h"

bool ton_cell_repr_hash(const uint8_t *data, size_t bit_len,
                        const uint8_t (*ref_hashes)[TON_CELL_HASH_LEN],
                        const uint16_t *ref_depths,
                        size_t ref_count,
                        uint8_t out_hash[TON_CELL_HASH_LEN]) {
    if (!out_hash || bit_len > TON_CELL_MAX_BITS || ref_count > TON_CELL_MAX_REFS)
        return false;
    const size_t data_bytes = (bit_len + 7) / 8;
    if (data_bytes > 0 && !data) return false;
    if (ref_count > 0 && (!ref_hashes || !ref_depths)) return false;

    uint8_t repr[2 + 128 + TON_CELL_MAX_REFS * (2 + TON_CELL_HASH_LEN)];
    size_t pos = 0;
    repr[pos++] = (uint8_t)ref_count;  // d1: ordinary cell, level 0
    repr[pos++] =
        (uint8_t)((bit_len / 8) + ((bit_len + 7) / 8));  // d2
    if (data_bytes > 0) memcpy(repr + pos, data, data_bytes);
    pos += data_bytes;
    const size_t rem = bit_len % 8;
    if (rem != 0) {
        repr[pos - 1] |= (uint8_t)(0x80u >> rem);  // augmentation bit
    }
    for (size_t i = 0; i < ref_count; i++) {
        repr[pos++] = (uint8_t)(ref_depths[i] >> 8);
        repr[pos++] = (uint8_t)(ref_depths[i]);
    }
    for (size_t i = 0; i < ref_count; i++) {
        memcpy(repr + pos, ref_hashes[i], TON_CELL_HASH_LEN);
        pos += TON_CELL_HASH_LEN;
    }

    bool ok = ton_sha256(repr, pos, out_hash);
    ton_secure_wipe(repr, pos);
    return ok;
}
