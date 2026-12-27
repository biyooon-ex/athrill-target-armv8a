"""The first user of Raspberry Pi OS: userconf.txt with the password's hash.

The hash is SHA-crypt with SHA-512 (Ulrich Drepper, "Unix crypt using SHA-256 and SHA-512",
in the public domain), which Python does not have any more.

Copyright 2026 Hakoniwa Laboratory
SPDX-License-Identifier: MIT
"""
import hashlib
import re
import secrets

ALPHABET = "./0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz"
ROUNDS = 5000


def repeat(block, size):
    return (block * (size // len(block) + 1))[:size]


def sha512_crypt(password, salt):
    word, seed = password.encode(), salt.encode()
    second = hashlib.sha512(word + seed + word).digest()
    first = hashlib.sha512(word + seed + repeat(second, len(word)))
    count = len(word)
    while count:
        first.update(second if count & 1 else word)
        count >>= 1
    digest = first.digest()
    p = repeat(hashlib.sha512(word * len(word)).digest(), len(word))
    s = repeat(hashlib.sha512(seed * (16 + digest[0])).digest(), len(seed))
    for i in range(ROUNDS):
        turn = p if i % 2 else digest
        turn += (s if i % 3 else b"") + (p if i % 7 else b"")
        digest = hashlib.sha512(turn + (digest if i % 2 else p)).digest()
    text = ""
    for i in range(21):
        a, b, c = (digest[(i * 22 + place) % 63] for place in (0, 21, 42))
        text += in_letters(a << 16 | b << 8 | c, 4)
    return f"$6${salt}${text}{in_letters(digest[63], 2)}"


def in_letters(value, count):
    return "".join(ALPHABET[value >> (6 * i) & 63] for i in range(count))


def is_name(name):
    return re.fullmatch(r"[a-z][a-z0-9-]{0,30}", name) is not None and name != "root"


def userconf(name, password):
    salt = "".join(secrets.choice(ALPHABET) for _ in range(16))
    return f"{name}:{sha512_crypt(password, salt)}\n".encode()
