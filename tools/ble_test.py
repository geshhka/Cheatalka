#!/usr/bin/env python3
"""BLE GATT test client for the ESP32-C3 board (Nordic UART Service transport).

Self-contained: CRC16 + TN frame builder/parser are inline. Uses `bleak`.

Protocol (same TN frame protocol as the USB-serial transport, see
docs/BLE_GUIDE.md):

    frame = 'T','N', ver=1, cmd, id, len u16 LE, payload,
            crc16-CCITT-FALSE (init 0xFFFF, little-endian) over ver..payload

    0x01 PING        (empty payload)      -> 0x81 payload b"PONG"
    0x02 GET_ADDRESS (empty payload)      -> 0x82 payload 70 bytes:
            [0]=ver [1]=workchain i8 [2:34]=addr hash [34:66]=pubkey
            [66:70]=network_id i32 LE     (or 0x86 [error code])
    0x03 SIGN_TX [recipient_uninit byte][unsigned BoC]
                                           -> 0x83 (96 B: sig64 + bodyhash32)
                                              / 0x84 rejected on device
                                              / 0x85 timeout (no hold)
                                              / 0x86 [error code]

Security: this tool never accepts, stores or prints secrets (no mnemonic,
no private key, no PIN - the protocol does not carry any). SIGN_TX is only
sent when --sign-demo is passed, and only to demonstrate that on-device
confirmation still requires a physical hold of the OK button; this script
never confirms anything automatically.
"""

import argparse
import asyncio
import sys

try:
    from bleak import BleakClient, BleakScanner
    from bleak.exc import BleakError
except ImportError:  # pragma: no cover
    print("[FAIL] bleak is not installed. Run: python -m pip install bleak")
    sys.exit(1)

NUS_SERVICE = "6e400000-b5a3-f393-e0a9-e50e24dcca9e"
NUS_TX_CHAR = "6e400003-b5a3-f393-e0a9-e50e24dcca9e"  # notify: board -> PC
NUS_RX_CHAR = "6e400002-b5a3-f393-e0a9-e50e24dcca9e"  # write:   PC -> board

FRAME_LEN_MAX = 4096

ERR_NAMES = {
    1: "frame crc",
    2: "sign parse / wallet_id",
    3: "unknown command",
    4: "frame too large",
    5: "busy / pending",
    6: "frame version",
    250: "no wallet on device",
}


# --------------------------------------------------------------------------
# TN frame protocol (self-contained; mirrors the firmware fr_* code)
# --------------------------------------------------------------------------

def crc16_ccitt_false(data: bytes) -> int:
    """CRC16-CCITT-FALSE: init 0xFFFF, poly 0x1021, no reflection."""
    crc = 0xFFFF
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if crc & 0x8000 else (crc << 1) & 0xFFFF
    return crc


def build_frame(cmd: int, fid: int, payload: bytes = b"") -> bytes:
    hdr = bytes([1, cmd, fid & 0xFF, len(payload) & 0xFF, (len(payload) >> 8) & 0xFF])
    crc = crc16_ccitt_false(hdr + payload)
    return b"TN" + hdr + payload + crc.to_bytes(2, "little")


class FrameParser:
    """Streaming TN frame parser. feed() accepts arbitrary chunk boundaries
    (BLE notifications may split or coalesce frames)."""

    def __init__(self):
        self.state = 0
        self.hdr = bytearray()
        self.payload = bytearray()
        self.need = 0

    def feed(self, data):
        out = []
        for b in data:
            if self.state == 0:
                if b == 0x54:  # 'T'
                    self.state = 1
                continue
            if self.state == 1:
                self.state = 2 if b == 0x4E else 0  # 'N'
                continue
            if self.state == 2:
                self.hdr = bytearray([b])
                self.state = 3
                continue
            if self.state == 3:
                self.hdr.append(b)
                if len(self.hdr) >= 5:
                    self.need = self.hdr[3] | (self.hdr[4] << 8)
                    if self.need > FRAME_LEN_MAX:
                        self.state = 0
                        continue
                    self.payload = bytearray()
                    self.state = 4 if self.need else 6
                continue
            if self.state == 4:
                self.payload.append(b)
                if len(self.payload) >= self.need:
                    self.state = 5
                continue
            if self.state == 5:
                self.payload.append(b)
                if len(self.payload) >= self.need + 2:
                    body = bytes(self.hdr + self.payload[: self.need])
                    crc = self.payload[self.need] | (self.payload[self.need + 1] << 8)
                    self.state = 0
                    if crc == crc16_ccitt_false(body):
                        out.append((self.hdr[1], self.hdr[2], bytes(self.payload[: self.need])))
                continue
            if self.state == 6:
                self.payload.append(b)
                if len(self.payload) >= 2:
                    body = bytes(self.hdr)
                    crc = self.payload[0] | (self.payload[1] << 8)
                    self.state = 0
                    if crc == crc16_ccitt_false(body):
                        out.append((self.hdr[1], self.hdr[2], b""))
                continue
        return out


