# chimera-core-minima68

Minima68 (https://github.com/inufuto/Minima68) as a core for Chimera
(https://github.com/ToolAssisted-run/chimera), a frontend for tool-assisted
speedruns. It produces one file, `minima68.chimeraCore`: Inufuto's Minima68
emulator core compiled to run inside Chimera's sandbox (miniBox), a small
program around it, and the declarations Chimera reads (buttons, machine,
file types).

Minima68 is a fictional 8-bit machine of Inufuto's design: an MC6800 at
1 MHz, 52 KB of RAM, a 128x208 tile-and-sprite picture in 16 colours,
three square-wave tones and a noise channel, and a joystick. Programs are
raw `.BIN` files loaded at $0100 - there is no firmware to supply. Inufuto
wrote the machine to run on real hardware (a Raspberry Pi Pico with a
video output, after the MachiKania type PU circuit) as well as in his
Windows emulator; this core runs the same machine core, frame by frame,
in Chimera.

Read docs/BUILDING.md before building, and scope notes in AGENTS.md before
changing how the core works.

## Layout

- `extern/Minima68` - Inufuto's Minima68 at a pinned commit, a submodule.
  Only its `core/` is compiled; its Pico and Windows front-ends are not.
  Never edited in place: a change would be a numbered patch in `patches/`
  (there are none yet).
- `meson.build` - the build of both flavors (native reference, guest).
- `waterbox/cinterface.cpp` - the program around Minima68: it loads the
  .BIN, gives the machine the controls, steps its CPU cycle by cycle for
  one frame (raising the vsync interrupt the machine's Cate runtime
  counts), makes the picture from the machine's memory, and makes the
  sound as integer sums at 32,768 samples a second. It is what Chimera's
  engine calls.
- `waterbox/waterbox.config`, `file_slots.json`, `default_keybinds.json`,
  `package-licenses.json` - what the package declares. `licenses/` holds
  the licence text.
- `waterbox/run-native.c`, `waterbox/run-wbx.c` - the native runner and
  the sandbox runner. They take the same options and print the same lines
  (`waterbox/gate-harness.h` is the part they share).
- `waterbox/*.sh` - `apply-patches.sh`, `make-patches.sh`, `setup-guest.sh`
  (configures the sandbox build), `build-package.sh`, `run-gate.sh` (the
  test script).
- `tests/` - `make-testprog.py` (the test program, machine code assembled
  in the script) and `results.py` (reads what it left in memory),
  `make-project.py` (writes a project), `bgra-to-png.py` (a picture the
  runners leave, to look at), `check-key-names.py`. `games-local/` holds
  .BIN programs of yours and is ignored by git.
- `build/` - every build output, ignored by git.

## Build and test

```sh
git submodule update --init
meson setup build/meson-native -Dminibox_dir=<miniBox> && ninja -C build/meson-native
waterbox/setup-guest.sh -m <miniBox> && ninja -C build/meson-guest
waterbox/build-package.sh -r <chimera checkout>
CHIMERA_ROOT=<chimera checkout> bash waterbox/run-gate.sh
```

This core is built on Linux (in WSL on this machine); see docs/BUILDING.md.
Run the gate before every commit that touches what it covers, and say in
the commit what ran, with the numbers.

## Rules of the repository

- **Minima68's machine, as upstream has it.** The core changes nothing in
  the emulation. A difference from upstream's Windows emulator is a bug
  to find, not to accept - with two named exceptions, both deliberate and
  documented in `waterbox/cinterface.cpp`: the picture is taken at the
  frame's end (upstream draws it whenever its window paints), and a
  sprite that runs off the right edge wraps to the left, as upstream's
  Pico hardware renderer wraps it (its Windows renderer reads its x as a
  signed byte instead).
- **The machine's own time.** The frame is 1/60 of the machine's second
  (16,666 or 16,667 of its cycles, exactly), never the computer's clock:
  `time()` is defined in the core to say no time passes.
- **The same numbers in both builds.** The sound is integer sums, divided
  once, with no floating point.
- **The machine's state is its memory.** A savestate is the sandbox's copy
  of the core's memory: the machine's RAM, its processor's registers and
  cycle counter, the palette, the page, the sound channels' phases and
  the frame and sample counts. The picture buffer is in no state.
- **The controls are in two places that must agree**: the tables in
  `cinterface.cpp` and the `input` of the machine in `waterbox.config`.
  The test `package:controls` compares them; `package:key-names` checks
  the default bindings name keys Chimera knows.
- **No program is committed**, uploaded to CI or attached to an issue.
  Test programs are this repository's own (`tests/make-testprog.py`).
- **Nothing from another emulator**: no movie, save or other file of
  another emulator's, not even for a test.
- **Say what was not tried.** A program that was not run has not been
  shown to work.
- **Write in plain language**: commit messages, documents, comments and
  setting descriptions are read by people who have never seen this
  repository. `.md` files are ASCII.
- **Commits**: `type(scope): what changed`; a short body with what
  changed, why, and how it was tested, with the numbers. Stage explicit
  paths. No amending, no force push.

## What is the owner's to decide

Publishing, the roster row in Chimera, moving to another Minima68 commit,
and anything a licence does not plainly allow.

## Known limits of the first version

- The keyboard character queue ($FF81) always reads empty: programs are
  played with the joystick (Up, Down, Left, Right, Fire, Start); anything
  typed on the machine's keyboard gets no characters.
- The CPU trace (Trace Logger) and the memory watches (execute, read and
  write, with byte replacement on reads and writes) are exposed, as in
  the other cores; the trace is taken at upstream's fetch hook and never
  pauses the machine.
- Upstream's WAI instruction, while halted, runs again each cycle and
  pushes registers again (its fetch returns early when halted). Programs
  written with Inufuto's Cate runtime wait on the vsync interrupt by
  polling a counter, not with WAI, so this does not bite them; it is left
  as upstream has it until a program that uses WAI shows it wrong.

## AI assistance

This core was written with AI assistance: an AI coding agent
(Muse Ember 1.1) did the implementation, tests and documents under the
repository owner's direction. The owner set the scope and made every
decision that mattered - the core's shape, the frame and sound model,
the debugger surface, the display aspect, the low-pass setting and the
publishing - and the machine claims here are checked against upstream
Minima68's own sources and Inufuto's released Cate programs (Impetus,
Mazy, Neuras and Ruptus run through the core; docs/SCOPE.md records the
scope), not taken on trust. Treat the code as any other: read it, run
the gate, and judge it on what it does.
