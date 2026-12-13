# Minima68 core for Chimera - scope

Minima68 is Inufuto's fictional 8-bit machine (github.com/inufuto/Minima68):
MC6800 at 1 MHz, 64 KB address space (RAM $0000-$CFFF), 128x208 tile/sprite
picture in 16 colours, 3 square-wave tones + 1 noise channel, joystick at
$FF80, keyboard character queue at $FF81. Programs are raw .BIN files loaded
at $0100; there is no BIOS or firmware. 23 games exist in Cate_examples/
minima68, built with Inufuto's Cate compiler.

This scope wraps upstream Minima68 as a Chimera core, modelled on
chimera-core-gambatte: upstream pinned as a submodule, never edited in place
(changes, if any, are numbered patches in patches/), one waterbox/
cinterface.cpp around it, native and guest builds from the same sources,
run-native/run-wbx gate harness, package built with
waterbox/build-package.sh -r <chimera-csx checkout> (C:\chimera-csx here).

## What is taken from upstream

core/ only, pinned at 368928b80318f142c3ba74ad72ae2cd36d759f97 (main at
scoping time):

- Cpu6800.cpp/.h - the whole CPU (1780 lines, mostly the instruction table);
  __not_in_flash_func already degrades to identity off Pico.
- Minima68.cpp/.h - memory map, palette/page/sound register callbacks,
  joystick masking, reset vector setup.
- ClockSource, MemorySpace, MemoryMap, Video, Sound, Input, Cpu,
  AbtractEmulator, Uncopyable - headers plus ClockSource.cpp (the dispatch
  vector is not needed by the wrapper; Cpu().OnClock() is called directly).

Not taken: platforms/pico (Pico SDK, TinyUSB, Petit FatFs), platforms/
windows (Win32, Direct2D, WASAPI, threaded PrimaryClock). The package
license is therefore just Minima68's MIT; the Pico third-party notices in
upstream LICENSE do not enter the package.

## The wrapper (waterbox/cinterface.cpp)

One subclass, Minima68Chimera : public Minima68, implementing the six pure
virtuals. Debugger pointer stays nullptr in v1.

- SetColor(i, r, g, b): store BGRA into palette[16] (zero-initialised;
  upstream Reset() does not set a palette, games write one at startup).
- SetPage(p): store page index (upstream Windows stores a pointer into
  ram[]; an index is cleaner and is part of the saved memory either way).
- SetToneFrequency/Volume, SetEffect*: keep Pico SoundChannel's model at
  Chimera's rate: phaseDelta = (frequency << 32) / 32768, volume clamped to
  63, effect volume bit 7 resets phase and the LFSR (state 1, feedback
  0xB800 on wrap). All state lives in the object, hence in guest memory,
  hence in the savestate.

Frame run. There is no raster inside the core; the Windows build raises a
vsync IRQ at 60 Hz via a SecondaryClockSource (double accumulator) after
clocking the CPU for that cycle, and Cate's runtime counts those IRQs in a
memory byte (TimerCount, handler at $FFF8, cli after setup). The wrapper
replaces the double clock with exact integers:

- frame n runs floor((n+1)*1000000/60) - floor(n*1000000/60) CPU cycles
  (16666/16667 pattern; frame counter kept in guest memory);
- one cycle is Cpu().OnClock(t) - the CPU decrements its own instruction
  clock count and executes atomically, so per-cycle stepping is exact;
- after the last cycle of the frame, MakeInterrupt() (the IRQ latch, taken
  at the next instruction fetch if the I flag is clear), then render.

Audio is interleaved in the same loop: an accumulator adds 32768 per CPU
cycle; each time it reaches 1000000 a sample is emitted and 1000000 is
subtracted (546.13 samples/frame). Mixing is integer only (the gambatte
rule - same numbers in both builds): each channel contributes
+/-volume/63, sample = clamp(sum * 32767 / (63*4)), duplicated to both
channels (the Windows build is mono duplicated).

Input. Before each frame the wrapper writes the button byte into
ram[$FF80] (Left 1, Right 2, Up 4, Down 8, Fire/Button0 16, Start/Button1
32 - Fire is Z/Space, Start is X/Enter upstream). Lag reporting: override
ReadMemory to set inputWasRead when $FF80 is read (Memory::Read then masks
with Joystick::All, as upstream). Cate's ScanKeys reads $FF81 (discard)
then $FF80, so lag frames work. The key-code queue stays empty in v1:
$FF81 reads return 0. Limitation to document: keyboard-only features
(name entry etc.) get no characters.