def parse_address_payload(pl: bytes):
    """Parse the 70-byte 0x82 GET_ADDRESS payload."""
    if len(pl) < 70:
        return None
    return {
        "ver": pl[0],
        "wc": int.from_bytes(pl[1:2], "little", signed=True),
        "hash": pl[2:34].hex(),
        "pubkey": pl[34:66].hex(),
        "network_id": int.from_bytes(pl[66:70], "little", signed=True),
    }


# --------------------------------------------------------------------------
# BLE session
# --------------------------------------------------------------------------

async def find_device(name: str, scan_timeout: float):
    """Scan and return the BLEDevice whose advertising name contains `name`."""
    print("[..] scanning %.0f s for a device named like %r ..." % (scan_timeout, name))
    try:
        results = await BleakScanner.discover(timeout=scan_timeout, return_adv=True)
    except BleakError as e:
        print("[FAIL] scan error: %s" % e)
        return None
    candidates = []
    pairs = results.items() if isinstance(results, dict) else list(results)
    for dev, adv in pairs:
        if isinstance(adv, (tuple, list)):
            # some bleak builds yield (device, advertisement) pairs
            dev, adv = adv if adv else (dev, None)
        if adv is None:
            nm = getattr(dev, "name", None) or ""
            rssi = None
        else:
            nm = adv.local_name or getattr(dev, "name", None) or ""
            rssi = getattr(adv, "rssi", None)
        candidates.append((nm, dev.address, dev, rssi))
    if not candidates:
        print("[FAIL] no BLE devices found during the scan")
        return None
    matches = [c for c in candidates if name.lower() in c[0].lower()]
    if not matches:
        print("[FAIL] no device with a name containing %r" % name)
        print("       devices seen:")
        for nm, addr, _dev, rssi in sorted(candidates, key=lambda c: -(c[3] or -200)):
            print("         %6s dBm  %-24s %s" % (rssi if rssi is not None else "?", nm or "(no name)", addr))
        print("       use --name <substring> or --address XX:XX:XX:XX:XX:XX")
        return None
    matches.sort(key=lambda c: -(c[3] or -200))
    nm, addr, dev, rssi = matches[0]
    if len(matches) > 1:
        print("[WARN] %d devices match %r; picking the strongest (see --address to choose)"
              % (len(matches), name))
    print("[OK] found %r at %s (rssi %s dBm)" % (nm, addr, rssi))
    return dev


async def wait_frame(queue, cmds, fid, timeout):
    """Wait for a frame with the given frame id and one of `cmds`."""
    if isinstance(cmds, int):
        cmds = {cmds}
    loop = asyncio.get_running_loop()
    deadline = loop.time() + timeout
    while True:
        remaining = deadline - loop.time()
        if remaining <= 0:
            return None
        try:
            fr = await asyncio.wait_for(queue.get(), timeout=remaining)
        except asyncio.TimeoutError:
            return None
        if fr[1] == fid and fr[0] in cmds:
            return fr
        print("[..] ignoring frame cmd=0x%02x id=%d (waiting for %s id=%d)"
              % (fr[0], fr[1], "/".join("0x%02x" % c for c in sorted(cmds)), fid))


