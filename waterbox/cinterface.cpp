// cinterface.cpp - Minima68 as a Chimera core: the functions Chimera calls.
//
// The machine is Inufuto's Minima68 (extern/Minima68, core/ only): a
// fictional 8-bit machine built around an MC6800 - 52 KB of RAM, a
// 128x208 tile-and-sprite picture in 16 colours, three square-wave tones
// and a noise channel, a joystick at $FF80 and a keyboard queue at $FF81.
// Programs are raw .BIN files loaded at $0100; there is no firmware.
//
// Upstream's own front-ends are not built: the Pico one times the CPU from
// the real clock and makes its picture as an NTSC signal, the Windows one
// runs the CPU on a thread and mixes its sound from a sound thread. This
// file takes their place inside the sandbox, in the way every core here
// works: the CPU is stepped cycle by cycle for one frame's worth of the
// machine's own cycles (1,000,000 a second, 60 pictures a second, the
// vsync interrupt raised at the frame's end, as upstream's video clock
// raises it), the picture is taken from the machine's memory at the
// frame's end, and the sound is made with integer sums at 32,768 samples
// a second - the same numbers in the native and the sandboxed build.
//
// SPDX-License-Identifier: MIT
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <cstdlib>
#include <cstring>

#include <emulibc.h>
#include <waterbox_settings.h>
#include <waterbox_slots.h>

/* this core's windows in Chimera's Emulator menu: miniBox's ready-made ones,
 * built on its exports (Chimera has no tool of its own for a core) */
#define WBX_WINDOWS_IMPLEMENTATION
#include <waterbox_windows.h>

#include "Input.h"
#include "MemoryMap.h"
#include "Minima68.h"
#include "Sound.h"
#include "Video.h"

// Chimera's error texts carry their arguments after a \x1f separator.
#define TEXT_ARG "\x1f"

// The machine's own clock is never the computer's; nothing in the core
// asks for the time, but the C library's time() is linked in regardless.
extern "C" time_t time(time_t *t)
{
	if (t)
		*t = 0;
	return 0;
}

// ---- the picture --------------------------------------------------------------
// ECL_INVISIBLE: in no savestate. Each frame drawn makes it afresh from
// the machine's memory, and a frame run without drawing (a Turbo seek)
// leaves it as it was, so a state stored undrawn is the state stored
// drawn.
ECL_INVISIBLE static uint32_t g_picture[XResolution * YResolution];

// ---- the buttons --------------------------------------------------------------
// Up, Down, Left, Right, Fire, Start - in this order, in the core and in
// waterbox.config alike. Fire is Z (or Space) and Start is X (or Enter)
// on the machine's own keyboard mapping upstream uses.
enum { kButtons = 6 };
static const char *const kButtonNames[kButtons] = {
	"Up", "Down", "Left", "Right", "Fire", "Start",
};
// the machine's bits at $FF80 for them (core/Input.h)
static const uint8_t kButtonBits[kButtons] = {
	Joystick::Up, Joystick::Down, Joystick::Left, Joystick::Right,
	Joystick::Button0, Joystick::Button1,
};
static bool g_held[kButtons];
static bool g_inputRead;

// Chimera's function to call at each read of the buttons, so a Lua
// script's event.oninputpoll runs there. It is the same callback slot in
// every session and no savestate carries it.
ECL_INVISIBLE static uintptr_t (*g_inputPoll)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t);
ECL_EXPORT void SetInputPollCallback(uint64_t fn)
{
	g_inputPoll = (uintptr_t (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t))(uintptr_t)fn;
}

// ---- the machine --------------------------------------------------------------
struct ToneState
{
	uint32_t phase = 0;
	uint32_t phaseDelta = 0;
	uint8_t volume = 0;
	int32_t Sample()
	{
		if (volume == 0 || phaseDelta == 0)
			return 0;
		phase += phaseDelta;
		// the top bit is the high half of a 50% duty square wave
		return ((phase & 0x80000000u) != 0 ? 1 : -1) * (int32_t)volume;
	}
};

