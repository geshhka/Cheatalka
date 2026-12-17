"""toncenter testnet v2 HTTP helpers for the desktop app (read-only + sendBoc).

No API key is used or stored. Every helper refuses to run against mainnet:
the module only ever talks to testnet.toncenter.com.
"""

import base64
import json
import urllib.parse
import urllib.request

BASE = "https://testnet.toncenter.com/api/v2/"
TONVIEWER = "https://testnet.tonviewer.com"


class HttpError(Exception):
    pass


def _req(url: str, body: bytes = None):
    req = urllib.request.Request(url, data=body,
                                 headers={"Content-Type": "application/json"}
                                 if body else {})
    try:
        with urllib.request.urlopen(req, timeout=20) as r:
            d = json.loads(r.read().decode())
    except Exception as e:
        raise HttpError("toncenter request failed: %s" % e)
    if not d.get("ok"):
        raise HttpError("toncenter error: %s" % json.dumps(d.get("error"))[:200])
    return d.get("result")


def recipient_state(addr_raw: str) -> str:
    return _req(BASE + "getAddressState?" + urllib.parse.urlencode({"address": addr_raw}))


def wallet_info(addr_raw: str) -> dict:
    return _req(BASE + "getWalletInformation?" + urllib.parse.urlencode({"address": addr_raw}))


def fetch_seqno(addr_raw: str):
    info = wallet_info(addr_raw) or {}
    seq = info.get("seqno")
    if seq is None:
        return None
    return int(seq)


def prev_lt(addr_raw: str) -> int:
    info = wallet_info(addr_raw) or {}
    tx = info.get("last_transaction_id") or {}
    return int(tx.get("lt") or 0)


def send_boc(boc: bytes) -> dict:
    body = json.dumps({"boc": base64.b64encode(boc).decode()}).encode()
    return _req(BASE + "sendBoc", body) or {}


def tx_after(addr_raw: str, lt_before: int):
    res = _req(BASE + "getTransactions?" +
               urllib.parse.urlencode({"address": addr_raw, "limit": 10}))
    for tx in res or []:
        tid = tx.get("transaction_id") or {}
        lt = int(tid.get("lt") or 0)
        if lt > lt_before:
            return tx
    return None


def tx_hash_hex(tx: dict) -> str:
    h = (tx.get("transaction_id") or {}).get("hash") or ""
    try:
        return base64.b64decode(h).hex()
    except Exception:
        return h


def tonviewer_tx(tx: dict) -> str:
    return TONVIEWER + "/transaction/" + tx_hash_hex(tx)