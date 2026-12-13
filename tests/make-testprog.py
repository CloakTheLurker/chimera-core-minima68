#!/usr/bin/env python3
"""Writes the test program (testprog.bin) of this repository's own: a
Minima68 program in MC6800 machine code, assembled by the small assembler
below. It is nobody's game.

The program sets a palette, two tile patterns, the first tiles of the
tile map, one sprite pattern and sprite 0, and the sound registers; then
it loops once per vsync interrupt (the handler at $FFF8 counts them, as
Inufuto's Cate runtime does): it counts frames at $0602, reads the
joystick at $FF80 (keeping the last reading at $0601 and every button
seen so far at $0600), puts the frame counter on the sprite's x and the
joystick byte in the first tone's frequency low byte, so the picture and
the sound both answer the buttons. tests/results.py reads $0600.

usage: make-testprog.py <out.bin> [nopad]

nopad writes the twin that never reads the joystick (for the lag test).

The opcodes are those of upstream's Cpu6800 instruction table
(extern/Minima68/core/Cpu6800.cpp, whose comments number them)."""

# mnemonic -> (opcode, operand form)  form: -, #b, #w, w, r (relative)
OPS = {
    "NOP": (0x01, "-"), "CLI": (0x0E, "-"), "SEI": (0x0F, "-"),
    "TAB": (0x16, "-"), "ABA": (0x1B, "-"),
    "BRA": (0x20, "r"), "BNE": (0x26, "r"), "BEQ": (0x27, "r"),
    "PULA": (0x32, "-"), "PSHA": (0x36, "-"), "RTI": (0x3B, "-"),
    "INCA": (0x4C, "-"),
    "LDAA": (None, None), "LDAB": (None, None),
    "STAA": (None, None), "STAB": (None, None),
    "ORAA": (None, None), "CMPA": (0x81, "#b"),
    "LDS": (None, None), "LDX": (0xCE, "#w"),
    "INC": (0x7C, "w"), "JMP": (0x7E, "w"), "STX": (0xFF, "w"),
}
FORMS = {  # mnemonic, form -> opcode (the ones the program uses)
    ("LDAA", "#b"): 0x86, ("LDAA", "w"): 0xB6,
    ("LDAB", "#b"): 0xC6, ("LDAB", "w"): 0xF6,
    ("STAA", "w"): 0xB7, ("STAB", "w"): 0xF7,
    ("ORAA", "#b"): 0x8A, ("ORAA", "w"): 0xBA,
    ("LDS", "#w"): 0x8E, ("LDS", "w"): 0xBE,
    ("CMPA", "w"): 0xB1,
}
IMM8 = {"LDAA", "LDAB", "CMPA", "ORAA"}
IMM16 = {"LDS", "LDX"}


def assemble(lines, origin=0x0100):
    # pass 1: sizes and labels
    labels = {}
    items = []  # (form, opcode, operand text, ea)
    ea = origin
    for raw in lines:
        line = raw.strip()
        if not line or line.startswith(";"):
            continue
        if ":" in line:
            name, line = line.split(":", 1)
            labels[name.strip()] = ea
            line = line.strip()
            if not line:
                continue
        parts = line.split(None, 1)
        mnem = parts[0]
        operand = parts[1].strip() if len(parts) > 1 else ""
        if operand.startswith("#"):
            form = "#w" if mnem in IMM16 else "#b"
            size = 1 + (2 if form == "#w" else 1)
        elif mnem in ("BRA", "BNE", "BEQ"):
            form, size = "r", 2
        elif operand:
            form, size = "w", 3
        else:
            form, size = "-", 1
        opcode = FORMS.get((mnem, form)) or OPS[mnem][0]
        items.append((form, opcode, operand, ea))
        ea += size

    def value(text):
        text = text.lstrip("#")
        if text in labels:
            return labels[text]
        return int(text[1:], 16) if text.startswith("$") else int(text, 0)

    out = bytearray(ea - origin)
    for form, opcode, operand, at in items:
        i = at - origin
        out[i] = opcode
        if form == "#b":
            out[i + 1] = value(operand) & 0xFF
        elif form in ("#w", "w"):
            v = value(operand)
            out[i + 1], out[i + 2] = (v >> 8) & 0xFF, v & 0xFF
        elif form == "r":
            rel = value(operand) - (at + 2)
            assert -128 <= rel <= 127, "branch out of range"
            out[i + 1] = rel & 0xFF
    return bytes(out)


def poke(addr, value):
    return [f"LDAA #{value}", f"STAA ${addr:04X}"]


def program(nopad=False):
    lines = [
        "start: LDS #$CFFF",
        "LDX handler",
        "STX $FFF8",
    ]
    # palette: 16 colours, red green blue a byte each at $FF00
    palette = [(0, 0, 0), (255, 0, 0), (0, 255, 0), (0, 0, 255),
               (255, 255, 0), (0, 255, 255), (255, 0, 255), (255, 255, 255)]
    palette += [(i * 16, i * 16, i * 16) for i in range(8, 16)]
    for i, (r, g, b) in enumerate(palette):
        lines += poke(0xFF00 + i * 3, r)
        lines += poke(0xFF00 + i * 3 + 1, g)
        lines += poke(0xFF00 + i * 3 + 2, b)
    # tile 1's pattern at $D010: solid colour 1; tile 2's at $D020: colour 3
    for i in range(16):
        lines += poke(0xD010 + i, 0x11)
        lines += poke(0xD020 + i, 0x33)
    # the first two tiles of the tile map's first line; the rest stays 0
    lines += poke(0xF000, 1)
    lines += poke(0xF001, 2)
    # sprite pattern 2 at $E080: solid colour 2
    for i in range(64):
        lines += poke(0xE080 + i, 0x22)
    # sprite 0: y 16, x 50 (the loop moves x), pattern 2
    lines += poke(0xF800, 16)
    lines += poke(0xF801, 50)
    lines += poke(0xF802, 2)
    lines += poke(0xF803, 0)
    # sound: tone 0 at 440 ($01B8), tones 1 and 2 quieter/silent, noise on
    lines += poke(0xFF40, 0x01)
    lines += poke(0xFF41, 0xB8)
    lines += poke(0xFF46, 63)
    lines += poke(0xFF48, 32)
    lines += poke(0xFF4A, 0)
    lines += poke(0xFF4C, 0x10)
    lines += poke(0xFF4D, 0x00)
    lines += poke(0xFF4E, 0xA8)   # effect volume, bit 7 resets its noise
    lines += ["CLI",
              "loop: LDAA $0610",
              "CMPA $0611",
              "BEQ loop",
              "STAA $0611",
              "INC $0602",
              "LDAA $0602",
              "BNE nohi",
              "INC $0603",
              "nohi: NOP"]
    if not nopad:
        lines += ["LDAA $FF81",          # consume a key code, as Cate does
                  "LDAA $FF80",
                  "STAA $0601",
                  "LDAA $0600",
                  "ORAA $0601",
                  "STAA $0600",
                  "LDAA $0601",
                  "STAA $FF41"]          # the tone follows the buttons
    lines += ["LDAA $0610",
              "STAA $F801",              # sprite 0's x follows the timer
              "BRA loop",
              "handler: INC $0610",
              "RTI"]
    return assemble(lines)


def main():
    import sys
    nopad = len(sys.argv) > 2 and sys.argv[2] == "nopad"
    data = program(nopad)
    assert len(data) <= 0xD000 - 0x0100
    with open(sys.argv[1], "wb") as f:
        f.write(data)
    print(f"{sys.argv[1]}: {len(data)} bytes")


if __name__ == "__main__":
    main()
