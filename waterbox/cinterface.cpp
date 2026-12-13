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

class Minima68Core : public Minima68
{
public:
	Minima68Core() : Minima68(nullptr) {}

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
		return Minima68::ReadMemory(address);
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
		// MemorySpaceAt answers a const MemorySpace* (upstream's
		// AbstractEmulator declares it so) though Write is the
		// non-const half of its interface; the machine is ours here.
		const_cast<MemorySpace *>(g_machine.MemorySpaceAt(0))->Write((uint16_t)addr, (uint8_t)value);
}

// no battery-backed memory: programs keep nothing between runs
ECL_EXPORT int32_t GetSaveDataFileCount(void) { return 0; }
ECL_EXPORT const char *GetSaveDataFileName(int32_t) { return ""; }
ECL_EXPORT int64_t GetSaveDataFileSize(int32_t) { return 0; }
ECL_EXPORT const uint8_t *GetSaveDataFileBuffer(int32_t) { return nullptr; }

// no trace in v1: the CPU's disassembly exists upstream, but the sink is
// left for the core's second step
ECL_EXPORT void TraceSetEnabled(int32_t) {}
ECL_EXPORT int32_t TraceGetLineCount(void) { return 0; }
ECL_EXPORT int32_t TraceGetUsedBytes(void) { return 0; }
ECL_EXPORT const char *TraceGetBuffer(void) { return ""; }
ECL_EXPORT void TraceClear(void) {}
ECL_EXPORT int32_t TraceGetOverflow(void) { return 0; }
ECL_EXPORT const char *TraceGetHeader(void) { return "Minima68: PC"; }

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

// memory watches are not offered in v1 (the CPU reads its memory through
// MemorySpace, which a watch could wrap); the scopes still answer so the
// engine's probe finds the one bus, and taking a watch is refused
static uint64_t g_memPc;
ECL_EXPORT const char *GetMemoryCallbackScopes(void) { return "System Bus"; }
ECL_EXPORT void SetMemoryCallback(uint64_t) {}
ECL_EXPORT int32_t AddMemoryWatch(int32_t, int32_t, uint64_t) { return 0; }
ECL_EXPORT void RemoveMemoryWatch(int32_t, int32_t, uint64_t) {}
ECL_EXPORT int32_t GetMemoryCallbackReplaceable(void) { return 0; }
ECL_EXPORT const uint64_t *GetMemoryCallbackPc(void) { return &g_memPc; }

} // extern "C"
