#pragma once

// Minimal TON cell representation hash for constructed ordinary (level 0)
// cells. Bits are packed MSB-first. Parsed-cell support comes later.

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define TON_CELL_MAX_BITS 1023
#define TON_CELL_MAX_REFS 4
#define TON_CELL_HASH_LEN 32

// SHA-256 of the cell representation:
//   d1 || d2 || augmented data || ref depths (u16 BE each) || ref hashes.
// `data` holds ceil(bit_len/8) bytes; for a partial last byte its low bits
// must be zero (the augmentation '1' bit is added here). ref_count <= 4.
bool ton_cell_repr_hash(const uint8_t *data, size_t bit_len,
                        const uint8_t (*ref_hashes)[TON_CELL_HASH_LEN],
                        const uint16_t *ref_depths,
                        size_t ref_count,
                        uint8_t out_hash[TON_CELL_HASH_LEN]);

#ifdef __cplusplus
}
#endif
