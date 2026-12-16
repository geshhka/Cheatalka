#include "ton_message.h"

#include <string.h>

#include "ton_boc.h"
#include "ton_cell.h"
#include "ton_keys.h"
#include "ton_address.h"

namespace {

// ===== Helper functions (must be defined first) =====

struct Reader {
    const TonCell *cell;
    size_t bit_pos;
    size_t ref_pos;
};

bool read_bit(Reader &r, uint32_t *out) {
    if (r.bit_pos >= r.cell->bit_len) return false;
    const TonCell *c = r.cell;
    if (out) *out = (c->data[r.bit_pos >> 3] >> (7 - (r.bit_pos & 7))) & 1u;
    r.bit_pos++;
    return true;
}

bool read_uint(Reader &r, size_t bits, uint64_t *out) {
    uint64_t v = 0;
    for (size_t i = 0; i < bits; i++) {
        uint32_t b = 0;
        if (!read_bit(r, &b)) return false;
        v = (v << 1) | b;
    }
    if (out) *out = v;
    return true;
}

TonParseError read_coins(Reader &r, uint8_t out_be[16]) {
    uint64_t len64 = 0;
    if (!read_uint(r, 4, &len64)) return TON_PARSE_ERR_TRUNCATED;
    if (len64 > TON_COINS_MAX_LEN) return TON_PARSE_ERR_UNSUPPORTED;
    memset(out_be, 0, 16);
    for (uint64_t i = 0; i < len64; i++) {
        uint64_t byte = 0;
        if (!read_uint(r, 8, &byte)) return TON_PARSE_ERR_TRUNCATED;
        out_be[16 - len64 + i] = (uint8_t)byte;
    }
    return TON_PARSE_OK;
}

bool valid_utf8(const uint8_t *s, size_t len) {
    size_t i = 0;
    while (i < len) {
        uint8_t c = s[i];
        if (c < 0x80) {
            if (c < 0x20 || c == 0x7F) return false;
            i++;
            continue;
        }
        uint32_t cp = 0;
        size_t extra = 0;
        if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; extra = 1; if (cp < 2) return false; }
        else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; extra = 2; }
        else if ((c & 0xF8) == 0xF0) { cp = c & 0x0F; extra = 3; if (cp > 4) return false; }
        else return false;
        if (i + extra >= len) return false;
        for (size_t j = 1; j <= extra; j++) {
            if ((s[i + j] & 0xC0) != 0x80) return false;
            cp = (cp << 6) | (s[i + j] & 0x3F);
        }
        if (extra == 2 && cp < 0x800) return false;
        if (extra == 3 && cp < 0x10000) return false;
        if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return false;
        if (cp < 0x20 || cp == 0x7F) return false;
        i += extra + 1;
    }
    return true;
}

struct BodyView {
    const TonCell *cell;
    size_t bit_pos;
    size_t ref_pos;
};

TonParseError read_snake(const TonBoc *boc, BodyView view,
                         char *out, size_t out_cap, uint8_t *out_len) {
    const TonCell *cur = view.cell;
    size_t bit_pos = view.bit_pos;
    size_t ref_pos = view.ref_pos;
    size_t total = 0;
    for (;;) {
        const size_t remaining_refs =
            cur->ref_count >= ref_pos ? (size_t)cur->ref_count - ref_pos : 0;
        if (remaining_refs > 1) return TON_PARSE_ERR_UNSUPPORTED;
        if (bit_pos > cur->bit_len) return TON_PARSE_ERR_TRUNCATED;
        const size_t remaining_bits = cur->bit_len - bit_pos;
        if ((remaining_bits % 8) != 0) return TON_PARSE_ERR_COMMENT;
        const size_t seg_bytes = remaining_bits / 8;
        if (total + seg_bytes > TON_COMMENT_MAX) return TON_PARSE_ERR_UNSUPPORTED;
        if (total + seg_bytes + 1 > out_cap) return TON_PARSE_ERR_LIMIT;
        for (size_t i = 0; i < seg_bytes; i++) {
            uint32_t v = 0;
            for (int b = 0; b < 8; b++) {
                const size_t bp = bit_pos + i * 8 + (size_t)b;
                v = (v << 1) |
                    (uint32_t)((cur->data[bp >> 3] >> (7 - (bp & 7))) & 1u);
            }
            out[total++] = (char)(uint8_t)v;
        }
        if (remaining_refs == 0) break;
        cur = &boc->cells[cur->refs[ref_pos]];
        bit_pos = 0;
        ref_pos = 0;
    }
    out[total] = '\0';
    if (out_len) *out_len = (uint8_t)total;
    return TON_PARSE_OK;
}

