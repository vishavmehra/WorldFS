"""Hive (qnx/hive/): an independent second computation of the golden values in the C tests.

The C unit tests (test_hive_handshake.c) pin the handshake messages, the two keys and three sealed
records as hex strings. Those strings must not come from the C code under test, so this file
recomputes every one of them from the protocol text in qnx/hive/hive.h using only Python's hashlib,
hmac and its own small ChaCha20-Poly1305, which is itself checked against the RFC 8439 section
2.8.2 vector before it is trusted. If the C and this file ever disagree, one of them is wrong.
"""
import hashlib
import hmac
import re
import struct
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
C_TEST = ROOT / "tests" / "unit" / "test_hive_handshake.c"


# ---- ChaCha20-Poly1305 (RFC 8439), written from the RFC, not from qnx/hive/ ----------------------

def _rotl(x, n):
    return ((x << n) & 0xFFFFFFFF) | (x >> (32 - n))


def _chacha_block(key, counter, nonce):
    state = list(struct.unpack("<4I", b"expand 32-byte k")) + list(struct.unpack("<8I", key)) \
        + [counter] + list(struct.unpack("<3I", nonce))
    x = state[:]

    def qr(a, b, c, d):
        x[a] = (x[a] + x[b]) & 0xFFFFFFFF
        x[d] = _rotl(x[d] ^ x[a], 16)
        x[c] = (x[c] + x[d]) & 0xFFFFFFFF
        x[b] = _rotl(x[b] ^ x[c], 12)
        x[a] = (x[a] + x[b]) & 0xFFFFFFFF
        x[d] = _rotl(x[d] ^ x[a], 8)
        x[c] = (x[c] + x[d]) & 0xFFFFFFFF
        x[b] = _rotl(x[b] ^ x[c], 7)

    for _ in range(10):
        qr(0, 4, 8, 12), qr(1, 5, 9, 13), qr(2, 6, 10, 14), qr(3, 7, 11, 15)
        qr(0, 5, 10, 15), qr(1, 6, 11, 12), qr(2, 7, 8, 13), qr(3, 4, 9, 14)
    return struct.pack("<16I", *[(x[i] + state[i]) & 0xFFFFFFFF for i in range(16)])


