"""Check the component's packets against an independent Python implementation.

Run from the project folder:
  uv run --no-project --python 3.13 --with esphome==2026.12.2 --with pycryptodome python tests/test_protocol.py

The reference follows packetutils.py of https://github.com/SleepyNinja0o/Zengge-Home (MIT),
which is known to work with real lights.
"""

import os
from pathlib import Path
import random
import subprocess
import tempfile

from Crypto.Cipher import AES
import esphome

HERE = Path(__file__).parent
ROUNDS = 100


def encrypt(key, value):
    cipher = AES.new(bytes(key)[::-1], AES.MODE_ECB)
    return cipher.encrypt(bytes(value).ljust(16, b"\0")[::-1])[::-1]


def xor(a, b):
    return bytes(x ^ y for x, y in zip(a, b))


def checksum(key, nonce, payload):
    check = encrypt(key, nonce + bytes([len(payload)]))
    for i in range(0, len(payload), 16):
        check = encrypt(key, xor(check, payload[i : i + 16].ljust(16, b"\0")))
    return check


def crypt(key, nonce, payload):
    out = b""
    for i in range(0, len(payload), 16):
        out += xor(encrypt(key, bytes([i // 16]) + nonce), payload[i : i + 16])
    return out


def build(tmp):
    """Compile the component's code with ESPHome's own AES, stubbing only its helpers header."""
    root = Path(esphome.__file__).parent / "components/ble_device_base"
    include = Path(tmp) / "esphome"
    (include / "core").mkdir(parents=True)
    (include / "core/helpers.h").write_text(
        "#pragma once\n#include <cstdint>\n"
        "inline void put_be16(uint8_t *out, uint16_t v) { out[0] = v >> 8; out[1] = v & 0xFF; }\n"
    )
    (include / "components").mkdir()
    (include / "components/ble_device_base").symlink_to(root)
    binary = Path(tmp) / "protocol"
    subprocess.run(
        ["c++", "-std=c++20", "-Wall", "-Wextra", "-fsanitize=address,undefined", f"-I{tmp}",
         HERE / "protocol_cli.cpp", HERE.parent / "components/zengge_mesh/zengge_protocol.cpp",
         root / "ble_aes_ccm.cpp", "-o", binary],
        check=True,
    )
    return lambda *args: subprocess.run([binary, *args], check=True, capture_output=True, text=True).stdout.split()


def main():
    with tempfile.TemporaryDirectory() as tmp:
        run = build(tmp)
        for _ in range(ROUNDS):
            mac, rand, resp, seq = os.urandom(6), os.urandom(8), os.urandom(8), os.urandom(3)
            name, password = "ZenggeMesh", random.choice(["ZenggeTechnology", "short"])

            name_pass = xor(name.encode().ljust(16, b"\0"), password.encode().ljust(16, b"\0"))
            pair = b"\x0c" + rand + encrypt(rand.ljust(16, b"\0"), name_pass)[:8]
            key = encrypt(name_pass, rand + resp)
            assert run("login", name, password, rand.hex(), resp.hex()) == [pair.hex(), key.hex()]

            dest, opcode = random.randrange(0x10000), random.choice([0xD0, 0xE2, 0x01])
            data = os.urandom(random.randrange(11))
            payload = (dest.to_bytes(2, "little") + bytes([opcode]) + b"\x11\x02" + data).ljust(15, b"\0")
            nonce = mac[::-1][:4] + b"\x01" + seq
            packet = seq + checksum(key, nonce, payload)[:2] + crypt(key, nonce, payload)
            assert run("command", key.hex(), mac.hex(), seq.hex(), f"{dest:x}", f"{opcode:x}", data.hex()) == [
                packet.hex()
            ]

            head, status = os.urandom(5), os.urandom(13)
            nonce = mac[::-1][:3] + head
            check = checksum(key, nonce, status)[:2]
            packet = head + check + crypt(key, nonce, status)
            assert run("decrypt", key.hex(), mac.hex(), packet.hex()) == [(head + check + status).hex()]
            broken = packet[:5] + bytes([packet[5] ^ 1]) + packet[6:]
            assert run("decrypt", key.hex(), mac.hex(), broken.hex()) == ["rejected"]
    print(f"OK: login, commands and status match the reference ({ROUNDS} random rounds)")


if __name__ == "__main__":
    main()