struct EffectState
{
	uint32_t phase = 0;
	uint32_t phaseDelta = 0;
	uint8_t volume = 0;
	uint16_t noiseState = 1;
	int32_t Sample()
	{
		if (volume == 0 || phaseDelta == 0)
			return 0;
		const uint32_t before = phase;
		phase += phaseDelta;
		// the LFSR advances when the phase wraps, as upstream's does
		if (phase < before)
		{
			const uint32_t lsb = noiseState & 1;
			noiseState >>= 1;
			if (lsb != 0)
				noiseState ^= 0xB800;
		}
		return ((noiseState & 1) != 0 ? 1 : -1) * (int32_t)volume;
	}
};

// ---- the trace ------------------------------------------------------------------
// One line per instruction fetched, taken at upstream's Debugger hook
// (Cpu6800 calls PauseRequired at every fetch; ours never pauses - it
// records, and answers false). The buffer and its counters are invisible:
// in no savestate, drained and cleared by the engine once a frame, as
// the other cores' traces are. On overflow the line is dropped and the
// flag is left for the frontend to report.
enum { kTraceBytes = 8 << 20 };
ECL_INVISIBLE static char g_trace[kTraceBytes];
ECL_INVISIBLE static int g_traceUsed, g_traceLines, g_traceEnabled, g_traceOverflow;

static void trace_clear_buffer()
{
	g_traceUsed = g_traceLines = g_traceOverflow = 0;
	g_trace[0] = '\0';
}

static void trace_append(const char *line)
{
	const int n = (int)strlen(line);
	if (g_traceUsed + n + 1 > kTraceBytes)
	{
		g_traceOverflow = 1;
		return;
	}
	memcpy(g_trace + g_traceUsed, line, n);
	g_traceUsed += n;
	g_trace[g_traceUsed++] = '\0';
	g_traceLines++;
}

// ---- memory watches (breakpoints and watchpoints) -------------------------------
// The engine hands the guest address of its callback slot over with
// SetMemoryCallback. Kinds: 0 an instruction about to run, 1 a read,
// 2 a write, of the one system bus (scope 0). Hits carry the access's
// byte (0 for an instruction); for kinds 1 and 2 the engine's answer
// may replace that byte before the machine reads or writes it
// (GetMemoryCallbackReplaceable offers bits 1 and 2 next to the
// engine's 1.2.x, which reads the bitmask). The watch table and the
// callback address are invisible: in no savestate, so watches survive
// a load in the same session and are gone in a new sandbox, as the
// engine promises. Two upstream wrinkles: a read answered for $FF81
// still returns the key queue's byte (upstream reads the queue after
// this core's ReadMemory), and a poke through PokeBus is a debugger
// write, so it does not count as a hit (see PokeBus).
enum { kWatchKinds = 3, kWatchMax = 64 };
ECL_INVISIBLE static uint64_t g_memCallback;
ECL_INVISIBLE static uint64_t g_memPc;
ECL_INVISIBLE static uint16_t g_watchAddr[kWatchKinds][kWatchMax];
ECL_INVISIBLE static uint8_t g_watchCount[kWatchKinds];
ECL_INVISIBLE static bool g_watchAny[kWatchKinds];

typedef uintptr_t (*MemCall)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t);

// the low-pass filter's setting and state (see EmitSample): plain guest
// memory, so the state is in every savestate
static bool g_lowPass;
static int32_t g_lpState;

// forward: the machine below reports its reads, writes and fetches here
class Minima68Core;

class Minima68Core : public Minima68
{
public:
	Minima68Core() : Minima68(&debugger) {}