TonParseError read_ext_action(Reader &r, TonExtAction *out) {
    uint64_t tag = 0;
    if (!read_uint(r, 8, &tag)) return TON_PARSE_ERR_TRUNCATED;
    memset(out, 0, sizeof(*out));
    out->tag = (uint8_t)tag;
    if (tag == TON_EXT_SET_PUBKEY_ENABLED) {
        uint64_t en = 0;
        if (!read_uint(r, 1, &en)) return TON_PARSE_ERR_TRUNCATED;
        out->is_enabled = en != 0;
        return TON_PARSE_OK;
    }
    if (tag != TON_EXT_ADD_EXTENSION && tag != TON_EXT_REMOVE_EXTENSION)
        return TON_PARSE_ERR_EXT_ACTION;
    // MsgAddress addr_std: '10' + anycast(0) + workchain(i8) + hash(256)
    uint64_t addr_type = 0;
    if (!read_uint(r, 2, &addr_type)) return TON_PARSE_ERR_TRUNCATED;
    if (addr_type != 2) return TON_PARSE_ERR_UNSUPPORTED;
    uint32_t bit = 0;
    if (!read_bit(r, &bit)) return TON_PARSE_ERR_TRUNCATED;
    if (bit != 0) return TON_PARSE_ERR_UNSUPPORTED;  // anycast
    uint64_t wc = 0;
    if (!read_uint(r, 8, &wc)) return TON_PARSE_ERR_TRUNCATED;
    out->dest_workchain = (int32_t)(int8_t)(uint8_t)wc;
    for (int i = 0; i < 32; i++) {
        uint64_t byte = 0;
        if (!read_uint(r, 8, &byte)) return TON_PARSE_ERR_TRUNCATED;
        out->dest_hash[i] = (uint8_t)byte;
    }
    return TON_PARSE_OK;
}


TonParseError parse_body(const TonBoc *boc, Reader &msg_reader,
                         TonTransfer *out) {
    uint32_t body_in_ref = 0;
    if (!read_bit(msg_reader, &body_in_ref)) return TON_PARSE_ERR_TRUNCATED;
    const TonCell *cell = msg_reader.cell;
    BodyView view{cell, 0, 0};

    if (body_in_ref) {
        // With a ref body, no bits may remain in the message cell: every
        // signed bit must belong to a parsed, displayed field.
        if (msg_reader.bit_pos != cell->bit_len)
            return TON_PARSE_ERR_UNSUPPORTED;
        if (msg_reader.ref_pos >= cell->ref_count)
            return TON_PARSE_ERR_TRUNCATED;
        const TonCell *body_cell =
            &boc->cells[cell->refs[msg_reader.ref_pos++]];
        if (msg_reader.ref_pos != cell->ref_count)
            return TON_PARSE_ERR_TRAILING;
        if (body_cell->bit_len == 0) {
            if (body_cell->ref_count != 0) return TON_PARSE_ERR_UNSUPPORTED;
            return TON_PARSE_OK;  // empty body cell: no comment
        }
        if (body_cell->bit_len < 32) return TON_PARSE_ERR_UNSUPPORTED;
        view = BodyView{body_cell, 32, 0};
        // Body must be exactly the opcode-0 snake: no bits before opcode.
        Reader br{body_cell, 0, 0};
        uint64_t opcode = 0;
        if (!read_uint(br, 32, &opcode)) return TON_PARSE_ERR_TRUNCATED;
        if (opcode != 0) return TON_PARSE_ERR_UNSUPPORTED;
    } else {
        const size_t rem_bits = cell->bit_len - msg_reader.bit_pos;
        const size_t rem_refs = cell->ref_count - msg_reader.ref_pos;
        if (rem_bits == 0 && rem_refs == 0) return TON_PARSE_OK;
        if (rem_bits < 32) return TON_PARSE_ERR_UNSUPPORTED;
        uint64_t opcode = 0;
        if (!read_uint(msg_reader, 32, &opcode)) return TON_PARSE_ERR_TRUNCATED;
        if (opcode != 0) return TON_PARSE_ERR_UNSUPPORTED;
        view = BodyView{cell, msg_reader.bit_pos, msg_reader.ref_pos};
    }

    uint8_t clen = 0;
    TonParseError e = read_snake(boc, view, out->comment,
                                 sizeof(out->comment), &clen);
    if (e != TON_PARSE_OK) return e;
    if (clen > 0 && (uint8_t)out->comment[0] == 0xFF)
        return TON_PARSE_ERR_UNSUPPORTED;  // binary comment marker
    if (!valid_utf8((const uint8_t *)out->comment, clen))
        return TON_PARSE_ERR_UNSUPPORTED;
    out->has_comment = true;
    out->comment_len = clen;
    return TON_PARSE_OK;
}