def _chacha_xor(key, counter, nonce, data):
    out = bytearray()
    for i in range(0, len(data), 64):
        block = _chacha_block(key, counter + i // 64, nonce)
        out += bytes(a ^ b for a, b in zip(data[i:i + 64], block))
    return bytes(out)


def _poly1305(key, msg):
    r = int.from_bytes(key[:16], "little") & 0x0FFFFFFC0FFFFFFC0FFFFFFC0FFFFFFF
    s = int.from_bytes(key[16:], "little")
    acc = 0
    for i in range(0, len(msg), 16):
        acc = (acc + int.from_bytes(msg[i:i + 16] + b"\x01", "little")) * r % ((1 << 130) - 5)
    return ((acc + s) % (1 << 128)).to_bytes(16, "little")


def _pad16(b):
    return b"\x00" * (-len(b) % 16)


def aead_seal(key, nonce, aad, pt):
    ct = _chacha_xor(key, 1, nonce, pt)
    otk = _chacha_block(key, 0, nonce)[:32]
    mac = aad + _pad16(aad) + ct + _pad16(ct) + struct.pack("<QQ", len(aad), len(ct))
    return ct + _poly1305(otk, mac)


# ---- the hive protocol, written from the description in qnx/hive/hive.h --------------------------

def hkdf(salt, ikm, info, length):
    prk = hmac.new(salt, ikm, hashlib.sha256).digest()
    out, t, i = b"", b"", 1
    while len(out) < length:
        t = hmac.new(prk, t + info + bytes([i]), hashlib.sha256).digest()
        out += t
        i += 1
    return out[:length]


def handshake(psk, id_i, id_r, nonce_i, nonce_r):
    m1 = b"WH\x01\x01" + bytes([len(id_i)]) + id_i + nonce_i
    th = hashlib.sha256(b"wfs-hive-v1" + bytes([len(id_i)]) + id_i + bytes([len(id_r)]) + id_r
                        + nonce_i + nonce_r).digest()
    proof_r = hmac.new(psk, b"wfs-hive-v1 responder" + th, hashlib.sha256).digest()
    proof_i = hmac.new(psk, b"wfs-hive-v1 initiator" + th, hashlib.sha256).digest()
    m2 = b"WH\x01\x02" + nonce_r + proof_r
    m3 = b"WH\x01\x03" + proof_i
    okm = hkdf(th, psk, b"wfs-hive-v1 keys", 64)
    return m1, m2, m3, okm[:32], okm[32:]


def record(key, counter, kind, payload):
    """One frame: length(2) + AEAD(key, 0000 || counter(8, big endian), aad = length, kind|data)."""
    body = len(payload) + 1 + 16
    aad = struct.pack(">H", body)
    nonce = b"\x00" * 4 + struct.pack(">Q", counter)
    return aad + aead_seal(key, nonce, aad, bytes([kind]) + payload)


def gold(name):
    """The hex string of #define GOLD_<name> in the C test, adjacent string literals joined."""
    text = C_TEST.read_text()
    m = re.search(r"#define GOLD_%s\s+((?:\"[0-9a-f]*\"\s*\\?\s*)+)" % name, text)
    assert m, "GOLD_%s not found in %s" % (name, C_TEST)
    return "".join(re.findall(r'"([0-9a-f]*)"', m.group(1)))


PSK = bytes(range(32))
NI = bytes(range(1, 33))
NR = bytes(0x80 + i for i in range(32))


@pytest.fixture(scope="module")
def ref():
    return handshake(PSK, b"alpha", b"bravo", NI, NR)


def test_the_aead_here_is_the_one_in_rfc_8439(  # the reason to trust the rest of this file
):
    key = bytes(range(0x80, 0xA0))
    nonce = bytes.fromhex("070000004041424344454647")
    aad = bytes.fromhex("50515253c0c1c2c3c4c5c6c7")
    pt = (b"Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the "
          b"future, sunscreen would be it.")
    out = aead_seal(key, nonce, aad, pt)
    assert out[-16:].hex() == "1ae10b594f09e26a7e902ecbd0600691"
    assert out[:16].hex() == "d31a8d34648e60db7b86afbc53ef7ec2"


def test_the_c_messages_are_the_reference_messages(ref):
    m1, m2, m3, _, _ = ref
    assert gold("M1") == m1.hex()
    assert gold("M2") == m2.hex()
    assert gold("M3") == m3.hex()


def test_the_c_keys_are_the_reference_keys(ref):
    _, _, _, k_i2r, k_r2i = ref
    assert gold("K_I2R") == k_i2r.hex()
    assert gold("K_R2I") == k_r2i.hex()
    assert k_i2r != k_r2i


def test_the_c_records_are_the_reference_records(ref):
    k_i2r = ref[3]
    assert gold("REC0") == record(k_i2r, 0, 0, b"mv /world/shelf/gear").hex()
    assert gold("REC1") == record(k_i2r, 1, 0, b"").hex()
    assert gold("REC2") == record(k_i2r, 2, 1, b"").hex()


def test_the_two_proofs_are_different_and_each_depends_on_every_input():
    base = handshake(PSK, b"alpha", b"bravo", NI, NR)
    assert base[1][36:] != base[2][4:]
    variants = [
        handshake(PSK[:-1] + b"\x00", b"alpha", b"bravo", NI, NR),
        handshake(PSK, b"alphb", b"bravo", NI, NR),
        handshake(PSK, b"alpha", b"bravp", NI, NR),
        handshake(PSK, b"alpha", b"bravo", NI[:-1] + b"\x00", NR),
        handshake(PSK, b"alpha", b"bravo", NI, NR[:-1] + b"\x00"),
    ]
    for v in variants:
        assert v[1][36:] != base[1][36:] and v[2][4:] != base[2][4:] and v[3] != base[3]


def test_the_c_test_file_holds_every_golden_constant():
    for name in ("M1", "M2", "M3", "K_I2R", "K_R2I", "REC0", "REC1", "REC2"):
        assert re.fullmatch(r"[0-9a-f]+", gold(name))
