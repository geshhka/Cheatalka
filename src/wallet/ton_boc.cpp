#include "ton_boc.h"

#include <string.h>

#include "ton_cell.h"
#include "ton_keys.h"

namespace {

TonBoc g_boc;
bool g_boc_valid = false;

// CRC32C (Castagnoli), reflected polynomial 0x82F63B78, init/xorout 0xFFFFFFFF.
uint32_t crc32c(const uint8_t *data, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc & 1u) ? (0x82F63B78u ^ (crc >> 1)) : (crc >> 1);
        }
    }
    return crc ^ 0xFFFFFFFFu;
}

uint32_t read_be(const uint8_t *p, size_t n) {
    uint32_t v = 0;
    for (size_t i = 0; i < n; i++) v = (v << 8) | p[i];
    return v;
}

bool fail(TonBocError *err, TonBocError code) {
    if (err) *err = code;
    g_boc_valid = false;
    return false;
}

}  // namespace

const TonBoc *ton_boc_current(void) {
    return g_boc_valid ? &g_boc : nullptr;
}

bool ton_boc_parse(const uint8_t *boc, size_t len,
                   const TonBoc **out_boc, TonBocError *out_err) {
    if (out_boc) *out_boc = nullptr;
    g_boc_valid = false;
    if (!boc || len == 0) return fail(out_err, TON_BOC_ERR_TRUNCATED);
    if (len > TON_BOC_MAX_LEN) return fail(out_err, TON_BOC_ERR_LIMIT);
    if (len < 9) return fail(out_err, TON_BOC_ERR_TRUNCATED);
    if (boc[0] != 0xB5 || boc[1] != 0xEE || boc[2] != 0x9C || boc[3] != 0x72)
        return fail(out_err, TON_BOC_ERR_MAGIC);

    const uint8_t flags = boc[4];
    const bool has_idx = (flags & 0x80) != 0;
    const bool has_crc = (flags & 0x40) != 0;
    if ((flags & 0x38) != 0) return fail(out_err, TON_BOC_ERR_DESCRIPTOR);
    const size_t size_bytes = flags & 0x07;
    if (size_bytes == 0 || size_bytes > 4)
        return fail(out_err, TON_BOC_ERR_LIMIT);

    size_t effective_len = len;
    if (has_crc) {
        if (len < 13) return fail(out_err, TON_BOC_ERR_TRUNCATED);
        effective_len = len - 4;
        uint32_t stored = (uint32_t)boc[effective_len] |
                          ((uint32_t)boc[effective_len + 1] << 8) |
                          ((uint32_t)boc[effective_len + 2] << 16) |
                          ((uint32_t)boc[effective_len + 3] << 24);
        if (crc32c(boc, effective_len) != stored)
            return fail(out_err, TON_BOC_ERR_CRC);
    }

    // Header after magic: flags byte, off_bytes byte, then
    // cells/roots/absent (size_bytes each) and total_size (off_bytes).
    const size_t off_bytes = boc[5];
    if (off_bytes == 0 || off_bytes > 4) return fail(out_err, TON_BOC_ERR_LIMIT);
    const size_t header_fields = 6 + 3 * size_bytes + off_bytes;
    if (effective_len < header_fields) return fail(out_err, TON_BOC_ERR_TRUNCATED);
    const uint32_t cell_count = read_be(boc + 6, size_bytes);
    const uint32_t root_count = read_be(boc + 6 + size_bytes, size_bytes);
    const uint32_t absent_count = read_be(boc + 6 + 2 * size_bytes, size_bytes);
    const uint32_t total_size = read_be(boc + 6 + 3 * size_bytes, off_bytes);
    if (cell_count == 0 || cell_count > TON_BOC_MAX_CELLS)
        return fail(out_err, TON_BOC_ERR_LIMIT);
    if (root_count != 1 || absent_count != 0)
        return fail(out_err, TON_BOC_ERR_DESCRIPTOR);
    if (total_size > TON_BOC_MAX_LEN) return fail(out_err, TON_BOC_ERR_LIMIT);

    size_t pos = header_fields;
    if (effective_len < pos + size_bytes) return fail(out_err, TON_BOC_ERR_TRUNCATED);
    const uint32_t root_index = read_be(boc + pos, size_bytes);
    pos += size_bytes;
    if (root_index >= cell_count) return fail(out_err, TON_BOC_ERR_REF);
    if (has_idx) pos += (size_t)cell_count * off_bytes;
    if (pos + total_size != effective_len)
        return fail(out_err, TON_BOC_ERR_TRAILING);

    memset(&g_boc, 0, sizeof(g_boc));
    uint32_t cell_offsets[TON_BOC_MAX_CELLS];
    size_t offset = pos;
    for (uint32_t i = 0; i < cell_count; i++) {
        cell_offsets[i] = (uint32_t)(offset - pos);
        if (offset + 2 > effective_len) return fail(out_err, TON_BOC_ERR_TRUNCATED);
        const uint8_t d1 = boc[offset];
        const uint8_t d2 = boc[offset + 1];
        if ((d1 & 0x08) != 0) return fail(out_err, TON_BOC_ERR_EXOTIC);
        if ((d1 & 0xF0) != 0) return fail(out_err, TON_BOC_ERR_EXOTIC);
        const uint8_t ref_count = d1 & 0x07;
        if (ref_count > TON_CELL_MAX_REFS) return fail(out_err, TON_BOC_ERR_LIMIT);
        const size_t full_bytes = d2 >> 1;
        const bool partial = (d2 & 1) != 0;
        const size_t data_bytes = full_bytes + (partial ? 1 : 0);
        if (data_bytes > TON_CELL_DATA_MAX) return fail(out_err, TON_BOC_ERR_LIMIT);
        const size_t cell_bytes = 2 + data_bytes + (size_t)ref_count * size_bytes;
        if (offset + cell_bytes > effective_len)
            return fail(out_err, TON_BOC_ERR_TRUNCATED);

        TonCell *cell = &g_boc.cells[i];
        memset(cell, 0, sizeof(*cell));
        cell->ref_count = ref_count;
        if (data_bytes > 0)
            memcpy(cell->data, boc + offset + 2, data_bytes);
        if (partial) {
            const uint8_t last = cell->data[data_bytes - 1];
            if (last == 0) return fail(out_err, TON_BOC_ERR_DESCRIPTOR);
            size_t tz = 0;
            while (tz < 8 && ((last >> tz) & 1u) == 0) tz++;
            if (tz >= 7) return fail(out_err, TON_BOC_ERR_DESCRIPTOR);
            const size_t valid_last = 7 - tz;
            cell->bit_len = (uint16_t)(full_bytes * 8 + valid_last);
            cell->data[data_bytes - 1] =
                (uint8_t)(last & (uint8_t)(0xFFu << (8 - valid_last)));
        } else {
            cell->bit_len = (uint16_t)(full_bytes * 8);
        }
        if (cell->bit_len > TON_CELL_MAX_BITS)
            return fail(out_err, TON_BOC_ERR_LIMIT);
        for (uint8_t r = 0; r < ref_count; r++) {
            const uint32_t ref_idx =
                read_be(boc + offset + 2 + data_bytes + (size_t)r * size_bytes,
                        size_bytes);
            if (ref_idx >= cell_count || ref_idx <= i)
                return fail(out_err, TON_BOC_ERR_REF);
            cell->refs[r] = (uint16_t)ref_idx;
        }
        offset += cell_bytes;
    }
    if (offset != effective_len) return fail(out_err, TON_BOC_ERR_TRAILING);

    if (has_idx) {
        // Accept start-of-cell offsets (spec) and cumulative end offsets
        // (@ton/core writer). The index never guides parsing in this parser.
        const size_t idx_base = header_fields + size_bytes;  // root_count == 1
        for (uint32_t i = 0; i < cell_count; i++) {
            const uint32_t entry =
                read_be(boc + idx_base + (size_t)i * off_bytes, off_bytes);
            const uint32_t start = cell_offsets[i];
            const uint32_t end =
                (i + 1 < cell_count) ? cell_offsets[i + 1] : total_size;
            if (entry != start && entry != end)
                return fail(out_err, TON_BOC_ERR_DESCRIPTOR);
        }
    }

    // Every cell must be reachable from the root.
    {
        bool seen[TON_BOC_MAX_CELLS] = {};
        uint16_t stack[TON_BOC_MAX_CELLS];
        size_t sp = 0;
        stack[sp++] = (uint16_t)root_index;
        seen[root_index] = true;
        while (sp > 0) {
            const uint16_t cur = stack[--sp];
            const TonCell *c = &g_boc.cells[cur];
            for (uint8_t r = 0; r < c->ref_count; r++) {
                if (!seen[c->refs[r]]) {
                    seen[c->refs[r]] = true;
                    stack[sp++] = c->refs[r];
                }
            }
        }
        for (uint32_t i = 0; i < cell_count; i++)
            if (!seen[i]) return fail(out_err, TON_BOC_ERR_DESCRIPTOR);
    }

    // Depths/hashes bottom-up: refs always point to higher indices.
    for (int64_t i = (int64_t)cell_count - 1; i >= 0; i--) {
        TonCell *cell = &g_boc.cells[i];
        uint16_t depth = 0;
        uint8_t child_hashes[TON_CELL_MAX_REFS][TON_CELL_HASH_LEN];
        uint16_t child_depths[TON_CELL_MAX_REFS];
        for (uint8_t r = 0; r < cell->ref_count; r++) {
            const TonCell *child = &g_boc.cells[cell->refs[r]];
            memcpy(child_hashes[r], child->hash, TON_CELL_HASH_LEN);
            child_depths[r] = child->depth;
            const uint16_t cand = (uint16_t)(child->depth + 1);
            if (cand > depth) depth = cand;
        }
        if (depth > TON_BOC_MAX_DEPTH) return fail(out_err, TON_BOC_ERR_LIMIT);
        cell->depth = depth;
        if (!ton_cell_repr_hash(cell->data, cell->bit_len,
                                cell->ref_count ? child_hashes : nullptr,
                                cell->ref_count ? child_depths : nullptr,
                                cell->ref_count, cell->hash)) {
            ton_secure_wipe(&g_boc, sizeof(g_boc));
            return fail(out_err, TON_BOC_ERR_DESCRIPTOR);
        }
    }

    g_boc.cell_count = (uint8_t)cell_count;
    g_boc.root_index = (uint16_t)root_index;
    g_boc_valid = true;
    if (out_boc) *out_boc = &g_boc;
    if (out_err) *out_err = TON_BOC_OK;
    return true;
}