Video. GetVideoBgra renders at frame end, copying upstream's
ScreenWindow::UpdateScreenBitmap / Pico Ntsc logic exactly:

- background: page at ram + $F000 + page*$400; 32x26 tiles of 4x8 dots,
  2 dots per byte, high nibble first; patterns at $D000 + tile*16.
- sprites: attributes at $F800 (y, x, pattern, dummy), scanned 31 down
  to 0 (later sprites win), pattern & $3F at $E000 + pattern*64, colour 0
  transparent, x read as int8 (may start off-screen), at most 8 sprites
  per scanline. Note: upstream readme says 16 per line, but Video.h and
  both renderers use MaxHorizontalSpriteCount = 8 - follow the code.

Loading. file_slots: one ROM slot, .BIN, copied to Ram() + $0100, maximum
$CF00 bytes (upstream Windows LoadFile), then Reset() (writes the $0100
reset vector at $FFFE and resets the CPU).

waterbox.config declaration: one machine "Minima68", extension .bin, no
firmware, no settings in v1; video 128x208, vsync 60/1; audio rate 32768,
samplesPerFrame capacity 1024, 2 channels; buttons Up, Down, Left, Right,
Fire, Start; deterministic. minibox memory layout can be small (the whole
machine is 64 KB plus the guest's own code).

## Known upstream quirks (checked, none blocking)

- WAI/halted: Cpu6800 re-executes the fetched instruction while halted
  (FetchInstruction returns early, ExecuteInstruction re-runs WAI and
  pushes registers again). Cate games do not use WAI (the runtime polls
  TimerCount), so v1 ships without touching it; a tiny handmade test
  program should confirm the behaviour, and if broken it becomes
  patches/0001. Not a silent fix.
- MemorySpaceCount() returns 2 but MemorySpaceAt() only knows index 0.
  The wrapper does not use the debugger/memory-space API in v1; Chimera
  RAM domains read ram[] directly (bypassing the $FF80 mask and the $FF81
  queue pop side effects). Leave upstream alone.
- Undefined 6800 opcodes decode as 2-cycle NOPs in upstream's table.
  Cate-generated code does not emit them. Leave as is (machine as
  upstream has it).
- Cpu6800::OnClock ignores its time argument; asserts guard the
  instruction table. Build the guest with NDEBUG like other cores.

## Savestate shape

miniBox saves the guest's memory, so the machine state is: ram[64K]
(including palette registers, VRAM, sound registers, joystick byte,
vectors), CPU registers and cycle counter, palette[16], page index, sound
channel phase/volume/noise state, frame and audio accumulators, and the
(empty) key-code queue. Two things to prove in the gate: pNextInstruction
points into the static instruction table inside guest memory (stable
within one build), and a save/load mid-instruction (clockCountToExecute
> 0) continues identically.

## Tests (gambatte rules: own test inputs, broken-on-purpose first)

- tests/make-testprog.py writes a small .BIN by hand (6800 code): sets
  palette, one tile pattern, tilemap contents, one sprite, tone + noise
  registers; waits on the IRQ timer like Cate; copies the joystick byte
  into the sprite x position. No game ROM is committed.
- Gate (run-native vs run-wbx through gate-harness): N frames ->
  identical BGRA picture hash and identical audio sample sequence in both
  builds; savestate round-trip mid-frame continues identically.
- Frontend test in real Chimera (C:\chimera-csx): project with the test
  .BIN, run frames, save/load state, advance.
- Break the test on purpose once (e.g. wrong palette byte expected) and
  see the gate fail before trusting it.

## Explicitly out of v1

Pico/Windows platform code and the SD launcher/INI; keyboard queue input;
debugger breakpoints, register panel and trace logger (phase 2 - Cpu6800
already exposes RegisterViews and BuildAssemblyElement for this);
the $FF81 queue; any upstream edit beyond a numbered patch if the WAI
test fails.

## Effort estimate

Repo skeleton + meson native/guest builds following the gambatte template:
half a day. cinterface subclass (frame loop, audio, rendering, input):
one to two days. Gate tests and frontend run: one day. Total roughly
three to four focused days, plus the owner's decisions (publishing, roster
row) which are not the core author's to make.