	uint32_t colors[ColorCount] = {};
	uint8_t page = 0;
	ToneState tones[ToneChannelCount];
	EffectState effect;
	uint64_t frameIndex = 0;
	uint32_t audioAccumulator = 0;
	int16_t audio[1024 * 2] = {};
	int audioSamples = 0;
	bool rendering = true;
	mutable bool inputReadThisFrame = false;
	// while the trace disassembles an instruction, its operand reads are
	// the debugger's, not the machine's: no watch fires for them and the
	// key queue is not consumed
	mutable bool inDisassembly = false;

	// upstream's debugger hook, at every instruction fetch: record the
	// trace line (registers as they stand before the instruction runs)
	// and report an execute hit, then let the instruction run - a
	// returned true would wedge upstream's fetch loop, whose clock count
	// has already run out, and Chimera pauses between frames anyway
	struct DebuggerImpl : public Debugger
	{
		Minima68Core *owner;
		explicit DebuggerImpl(Minima68Core *o) : owner(o) {}
		bool PauseRequired(const ::Cpu *cpu, uint16_t address) override;
		void Pause() override {}
	};
	DebuggerImpl debugger{ this };

	// one watch hit, if the table has this address (or any address):
	// the callback slot's answers are (kind, scope, address, value,
	// size 1, replacement pointer or 0); a nonzero answer with a
	// replacement pointer replaces the byte
	bool FireWatch(int kind, uint16_t address, unsigned value, unsigned *replacement) const
	{
		if (!g_memCallback)
			return false;
		if (!g_watchAny[kind])
		{
			bool found = false;
			for (int i = 0; i < g_watchCount[kind]; i++)
				if (g_watchAddr[kind][i] == address)
				{
					found = true;
					break;
				}
			if (!found)
				return false;
		}
		g_memPc = Cpu().CurrentInstructionAddress();
		uint64_t rv = value;
		const uintptr_t ret = ((MemCall)g_memCallback)(kind, 0, address, value, 1,
			replacement ? (uintptr_t)&rv : 0);
		if (replacement && ret)
		{
			*replacement = (unsigned)rv;
			return true;
		}
		return false;
	}

	void OnFetch(uint16_t address)
	{
		if (g_traceEnabled)
		{
			AssemblyElement element;
			inDisassembly = true;
			Cpu().BuildAssemblyElement(address, &element);
			inDisassembly = false;
			char line[128];
			snprintf(line, sizeof line, "%04X %s %s | A:%02X B:%02X X:%04X SP:%04X CC:%02X",
				address, element.mnemonic.c_str(), element.operand.c_str(),
				Cpu().ReadRegister(0), Cpu().ReadRegister(1), Cpu().ReadRegister(2),
				Cpu().ReadRegister(4), Cpu().ReadRegister(5));
			trace_append(line);
		}
		if (g_watchAny[0] || g_watchCount[0])
			FireWatch(0, address, 0, nullptr);
	}

	// the joystick read is the lag signal: Cate's ScanKeys reads $FF80
	// every frame it looks at the controls
	uint8_t ReadMemory(uint16_t address) const override
	{
		if (address == JoystickAddress)
		{
			inputReadThisFrame = true;
			if (g_inputPoll)
				g_inputPoll(0, 0, 0, 0, 0, 0);
		}
		uint8_t value = Minima68::ReadMemory(address);
		// a read of the current instruction's own address is mostly its
		// opcode fetch, which the execute kind reports instead; operand
		// fetches (the bytes after it) do read as data reads here
		if (!inDisassembly && address != Cpu().CurrentInstructionAddress()
			&& (g_watchAny[1] || g_watchCount[1]))
		{
			unsigned replacement = value;
			if (FireWatch(1, address, value, &replacement))
				value = (uint8_t)replacement;
		}
		return value;
	}

	void WriteMemory(uint16_t address, uint8_t value) override
	{
		if (!inDisassembly && (g_watchAny[2] || g_watchCount[2]))
		{
			unsigned replacement = value;
			if (FireWatch(2, address, value, &replacement))
				value = (uint8_t)replacement;
		}
		Minima68::WriteMemory(address, value);
	}