TonParseError parse_internal(const TonBoc *boc, uint16_t cell_index,
                             TonTransfer *out) {
    memset(out, 0, sizeof(*out));
    Reader r{&boc->cells[cell_index], 0, 0};
    uint32_t bit = 0;

    if (!read_bit(r, &bit)) return TON_PARSE_ERR_TRUNCATED;
    if (bit != 0) return TON_PARSE_ERR_UNSUPPORTED;  // must be internal
    if (!read_bit(r, &bit)) return TON_PARSE_ERR_TRUNCATED;
    out->ihr_disabled = bit != 0;
    if (!read_bit(r, &bit)) return TON_PARSE_ERR_TRUNCATED;
    out->bounce = bit != 0;
    if (!read_bit(r, &bit)) return TON_PARSE_ERR_TRUNCATED;
    if (bit != 0) return TON_PARSE_ERR_UNSUPPORTED;  // bounced must be 0

    // src: addr_none required for wallet outbound messages.
    uint64_t addr_type = 0;
    if (!read_uint(r, 2, &addr_type)) return TON_PARSE_ERR_TRUNCATED;
    if (addr_type != 0) return TON_PARSE_ERR_UNSUPPORTED;

    if (!read_uint(r, 2, &addr_type)) return TON_PARSE_ERR_TRUNCATED;
    if (addr_type != 2) return TON_PARSE_ERR_UNSUPPORTED;  // addr_std dest
    if (!read_bit(r, &bit)) return TON_PARSE_ERR_TRUNCATED;
    if (bit != 0) return TON_PARSE_ERR_UNSUPPORTED;  // anycast unsupported
    uint64_t wc = 0;
    if (!read_uint(r, 8, &wc)) return TON_PARSE_ERR_TRUNCATED;
    out->dest_workchain = (int32_t)(int8_t)(uint8_t)wc;
    for (int i = 0; i < 32; i++) {
        uint64_t byte = 0;
        if (!read_uint(r, 8, &byte)) return TON_PARSE_ERR_TRUNCATED;
        out->dest_hash[i] = (uint8_t)byte;
    }

    TonParseError e = read_coins(r, out->amount_be);
    if (e != TON_PARSE_OK) return e;
    if (!read_bit(r, &bit)) return TON_PARSE_ERR_TRUNCATED;
    if (bit != 0) return TON_PARSE_ERR_UNSUPPORTED;  // extra currencies dict

    e = read_coins(r, out->ihr_fee_be);
    if (e != TON_PARSE_OK) return e;
    e = read_coins(r, out->fwd_fee_be);
    if (e != TON_PARSE_OK) return e;

    uint64_t skip = 0;
    if (!read_uint(r, 64, &skip)) return TON_PARSE_ERR_TRUNCATED;
    out->created_lt = skip;
    if (!read_uint(r, 32, &skip)) return TON_PARSE_ERR_TRUNCATED;
    out->created_at = (uint32_t)skip;

    if (!read_bit(r, &bit)) return TON_PARSE_ERR_TRUNCATED;
    if (bit != 0) return TON_PARSE_ERR_UNSUPPORTED;  // state-init present

    return parse_body(boc, r, out);
}

