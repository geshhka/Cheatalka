#pragma once

// Strict Bag-of-Cells parser for one ordinary root cell.
// Hard limits are enforced; anything over a limit is rejected, never
// truncated. Exotic cells and merkle levels are rejected in v1.
// The parsed arena is a single static workspace (not reentrant): valid
// until the next ton_boc_parse() call. Single-threaded loop() usage only.

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define TON_BOC_MAX_LEN   4096
#define TON_BOC_MAX_CELLS 64
#define TON_BOC_MAX_DEPTH 32
#define TON_CELL_DATA_MAX 128  // 1023 bits, rounded up
#define TON_CELL_MAX_REFS 4

typedef struct {
    uint8_t data[TON_CELL_DATA_MAX];
    uint16_t bit_len;
    uint8_t ref_count;
    uint16_t refs[TON_CELL_MAX_REFS];  // arena indices, refs > own index
    uint16_t depth;
    uint8_t hash[32];
} TonCell;

typedef struct {
    TonCell cells[TON_BOC_MAX_CELLS];
    uint8_t cell_count;
    uint16_t root_index;
} TonBoc;

typedef enum {
    TON_BOC_OK = 0,
    TON_BOC_ERR_MAGIC,
    TON_BOC_ERR_TRUNCATED,
    TON_BOC_ERR_LIMIT,
    TON_BOC_ERR_EXOTIC,
    TON_BOC_ERR_DESCRIPTOR,
    TON_BOC_ERR_REF,
    TON_BOC_ERR_CRC,
    TON_BOC_ERR_TRAILING,
} TonBocError;

bool ton_boc_parse(const uint8_t *boc, size_t len,
                   const TonBoc **out_boc, TonBocError *out_err);
const TonBoc *ton_boc_current(void);

#ifdef __cplusplus
}
#endif
