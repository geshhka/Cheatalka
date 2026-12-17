"""USB-serial protocol module for the ESP32-C3 TON wallet testnet desktop app.

Mirrors the firmware frame protocol (src/main.cpp fr_*): magic 'TN', ver=1,
cmd, id, len u16 LE, payload, CRC16-CCITT-FALSE (init 0xFFFF) over ver..payload.
Commands: 0x01 PING -> 0x81, 0x02 GET_ADDRESS -> 0x82, 0x03 SIGN_TX ->
0x83 (sig64+bodyhash32) / 0x84 REJECTED / 0x85 TIMEOUT / 0x86 ERR [code].
The module never holds or prints secrets; signing happens on the device only.
"""

import base64
import json
import re
import subprocess
import time

import serial
from serial.tools import list_ports

BROADCAST_NETWORK = -3  # testnet only, mirrors REFUSE_BROADCAST_MAINNET_OR_UNKNOWN
TON_COMMENT_MAX = 128   # firmware TON_COMMENT_MAX, bytes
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


class DeviceError(Exception):
    pass


class GuardRefusal(Exception):
    pass


class TimeoutError_(Exception):
    pass


def crc16_ccitt_false(data: bytes) -> int:
    crc = 0xFFFF
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if crc & 0x8000 else (crc << 1) & 0xFFFF
    return crc


def crc16_xmode(data: bytes) -> int:
    crc = 0
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if crc & 0x8000 else (crc << 1) & 0xFFFF
    return crc


def build_frame(cmd: int, fid: int, payload: bytes = b"") -> bytes:
    hdr = bytes([1, cmd, fid & 0xFF, len(payload) & 0xFF, (len(payload) >> 8) & 0xFF])
    crc = crc16_ccitt_false(hdr + payload)
    return b"TN" + hdr + payload + crc.to_bytes(2, "little")


class FrameReader:
    def __init__(self):
        self.state = 0
        self.hdr = bytearray()
        self.payload = bytearray()
        self.need = 0

    def feed(self, data: bytes):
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


class Device:
    def __init__(self, port: str, baud: int = 115200):
        self.port = port
        self.ser = serial.Serial(port, baud, timeout=1)
        self.ser.reset_input_buffer()
        self.reader = FrameReader()
        self.next_id = 1
        self.text = ""  # recent device status text (no secrets by firmware design)

    def _read_frames(self, timeout: float, on_frame=None):
        t0 = time.time()
        while time.time() - t0 < timeout:
            data = self.ser.read(4096)
            if data:
                txt = data.decode("utf-8", "replace")
                self.text = (getattr(self, "text", "") + txt)[-4000:]
                for fr in self.reader.feed(data):
                    if on_frame and on_frame(fr):
                        return True
            else:
                time.sleep(0.02)
        return False

    def close(self):
        try:
            self.ser.close()
        except Exception:
            pass

    def _new_id(self):
        self.next_id = (self.next_id + 1) & 0xFF or 1
        return self.next_id

    def call(self, cmd: int, payload: bytes = b"", timeout: float = 20.0):
        fid = self._new_id()
        self.ser.write(build_frame(cmd, fid, payload))
        self.ser.flush()
        got = {}

        def on_frame(fr):
            if fr[1] == fid:
                got["v"] = fr
                return True
            return False

        if not self._read_frames(timeout, on_frame):
            raise TimeoutError_("device did not answer cmd 0x%02x" % cmd)
        return got["v"][0], got["v"][2]

    def ping(self, timeout: float = 10.0) -> bool:
        c, pl = self.call(0x01, b"", timeout)
        return c == 0x81 and pl == b"PONG"

    def get_address(self, timeout: float = 15.0):
        return parse_address_payload(*self.call(0x02, b"", timeout))

    def sign_tx(self, boc: bytes, recip_uninit: bool, timeout: float = 65.0):
        fid = self._new_id()
        self.ser.write(build_frame(0x03, fid, bytes([1 if recip_uninit else 0]) + boc))
        self.ser.flush()
        got = {}

        def on_frame(fr):
            if fr[1] == fid:
                got["v"] = parse_sign_response(fr[0], fr[2])
                return True
            return False

        if not self._read_frames(timeout, on_frame):
            raise TimeoutError_("no SIGN_TX result within %s s" % timeout)
        return got["v"]


def parse_address_payload(c: int, pl: bytes):
    if c == 0x86:
        code = pl[0] if pl else 0
        raise DeviceError("GET_ADDRESS error %d (%s)" % (code, ERR_NAMES.get(code, "?")))
    if c != 0x82 or len(pl) < 70:
        raise DeviceError("unexpected GET_ADDRESS response 0x%02x len=%d" % (c, len(pl)))
    wc = int.from_bytes(pl[1:2], "little", signed=True)
    net = int.from_bytes(pl[66:70], "little", signed=True)
    return {
        "ver": pl[0],
        "wc": wc,
        "hash": pl[2:34].hex(),
        "pubkey": pl[34:66].hex(),
        "network_id": net,
        "raw": "%d:%s" % (wc, pl[2:34].hex()),
    }


