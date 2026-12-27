"""Emit NEON inputs as three 128-bit operands per sample."""
from vfp_cases import floating, halves


def vector(values, bits):
    mask = (1 << bits) - 1
    return sum((value & mask) << (i * bits) for i, value in enumerate(values))


def integers(bits, shifts):
    sign = 1 << (bits - 1)
    alternating = (2 * sign - 1) // 3
    values = [0, 1, -1, 2, -2, sign, sign - 1, sign + 1, sign - 2, alternating,
              2 * alternating, 3, 7, 42, -37, 0x123456789abcdef0]
    lanes = 128 // bits
    amounts = list(range(-bits - 1, bits + 2)) if shifts else values
    for i in range(0, len(amounts), lanes // 2):
        a = [amounts[(i + e) % len(amounts)] for e in range(lanes)]
        b = [values[(i + 3 * e + 1) % len(values)] for e in range(lanes)]
        c = [values[(i + 5 * e + 2) % len(values)] for e in range(lanes)]
        yield tuple(vector(row, bits) for row in (c, a, b))
    for i, value in enumerate(values):
        a = amounts[i % len(amounts)]
        b = values[(i + 1) % len(values)]
        yield tuple(vector([x] * lanes, bits) for x in (value, a, b))


def floats(rows):
    rows = list(rows)
    for i, row in enumerate(rows):
        yield tuple(vector([row[j], *(rows[(i + k) % len(rows)][j] for k in (1, 3, 5))], 32)
                    for j in range(3))


def emit():
    pools = [integers(bits, False) for bits in (8, 16, 32, 64)]
    pools += [floats(floating(32)), floats(halves())]
    pools += [integers(bits, True) for bits in (8, 16, 32, 64)]
    print("pools:")
    for i in range(len(pools)):
        print(f".word pool{i + 1} - pools")
    for i, pool in enumerate(pools, 1):
        rows = list(pool)
        print(f"pool{i}:")
        print(f".quad {len(rows)}")
        for row in rows:
            print(".quad " + ", ".join(f"0x{(x >> shift) & 0xffffffffffffffff:016x}"
                                        for x in row for shift in (0, 64)))


if __name__ == "__main__":
    emit()
