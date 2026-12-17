import unittest

import ton_protocol as tp


class TestCrc(unittest.TestCase):
    def test_ccitt_known_vector(self):
        self.assertEqual(tp.crc16_ccitt_false(b"123456789"), 0x29B1)

    def test_xmode_zero_init(self):
        self.assertEqual(tp.crc16_xmode(b"\x00\x00"), 0)
        self.assertNotEqual(tp.crc16_xmode(b"\x01"), 0)


class TestFrames(unittest.TestCase):
    def test_roundtrip(self):
        frame = tp.build_frame(0x03, 7, b"abc")
        out = tp.FrameReader().feed(frame)
        self.assertEqual(out, [(3, 7, b"abc")])

    def test_split_feeds(self):
        frame = tp.build_frame(0x03, 7, b"abc")
        r = tp.FrameReader()
        self.assertEqual(r.feed(frame[:4]), [])
        self.assertEqual(r.feed(frame[4:9]), [])
        self.assertEqual(r.feed(frame[9:]), [(3, 7, b"abc")])

    def test_empty_payload_frame(self):
        frame = tp.build_frame(0x02, 1, b"")
        r = tp.FrameReader()
        self.assertEqual(r.feed(frame[:7]), [])
        self.assertEqual(r.feed(frame[7:]), [(2, 1, b"")])

    def test_bad_crc_rejected(self):
        frame = bytearray(tp.build_frame(0x01, 2, b"PONG"))
        frame[-1] ^= 0xFF
        self.assertEqual(tp.FrameReader().feed(bytes(frame)), [])

    def test_bad_magic_rejected(self):
        frame = bytearray(tp.build_frame(0x01, 2, b""))
        frame[0] = 0x55
        self.assertEqual(tp.FrameReader().feed(bytes(frame)), [])

    def test_text_before_frame_ignored(self):
        data = b"[IR] Ready on GPIO8\nReady\n" + tp.build_frame(0x01, 3, b"PONG")
        self.assertEqual(tp.FrameReader().feed(data), [(1, 3, b"PONG")])


class TestAddressPayload(unittest.TestCase):
    def _pl(self, net):
        pl = bytearray(70)
        pl[0] = 5
        pl[1] = 0
        pl[2:34] = bytes(range(32))
        pl[34:66] = bytes(range(32, 64))
        pl[66:70] = int(net & 0xFFFFFFFF).to_bytes(4, "little")
        return bytes(pl)

    def test_parse_testnet(self):
        info = tp.parse_address_payload(0x82, self._pl(-3))
        self.assertEqual(info["network_id"], -3)
        self.assertEqual(info["raw"], "0:" + bytes(range(32)).hex())
        self.assertEqual(info["ver"], 5)

    def test_parse_mainnet_id_present(self):
        info = tp.parse_address_payload(0x82, self._pl(-239))
        self.assertEqual(info["network_id"], -239)

    def test_error_code(self):
        with self.assertRaises(tp.DeviceError):
            tp.parse_address_payload(0x86, bytes([250]))

    def test_short_payload(self):
        with self.assertRaises(tp.DeviceError):
            tp.parse_address_payload(0x82, b"\x05" + b"\x00" * 10)


class TestSignResponse(unittest.TestCase):
    def test_sign_split(self):
        pl = bytes(range(64)) + bytes(range(32))
        r = tp.parse_sign_response(0x83, pl)
        self.assertEqual(r, ("sign", bytes(range(64)), bytes(range(32))))

    def test_rejected_timeout_err(self):
        self.assertEqual(tp.parse_sign_response(0x84, b"")[0], "rejected")
        self.assertEqual(tp.parse_sign_response(0x85, b"")[0], "timeout")
        self.assertEqual(tp.parse_sign_response(0x86, bytes([2])), ("err", 2, None))

    def test_unexpected(self):
        with self.assertRaises(tp.DeviceError):
            tp.parse_sign_response(0x83, b"\x00" * 10)


class TestGuard(unittest.TestCase):
    def test_testnet_ok(self):
        tp.assert_network(-3)

    def test_mainnet_refused(self):
        with self.assertRaises(tp.GuardRefusal):
            tp.assert_network(-239)

    def test_unknown_refused(self):
        with self.assertRaises(tp.GuardRefusal):
            tp.assert_network(None)