def parse_sign_response(c: int, pl: bytes):
    if c == 0x83 and len(pl) == 96:
        return ("sign", pl[:64], pl[64:96])
    if c == 0x84:
        return ("rejected", None, None)
    if c == 0x85:
        return ("timeout", None, None)
    if c == 0x86:
        return ("err", pl[0] if pl else 0, None)
    raise DeviceError("unexpected SIGN_TX response 0x%02x len=%d" % (c, len(pl)))


def assert_network(network_id):
    if network_id != BROADCAST_NETWORK:
        raise GuardRefusal(
            "network_id=%s != %d: mainnet/unknown network, broadcast blocked"
            % (network_id, BROADCAST_NETWORK))


def parse_ton_to_nano(text: str) -> int:
    s = (text or "").strip()
    m = re.fullmatch(r"(\d{1,9})(?:\.(\d{1,9}))?", s)
    if not m:
        raise ValueError("bad TON amount: %r" % text)
    ip, frac = m.group(1), m.group(2) or ""
    if ip == "0" and frac and int(frac) == 0:
        raise ValueError("zero amount")
    nano = int(ip) * 10 ** 9 + int(frac.ljust(9, "0")) if frac else int(ip) * 10 ** 9
    if nano <= 0:
        raise ValueError("amount must be > 0")
    return nano


def check_comment(text: str) -> bytes:
    b = (text or "").encode("utf-8")
    if len(b) > TON_COMMENT_MAX:
        raise ValueError("comment longer than %d bytes" % TON_COMMENT_MAX)
    for ch in b:
        if ch < 0x20 or ch == 0x7F:
            raise ValueError("comment contains control characters")
    return b


_RAW_RE = re.compile(r"^(-?\d+):([0-9a-fA-F]{64})$")


def parse_addr_input(text: str):
    s = (text or "").strip()
    m = _RAW_RE.fullmatch(s)
    if m:
        wc = int(m.group(1))
        if wc not in (0, -1):
            raise ValueError("workchain must be 0 or -1")
        return wc, m.group(2).lower(), True
    try:
        pad = "=" * ((4 - len(s) % 4) % 4)
        raw = base64.urlsafe_b64decode(s + pad)
    except Exception:
        raise ValueError("recipient is neither raw 0:hash nor testnet friendly form")
    if len(raw) != 36:
        raise ValueError("friendly address must decode to 36 bytes")
    if crc16_xmode(raw[:34]) != (raw[34] << 8 | raw[35]):
        raise ValueError("friendly address CRC mismatch")
    wc = int.from_bytes(raw[1:2], "little", signed=True)
    if wc not in (0, -1):
        raise ValueError("workchain must be 0 or -1")
    if not (raw[0] & 0x80):
        raise GuardRefusal("mainnet-friendly recipient form is not allowed (testnet only)")
    return wc, raw[2:34].hex(), True


def make_friendly(wc: int, hash_hex: str, bounceable: bool, testnet: bool) -> str:
    payload = bytearray(36)
    tag = 0x11 if bounceable else 0x51
    if testnet:
        tag |= 0x80
    payload[0] = tag
    payload[1] = wc & 0xFF
    payload[2:34] = bytes.fromhex(hash_hex)
    crc = crc16_xmode(bytes(payload[:34]))
    payload[34] = crc >> 8
    payload[35] = crc & 0xFF
    b64 = base64.urlsafe_b64encode(bytes(payload)).decode().rstrip("=")
    return b64


def _node_json(script: str, *args, cwd: str):
    out = subprocess.run(["node", script, *args], cwd=cwd,
                         capture_output=True, text=True, timeout=60)
    if out.returncode != 0:
        raise DeviceError("node helper failed: %s" % out.stderr.strip()[-300:])
    return json.loads(out.stdout.strip().splitlines()[-1])


def verify_bodyhash(boc_hex: str, sig_hex: str, device_bh_hex: str, root_dir: str,
                    assembler=None) -> bool:
    if assembler is None:
        def assembler(b, s):
            return _node_json(root_dir + r"\ton-check\assemble_signed.mjs", b, s,
                              cwd=root_dir + r"\ton-check")
    res = assembler(boc_hex, sig_hex)
    h = res.get("hash") if isinstance(res, dict) else None
    if not h:
        raise DeviceError("assembler returned no hash")
    return h.lower() == device_bh_hex.lower()


def list_ports():
    return [p.device for p in list_ports.comports()]