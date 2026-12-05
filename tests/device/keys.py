#!/usr/bin/env python3
"""keys.py scenes.txt out_dir

Turns each line "name: tokens" of scenes.txt into out_dir/name.txt, the key codes for
sh4emu and the host build. A token is a key name, optionally *count, or characters to type:
p is pi and r is the root sign, as in the mock's scripts.
"""
import os
import sys

NAMED = {"F1": 30009, "F2": 30010, "F3": 30011, "F4": 30012, "F5": 30013, "F6": 30014, "EXE": 30004,
         "EXIT": 30002, "AC": 30015, "DEL": 30025, "LEFT": 30020, "UP": 30018, "DOWN": 30023,
         "RIGHT": 30021, "PLUS": 0x89, "MINUS": 0x99}
CHARS = {".": 0x2E, "-": 0x87, "+": 0x89, "/": 0xB9, ",": 0x2C, "i": 0x7F50, "p": 0xD0, "r": 0x86}
CHARS.update({c: ord(c) for c in "0123456789"})


def codes(tokens):
    out = []
    for token in tokens:
        repeat = 1
        if "*" in token and token.split("*")[1].isdigit():
            token, n = token.split("*")
            repeat = int(n)
        for _ in range(repeat):
            if token in NAMED:
                out.append(NAMED[token])
            else:
                out.extend(CHARS[c] for c in token)
    return out


def main():
    with open(sys.argv[1], encoding="ascii") as f:
        for line in f:
            line = line.split("#")[0].strip()
            if not line:
                continue
            name, tokens = line.split(":", 1)
            with open(os.path.join(sys.argv[2], name.strip() + ".txt"), "w", encoding="ascii") as o:
                o.write(" ".join(map(str, codes(tokens.split()))) + "\n")


if __name__ == "__main__":
    main()