async def write_frame(client, rx_char, frame: bytes, write_resp: bool):
    """Write a frame, chunking to the negotiated ATT MTU when needed."""
    mtu = getattr(client, "mtu_size", None) or 23
    chunk = max(20, mtu - 3)
    for i in range(0, len(frame), chunk):
        await client.write_gatt_char(rx_char, frame[i:i + chunk], response=write_resp)


def sign_demo_gate():
    """Interactive warning gate before any SIGN_TX demo request."""
    print("")
    print("[WARN] SIGN-DEMO: the script will send ONE SIGN_TX request (cmd 0x03).")
    print("[WARN] The board switches to its wallet review screen. Confirmation is")
    print("[WARN] ONLY possible by physically holding the OK button on the board")
    print("[WARN] for 1.5 s. This script never confirms automatically and never")
    print("[WARN] sees any secret (no mnemonic / private key / PIN exists in it).")
    print("[WARN] Without a hold the board answers 0x85 TIMEOUT; without a valid")
    print("[WARN] BoC it answers 0x86 error 2 (parse).")
    try:
        answer = input("Type 'yes' to send the demo SIGN_TX (anything else aborts): ")
    except EOFError:
        answer = ""
    if answer.strip().lower() != "yes":
        print("[..] SIGN-DEMO aborted by the user; no SIGN_TX was sent")
        return False
    return True


async def run_session(client, args):
    # --- discover the Nordic UART Service -------------------------------
    tx_char = None
    rx_char = None
    for svc in client.services:
        if str(svc.uuid).lower() != NUS_SERVICE:
            continue
        for ch in svc.characteristics:
            u = str(ch.uuid).lower()
            if u == NUS_TX_CHAR:
                tx_char = ch
            elif u == NUS_RX_CHAR:
                rx_char = ch
    if tx_char is None or rx_char is None:
        print("[FAIL] Nordic UART Service (%s) or its characteristics not found;"
              " is the BLE transport enabled on the board?" % NUS_SERVICE)
        return 1
    props = set(rx_char.properties)
    if "write" not in props and "write-without-response" not in props:
        print("[FAIL] RX characteristic %s is not writable (properties: %s)"
              % (NUS_RX_CHAR, sorted(props)))
        return 1
    write_resp = "write" in props
    print("[OK] NUS service found; TX=%s (notify), RX=%s (write%s)"
          % (NUS_TX_CHAR, NUS_RX_CHAR, "-with-response" if write_resp else "-without-response"))
    print("[OK] connected, MTU=%s" % (getattr(client, "mtu_size", None) or "?"))

    # --- subscribe to notifications -------------------------------------
    queue = asyncio.Queue()
    parser = FrameParser()

    def on_notify(_sender, data):
        for frame in parser.feed(bytes(data)):
            queue.put_nowait(frame)

    await client.start_notify(tx_char, on_notify)
    print("[OK] subscribed to TX notifications")

    rc = 0

    # --- PING / PONG ------------------------------------------------------
    print("[..] PING ...")
    fid = 1
    await write_frame(client, rx_char, build_frame(0x01, fid, b""), write_resp)
    fr = await wait_frame(queue, 0x81, fid, args.timeout)
    if fr is None:
        print("[FAIL] no PING response within %.0f s" % args.timeout)
        return 1
    if fr[2] != b"PONG":
        print("[FAIL] unexpected PING payload: %r" % (fr[2],))
        return 1
    print("[OK] PING -> PONG")

    # --- GET_ADDRESS ------------------------------------------------------
    if not args.ping_only:
        print("[..] GET_ADDRESS ...")
        fid = 2
        await write_frame(client, rx_char, build_frame(0x02, fid, b""), write_resp)
        fr = await wait_frame(queue, {0x82, 0x86}, fid, args.timeout)
        if fr is None:
            print("[FAIL] no GET_ADDRESS response within %.0f s" % args.timeout)
            rc = 1
        elif fr[0] == 0x86:
            code = fr[2][0] if fr[2] else 0
            print("[FAIL] GET_ADDRESS error %d (%s)" % (code, ERR_NAMES.get(code, "?")))
            rc = 1
        else:
            info = parse_address_payload(fr[2])
            if info is None:
                print("[FAIL] short GET_ADDRESS payload (len=%d, expected >= 70)" % len(fr[2]))
                rc = 1
            else:
                print("[OK] GET_ADDRESS")
                print("     ver=%d workchain=%d network_id=%d"
                      % (info["ver"], info["wc"], info["network_id"]))
                print("     address : %d:%s" % (info["wc"], info["hash"]))
                print("     pubkey  : %s  (public key, not a secret)" % info["pubkey"])
                if info["network_id"] != -3:
                    print("[WARN] device network_id=%d is not testnet (-3); the host app"
                          " blocks mainnet/unknown-network broadcast - guard unchanged"
                          % info["network_id"])

    # --- optional SIGN_TX demo --------------------------------------------
    if args.sign_demo:
        if not sign_demo_gate():
            return rc
        if args.boc_hex is not None:
            try:
                boc = bytes.fromhex(args.boc_hex.replace(" ", ""))
            except ValueError:
                print("[FAIL] --boc-hex is not valid hex")
                return 1
        else:
            boc = bytes(8)  # dummy: demonstrates the flow, not a real transaction
            print("[WARN] using a dummy BoC (8 zero bytes); the board will most likely")
            print("[WARN] answer 0x86 error 2 (parse) instead of asking for a hold.")
            print("[WARN] pass --boc-hex <hex> with a real unsigned BoC to see the hold flow.")
        fid = 3
        await write_frame(client, rx_char, build_frame(0x03, fid, bytes([1]) + boc), write_resp)
        print("[..] waiting up to %d s for the board result (hold OK on the board to confirm) ..."
              % args.sign_timeout)
        fr = await wait_frame(queue, {0x83, 0x84, 0x85, 0x86}, fid, args.sign_timeout)
        if fr is None:
            print("[FAIL] no SIGN_TX result within %d s" % args.sign_timeout)
            rc = 1
        elif fr[0] == 0x83:
            print("[OK] SIGN result 0x83: %d bytes (sig64 + bodyhash32); confirmed on device"
                  % len(fr[2]))
        elif fr[0] == 0x84:
            print("[OK] board REJECTED the request (0x84)")
        elif fr[0] == 0x85:
            print("[..] board TIMEOUT (0x85): no physical OK hold within 60 s - as designed")
        else:
            code = fr[2][0] if fr[2] else 0
            print("[..] board error 0x86 code %d (%s)" % (code, ERR_NAMES.get(code, "?")))

    return rc


