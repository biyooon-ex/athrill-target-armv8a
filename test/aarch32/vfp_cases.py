"""Emit the VFP input vectors for vfp.S."""
import struct


def floats(width):
    fmt = {32: "f", 64: "d"}[width]
    sign = 1 << (width - 1)
    frac = {32: 23, 64: 52}[width]
    inf = sign - (1 << frac)
    one = int.from_bytes(struct.pack("<" + fmt, 1.0), "little")
    quiet = inf | (1 << (frac - 1)) | 0x135
    signal = inf | 0x246
    values = [0, one, 1, (1 << frac) - 1, 1 << frac, inf - 1, inf, quiet, signal,
              one + 1, one - 1, one + (1 << frac), inf - (1 << frac)]
    values += [int.from_bytes(struct.pack("<" + fmt, x), "little")
               for x in (0.5, 1.5, 2.5, 3.5, 0.125, 32767.5, 65535.5,
                         2**31 - 0.5, 2**31, 2**31 + 0.5, 2**32 - 0.5, 2**32)]
    values += [one - (frac + 1) * (1 << frac), inf - (1 << frac) - 1,
               (1 << frac) + 1, inf | 0x77, quiet + 1, one + (1 << (frac - 1)) + 1,
               one + (1 << (frac - 1)) - 1]
    return values + [x | sign for x in values]


def triples(values):
    for i, value in enumerate(values):
        yield value, values[(i + 1) % 64], values[(i * 5 + 3) % 64]


def floating(width):
    values = floats(width)
    zero, one, tiny, denorm, normal, largest, inf, quiet, signal = values[:9]
    rows = [
        (quiet, inf, zero), (signal, zero, inf), (quiet, zero, inf),
        (inf, inf, zero), (zero, zero, zero), (one, one, one),
        (tiny, tiny, tiny), (denorm, normal, denorm), (normal, normal, tiny),
        (largest, largest, largest), (inf, inf, inf), (signal, quiet, signal),
    ]
    rows.extend(triples(values))
    return rows


def integers():
    values = [0, 1, 2, 3, 0x7fff, 0x8000, 0xffff, 0x10000, 0x1000001,
              0x7fffffff, 0x80000000, 0xfffffffe, 0xffffffff, 0x55555555,
              0xaaaaaaaa, 0x12345678]
    values += [x ^ 0xffffffff for x in values]
    values += [(x + 1) & 0xffffffff for x in values]
    return triples(values)


def halves():
    values = [0, 1, 0x3ff, 0x400, 0x401, 0x3800, 0x3c00, 0x3c01, 0x7bff,
              0x7c00, 0x7c01, 0x7c55, 0x7e12, 0x7fff, 0x3555, 0x3e00]
    values += [x | 0x8000 for x in values]
    return triples([x | (y << 16) for x, y in zip(values + values, values[::-1] + values)])


def emit():
    for index, pool in enumerate((floating(32), floating(64), integers(), halves()), 1):
        print(f"pool{index}:")
        rows = list(pool)
        assert len(rows) == (76 if index in (1, 2) else 64)
        print(f".quad {len(rows)}")
        for d, n, m in rows:
            print(f".quad 0x{d:016x}, 0x{n:016x}, 0x{m:016x}")


if __name__ == "__main__":
    emit()
