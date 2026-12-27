"""Make the system probe's fixed-size cases. The operands use r0, r1 and r4."""
from itertools import product


def single(cp, read, n, m, op, opc=0):
    return 0xee000010 | (opc << 21) | (read << 20) | (n << 16) | (cp << 8) | (op << 5) | m


def pair(cp, read, m, op):
    return 0xec410000 | (read << 20) | (cp << 8) | (op << 4) | m


def row(name, code, status, kctl=0, sctlr=0, mdcr=6, mdscr=0, hstr=0,
        host=3, hcr=0, pm=0, check=0, irq=0):
    words = [status, kctl, sctlr, mdcr, mdscr, hstr, host, hcr, pm, check, irq, 0]
    print("/* " + name + " */")
    print(".word " + ", ".join(hex(x) for x in words))
    print(".hword " + ", ".join(hex(x) for x in code))
    print(".space", 16 - 2 * len(code))


def cases(name, insn, **controls):
    for thumb, cond in product((False, True), (14, 0, 1)):
        status = 0x480a0010 | (thumb << 5)
        if thumb:
            code = [0xbf00 | (cond << 4) | 8] if cond != 14 else [0xbf00]
            code += [insn >> 16, insn & 65535, 0xdf00]
        else:
            code = [insn & 65535, (insn >> 16 & 4095) | (cond << 12), 0, 0xef00]
        settings = controls.copy()
        if cond == 1:
            settings["check"] = 0
        row(name, code, status, **settings)


def timers():
    for enabled in (False, True):
        mask = 0x303 if enabled else 0
        cases("CNTFRQ", single(15, 1, 14, 0, 0), kctl=mask, check=1)
        for virtual in (0, 1):
            cases("counter", pair(15, 1, 14, virtual), kctl=mask, check=2 + virtual)
            for read in (0, 1):
                cases("TVAL", single(15, read, 14, 2 + virtual, 0), kctl=mask, check=(4 if read else 9) + virtual)
                cases("CTL", single(15, read, 14, 2 + virtual, 1), kctl=mask)
                cases("CVAL", pair(15, read, 14, 2 + virtual), kctl=mask, check=(11 if read else 13) + virtual)
    for mask in (1, 2):
        cases("CNTFRQ", single(15, 1, 14, 0, 0), kctl=mask, check=1)
    for virtual in (0, 1):
        cases("one counter", pair(15, 1, 14, virtual), kctl=2 - virtual)
        cases("one timer", pair(15, 1, 14, 2 + virtual), kctl=0x100 << virtual)
    cases("EL2 CNTPCT", pair(15, 1, 14, 0), kctl=1, host=2)
    for read in (0, 1):
        cases("EL2 CNTP_CTL", single(15, read, 14, 2, 1), kctl=512, host=1)
        cases("EL2 CNTP_TVAL", single(15, read, 14, 2, 0), kctl=512, host=1)
        cases("EL2 CNTP_CVAL", pair(15, read, 14, 2), kctl=512, host=1)


def pmu():
    for pm in (0, 1):
        for m, ops in ((12, range(8)), (13, range(3)), (14, (0, 3))):
            for op in ops:
                for read in (0, 1):
                    if pm and read and (m, op) in ((12, 0), (12, 6), (12, 7), (13, 1)):	# what is implemented
                        continue
                    if (m, op) == (12, 4) and read:
                        continue
                    if ((m == 12 and op >= 6) or (m, op) == (14, 0)) and not read:
                        continue
                    check = 6 if (m, op) == (13, 0) and read else 0
                    cases("PMU", single(15, read, 9, m, op), pm=pm, check=check)
        for read in (0, 1):
            if not (pm and read):
                cases("PMCCFILTR", single(15, read, 14, 15, 7), pm=pm)
            for op in range(6):
                for m in (8, 12):
                    if (pm, read, m) == (1, 1, 12):
                        continue
                    cases("PM event", single(15, read, 14, m, op), pm=pm)
    for pm, m, op in ((2, 12, 4), (4, 13, 0), (8, 12, 5), (8, 13, 2)):
        cases("PMUSERENR", single(15, int(pm != 2), 9, m, op), pm=pm, check=6 if pm == 4 else 0)
    cases("ER", single(15, 1, 14, 8, 1), pm=8)
    cases("TPM", single(15, 1, 9, 13, 0), pm=1, mdcr=0x46)
    cases("ER write", single(15, 0, 14, 8, 0), pm=8)