void put_bits(uint8_t *buf, size_t bit_pos, uint64_t value, size_t count) {
    for (size_t i = 0; i < count; i++) {
        const size_t bp = bit_pos + i;
        const uint32_t b = (uint32_t)((value >> (count - 1 - i)) & 1u);
        if (b) buf[bp >> 3] |= (uint8_t)(1u << (7 - (bp & 7)));
    }
}

bool fail_with(TonParseError *err, TonParseError code) {
    if (err) *err = code;
    return false;
}


}  // namespace

static uint32_t ton_wallet_v5r1_context_int32(int32_t workchain, int32_t subwallet) {
    // isClientContext=1 | workchain(8) | walletVersion(8)=0 | subwallet(15)
    return (1u << 31) |
           ((uint32_t)(workchain & 0xFF) << 23) |
           ((uint32_t)(0) << 15) |
           ((uint32_t)subwallet & 0x7FFFu);
}

static uint32_t ton_wallet_v5r1_wallet_id(int32_t workchain, int32_t subwallet,
                                          int32_t networkGlobalId) {
    uint32_t context = (1u << 31) |
                       ((uint32_t)(workchain & 0xFF) << 23) |
                       ((uint32_t)(0) << 15) |
                       ((uint32_t)subwallet & 0x7FFFu);
    return (uint32_t)networkGlobalId ^ context;
}

static TonParseError read_wallet_id_context_v5r1(Reader &r, uint32_t *out_context) {
    uint64_t v = 0;
    if (!read_uint(r, 32, &v)) return TON_PARSE_ERR_TRUNCATED;
    *out_context = (uint32_t)v;
    return TON_PARSE_OK;
}

// V5R1 OutListExtended parsing (refs topology per @ton/core loadOutListExtendedV5R1):
// root bits: maybeRef(OutList) + hasExt bit + optional first ext action inline;
// root refs: [OutListPacked?, extRest?]. OutList node cell: bits tag+mode, refs [prev, outMsg].
TonParseError parse_out_list_extended_v5r1(Reader &r, const TonBoc *boc,
                                           TonSignRequest *out, bool external) {
    uint32_t has_list = 0;
    if (!read_bit(r, &has_list)) return TON_PARSE_ERR_TRUNCATED;
    if (has_list) {
        if (r.ref_pos >= r.cell->ref_count) return TON_PARSE_ERR_TRUNCATED;
        uint16_t node_idx = r.cell->refs[r.ref_pos++];
        uint8_t guard = 0;
        while (true) {
            if (++guard > TON_MAX_TRANSFERS + 1) return TON_PARSE_ERR_UNSUPPORTED;
            const TonCell *node = &boc->cells[node_idx];
            if (node->ref_count == 0) {
                if (node->bit_len != 0) return TON_PARSE_ERR_UNSUPPORTED;
                break;  // empty base node ends the list
            }
            if (node->ref_count != 2) return TON_PARSE_ERR_UNSUPPORTED;
            Reader nr{node, 0, 0};
            uint64_t tag = 0, mode = 0;
            if (!read_uint(nr, 32, &tag) || !read_uint(nr, 8, &mode))
                return TON_PARSE_ERR_TRUNCATED;
            if (tag != 0x0ec3c86d) return TON_PARSE_ERR_UNSUPPORTED;  // sendMsg only
            if (nr.bit_pos != node->bit_len) return TON_PARSE_ERR_UNSUPPORTED;
            if (external && ((mode & 2u) == 0)) return TON_PARSE_ERR_UNSUPPORTED;
            // Only PAY_GAS_SEPARATELY(1)|IGNORE_ERRORS(2) allowed: reject
            // carry-all-balance / carry-incoming / destroy-if-zero bits so
            // the displayed amount cannot differ from what actually moves.
            if ((mode & ~0x03u) != 0) return TON_PARSE_ERR_UNSUPPORTED;
            if (out->transfer_count >= TON_MAX_TRANSFERS)
                return TON_PARSE_ERR_UNSUPPORTED;
            TonTransfer *t = &out->transfers[out->transfer_count];
            TonParseError e = parse_internal(boc, node->refs[1], t);
            if (e != TON_PARSE_OK) return e;
            t->mode = (uint8_t)mode;
            out->transfer_count++;
            node_idx = node->refs[0];
        }
    }

    uint32_t has_ext = 0;
    if (!read_bit(r, &has_ext)) return TON_PARSE_ERR_TRUNCATED;
    if (has_ext) {
        if (out->ext_actions.count >= TON_MAX_EXT_ACTIONS)
            return TON_PARSE_ERR_UNSUPPORTED;
        TonParseError e =
            read_ext_action(r, &out->ext_actions.actions[out->ext_actions.count++]);
        if (e != TON_PARSE_OK) return e;
        // Remaining extended actions: root refs -> chain cells (action bits + [next]).
        while (r.ref_pos < r.cell->ref_count) {
            uint16_t cell_idx = r.cell->refs[r.ref_pos++];
            uint8_t guard = 0;
            while (true) {
                if (++guard > TON_MAX_EXT_ACTIONS + 1) return TON_PARSE_ERR_UNSUPPORTED;
                Reader er{&boc->cells[cell_idx], 0, 0};
                if (out->ext_actions.count >= TON_MAX_EXT_ACTIONS)
                    return TON_PARSE_ERR_UNSUPPORTED;
                e = read_ext_action(
                    er, &out->ext_actions.actions[out->ext_actions.count++]);
                if (e != TON_PARSE_OK) return e;
                if (er.bit_pos != er.cell->bit_len) return TON_PARSE_ERR_UNSUPPORTED;
                if (er.cell->ref_count == 0) break;
                if (er.cell->ref_count != 1) return TON_PARSE_ERR_UNSUPPORTED;
                cell_idx = er.cell->refs[0];
            }
            break;  // whole rest-chain consumed from the single root ref
        }
    }
    return TON_PARSE_OK;
}

