#!/usr/bin/env python3
"""Host client for offline V5R1 signing by the ESP32-C3 board (Etapa B).

Wire protocol (USB CDC serial @115200): frame = 'T','N', ver=1, cmd, id,
len(u16 LE), payload, crc16-CCITT-FALSE (init 0xFFFF) over ver..payload.
Commands: 0x01 PING -> 0x81, 0x02 GET_ADDRESS -> 0x82 [ver,wc,hash32],
0x03 SIGN_TX (unsigned BoC) -> 0x83 SIGN_RESULT [sig64|bodyhash32]
after on-device review, 0x84 REJECTED, 0x85 TIMEOUT, 0x86 ERR_PARSE [code].

The BoC is built with @ton/ton via node helpers in ../ton-check/.
This client never sees private keys or mnemonics. Broadcast is opt-in.
"""
import argparse
import base64
import json
import os
import re
import subprocess
import sys
import time
import urllib.request

import serial

PORT = 'COM12'
BAUD = 115200
# Repo root, relative to this file (no personal machine paths in the repo).
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CHARSET = '0123456789abcdefghijklmnopqrstuvwxyz'


def crc16(data: bytes, crc: int = 0xFFFF) -> int:
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if crc & 0x8000 else (crc << 1) & 0xFFFF
    return crc


def make_frame(cmd: int, fid: int, payload: bytes, bad_crc=False) -> bytes:
    hdr = bytes([1, cmd, fid, len(payload) & 0xFF, (len(payload) >> 8) & 0xFF])
    crc = crc16(hdr + payload)
    if bad_crc:
        crc ^= 0xFFFF
    return b'TN' + hdr + payload + crc.to_bytes(2, 'little')


class Dev:
    def __init__(self):
        self.s = None
        for _ in range(10):
            try:
                self.s = serial.Serial(PORT, BAUD, timeout=50)
                break
            except Exception:
                time.sleep(1)
        if self.s is None:
            raise RuntimeError('cannot open ' + PORT)
        self.s.timeout = 0.05
        self.buf = bytearray()
        self.next_id = 1
        self.pubkey_hex = ''
        self.network_id = None

    def _reopen(self):
        try:
            self.s.close()
        except Exception:
            pass
        time.sleep(0.5)
        for _ in range(10):
            try:
                self.s = serial.Serial(PORT, BAUD, timeout=50)
                self.s.timeout = 0.05
                return
            except Exception:
                time.sleep(1)

    def close(self):
        self.s.close()

    def _pump(self, dur):
        end = time.time() + dur
        while time.time() < end:
            try:
                d = self.s.read(4096)
            except Exception:
                self._reopen()
                continue
            if d:
                self.buf += d
                try:
                    sys.stdout.buffer.write(d)
                    sys.stdout.buffer.flush()
                except Exception:
                    pass

    def send_raw(self, data: bytes, drain=0.5):
        try:
            self.s.write(data)
        except Exception:
            self._reopen()
            self.s.write(data)
        time.sleep(0.1)
        self._pump(drain)

    def wait_text(self, snippet, timeout):
        t0 = time.time()
        while time.time() - t0 < timeout:
            if snippet.encode() in self.buf:
                return True
            self._pump(0.5)
        return snippet.encode() in self.buf

    def text(self):
        return self.buf.decode('utf-8', 'replace')

    def read_frame(self, timeout):
        t0 = time.time()
        while time.time() - t0 < timeout:
            idx = self.buf.find(b'TN')
            if idx >= 0:
                if len(self.buf) - idx >= 7:
                    ln = self.buf[idx + 5] | (self.buf[idx + 6] << 8)
                    if ln > 4096:
                        # False sync (e.g. 'TN' inside 'TESTNET' text): drop
                        # one byte and resync instead of waiting forever.
                        del self.buf[:idx + 1]
                        continue
                    total = 7 + ln + 2
                    if len(self.buf) - idx >= total:
                        frame = bytes(self.buf[idx:idx + total])
                        ver, cmd, fid = frame[2], frame[3], frame[4]
                        payload = frame[7:7 + ln]
                        crc_recv = frame[7 + ln] | (frame[8 + ln] << 8)
                        if crc16(frame[2:7 + ln]) == crc_recv:
                            del self.buf[:idx + total]
                            print(f'FRAME cmd={cmd:#x} id={fid} len={ln}', file=sys.stderr)
                            with open('.work/frames.log', 'a') as fh:
                                fh.write(f'cmd={cmd:#x} id={fid} len={ln} hex={frame.hex()}\n')
                            return ver, cmd, fid, payload
                        print('FRAME CRC MISMATCH:', frame.hex(),
                              'calc=%04x recv=%04x' % (crc16(frame[2:7 + ln]), crc_recv),
                              file=sys.stderr)
                        del self.buf[:idx + 1]  # resync: drop only sync byte
                        continue
            self._pump(0.4)
        return None

    def call(self, cmd, payload=b'', timeout=20):
        fid = self.next_id
        self.next_id = (self.next_id + 1) & 0xFF or 1
        self.send_raw(make_frame(cmd, fid, payload), 0.3)
        t0 = time.time()
        while time.time() - t0 < timeout:
            r = self.read_frame(max(0.1, timeout - (time.time() - t0)))
            if r is None:
                break
            _, rc, rid, pl = r
            if rid == fid:
                return rc, pl
        return None, None

    def pin_enter(self, pin):
        for ch in pin:
            idx = CHARSET.index(ch)
            up = idx
            down = (-idx) % 36
            key = b'u' if up <= down else b'd'
            for _ in range(min(up, down)):
                self.send_raw(key, 0.22)
            self.send_raw(b'e', 0.3)


