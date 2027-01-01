#!/usr/bin/env python3
"""Give firmware integer division the Cortex-M3 result on every host.

The display firmware divides by zero in normal operation (for example with
zero battery and pedal power). The Cortex-M3 UDIV/SDIV instructions return 0
for a zero divisor and INT_MIN for INT_MIN / -1, so the display continues. On
x86 these operations raise SIGFPE and in WebAssembly they trap.

This script rewrites a textual LLVM IR module: every udiv, sdiv, urem and srem
whose divisor is not a literal other than 0 and -1 becomes a call to a
sim_cm3_* helper (simulator/src/sim_cm3div.c). It stops with an error on any
division it cannot rewrite, so no trapping division is left silently.

usage: cm3_div.py <in.ll> <out.ll>
"""
import re
import sys

DIV_RE = re.compile(
    r"^(?P<indent>\s*)(?P<res>%[-\w.$]+) = (?P<op>udiv|sdiv|urem|srem)(?: exact)? "
    r"(?P<ty>i\d+) (?P<a>[^,\s]+), (?P<b>[^,\s]+)(?P<rest>,.*)?$"
)
ANY_RE = re.compile(r"= (udiv|sdiv|urem|srem)\b|\b(udiv|sdiv|urem|srem) \(")
LITERAL_RE = re.compile(r"^-?\d+$")


def main(src, dst):
    with open(src) as f:
        lines = f.read().split("\n")

    used = {}
    calls = 0
    out = []
    for n, line in enumerate(lines, 1):
        if line.lstrip().startswith(";") or not ANY_RE.search(line):
            out.append(line)
            continue
        m = DIV_RE.match(line)
        if not m:
            sys.exit("%s:%d: cannot rewrite division: %s" % (src, n, line.strip()))
        ty, b = m.group("ty"), m.group("b")
        if ty not in ("i32", "i64"):
            sys.exit("%s:%d: unsupported division type %s: %s" % (src, n, ty, line.strip()))
        if LITERAL_RE.match(b) and int(b) not in (0, -1):
            out.append(line)  # constant divisor: no zero divisor and no overflow
            continue
        name = "sim_cm3_%s%s" % (m.group("op"), ty[1:])
        used[name] = ty
        calls += 1
        out.append("%s%s = call %s @%s(%s %s, %s %s)%s" % (
            m.group("indent"), m.group("res"), ty, name, ty, m.group("a"), ty, b, m.group("rest") or ""))

    for name in sorted(used):
        out.append("declare %s @%s(%s, %s)" % (used[name], name, used[name], used[name]))
    with open(dst, "w") as f:
        f.write("\n".join(out) + "\n")
    print("cm3_div: %s: %d division(s) rewritten" % (src, calls))


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    main(sys.argv[1], sys.argv[2])