def debug():
    for mdcr in (0x206, 0x106):
        cases("DBGDIDR", single(14, 1, 0, 0, 0), mdcr=mdcr)
    for mdcr in (6, 0x106, 0x806):
        for n in (1, 2):
            cases("debug ROM", single(14, 1, n, 0, 0), mdcr=mdcr)


def waits():
    for wfe, enabled in ((False, False), (False, True), (True, True)):
        control = (0x40000 if wfe else 0x10000) if enabled else 0
        for thumb, cond in product((False, True), (14, 0, 1)):
            status = 0x480a0010 | (thumb << 5)
            in_it = thumb and cond == 0
            code = []
            if thumb:
                if wfe:
                    code.append(0xbf20)
                code += [0xbf00 | (cond << 4) | 8 if cond != 14 else 0xbf00]
                code += [0xbf20 if wfe else 0xbf30, 0xdf00]
            else:
                if wfe:
                    code += [0xf002, 0xe320]
                code += [0xf002 if wfe else 0xf003, (cond << 12) | 0x320, 0, 0xef00]
            wake = enabled and not wfe and cond != 1
            if enabled or not in_it:
                row("WFE" if wfe else "WFI", code, status, sctlr=control, check=8 if wake else 0)
            if enabled and not wfe and not in_it:
                row("EL2 wait", code, status, sctlr=control, hcr=0x4000 if wfe else 0x2000)


def interrupts():
    for endian, z in product((0, 1), repeat=2):
        flags = 0x880a0010 | (z << 30) | (endian << 9)
        row("ARM IRQ", [1, 0xe280, 0, 0xef00], flags, irq=1)
        for length in range(1, 5):
            for conds in product((0, 1), repeat=length):
                mask = (1 << (4 - length)) | sum(c << (4 - i) for i, c in enumerate(conds[1:], 1))
                it = (conds[0] << 4) | mask
                for slot in range(length):
                    status = flags | 0x20 | ((it & 3) << 25) | ((it & 0xfc) << 8)
                    code = [0x3000 | (1 << i) for i in range(slot, length)] + [0xdf00]
                    row("IT IRQ", code, status, irq=1)
                    it = (it & 0xe0) | ((it << 1) & 31)


def main():
    for read in (0, 1):
        cases("TPIDRURW", single(15, read, 13, 0, 2))
        cases("TPIDRURO", single(15, read, 13, 0, 3))
        cases("HSTR.T13", single(15, read, 13, 0, 2), hstr=0x2000)
    for m, op in ((10, 5), (10, 4), (5, 4)):
        cases("barrier", single(15, 0, 7, m, op), sctlr=32)
        cases("HSTR.T7", single(15, 0, 7, m, op), sctlr=32, hstr=128)
    for insn in (0xee100f10, 0xee000f10, 0xec510f00, 0xec410f00, 0xed945f01, 0xed845f01,
                 0xee100e50, 0xee000e50, 0xec510e00, 0xec410e00):
        cases("CP transfer", insn)
        row("unconditional space", [insn & 65535, insn >> 16 | 0x1000, 0, 0xef00], 0x480a0010)
        row("unconditional space", [insn >> 16 | 0x1000, insn & 65535, 0xdf00], 0x480a0030)
    cases("HSTR.T13", single(15, 1, 13, 0, 3), hstr=0x2000)
    timers()
    pmu()
    debug()
    waits()
    interrupts()


if __name__ == "__main__":
    main()