	void SetColor(int index, uint8_t r, uint8_t g, uint8_t b) override
	{
		colors[index] = (uint32_t)b | ((uint32_t)g << 8) | ((uint32_t)r << 16) | (0xFFu << 24);
	}
	void SetPage(uint8_t p) override { page = p & 0x01; }
	void SetToneFrequency(int index, uint16_t frequency) override
	{
		tones[index].phaseDelta = (uint32_t)(((uint64_t)frequency << 32) / 32768);
	}
	void SetToneVolume(int index, uint8_t volume) override
	{
		tones[index].volume = volume < MaxVolume ? volume : MaxVolume;
	}
	void SetEffectFrequency(uint16_t frequency) override
	{
		effect.phaseDelta = (uint32_t)(((uint64_t)frequency << 32) / 32768);
	}
	void SetEffectVolume(uint8_t volume) override
	{
		effect.volume = volume < MaxVolume ? volume : MaxVolume;
		if ((volume & 0x80) != 0)
		{
			effect.phase = 0;
			effect.noiseState = 1;
		}
	}

	void EmitSample()
	{
		int32_t sum = effect.Sample();
		for (int i = 0; i < ToneChannelCount; i++)
			sum += tones[i].Sample();
		int32_t v = sum * 32767 / (MaxVolume * (ToneChannelCount + 1));
		if (v < -32768)
			v = -32768;
		if (v > 32767)
			v = 32767;
		// the project's low-pass setting: a one-pole filter (a quarter
		// of the way to each sample, about 1.5 kHz at 32,768 Hz) softens
		// the square waves' edges, whose harmonics alias at this rate.
		// Its state is plain guest memory, so a savestate carries it and
		// the filtered sound continues identically after a load.
		if (g_lowPass)
		{
			g_lpState += (v - g_lpState) >> 2;
			v = g_lpState;
		}
		if (audioSamples < 1024)
		{
			audio[audioSamples * 2] = (int16_t)v;
			audio[audioSamples * 2 + 1] = (int16_t)v;
			audioSamples++;
		}
	}

	// one frame: the machine's cycles for 1/60 of a second, the vsync
	// interrupt at the end of them, then the picture
	void Frame()
	{
		uint8_t pad = 0;
		for (int b = 0; b < kButtons; b++)
			if (g_held[b])
				pad |= kButtonBits[b];
		Ram()[JoystickAddress] = pad;

		inputReadThisFrame = false;
		audioSamples = 0;
		const uint32_t cycles = (uint32_t)(((frameIndex + 1) * 1000000ULL) / 60
			- (frameIndex * 1000000ULL) / 60);
		for (uint32_t c = 0; c < cycles; c++)
		{
			Cpu().OnClock(0);
			audioAccumulator += 32768;
			while (audioAccumulator >= 1000000)
			{
				audioAccumulator -= 1000000;
				EmitSample();
			}
		}
		// the interrupt is raised after the frame's last cycle, as
		// upstream's video clock (a destination clocked after the CPU)
		// raises it; the CPU takes it at its next fetch if unmasked
		MakeInterrupt();
		frameIndex++;

		g_inputRead = inputReadThisFrame;
		if (rendering)
			Render();
	}

