"""Manual on-board test scenario for the mainnet desktop client.

Run on a PC with the board connected; the ONLY confirmation is the physical
hold of OK on the device screen (1.5 s). Prints statuses, addresses, amounts
and hashes only - never secrets.
"""

import argparse
import sys
import time

import ton_broadcast as tb
import ton_http as th
import ton_protocol as tp


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", required=True)
    ap.add_argument("--dest", required=True)
    ap.add_argument("--amount-ton", default="0.05")
    ap.add_argument("--comment", default="pc app test")
    ap.add_argument("--seqno", default="")
    args = ap.parse_args()

    def log(msg):
        print("[%s] %s" % (time.strftime("%H:%M:%S"), msg), flush=True)

    dev = tp.Device(args.port)
    log("PING ...")
    if not dev.ping():
        log("FAIL: no PONG")
        return 1
    info = dev.get_address()
    log("device: %s network_id=%d ver=%d" % (info["raw"], info["network_id"], info["ver"]))
    if info["network_id"] != tp.BROADCAST_NETWORK:
        log("FAIL: device network is not mainnet; abort")
        return 1

    wc, hash_hex, _ = tp.parse_addr_input(args.dest)
    dest_raw = "%d:%s" % (wc, hash_hex)
    nano = tp.parse_ton_to_nano(args.amount_ton)
    comment = tp.check_comment(args.comment)
    try:
        seqno = int(args.seqno) if args.seqno.strip() else (th.fetch_seqno(info["raw"]) or 0)
    except ValueError:
        log("FAIL: seqno must be an integer")
        return 1
    state = th.recipient_state(dest_raw)
    bounce = state == "active"
    log("recipient %s state=%s bounce=%s amount=%d nano comment=%r seqno=%d"
        % (dest_raw, state, bounce, nano, comment.decode(), seqno))

    boc_hex, cell_hash = tb.build_signing_boc(dest_raw, nano, comment.decode(), seqno,
                                              bounce=bounce, network_id=info["network_id"])
    log("signing cell hash %s; sending SIGN_TX, wait for the hold on the device (60 s)"
        % cell_hash)
    try:
        res = dev.sign_tx(bytes.fromhex(boc_hex), recip_uninit=(state != "active"), timeout=70)
    except tp.TimeoutError_:
        if "PIN_REQUIRED" in dev.text or "LOCKED" in dev.text:
            log("плата ждёт PIN/разблокировки: разблокируйте кошелёк на клавиатуре платы и повторите")
            return 2
        log("FAIL: no SIGN_TX result (timeout)")
        return 1
    kind = res[0]
    if kind == "err":
        log("FAIL: ERR_PARSE code %d (%s)" % (res[1], tp.ERR_NAMES.get(res[1], "?")))
        return 1
    if kind == "rejected":
        log("REJECTED on device")
        return 1
    if kind == "timeout":
        log("TIMEOUT on device (60 s, no hold)")
        return 1
    sig_hex, bh_hex = res[1].hex(), res[2].hex()
    log("device signature bodyhash %s" % bh_hex)
    assembled = tb.node_json("assemble_signed.mjs", boc_hex, sig_hex)
    if not tp.verify_bodyhash(boc_hex, sig_hex, bh_hex, tb.ROOT,
                              assembler=lambda b, s: assembled):
        log("FAIL: bodyhash mismatch, broadcast blocked")
        return 1
    log("bodyhash match: True")
    tp.assert_network(info["network_id"])
    lt_before = th.prev_lt(info["raw"])
    tx, wrapped = tb.broadcast_and_track(assembled["boc_hex"], info["raw"],
                                         info["pubkey"], lt_before)
    if tx is None:
        log("sent to mainnet; transaction not observed within 60 s")
        return 0
    log("tx hash: %s" % th.tx_hash_hex(tx))
    log("tonviewer: %s" % th.tonviewer_tx(tx))
    return 0


if __name__ == "__main__":
    sys.exit(main())