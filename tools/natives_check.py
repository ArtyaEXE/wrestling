"""Every entry of natives.txt must have native code registered at its address.

    python natives_check.py NATIVES_TXT SYMBOLS_TXT REPORT

An entry nobody registers is not harmless: gsp2c starts a block at every listed address, so the original's blocks
there are cut in two and native code that charges the original's blocks (LEAF_BLK) no longer matches them. (2026-11-20:
a wrong table row put two addresses inside TAKER's mode_chokehold; the runs diverged with no error at start.)
Exit 1 if any entry is not registered (REPORT: a wwf_engine --report file, which lists the registered addresses).
"""
import re
import sys


def main():
    nat, syms, rep = sys.argv[1:4]
    by_name = {}
    for line in open(syms):
        parts = line.split()
        if len(parts) == 2:
            by_name.setdefault(parts[1], int(parts[0], 16))
    registered = set()
    for line in open(rep):
        m = re.match(r"native .* at ([0-9A-F]{8})$", line.strip())
        if m:
            registered.add(int(m.group(1), 16))
    bad = []
    for line in open(nat):
        fields = line.split()
        if not fields or fields[0].startswith("#"):
            continue
        e = fields[0]  # Local assembly labels contain '#'; comments begin at the next token.
        if len(fields) > 1 and not fields[1].startswith("#"):
            bad.append(f"{line.strip()}: unexpected text after entry")
            continue
        addr = int(e, 16) if e.startswith("0x") else by_name.get(e)
        if addr is None:
            bad.append(f"{e}: no such symbol")
        elif addr not in registered:
            bad.append(f"{e} ({addr:08X}): listed in natives.txt but no native code is registered there")
    for b in bad:
        print(b)
    print(f"natives.txt: {len(bad)} entries without native code" if bad else "natives.txt: every entry is registered")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