	// the picture upstream's two renderers draw, from the machine's
	// memory: the tile page selected, then the sprites over it in
	// reverse order (the last attribute is drawn first, the first one
	// wins), colour 0 transparent in a sprite, at most
	// MaxHorizontalSpriteCount sprites on a line. A sprite's x is a
	// byte that wraps past the right edge back to the left, as the
	// Pico hardware's renderer wraps it.
	void Render()
	{
		const uint8_t *ram = Ram();
		const uint8_t *tileMap = ram + TileMapAddress + (uint16_t)page * 0x400;
		const uint8_t *tilePattern = ram + TilePatternAddress;
		for (int tileY = 0; tileY < VramHeight; tileY++)
			for (int tileX = 0; tileX < VramWidth; tileX++)
			{
				const uint8_t tile = tileMap[tileY * VramWidth + tileX];
				const uint8_t *pattern = tilePattern + (uint16_t)tile * TilePatternSize;
				for (int y = 0; y < TileHeight; y++)
					for (int i = 0; i < TileWidthInBytes; i++)
					{
						const uint8_t byte = *pattern++;
						const int x = tileX * TileWidth + i * 2;
						g_picture[(tileY * TileHeight + y) * XResolution + x] = colors[byte >> 4];
						g_picture[(tileY * TileHeight + y) * XResolution + x + 1] = colors[byte & 0x0f];
					}
			}
		const SpriteAttribute *attrs = (const SpriteAttribute *)(ram + SpriteAttributeAddress);
		const uint8_t *spritePattern = ram + SpritePatternAddress;
		for (int y = 0; y < YResolution; y++)
		{
			int horizontalCount = 0;
			const SpriteAttribute *sprite = attrs + SpriteCount;
			for (int i = 0; i < SpriteCount; i++)
			{
				--sprite;
				const uint8_t yOffset = (uint8_t)(y - sprite->y);
				if (yOffset >= SpriteHeight)
					continue;
				uint8_t x = sprite->x;
				const uint8_t *pattern = spritePattern
					+ (uint16_t)(sprite->pattern & 0x3f) * SpritePatternSize
					+ yOffset * (SpriteWidth / DotsPerByte);
				for (int j = 0; j < SpriteWidth / DotsPerByte; j++)
				{
					const uint8_t byte = *pattern++;
					if (x < XResolution)
					{
						const uint8_t dot = byte >> 4;
						if (dot != 0)
							g_picture[y * XResolution + x] = colors[dot];
					}
					++x;
					if (x < XResolution)
					{
						const uint8_t dot = byte & 0x0f;
						if (dot != 0)
							g_picture[y * XResolution + x] = colors[dot];
					}
					++x;
				}
				if (++horizontalCount >= MaxHorizontalSpriteCount)
					break;
			}
		}
	}
};

bool Minima68Core::DebuggerImpl::PauseRequired(const ::Cpu *, uint16_t address)
{
	owner->OnFetch(address);
	return false;
}

static Minima68Core g_machine;
static char g_loadError[512];

// ---- files ----------------------------------------------------------------------
static void *read_file(const char *name, long *size)
{
	FILE *f = fopen(name, "rb");
	if (!f)
		return nullptr;
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	void *data = n > 0 ? malloc((size_t)n) : nullptr;
	if (data && fread(data, 1, (size_t)n, f) != (size_t)n)
	{
		free(data);
		data = nullptr;
	}
	fclose(f);
	*size = n;
	return data;
}

