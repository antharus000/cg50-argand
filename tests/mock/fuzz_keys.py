#!/usr/bin/env python3
"""Write a pseudo-random key script for the mock: fuzz_keys.py out.txt [keys] [seed]."""
import random
import sys

KEYS = (
    ["EXE"] * 8 + ["F1"] * 5 + ["F2"] * 4 + ["F3"] * 3 + ["F4"] * 3 + ["F5"] * 2 + ["F6"] * 6
    + ["DEL"] * 3 + ["AC"] * 2 + ["EXIT"] * 4 + ["UP"] * 6 + ["DOWN"] * 8
    + ["LEFT"] * 5 + ["RIGHT"] * 5 + ["MENU"] * 2 + ["SHIFT"] * 2
    + list("0123456789") * 3 + [".", "-", "~", "/", "|", "+", ",", "i", "p", "r"] * 3 + ["x", "Z"]
)


def main():
    path = sys.argv[1]
    count = int(sys.argv[2]) if len(sys.argv) > 2 else 100000
    rng = random.Random(int(sys.argv[3]) if len(sys.argv) > 3 else 1)
    with open(path, "w", encoding="ascii") as f:
        for i in range(count):
            f.write(rng.choice(KEYS) + ("\n" if i % 16 == 15 else " "))


if __name__ == "__main__":
    main()