def node_json(script, *args):
    out = subprocess.run(['node', script, *args], cwd=ROOT + r'\ton-check',
                         capture_output=True, text=True, timeout=60)
    if out.returncode != 0:
        raise RuntimeError('node helper failed: ' + out.stderr.strip()[-500:])
    return json.loads(out.stdout.strip().splitlines()[-1])


def get_address(dev):
    rc, pl = dev.call(0x02, b'', timeout=15)
    if rc == 0x82 and pl and len(pl) >= 34:
        ver, wc = pl[0], int.from_bytes(pl[1:2], 'little', signed=True)
        if len(pl) >= 66:
            dev.pubkey_hex = pl[34:66].hex()
        if len(pl) >= 70:
            dev.network_id = int.from_bytes(pl[66:70], 'little', signed=True)
        return f'{wc}:{pl[2:34].hex()}', ver
    return None, None


def ensure_wallet(dev, create=True, create_wtest=False):
    if create_wtest:
        print('creating wtest wallet via CLI [W] (takes ~1-3 min)...')
        dev.send_raw(b'W', 1.0)
        if not dev.wait_text('[wallet-keep] phase=done', 400):
            raise RuntimeError('wtest keep-create did not finish')
        addr, _ = get_address(dev)
        return addr
    addr, _ = get_address(dev)
    if addr:
        return addr
    if not create:
        return None
    print('creating wtest wallet via CLI [W] (takes ~1-3 min)...')
    dev.send_raw(b'W', 1.0)
    if not dev.wait_text('[wallet-keep] phase=done', 400):
        raise RuntimeError('wtest keep-create did not finish')
    addr, _ = get_address(dev)
    return addr


def get_recipient_state(addr_raw):
    try:
        url = f'https://testnet.toncenter.com/api/v2/getAddressState?address={addr_raw}'
        with urllib.request.urlopen(url, timeout=20) as r:
            return json.loads(r.read().decode()).get('result')
    except Exception as e:
        print('recipient state check error:', e)
        return None


def send_sign_tx(dev, boc_hex, fid, recipient_uninit=False):
    payload = bytes([1 if recipient_uninit else 0]) + bytes.fromhex(boc_hex)
    dev.send_raw(make_frame(0x03, fid, payload), 0.5)
    return fid


def wait_result(dev, fid, timeout):
    t0 = time.time()
    while time.time() - t0 < timeout:
        r = dev.read_frame(max(0.1, timeout - (time.time() - t0)))
        if r is None:
            break
        _, rc, rid, pl = r
        print(f'wait_result candidate cmd={rc:#x} id={rid} expect_id={fid}', file=sys.stderr)
        if rid == fid:
            return rc, pl
    return None, None


