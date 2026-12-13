#!/usr/bin/env python3
"""Prints what the test program (tests/make-testprog.py) left in the
machine's memory, from a dump of the RAM domain: one name=value a line.
The program keeps its results at $0600.

usage: results.py RAM.bin [NAME]   (with a NAME, its value alone)"""
import sys

BASE = 0x600
w = open(sys.argv[1], "rb").read()
if len(w) < 0x10000:
    sys.exit("too short to be the Minima68 memory")
v = {
    "padSeen": w[BASE + 0],   # every joystick bit seen so far
    "padLast": w[BASE + 1],   # the buttons on the last frame
    "frames": w[BASE + 2] | w[BASE + 3] << 8,
    "timer": w[BASE + 0x10],  # the vsync count the interrupt keeps
}
if len(sys.argv) > 2:
    print(v[sys.argv[2]])
else:
    for k, x in v.items():
        print(f"{k}={x}")