// ---- Chimera's calls ------------------------------------------------------------
extern "C" {

ECL_EXPORT const char *GetLoadError(void) { return g_loadError; }
ECL_EXPORT const char *DescribeDips(void) { return ""; }

// the one machine needs no setting suggested
static char g_suggestion[128];
ECL_EXPORT const char *SuggestSettings(void)
{
	snprintf(g_suggestion, sizeof g_suggestion, "{\"values\":{},\"note\":\"\"}");
	return g_suggestion;
}

ECL_EXPORT int Init(void)
{
	g_loadError[0] = '\0';
	char gameName[256] = "";
	if (wbx_slot_count("game") > 0)
		wbx_slot_name("game", 0, gameName, sizeof gameName);
	else
	{
		// a game opened with no project is mounted under its own name
		FILE *f = fopen("rom.name", "rb");
		if (f)
		{
			size_t got = fread(gameName, 1, sizeof gameName - 1, f);
			gameName[got] = '\0';
			fclose(f);
		}
	}
	if (!gameName[0])
	{
		snprintf(g_loadError, sizeof g_loadError, "error.no_file");
		return 0;
	}
	long size = 0;
	uint8_t *bin = (uint8_t *)read_file(gameName, &size);
	if (!bin)
	{
		// read_file answers null for an empty file as for a missing
		// one; tell them apart so an empty .BIN is refused as too
		// short, not as unreadable
		FILE *f = fopen(gameName, "rb");
		if (f)
		{
			fclose(f);
			snprintf(g_loadError, sizeof g_loadError, "error.too_short" TEXT_ARG "%s" TEXT_ARG "0", gameName);
		}
		else
			snprintf(g_loadError, sizeof g_loadError, "error.not_read" TEXT_ARG "%s", gameName);
		return 0;
	}
	// a program runs at $0100 up to the tile patterns at $D000, which
	// is the room upstream's own loaders give it
	const long room = TilePatternAddress - Minima68::StartAddress;
	if (size <= 0)
	{
		snprintf(g_loadError, sizeof g_loadError, "error.too_short" TEXT_ARG "%s" TEXT_ARG "%ld", gameName, size);
		free(bin);
		return 0;
	}
	if (size > room)
	{
		snprintf(g_loadError, sizeof g_loadError, "error.too_long" TEXT_ARG "%s" TEXT_ARG "%ld" TEXT_ARG "%ld", gameName, size, room);
		free(bin);
		return 0;
	}
	memset(g_machine.Ram(), 0, 0x10000);
	memcpy(g_machine.Ram() + Minima68::StartAddress, bin, (size_t)size);
	free(bin);
	g_machine.Reset();
	g_lowPass = wbx_setting_bool("lowPass", 1) != 0;
	g_lpState = 0;
	memset(g_picture, 0, sizeof g_picture);
	memset(g_held, 0, sizeof g_held);
	g_inputRead = false;
	return 1;
}

ECL_EXPORT int GetButtonCount(void) { return kButtons; }
ECL_EXPORT const char *GetButtonName(int32_t i) { return i >= 0 && i < kButtons ? kButtonNames[i] : ""; }
ECL_EXPORT int IsButtonActive(int32_t i) { return i >= 0 && i < kButtons; }
ECL_EXPORT void SetButton(int32_t i, int32_t state)
{
	if (i >= 0 && i < kButtons)
		g_held[i] = state != 0;
}

ECL_EXPORT int GetAxisCount(void) { return 0; }
ECL_EXPORT const char *GetAxisName(int32_t) { return ""; }
ECL_EXPORT int IsAxisActive(int32_t) { return 0; }
ECL_EXPORT void SetAxis(int32_t, int32_t) {}

ECL_EXPORT void FrameAdvance(uint64_t packed)
{
	(void)packed;
	g_machine.Frame();
}

ECL_EXPORT int InputWasRead(void) { return g_inputRead; }
ECL_EXPORT void SetRenderingEnabled(int on) { g_machine.rendering = on != 0; }

ECL_EXPORT uint32_t *GetVideoBgra(void) { return g_picture; }
ECL_EXPORT int GetVideoWidth(void) { return XResolution; }
ECL_EXPORT int GetVideoHeight(void) { return YResolution; }
// the recommended display aspect for this machine is 5:4: the picture
// itself stays 128x208, but its pixels are not square on the television
// the original hardware drove, and the frontend stretches the picture
// to the aspect reported here over the declared virtual size
ECL_EXPORT int GetDisplayAspectX(void) { return 5; }
ECL_EXPORT int GetDisplayAspectY(void) { return 4; }
// 1,000,000 cycles a second, 60 pictures a second
ECL_EXPORT int GetVsyncNumerator(void) { return 60; }
ECL_EXPORT int GetVsyncDenominator(void) { return 1; }

ECL_EXPORT int16_t *GetAudio(void) { return g_machine.audio; }
ECL_EXPORT int GetAudioSampleCount(void) { return g_machine.audioSamples; }

// the one memory domain: the 64 KB the processor sees, tile patterns,
// sprite patterns, VRAM, palette and I/O registers included. Read and
// written as bytes, with no side effects: a read of $FF81 here does not
// consume a key code, and $FF80 reads back the last frame's buttons.
ECL_EXPORT int GetMemoryDomainCount(void) { return 1; }
ECL_EXPORT const char *GetMemoryDomainName(int i) { return i == 0 ? "RAM" : ""; }
ECL_EXPORT uint8_t *GetMemoryDomainPtr(int i) { return i == 0 ? g_machine.Ram() : nullptr; }
ECL_EXPORT int64_t GetMemoryDomainSize(int i) { return i == 0 ? 0x10000 : 0; }
ECL_EXPORT int GetMemoryDomainWritable(int i) { return i == 0; }

// the system bus: the same 64 KB, read as a debugger peeks (the bytes
// themselves, nothing consumed) and poked through the machine's own
// memory write, so a poke at the palette or page register takes effect
// as the program's own writes do
static const int64_t kBusRanges[] = { 0, 0x10000, 0, 0 };
ECL_INVISIBLE static uint8_t g_busBuf[0x10000];
ECL_EXPORT int32_t GetBusCount(void) { return 1; }
ECL_EXPORT const char *GetBusName(int32_t bus) { return bus == 0 ? "System Bus" : ""; }
ECL_EXPORT int64_t GetBusSize(int32_t bus) { return bus == 0 ? 0x10000 : 0; }
ECL_EXPORT int32_t GetBusWritable(int32_t bus) { return bus == 0; }
ECL_EXPORT int32_t PeekBus(int32_t bus, int32_t addr)
{
	if (bus != 0 || addr < 0 || addr >= 0x10000)
		return 0;
	return g_machine.Ram()[addr];
}
ECL_EXPORT const int64_t *GetBusRanges(int32_t bus) { return bus == 0 ? kBusRanges : nullptr; }
ECL_EXPORT const uint8_t *ReadBus(int32_t bus, int64_t addr, int32_t len)
{
	if (bus != 0 || addr < 0 || len < 0 || addr + len > 0x10000)
		return nullptr;
	memcpy(g_busBuf, g_machine.Ram() + addr, (size_t)len);
	return g_busBuf;
}
ECL_EXPORT void PokeBus(int32_t bus, int32_t addr, int32_t value)
{
	if (bus == 0 && addr >= 0 && addr < 0x10000)
	{
		// MemorySpaceAt answers a const MemorySpace* (upstream's
		// AbstractEmulator declares it so) though Write is the
		// non-const half of its interface; the machine is ours here.
		// A poke is the debugger's write, not the machine's, so no
		// watch fires for it (the inDisassembly flag says so).
		g_machine.inDisassembly = true;
		const_cast<MemorySpace *>(g_machine.MemorySpaceAt(0))->Write((uint16_t)addr, (uint8_t)value);
		g_machine.inDisassembly = false;
	}
}

// no battery-backed memory: programs keep nothing between runs
ECL_EXPORT int32_t GetSaveDataFileCount(void) { return 0; }
ECL_EXPORT const char *GetSaveDataFileName(int32_t) { return ""; }
ECL_EXPORT int64_t GetSaveDataFileSize(int32_t) { return 0; }
ECL_EXPORT const uint8_t *GetSaveDataFileBuffer(int32_t) { return nullptr; }

// the trace sink, for the engine's Trace Logger: enabling switches the
// recording on at the next fetch; disabling clears the buffer. The
// engine drains the buffer once a frame and clears it.
ECL_EXPORT void TraceSetEnabled(int32_t on)
{
	g_traceEnabled = on ? 1 : 0;
	if (!on)
		trace_clear_buffer();
}
ECL_EXPORT int32_t TraceGetLineCount(void) { return g_traceLines; }
ECL_EXPORT int32_t TraceGetUsedBytes(void) { return g_traceUsed; }
ECL_EXPORT const char *TraceGetBuffer(void) { return g_trace; }
ECL_EXPORT void TraceClear(void) { trace_clear_buffer(); }
ECL_EXPORT int32_t TraceGetOverflow(void) { return g_traceOverflow; }
ECL_EXPORT const char *TraceGetHeader(void) { return "Minima68: PC, instruction | A, B, X, SP, CC"; }

// the registers upstream keeps: A, B, X, PC, SP, CC
ECL_EXPORT int32_t GetRegisterCount(void) { return g_machine.Cpu().GetRegisterCount(); }
ECL_EXPORT const char *GetRegisterName(int32_t i)
{
	return i >= 0 && i < g_machine.Cpu().GetRegisterCount() ? g_machine.Cpu().GetRegisterName(i) : "";
}
ECL_EXPORT int32_t GetRegisterBits(int32_t i)
{
	return i >= 0 && i < g_machine.Cpu().GetRegisterCount() ? g_machine.Cpu().GetRegisterSize(i) * 8 : 0;
}
ECL_EXPORT int64_t GetRegisterValue(int32_t i)
{
	return i >= 0 && i < g_machine.Cpu().GetRegisterCount() ? g_machine.Cpu().ReadRegister(i) : 0;
}
ECL_EXPORT void SetRegisterValue(int32_t i, int64_t value)
{
	if (i >= 0 && i < g_machine.Cpu().GetRegisterCount())
		g_machine.Cpu().WriteRegister(i, (uint16_t)value);
}
ECL_EXPORT int64_t GetExecutedCycles(void)
{
	return (int64_t)((g_machine.frameIndex * 1000000ULL) / 60);
}

// the memory callbacks: the one scope (the system bus), the callback
// address the engine hands over, and the watch table itself.
// AddMemoryWatch answers 1 when it took the watch, 0 when it cannot (a
// kind or scope it lacks, an address outside the bus, or the table
// full); watches are taken between frames. Address UINT64_MAX is an
// any-address watch of that kind.
ECL_EXPORT const char *GetMemoryCallbackScopes(void) { return "System Bus"; }
ECL_EXPORT void SetMemoryCallback(uint64_t fn)
{
	g_memCallback = fn;
}
ECL_EXPORT int32_t AddMemoryWatch(int32_t kind, int32_t scope, uint64_t address)
{
	if (kind < 0 || kind >= kWatchKinds || scope != 0)
		return 0;
	if (address == UINT64_MAX)
	{
		g_watchAny[kind] = true;
		return 1;
	}
	if (address > 0xFFFF)
		return 0;
	uint8_t &count = g_watchCount[kind];
	for (int i = 0; i < count; i++)
		if (g_watchAddr[kind][i] == address)
			return 1;
	if (count >= kWatchMax)
		return 0;
	g_watchAddr[kind][count++] = (uint16_t)address;
	return 1;
}
ECL_EXPORT void RemoveMemoryWatch(int32_t kind, int32_t scope, uint64_t address)
{
	if (kind < 0 || kind >= kWatchKinds || scope != 0)
		return;
	if (address == UINT64_MAX)
	{
		g_watchAny[kind] = false;
		return;
	}
	uint8_t &count = g_watchCount[kind];
	for (int i = 0; i < count; i++)
		if (g_watchAddr[kind][i] == address)
		{
			g_watchAddr[kind][i] = g_watchAddr[kind][--count];
			break;
		}
}
ECL_EXPORT int32_t GetMemoryCallbackReplaceable(void)
{
	return (1 << 1) | (1 << 2);
}

// The address of the instruction making the access being reported, set
// before each call (for an instruction, its own); the CPU's snapshot of
// its current instruction, so an access with no instruction of its own
// (an interrupt's stack pushes) reads as the previous instruction's.
ECL_EXPORT const uint64_t *GetMemoryCallbackPc(void) { return &g_memPc; }

} // extern "C"
