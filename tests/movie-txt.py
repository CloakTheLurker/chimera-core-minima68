#!/usr/bin/env python3
"""Writes a movie text file for the window test: the [Input] block
chimera-run --new-project takes (LogKey plus one entry a frame), over
the controls the panel file says are live, with the presses given held.

usage: movie-txt.py <panel.out> <frames> <out.movie.txt>
                    [press=<control>:<first>:<count> ...]

<panel.out> is the test harness's --list-panel output for the same game
and settings (its live controls, in panel order), as make-project.py
takes it. first is the 0-based row: the press shows from frame
first+1 of the movie. This core has no axes, so axis lines in the
panel are refused rather than guessed at.
"""
import sys


def player_of(name):
    return int(name[1]) if len(name) > 2 and name[0] == "P" and name[1].isdigit() else 0


def main():
    panel, frames, out = sys.argv[1], int(sys.argv[2]), sys.argv[3]
    presses = {}
    for o in sys.argv[4:]:
        control, first, count = o.split("=", 1)[1].rsplit(":", 2)
        presses.setdefault(control, []).append((int(first), int(count)))

    buttons = []
    for line in open(panel):
        word = line.split()
        if len(word) >= 3 and word[0] == "panel" and word[-1] == "active":
            buttons.append(line[line.index("'") + 1:line.rindex("'")])
        elif len(word) == 3 and word[0] == "axis" and word[2] == "active":
            sys.exit("movie-txt.py: live axes are not supported (this core has none)")

    groups = max([player_of(b) for b in buttons] + [0]) + 1
    key = ""
    for g in range(groups):
        key += "#"
        for b in buttons:
            if player_of(b) == g:
                key += b + "|"
    rows = []
    for f in range(frames):
        row = ""
        for g in range(groups):
            row += "|"
            for b in buttons:
                if player_of(b) == g:
                    row += "X" if any(first <= f < first + count
                                      for first, count in presses.get(b, [])) else "."
        rows.append(row + "|")
    with open(out, "w") as fh:
        fh.write("[Input]\nLogKey:" + key + "\n" + "\n".join(rows) + "\n[/Input]\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