TonParseError parse_sign_message_v5r1(const TonBoc *boc, uint16_t cell_index,
                                      TonSignRequest *out) {
    memset(out, 0, sizeof(*out));
    out->version = TON_WALLET_V5R1;

    const TonCell *root = &boc->cells[cell_index];
    out->root_index = cell_index;
    Reader r{root, 0, 0};

    uint64_t opcode = 0;
    if (!read_uint(r, 32, &opcode)) return TON_PARSE_ERR_TRUNCATED;
    if (opcode != 0x7369676e && opcode != 0x73696e74)
        return TON_PARSE_ERR_UNSUPPORTED;
    out->opcode = (uint32_t)opcode;
    const bool external = opcode == 0x7369676e;

    uint64_t wallet_id = 0;
    if (!read_uint(r, 32, &wallet_id)) return TON_PARSE_ERR_TRUNCATED;
    out->wallet_id = (uint32_t)wallet_id;

    uint64_t timeout_or_ones = 0;
    if (!read_uint(r, 32, &timeout_or_ones)) return TON_PARSE_ERR_TRUNCATED;

    uint64_t seqno = 0;
    if (!read_uint(r, 32, &seqno)) return TON_PARSE_ERR_TRUNCATED;
    out->seqno = (uint32_t)seqno;
    if (seqno == 0) {
        if (timeout_or_ones != 0xFFFFFFFFull) return TON_PARSE_ERR_UNSUPPORTED;
        out->valid_until = 0;
    } else {
        out->valid_until = (uint32_t)timeout_or_ones;
    }

    TonParseError e = parse_out_list_extended_v5r1(r, boc, out, external);
    if (e != TON_PARSE_OK) return e;

    if (r.bit_pos != r.cell->bit_len || r.ref_pos != r.cell->ref_count)
        return TON_PARSE_ERR_TRAILING;
    if (out->transfer_count + out->ext_actions.count == 0)
        return TON_PARSE_ERR_UNSUPPORTED;

    // Sign the parsed root cell as-is: its BoC-computed hash is the
    // signing hash (no reconstruction, so display == signed by construction).
    memcpy(out->signing_hash, root->hash, TON_CELL_HASH_LEN);
    return TON_PARSE_OK;
}