async def run(args):
    if args.address:
        target = args.address
        print("[..] connecting directly to %s ..." % target)
    else:
        dev = await find_device(args.name, args.scan_timeout)
        if dev is None:
            return 1
        target = dev
    try:
        async with BleakClient(target, timeout=15.0) as client:
            return await run_session(client, args)
    except BleakError as e:
        print("[FAIL] BLE error: %s" % e)
        return 1


def main():
    ap = argparse.ArgumentParser(
        description="BLE GATT test client for the ESP32-C3 board (TN frame protocol "
                    "over Nordic UART Service). Never handles secrets.")
    ap.add_argument("--name", default="ValetBoard",
                    help="advertising name substring to scan for (default: ValetBoard)")
    ap.add_argument("--address", default=None,
                    help="connect directly to this BLE address XX:XX:XX:XX:XX:XX (skip scan)")
    ap.add_argument("--ping-only", action="store_true",
                    help="run only PING/PONG, skip GET_ADDRESS")
    ap.add_argument("--sign-demo", action="store_true",
                    help="also send one SIGN_TX demo request; confirmation still requires "
                         "a physical OK hold on the board (never automated)")
    ap.add_argument("--boc-hex", default=None,
                    help="optional unsigned BoC in hex for --sign-demo (default: dummy BoC)")
    ap.add_argument("--scan-timeout", type=float, default=10.0,
                    help="scan duration in seconds (default: 10)")
    ap.add_argument("--timeout", type=float, default=10.0,
                    help="per-response timeout in seconds (default: 10)")
    ap.add_argument("--sign-timeout", type=int, default=70,
                    help="SIGN_TX result timeout in seconds (default: 70)")
    args = ap.parse_args()
    try:
        rc = asyncio.run(run(args))
    except KeyboardInterrupt:
        print("[..] interrupted")
        rc = 130
    sys.exit(rc)


if __name__ == "__main__":
    main()