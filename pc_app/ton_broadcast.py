"""Shared BoC build / wrap / broadcast helpers for the desktop app.

All helpers shell out to the existing ton-check node scripts (no protocol
invention) and never touch keys: the app only moves unsigned/signed BOC bytes
that the device produced or received.
"""

import json
import os
import subprocess
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


class NodeError(Exception):
    pass


def node_json(script_rel: str, *args):
    out = subprocess.run(["node", script_rel, *args], cwd=os.path.join(ROOT, "ton-check"),
                         capture_output=True, text=True, timeout=60)
    if out.returncode != 0:
        raise NodeError("node helper failed: %s" % out.stderr.strip()[-300:])
    return json.loads(out.stdout.strip().splitlines()[-1])


def build_signing_boc(dest_raw: str, nano: int, comment: str, seqno: int,
                      jetton: bool = False, bounce: bool = False,
                      network_id: int = -3):
    res = node_json("gen_sign_boc.mjs", dest_raw, str(nano), comment, str(seqno),
                    "1" if jetton else "0", "1" if bounce else "0", str(network_id))
    return res["boc_hex"], res["hash"]


def wrap_external(wallet_raw: str, pubkey_hex: str, signed_boc_hex: str,
                  with_init: bool) -> str:
    res = node_json("wrap_external.mjs", wallet_raw, pubkey_hex, signed_boc_hex,
                    "1" if with_init else "0")
    return res["boc_hex"]


def wallet_initialized(wallet_raw: str) -> bool:
    import ton_http
    info = ton_http.wallet_info(wallet_raw) or {}
    return bool(info.get("wallet"))


def broadcast_and_track(signed_boc_hex: str, wallet_raw: str, pubkey_hex: str,
                        lt_before: int, poll_s: float = 60.0):
    import ton_http
    with_init = not wallet_initialized(wallet_raw)
    wrapped = wrap_external(wallet_raw, pubkey_hex, signed_boc_hex, with_init)
    ton_http.send_boc(bytes.fromhex(wrapped))
    t0 = time.time()
    while time.time() - t0 < poll_s:
        tx = ton_http.tx_after(wallet_raw, lt_before)
        if tx:
            return tx, wrapped
        time.sleep(3)
    return None, wrapped