bool ton_parse_sign_request(const uint8_t *boc_bytes, size_t len,
                            uint32_t expected_wallet_id,
                            TonWalletVersion version,
                            TonSignRequest *out, TonParseError *out_err) {
    if (out_err) *out_err = TON_PARSE_OK;
    if (!boc_bytes || !out) return fail_with(out_err, TON_PARSE_ERR_TRUNCATED);
    memset(out, 0, sizeof(*out));

    const TonBoc *boc = nullptr;
    TonBocError boc_err = TON_BOC_OK;
    if (!ton_boc_parse(boc_bytes, len, &boc, &boc_err))
        return fail_with(out_err, TON_PARSE_ERR_BOC);

    if (version == TON_WALLET_V5R1) {
        TonParseError e = parse_sign_message_v5r1(boc, boc->root_index, out);
        if (e != TON_PARSE_OK) return fail_with(out_err, e);

        if (out->wallet_id != expected_wallet_id)
            return fail_with(out_err, TON_PARSE_ERR_WALLET_ID);

        out->version = TON_WALLET_V5R1;

        // signing_hash already set to the root cell hash by the parser.
        return true;
    }

    // V4R2 parsing (existing)

    const TonCell *root = &boc->cells[boc->root_index];
    out->root_index = boc->root_index;
    Reader r{root, 0, 0};
    uint64_t v = 0;
    if (!read_uint(r, 32, &v)) return fail_with(out_err, TON_PARSE_ERR_TRUNCATED);
    out->wallet_id = (uint32_t)v;
    if (out->wallet_id != expected_wallet_id)
        return fail_with(out_err, TON_PARSE_ERR_WALLET_ID);
    if (!read_uint(r, 32, &v)) return fail_with(out_err, TON_PARSE_ERR_TRUNCATED);
    out->valid_until = (uint32_t)v;
    if (!read_uint(r, 32, &v)) return fail_with(out_err, TON_PARSE_ERR_TRUNCATED);
    out->seqno = (uint32_t)v;
    if (!read_uint(r, 8, &v)) return fail_with(out_err, TON_PARSE_ERR_TRUNCATED);
    if (v != 0) return fail_with(out_err, TON_PARSE_ERR_UNSUPPORTED);

    uint8_t count = 0;
    while (r.ref_pos < root->ref_count) {
        if (count >= TON_MAX_TRANSFERS)
            return fail_with(out_err, TON_PARSE_ERR_UNSUPPORTED);
        uint64_t mode = 0;
        if (!read_uint(r, 8, &mode))
            return fail_with(out_err, TON_PARSE_ERR_TRUNCATED);
        TonTransfer *t = &out->transfers[count];
        TonParseError e = parse_internal(boc, root->refs[r.ref_pos], t);
        if (e != TON_PARSE_OK) return fail_with(out_err, e);
        t->mode = (uint8_t)mode;
        r.ref_pos++;
        count++;
    }
    if (count == 0) return fail_with(out_err, TON_PARSE_ERR_UNSUPPORTED);
    if (r.bit_pos != root->bit_len)
        return fail_with(out_err, TON_PARSE_ERR_TRAILING);
    out->transfer_count = count;

    memset(out->signing_bits, 0, sizeof(out->signing_bits));
    put_bits(out->signing_bits, 0, out->wallet_id, 32);
    put_bits(out->signing_bits, 32, out->valid_until, 32);
    put_bits(out->signing_bits, 64, out->seqno, 32);
    put_bits(out->signing_bits, 96, 0, 8);
    for (uint8_t i = 0; i < count; i++)
        put_bits(out->signing_bits, 104 + (size_t)i * 8,
                 out->transfers[i].mode, 8);
    out->signing_bit_len = (uint16_t)(104 + (size_t)count * 8);

    uint8_t child_hashes[TON_MAX_TRANSFERS][TON_CELL_HASH_LEN];
    uint16_t child_depths[TON_MAX_TRANSFERS];
    for (uint8_t i = 0; i < count; i++) {
        const TonCell *child = &boc->cells[root->refs[i]];
        memcpy(child_hashes[i], child->hash, TON_CELL_HASH_LEN);
        child_depths[i] = child->depth;
    }
    if (!ton_cell_repr_hash(out->signing_bits, out->signing_bit_len,
                            child_hashes, child_depths, count,
                            out->signing_hash))
        return fail_with(out_err, TON_PARSE_ERR_BOC);
    if (memcmp(out->signing_hash, boc->cells[boc->root_index].hash, TON_CELL_HASH_LEN) != 0)
        return fail_with(out_err, TON_PARSE_ERR_BOC);

    out->version = TON_WALLET_V4R2;
    return true;
}

