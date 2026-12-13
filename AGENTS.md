# AGENTS.md - Minima68 core for Chimera

This repository builds Inufuto's Minima68 (https://github.com/inufuto/Minima68,
`core/` only) as a Chimera core (https://github.com/ToolAssisted-run/chimera),
a frontend for tool-assisted speedruns. It produces one file,
`minima68.chimeraCore`: Minima68 compiled to run inside Chimera's sandbox
(miniBox), a small program around it, and the declarations Chimera reads
(buttons, machine, file types). Its one machine is the Minima68: an MC6800
at 1 MHz, 52 KB RAM, a 128x208 picture in 16 colours, three tones and a
noise channel, a joystick at $FF80. Programs are raw .BIN files loaded at
$0100; there is no firmware.

Read README.md (layout and rules) and docs/BUILDING.md (build) before
changing how the core works.

## Build and test (on Linux; WSL on this machine)

```sh
git submodule update --init
meson setup build/meson-native -Dminibox_dir=<miniBox> && ninja -C build/meson-native
waterbox/setup-guest.sh -m <miniBox> && ninja -C build/meson-guest
waterbox/build-package.sh -r <chimera checkout>
CHIMERA_ROOT=<chimera checkout> bash waterbox/run-gate.sh
```

Build in WSL with paths quoted (this checkout's Windows path has spaces).
`core.autocrlf=false` must hold in this repo and in extern/Minima68, or
the WSL build dies on nested-build.sh in other cores' trees; set it here
too.

Run the gate before every commit that touches what it covers, and say in
the commit what ran, with the numbers. A new test is broken on purpose
once and seen to fail.

## Rules (summary; README.md has the full text)

- Minima68's machine, as upstream has it: no edit in `extern/Minima68`;
  a needed change is a numbered patch in `patches/` via
  `waterbox/make-patches.sh`, and `waterbox/apply-patches.sh` must then
  say "already applied".
- The machine's own time: a frame is 16,666 or 16,667 cycles (60 a
  second, Bresenham pattern from the frame counter), `time()` says no
  time passes, and the sound is integer arithmetic at 32,768 Hz - the
  same numbers in both builds.
- The machine's state is its memory (savestate = guest memory copy). The
  picture buffer and the input-poll callback are ECL_INVISIBLE.
- Controls in two places that must agree: `waterbox/cinterface.cpp` and
  `waterbox.config` (`package:controls` checks).
- No program (game) is committed or used as a test input; test programs
  are this repo's own (`tests/make-testprog.py`).
- Plain language in commits, documents, comments; `.md` files ASCII.
- Commits: `type(scope): what changed`, body with what/why/tested +
  numbers, explicit paths staged, no amend, no force push.

## Decisions already taken (do not revisit silently)

- Frame = fixed 1/60 s of machine cycles; the vsync IRQ is raised after
  the frame's last cycle (upstream's video clock is a destination
  clocked after the CPU), then the picture is taken. Upstream's
  SecondaryClockSource (a double accumulator) and threaded PrimaryClock
  are not used.
- Sprite x wraps as an unsigned byte (Pico renderer), not as the Windows
  renderer's signed byte. Sprite limit 8 per line (Video.h), whatever
  upstream's readme says (16).
- The recommended display aspect is 5:4 (`GetDisplayAspectX/Y` answer
  5 and 4), over the 128x208 picture: the machine's pixels are not
  square on the television the hardware drove. The gate's
  `engine:input-polls` checks the runner reports `aspect=5:4`.
- The `lowPass` project setting (bool, default on) switches a one-pole
  integer low-pass filter (~1.5 kHz) on the mixed sound; its state is
  plain guest memory (in savestates), it is read at `Init` only, and a
  movie records it like every setting. Off is upstream's raw square.
- The keyboard queue ($FF81) reads empty in v1; the joystick byte is
  rewritten into ram[$FF80] each frame, and a read of $FF80 (only) is
  the lag signal and the input-poll callback.
- Trace and memory watches are exposed (the gambatte protocol): the
  trace is recorded at upstream's `Debugger::PauseRequired` fetch hook
  (never returning true - that wedges upstream's fetch loop) with
  disassembly suppressed from watch hits and the key queue; watches
  (64 a kind, any-address at UINT64_MAX, replaceable reads/writes) live
  in invisible memory, an opcode fetch is not a data read, and pokes
  do not count as writes. The gate's `watch:*`/`trace:*` legs and the
  frontend's `window:trace` leg cover them.
- Upstream WAI-while-halted re-execution is left as-is (Cate programs
  poll a vsync counter instead); a program that uses WAI is the trigger
  to patch it as patches/0001 and prove it.
- `MemorySpaceCount()` returns 2 upstream but only index 0 is real; the
  core does not use that API (domains/bus read ram[] directly, PokeBus
  writes through MemorySpaceAt(0) so register pokes take effect).

## What is the owner's to decide

Publishing, the roster row in Chimera, moving to another Minima68 commit,
and anything a licence does not plainly allow.