class TestAmount(unittest.TestCase):
    def test_valid(self):
        self.assertEqual(tp.parse_ton_to_nano("0.05"), 50_000_000)
        self.assertEqual(tp.parse_ton_to_nano("1"), 1_000_000_000)
        self.assertEqual(tp.parse_ton_to_nano("0.1"), 100_000_000)
        self.assertEqual(tp.parse_ton_to_nano("12.000000001"), 12_000_000_001)

    def test_invalid(self):
        for bad in ["", "abc", "0", "0.0", "-1", "1.2.3", "0.1234567890",
                    "1e9", "0x1", "1.", ".5"]:
            with self.assertRaises(ValueError, msg=bad):
                tp.parse_ton_to_nano(bad)


class TestComment(unittest.TestCase):
    def test_ok(self):
        self.assertEqual(tp.check_comment("etap8 neg"), b"etap8 neg")
        self.assertEqual(len(tp.check_comment("x" * 128)), 128)

    def test_too_long(self):
        with self.assertRaises(ValueError):
            tp.check_comment("x" * 129)

    def test_control_char(self):
        with self.assertRaises(ValueError):
            tp.check_comment("ab\x00cd")


class TestAddrInput(unittest.TestCase):
    H = "cdac97c9162b2e141ad4463828b2a70efdf8762b97e83563f352becf902e88a6"

    def test_raw(self):
        wc, h, _ = tp.parse_addr_input("0:" + self.H)
        self.assertEqual((wc, h), (0, self.H))

    def test_friendly_roundtrip(self):
        fr = tp.make_friendly(0, self.H, False, True)
        wc, h, _ = tp.parse_addr_input(fr)
        self.assertEqual((wc, h), (0, self.H))

    def test_friendly_mainnet_refused(self):
        fr = tp.make_friendly(0, self.H, False, False)
        with self.assertRaises(tp.GuardRefusal):
            tp.parse_addr_input(fr)

    def test_friendly_bad_crc(self):
        fr = list(tp.make_friendly(0, self.H, False, True))
        fr[10] = "A" if fr[10] != "A" else "B"
        with self.assertRaises(ValueError):
            tp.parse_addr_input("".join(fr))

    def test_bad_wc(self):
        with self.assertRaises(ValueError):
            tp.parse_addr_input("5:" + self.H)


class TestBodyhash(unittest.TestCase):
    def test_match(self):
        ok = tp.verify_bodyhash("aa" * 10, "bb" * 64, "cc" * 32, ".",
                                assembler=lambda b, s: {"hash": "cc" * 32})
        self.assertTrue(ok)

    def test_mismatch(self):
        ok = tp.verify_bodyhash("aa" * 10, "bb" * 64, "dd" * 32, ".",
                                assembler=lambda b, s: {"hash": "cc" * 32})
        self.assertFalse(ok)

    def test_no_hash(self):
        with self.assertRaises(tp.DeviceError):
            tp.verify_bodyhash("aa" * 10, "bb" * 64, "cc" * 32, ".",
                               assembler=lambda b, s: {"boc_hex": "00"})


class _FakeSer:
    def __init__(self, frames):
        self.frames = list(frames)
        self.written = []

    def write(self, b):
        self.written.append(b)

    def flush(self):
        pass

    def read(self, n):
        if self.frames:
            return self.frames.pop(0)
        return b""

    def reset_input_buffer(self):
        pass

    def close(self):
        pass


class TestDeviceShape(unittest.TestCase):
    def _dev(self, frames):
        d = tp.Device.__new__(tp.Device)
        d.ser = _FakeSer(frames)
        d.reader = tp.FrameReader()
        d.next_id = 0
        return d

    def test_sign_tx_is_device_method(self):
        self.assertTrue(callable(getattr(tp.Device, "sign_tx", None)))
        self.assertTrue(callable(getattr(tp.Device, "call", None)))

    def test_sign_tx_sign_flow(self):
        sig = bytes(range(64))
        bh = bytes(range(32))
        d = self._dev([tp.build_frame(0x83, 1, sig + bh)])
        r = d.sign_tx(b"\xaa" * 10, False, timeout=2)
        self.assertEqual(r, ("sign", sig, bh))
        self.assertTrue(d.ser.written[0].startswith(b"TN"))

    def test_sign_tx_rejected_flow(self):
        d = self._dev([tp.build_frame(0x84, 1, b"")])
        self.assertEqual(d.sign_tx(b"\xaa" * 10, True, timeout=2)[0], "rejected")

    def test_sign_tx_timeout_flow(self):
        d = self._dev([tp.build_frame(0x85, 1, b"")])
        self.assertEqual(d.sign_tx(b"\xaa" * 10, False, timeout=2)[0], "timeout")

    def test_call_ping_flow(self):
        d = self._dev([tp.build_frame(0x81, 1, b"PONG")])
        self.assertTrue(d.ping(timeout=2))


if __name__ == "__main__":
    unittest.main(verbosity=2)