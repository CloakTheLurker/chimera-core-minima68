/* run-native.c - the native reference for the equivalence gate.
 *
 * Links the SAME frontend, exports and TIC-80 sources the guest build uses
 * (emulibc degraded to malloc by native-shim/) and drives the exports
 * directly. The work dir holds the same files the sandbox would see mounted:
 * the game and the firmware under their names, plus the "slots" and
 * "settings" JSON.
 *
 * usage: run-native <workdir> [options - see gate-harness.h]
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include <stdio.h>
#include <unistd.h>

#include "gate-harness.h"

extern int Init(void);
extern const char *SuggestSettings(void);
extern const char *GetLoadError(void);
extern void SetButton(int32_t index, int32_t state);
extern int IsButtonActive(int32_t index);
extern const char *GetButtonName(int32_t index);
extern int GetButtonCount(void);
extern const char *DescribeDips(void);
extern int32_t GetSaveDataFileCount(void);
extern const char *GetSaveDataFileName(int32_t i);
extern int64_t GetSaveDataFileSize(int32_t i);
extern const uint8_t *GetSaveDataFileBuffer(int32_t i);
static int save_count(void) { return GetSaveDataFileCount(); }
static const char *save_name(int i) { return GetSaveDataFileName(i); }
static int64_t save_size(int i) { return GetSaveDataFileSize(i); }
static const uint8_t *save_data(int i) { return GetSaveDataFileBuffer(i); }
extern void FrameAdvance(uint64_t packed);
extern int InputWasRead(void);
extern int IsAxisActive(int32_t index);
extern void SetAxis(int32_t index, int32_t value);
extern int GetAxisCount(void);
extern uint32_t *GetVideoBgra(void);
extern int GetVideoWidth(void);
extern int GetVideoHeight(void);
extern int16_t *GetAudio(void);
extern int GetAudioSampleCount(void);
extern int GetMemoryDomainCount(void);
extern const char *GetMemoryDomainName(int i);
extern uint8_t *GetMemoryDomainPtr(int i);
extern int64_t GetMemoryDomainSize(int i);

static void frame(void) { FrameAdvance(0); }
static const uint32_t *video(int *w, int *h)
{
	*w = GetVideoWidth();
	*h = GetVideoHeight();
	return GetVideoBgra();
}
static const int16_t *audio(int *n)
{
	*n = GetAudioSampleCount();
	return GetAudio();
}
static const uint8_t *domain_ptr(int i) { return GetMemoryDomainPtr(i); }
extern const int64_t *GetBusRanges(int32_t bus);
extern const uint8_t *ReadBus(int32_t bus, int64_t addr, int32_t len);
static const int64_t *bus_ranges(void) { return GetBusRanges(0); }
static const uint8_t *bus_read(int64_t addr, int32_t len) { return ReadBus(0, addr, len); }
extern void PokeBus(int32_t bus, int32_t addr, int32_t value);
static void bus_poke(int32_t addr, int32_t value) { PokeBus(0, addr, value); }
extern void TraceSetEnabled(int32_t on);
extern int32_t TraceGetLineCount(void);
extern const char *TraceGetBuffer(void);
extern int32_t TraceGetUsedBytes(void);
extern void TraceClear(void);
extern int32_t TraceGetOverflow(void);
extern const char *TraceGetHeader(void);
extern int32_t GetRegisterCount(void);
extern const char *GetRegisterName(int32_t i);
extern int32_t GetRegisterBits(int32_t i);
extern int64_t GetRegisterValue(int32_t i);
extern void SetRegisterValue(int32_t i, int64_t value);
extern int64_t GetExecutedCycles(void);
extern const char *GetMemoryCallbackScopes(void);
extern void SetMemoryCallback(uint64_t fn);
extern int32_t AddMemoryWatch(int32_t kind, int32_t scope, uint64_t address);
extern void RemoveMemoryWatch(int32_t kind, int32_t scope, uint64_t address);
extern int32_t GetMemoryCallbackReplaceable(void);
extern const uint64_t *GetMemoryCallbackPc(void);
static uint64_t native_memcb_addr(void) { return (uint64_t)(uintptr_t)&gate_memcb_dispatch; }

int main(int argc, char **argv)
{
	if (argc < 2)
	{
		fprintf(stderr, "usage: run-native <workdir> [options]\n");
		return 2;
	}
	if (chdir(argv[1]) != 0)
	{
		perror(argv[1]);
		return 1;
	}
	/* what the New Project window is told about the game, and nothing run */
	if (argc > 2 && !strcmp(argv[2], "--suggest"))
	{
		puts(SuggestSettings());
		return 0;
	}
	struct gate_opts o;
	if (!gate_parse_opts(argc, argv, 2, &o))
		return 2;
	struct gate_core c = {
		.init = Init,
		.load_error = GetLoadError,
		.set_button = SetButton,
		.button_count = GetButtonCount,
		.button_active = IsButtonActive,
		.button_name = GetButtonName,
		.describe = DescribeDips,
		.frame = frame,
		.input_was_read = InputWasRead,
		.axis_count = GetAxisCount,
		.axis_active = IsAxisActive,
		.set_axis = SetAxis,
		.video = video,
		.audio = audio,
		.domain_count = GetMemoryDomainCount,
		.domain_name = GetMemoryDomainName,
		.domain_ptr = domain_ptr,
		.domain_size = GetMemoryDomainSize,
		.bus_ranges = bus_ranges,
		.bus_read = bus_read,
		.bus_poke = bus_poke,
		.pre_frame = NULL,
		.save_count = save_count,
		.save_name = save_name,
		.save_size = save_size,
		.save_data = save_data,
		.trace_set_enabled = TraceSetEnabled,
		.trace_line_count = TraceGetLineCount,
		.trace_buffer = TraceGetBuffer,
		.trace_used_bytes = TraceGetUsedBytes,
		.trace_clear = TraceClear,
		.trace_overflow = TraceGetOverflow,
		.trace_header = TraceGetHeader,
		.register_count = GetRegisterCount,
		.register_name = GetRegisterName,
		.register_bits = GetRegisterBits,
		.register_value = GetRegisterValue,
		.register_set = SetRegisterValue,
		.executed_cycles = GetExecutedCycles,
		.memcb_scopes = GetMemoryCallbackScopes,
		.memcb_set_callback = SetMemoryCallback,
		.memcb_add = AddMemoryWatch,
		.memcb_remove = RemoveMemoryWatch,
		.memcb_replaceable = GetMemoryCallbackReplaceable,
		.memcb_dispatch_addr = native_memcb_addr,
		.memcb_pc = GetMemoryCallbackPc,
	};
	return gate_run(&c, &o);
}