def drive_review(dev, pin, action):
    """Page through review, then confirm/reject. Returns when last page shown."""
    # PIN first if requested
    if '[sign] PIN_REQUIRED' in dev.text() and pin:
        dev.pin_enter(pin)
        dev.wait_text('[wallet] unlock=OK', 20)
    # Page down to the last page as PAGE lines arrive.
    t0 = time.time()
    total = None
    last_send = 0.0
    while time.time() - t0 < 60:
        m = re.findall(r'\[sign\] PAGE (\d+)/(\d+)', dev.text())
        if m:
            cur, total = int(m[-1][0]), int(m[-1][1])
            if cur >= total:
                break
            if time.time() - last_send > 0.6:
                dev.send_raw(b'd', 0.4)
                last_send = time.time()
                continue
        dev._pump(0.3)
    if not total:
        raise RuntimeError('no PAGE lines from device')
    return total


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--dest', required=True)
    ap.add_argument('--amount', type=int, default=100000000)
    ap.add_argument('--comment', default='etap5 test')
    ap.add_argument('--seqno', type=int, default=0)
    ap.add_argument('--jetton', action='store_true', help='build jetton-like body (negative test)')
    ap.add_argument('--bad-crc', action='store_true', help='send SIGN_TX with bad CRC (negative test)')
    ap.add_argument('--action', choices=['confirm', 'reject', 'timeout', 'short'], default='confirm')
    ap.add_argument('--pin', default=os.environ.get('VALET_TEST_PIN', ''),
                    help='wtest selftest PIN (empty = manual; no credentials in repo)')
    ap.add_argument('--no-create', action='store_true')
    ap.add_argument('--create-wtest', action='store_true', help='always (re)create wtest wallet via CLI W')
    ap.add_argument('--broadcast', action='store_true')
    ap.add_argument('--allow-bounce-uninit', action='store_true',
                    help='allow bounceable send to uninitialized recipient (device shows warning)')
    ap.add_argument('--tamper', action='store_true',
                    help='negative test: rebuild BoC with doubled amount after display; must refuse to broadcast')
    ap.add_argument('--net-id', type=int, default=None,
                    help='override the device network id used for the BoC wallet_id (diagnostics)')
    args = ap.parse_args()

    dev = Dev()
    try:
        print('waiting for device (boot + PING)...')
        rc = None
        t0 = time.time()
        while time.time() - t0 < 300:
            if b'Ready' in dev.buf:
                rc, _ = dev.call(0x01, b'', timeout=10)
                if rc == 0x81:
                    break
            else:
                dev._pump(2.0)
                rc, _ = dev.call(0x01, b'', timeout=10)
                if rc == 0x81:
                    break
        print('PING ->', hex(rc) if rc else rc)
        if rc != 0x81:
            raise RuntimeError('device did not answer PING')
        wallet_raw = ensure_wallet(dev, create=not args.no_create,
                                   create_wtest=args.create_wtest)
        print('device wallet:', wallet_raw)
        if not wallet_raw:
            raise RuntimeError('no wallet on device')

        dest_raw = wallet_raw if args.dest == 'self' else args.dest
        recip_state = get_recipient_state(dest_raw)
        recip_uninit = recip_state != 'active'  # unknown/uninitialized: safe default
        use_bounce = (not recip_uninit) or args.allow_bounce_uninit
        print(f'recipient state={recip_state} bounce={use_bounce} '
              f'allow_bounce_uninit={args.allow_bounce_uninit}')
        net_id = args.net_id if args.net_id is not None else (
            getattr(dev, 'network_id', None) or -3)
        print('device network id for BoC wallet_id:', net_id)
        built = node_json(ROOT + r'\ton-check\gen_sign_boc.mjs',
                          dest_raw, str(args.amount), args.comment,
                          str(args.seqno), '1' if args.jetton else '0',
                          '1' if use_bounce else '0', str(net_id))
        boc_hex = built['boc_hex']
        print('signing cell hash:', built['hash'])

        fid = dev.next_id
        dev.next_id = (dev.next_id + 1) & 0xFF or 1
        if args.bad_crc:
            pl = bytes([1 if recip_uninit else 0]) + bytes.fromhex(boc_hex)
            dev.send_raw(make_frame(0x03, fid, pl, bad_crc=True), 0.5)
            rc, pl = wait_result(dev, fid, 15)
            print('BAD-CRC test -> cmd:', hex(rc) if rc else rc, 'payload:', pl.hex() if pl else pl)
            return

        send_sign_tx(dev, boc_hex, fid, recip_uninit)

        # PIN step if device asks (wait explicitly, no fixed sleep race)
        t0 = time.time()
        locked_seen = False
        while time.time() - t0 < 90:
            txt = dev.text()
            if '[sign] LOCKED' in txt:
                locked_seen = True
            if '[sign] PAGE' in txt:
                break
            if '[sign] PIN_REQUIRED' in txt:
                break
            if locked_seen and '[wallet-ui] sub=1' in txt:
                break
            r = dev.read_frame(0.2)
            if r is not None and r[1] == 0x86:
                print('ERR_PARSE from device, code:', r[3][0] if r[3] else '?')
                return
            dev._pump(0.3)
        if ('[sign] PIN_REQUIRED' in dev.text() or locked_seen) and args.pin:
            print('entering wtest PIN...')
            dev.pin_enter(args.pin)
            dev.wait_text('[wallet] unlock=OK', 25)

        if args.action == 'reject':
            dev.send_raw(b'b', 0.8)
            rc, pl = wait_result(dev, fid, 20)
            print('REJECT test -> cmd:', hex(rc) if rc else rc)
            return
        if args.action == 'timeout':
            print('waiting for 60s device timeout...')
            rc, pl = wait_result(dev, fid, 90)
            print('TIMEOUT test -> cmd:', hex(rc) if rc else rc)
            return

        total = drive_review(dev, None, args.action)
        print(f'review pages: {total}')
        if args.action == 'short':
            dev.send_raw(b'e', 1.0)
            # short press must NOT sign; then reject
            r = dev.read_frame(3)
            print('SHORT-press immediate frame (expect None):', r)
            dev.send_raw(b'b', 0.8)
            rc, pl = wait_result(dev, fid, 20)
            print('SHORT-press then Back -> cmd:', hex(rc) if rc else rc)
            return

        time.sleep(2.0)  # device requires >=1.5s dwell on the last page
        dev.send_raw(b'E', 1.0)
        rc, pl = wait_result(dev, fid, 30)
        if rc == 0x86:
            print('ERR_PARSE from device, code:', pl[0] if pl else '?')
            return
        if rc != 0x83 or not pl or len(pl) != 96:
            print('unexpected result cmd:', hex(rc) if rc else rc)
            return
        sig_hex = pl[:64].hex()
        body_hash = pl[64:].hex()
        print('SIG:', sig_hex)
        print('BODYHASH:', body_hash)
        assembled = node_json(ROOT + r'\ton-check\assemble_signed.mjs', boc_hex, sig_hex)
        hash_match = assembled['hash'].lower() == body_hash.lower()
        print('assembled hash:', assembled['hash'], 'match:', hash_match)
        print('signed boc hex:', assembled['boc_hex'])
        if args.tamper:
            tampered = node_json(ROOT + r'\ton-check\gen_sign_boc.mjs',
                                 dest_raw, str(args.amount * 2), args.comment,
                                 str(args.seqno), '1' if args.jetton else '0',
                                 '1' if use_bounce else '0')
            bad = node_json(ROOT + r'\ton-check\assemble_signed.mjs',
                            tampered['boc_hex'], sig_hex)
            refused = bad['hash'].lower() != body_hash.lower()
            print('TAMPER test assembled hash:', bad['hash'],
                  'device bodyhash match:', not refused)
            print('TAMPER_MISMATCH_REFUSED' if refused else 'TAMPER_UNEXPECTED_MATCH')
            return
        if not hash_match:
            print('REFUSE_BROADCAST_HASH_MISMATCH')
            return
        if args.broadcast:
            if dev.network_id != -3:
                print('REFUSE_BROADCAST_MAINNET_OR_UNKNOWN network_id=', dev.network_id)
                return
            try:
                st_url = f'https://testnet.toncenter.com/api/v2/getAddressState?address={wallet_raw}'
                acct_state = json.loads(urllib.request.urlopen(st_url, timeout=20).read().decode()).get('result')
            except Exception as e:
                acct_state = None
                print('state check error:', e)
            need_init = '1' if acct_state == 'uninitialized' else '0'
            print('account state:', acct_state, 'withInit:', need_init)
            wrapped = node_json(ROOT + r'\ton-check\wrap_external.mjs',
                                wallet_raw, dev.pubkey_hex or ('00' * 32),
                                assembled['boc_hex'], need_init)
            print('external message hash:', wrapped['hash'])
            payload = json.dumps({'boc': base64.b64encode(bytes.fromhex(wrapped['boc_hex'])).decode()}).encode()
            # v3 sendBoc requires an API key in this environment (403);
            # v2 works keyless (rate-limited). Prefer v2.
            req = urllib.request.Request('https://testnet.toncenter.com/api/v2/sendBoc',
                                         data=payload, headers={'Content-Type': 'application/json'})
            with urllib.request.urlopen(req, timeout=30) as resp:
                print('broadcast:', resp.read().decode())
            # Poll testnet explorer (v2) for the resulting transaction hash.
            for _ in range(6):
                time.sleep(5)
                try:
                    q = urllib.request.urlopen(
                        'https://testnet.toncenter.com/api/v2/getTransactions'
                        f'?address={wallet_raw}&limit=5', timeout=20)
                    txs = json.loads(q.read().decode()).get('result', [])
                except Exception as e:
                    print('tx poll error:', e)
                    continue
                if txs:
                    tid = txs[0].get('transaction_id', {})
                    h64 = tid.get('hash', '')
                    try:
                        hhex = base64.b64decode(h64).hex() if h64 else ''
                    except Exception:
                        hhex = ''
                    print('TX hash (b64):', h64)
                    print('TX hash (hex):', hhex)
                    print('TX out_msgs:', len(txs[0].get('out_msgs', [])))
                    break
            else:
                print('TX not found yet in explorer window')
    finally:
        dev.close()


if __name__ == '__main__':
    main()
