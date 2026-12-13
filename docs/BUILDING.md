# Building

This core is built on Linux. The result, `core.wbx`, is one file that runs in
Chimera on Linux and on Windows.

## What is needed

- GCC 13 or newer (C and C++), meson, ninja, git, python3.
- A checkout of Chimera with miniBox built, with its C++ guest toolchain
  (Chimera's `AGENTS.md`, "Build"). Below, `<miniBox>` is its
  `extern/chimera-common-minibox` folder.
- On this machine: WSL (Ubuntu), with this checkout reached as
  `/mnt/c/Users/admin/Documents/AIOpenChamber/Chimera Dev/chimera-core-minima68`
  - quote the path everywhere, it has spaces. `core.autocrlf=false` in this
  repo and in the submodule.

## Minima68's source

Inufuto's Minima68 (https://github.com/inufuto/Minima68) is a submodule,
`extern/Minima68`, at a pinned commit. Only its `core/` is compiled
(`Cpu6800.cpp`, `Minima68.cpp`, `ClockSource.cpp`, `AbtractEmulator.cpp`);
its Pico and Windows front-ends are not, so the Pico SDK, TinyUSB and
Petit FatFs never enter the package. There are no patches to Minima68. If
one is ever needed, it goes in `patches/` as a numbered file: edit the
files in `extern/Minima68`, build and test, add the file to the list in
`waterbox/make-patches.sh`, and run that script.
`waterbox/apply-patches.sh` lays the patches over the submodule (the build
runs it).

## The two flavors

- `native`: for the host. `run-native` is the reference the tests compare
  the sandbox with.
- `guest`: for miniBox's sandbox. This is `core.wbx`, and `run-wbx` runs it.

```sh
meson setup build/meson-native -Dminibox_dir=<miniBox> && ninja -C build/meson-native
waterbox/setup-guest.sh -m <miniBox> && ninja -C build/meson-guest
```

Both runners take a work folder that holds what the sandbox would see: the
program under its name, a file `slots` (`{"game":["game.bin"]}`) and a
file `settings` (`{}`). `waterbox/gate-harness.h` lists the options they
share (`--frames`, `--report`, `--press`, `--inputs`, `--watch`,
`--vid-out`, `--av-stream`, `--dump-domain`, `--list-panel`,
`--trace-out`, `--dump-registers`, `--set-register`, `--rerecord`,
`--session`, `--rewind`, `--count-input-polls` is the engine runner's).
`tests/bgra-to-png.py` turns a `--vid-out` picture into a PNG.

## The package

```sh
waterbox/build-package.sh -r <chimera checkout>
```

builds the sandbox core and writes `build/Cores/minima68.chimeraCore` in
that checkout. `tests/make-project.py` writes a project for a program,
which Chimera's `chimera-run --project` then plays.

## The tests

```sh
CHIMERA_ROOT=<chimera checkout> bash waterbox/run-gate.sh
TMPDIR=$PWD/build/t bash tests/run-frontend.sh --chimera-root <chimera checkout>
```

The second runs the package in Chimera's window, headless (no display is
needed): the Qt window (`tools/ci-chimera.sh` build), or CSX's `Chimera.exe`
under mono with an Xvfb when no display answers, driven by Lua
(`tests/frontend-ram.lua`). It plays the test program and each program in
`tests/games-local/` for 300 frames with Fire held, and compares the RAM
domain the window leaves with the headless runner's.

It runs every test and says, for each, what was compared. Everything runs
with no file of anyone's: `tests/make-testprog.py` writes a Minima68
program of this repository's own (MC6800 machine code assembled in the
script) that sets a palette, tiles, a sprite and the sound registers,
counts vsync interrupts, reports the joystick bits it saw, and puts the
joystick byte in a tone's frequency and the frame counter on the sprite;
`tests/results.py` reads what it left in the RAM domain at $0200.

`tests/games-local/` may hold .BIN programs of yours (ignored by git);
each runs 2,000 frames through both runners. Without any there, that one
test SKIPs - a skip is not a pass.

Chimera's own checks of a package:

```sh
CHIMERA_CORES_DIR=<folder with the package> <chimera>/build/meson-linux/source/ui/test-packages
```

run in the Chimera checkout.
