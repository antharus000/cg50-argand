#!/usr/bin/env python3
"""check_mac.py objdump.exe objects_dir

Fails if any add-in object reads MACH or MACL with a path back to a call, or to the
function's entry, that has no multiply on it: such a read trusts MAC to survive a call.

With -mhitachi alone GCC treats MAC as saved across every call, but the SDK's libgcc is
built with the default ABI and __muldf3 changes it. -mnomacsave in the Makefile is what
keeps GCC from relying on it; this checks the compiled result, not the flag.
"""
import os
import re
import subprocess
import sys

MUL = re.compile(r"\b(mul\.l|dmulu\.l|dmuls\.l|mulu\.w|muls\.w|mac\.[wl]|clrmac)\b")
STS = re.compile(r"\bsts\s+mac[lh],")
LDS = re.compile(r"\blds(\.l)?\s+\S+,mac[lh]\b")
CALL = re.compile(r"\b(jsr|bsr|bsrf)\b")
BRANCH = re.compile(r"(bf|bt|bf/s|bt/s|bf\.s|bt\.s|bra)\s+([0-9a-f]+)")
NO_FALL = ("bra", "rts", "jmp", "braf")
DELAYED = ("bra", "bf.s", "bt.s", "bf/s", "bt/s", "rts", "jmp", "braf")


def functions(objdump, path):
    text = subprocess.run([objdump, "-d", "-r", path], capture_output=True, text=True, check=True).stdout
    funcs, cur = {}, None
    for line in text.splitlines():
        m = re.match(r"^[0-9a-f]+ <([^>]+)>:", line)
        if m:
            cur = m.group(1)
            funcs[cur] = []
            continue
        m = re.match(r"^\s+([0-9a-f]+):\t[0-9a-f ]+\t(.*)$", line)
        if m and cur:
            funcs[cur].append((int(m.group(1), 16), m.group(2).strip()))
    return funcs


def predecessors(ins):
    addr = {a: i for i, (a, _) in enumerate(ins)}
    preds = {i: [] for i in range(len(ins))}
    for i, (_, t) in enumerate(ins):
        op = t.split()[0] if t else ""
        m = BRANCH.match(t)
        if m and int(m.group(2), 16) in addr:
            # A delayed branch takes effect after its slot.
            src = i + 1 if op in DELAYED else i
            if src < len(ins):
                preds[addr[int(m.group(2), 16)]].append(src)
        if i + 1 < len(ins):
            preds[i + 1].append(i)  # the next instruction, or the delay slot
    for i, (_, t) in enumerate(ins):
        op = t.split()[0] if t else ""
        if op in NO_FALL and i + 2 < len(ins):
            preds[i + 2] = [p for p in preds[i + 2] if p != i + 1]
    return preds


def stale_reads(ins):
    preds = predecessors(ins)
    for i, (a, t) in enumerate(ins):
        if not STS.search(t):
            continue
        # In a call's delay slot the read runs before the call: start from before the call.
        in_slot = i > 0 and CALL.search(ins[i - 1][1])
        seen, stack = set(), list(preds[i - 1] if in_slot else preds[i])
        while stack:
            j = stack.pop()
            if j in seen:
                continue
            seen.add(j)
            tj = ins[j][1]
            # Anything in the delay slot of a call, a multiply too, runs before the call.
            if j > 0 and CALL.search(ins[j - 1][1]):
                yield a, t, "call", ins[j - 1][0]
                break
            if MUL.search(tj) or LDS.search(tj):
                continue
            if CALL.search(tj):
                yield a, t, "call", ins[j][0]
                break
            if j == 0:
                yield a, t, "entry", 0
                break
            stack.extend(preds[j])


def main():
    objdump, folder = sys.argv[1], sys.argv[2]
    bad = total = 0
    for name in sorted(os.listdir(folder)):
        if not name.endswith(".o"):
            continue
        for func, ins in functions(objdump, os.path.join(folder, name)).items():
            total += sum(1 for _, t in ins if STS.search(t))
            for a, t, why, where in stale_reads(ins):
                print(f"FAIL: {name} {func} +{a:x}: {t}, reached from the {why} at +{where:x} with no multiply")
                bad += 1
    print(f"check_mac: {total} reads of MAC checked, {bad} stale")
    # No reads at all would mean the disassembly was not understood.
    if total == 0:
        print("FAIL: no reads of MAC found, so nothing was really checked")
        return 1
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