bool ton_sign_request_sign(const TonSignRequest *req,
                           const uint8_t priv_seed[32],
                           uint8_t out_sig[64], TonParseError *out_err) {
    if (out_err) *out_err = TON_PARSE_OK;
    if (!req || !priv_seed || !out_sig) return fail_with(out_err, TON_PARSE_ERR_TRUNCATED);

    if (req->version == TON_WALLET_V5R1) {
        // V5R1: packSignatureToTail (message || signature)
        uint8_t signing_hash[32];
        memcpy(signing_hash, req->signing_hash, 32);
        return ton_ed25519_sign(priv_seed, signing_hash, 32, out_sig);
    }
    return ton_ed25519_sign(priv_seed, req->signing_hash, 32, out_sig);
}

bool ton_signed_body_hash(const TonSignRequest *req, const uint8_t sig[64],
                          uint8_t out_hash[32]) {
    if (!req || !sig || !out_hash) return false;

    if (req->version == TON_WALLET_V5R1) {
        // V5R1: packSignatureToTail: signed cell = root bits || signature,
        // refs = the root cell's refs in their original order.
        const TonBoc *boc = ton_boc_current();
        if (!boc) return false;
        const TonCell *root = &boc->cells[req->root_index];
        if (root->bit_len + 512 > 1023) return false;
        if (root->ref_count > 4) return false;
        uint8_t bits[128];
        memset(bits, 0, sizeof(bits));
        memcpy(bits, root->data, (root->bit_len + 7) / 8);
        for (int i = 0; i < 64; i++)
            put_bits(bits, root->bit_len + (size_t)i * 8, sig[i], 8);
        uint8_t child_hashes[4][TON_CELL_HASH_LEN];
        uint16_t child_depths[4];
        for (uint8_t i = 0; i < root->ref_count; i++) {
            const TonCell *child = &boc->cells[root->refs[i]];
            memcpy(child_hashes[i], child->hash, TON_CELL_HASH_LEN);
            child_depths[i] = child->depth;
        }
        bool ok = ton_cell_repr_hash(bits, root->bit_len + 512, child_hashes,
                                     child_depths, root->ref_count, out_hash);
        ton_secure_wipe(bits, sizeof(bits));
        return ok;
    }

    // V4R2: packSignatureToFront (signature || message)
    const TonBoc *boc = ton_boc_current();
    if (!boc) return false;
    const TonCell *root = &boc->cells[req->root_index];

    uint8_t bits[64 + 17];
    memset(bits, 0, sizeof(bits));
    memcpy(bits, sig, 64);
    const size_t sign_bytes = (req->signing_bit_len + 7) / 8;
    memcpy(bits + 64, req->signing_bits, sign_bytes);

    uint8_t child_hashes[TON_MAX_TRANSFERS][TON_CELL_HASH_LEN];
    uint16_t child_depths[TON_MAX_TRANSFERS];
    for (uint8_t i = 0; i < req->transfer_count; i++) {
        const TonCell *child = &boc->cells[root->refs[i]];
        memcpy(child_hashes[i], child->hash, TON_CELL_HASH_LEN);
        child_depths[i] = child->depth;
    }
    bool ok = ton_cell_repr_hash(bits, (size_t)512 + req->signing_bit_len,
                                 child_hashes, child_depths,
                                 req->transfer_count, out_hash);
    ton_secure_wipe(bits, sizeof(bits));
    return ok;
}

