"""Insert source/target guards in test copies of the translated modules."""
import csv
from collections import defaultdict
from pathlib import Path
import re
import sys


def rows(path):
    with path.open(encoding="utf-8", newline="") as f:
        return list(csv.DictReader(f, delimiter="\t"))


def main():
    xlat, review, output = map(Path, sys.argv[1:4])
    modules = sys.argv[4:]
    sites = defaultdict(dict)
    targets = defaultdict(set)
    for target in rows(review / "indirect-targets.tsv"):
        targets[target["site"]].add(target["declared_value"])
    for row in rows(review / "indirect-sites.tsv"):
        site = row["site"]
        if not targets[site] and row["origin"] != "cabinet_only":
            raise ValueError(f"{site}: missing target set")
        module = row["source"].split(".ASM:")[0]
        sites[module][site] = row
    if set(sites) != set(modules):
        raise ValueError(f"module list changed: {sorted(set(sites) ^ set(modules))}")
    output.mkdir(parents=True, exist_ok=True)
    for module, places in sites.items():
        generated = (xlat / f"gsp_{module}.c").read_text()
        def guard(match):
            site = match[1]
            if site not in places:
                return match[0]
            row = places.pop(site)
            register = int(row["register"][1:])
            op = row["instruction"]
            if f"/* {op} {row['register']} */" not in match[0].lower():
                raise ValueError(f"{site}: generated instruction differs from map")
            choices = " ".join(f"case 0x{target}u:" for target in sorted(targets[site]))
            allowed = choices + " break;" if choices else ""
            return (f'{{ static int visited; if (!visited) {{ visited = 1; puts("indirect {site}"); }} '
                    f'switch (c->r[{register}]) {{ {allowed} default: '
                    f'fprintf(stderr, "unlisted {module} {site} -> %08X\\n", (unsigned)c->r[{register}]); '
                    f'exit(2); }} }}\n' + match[0])
        checked = re.sub(r"GSP_TRACE_INSN\(c, 0x([0-9A-F]{8})u\);[^\n]*", guard, generated)
        if places:
            raise ValueError(f"{module}: missing translated instructions {sorted(places)}")
        path = output / f"gsp_{module}.c"
        content = "#include <stdio.h>\n#include <stdlib.h>\n" + checked
        if not path.exists() or path.read_text() != content:
            path.write_text(content)


if __name__ == "__main__":
    main()
