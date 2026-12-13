/* run-wbx.c - drives core.wbx through the miniBox host over the same work
 * dir and schedule as run-native, reporting the same digests, so the two
 * builds diff directly. Every regular file in the work dir is mounted into
 * the guest under its basename - exactly what the frontend does with a
 * project's files, slot map and settings.
 *
 * usage: run-wbx <core.wbx> <workdir> [run-native's options] [--rerecord] [--session]
 *
 * --rerecord round-trips the WHOLE guest machine through the host's
 * save/load state around every frame; the digests must be identical.
 * --session saves the machine half way, tears the host down, builds a NEW
 * host from the same core and files, loads the state into it and finishes
 * the run there - the reopened-project case, which is where a host pointer
 * kept in guest state shows.
 */
#include "minibox.h"

#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "gate-harness.h"

typedef struct { FILE *f; } freader;
static intptr_t file_read(uintptr_t ud, uint8_t *d, uintptr_t s) { return (intptr_t)fread(d, 1, s, ((freader *)ud)->f); }
typedef struct { uint8_t *b; size_t len, cap, pos; } membuf;
static int32_t mem_write(uintptr_t ud, const uint8_t *d, uintptr_t n)
{
	membuf *m = (membuf *)ud;
	if (m->len + n > m->cap) { m->cap = (m->len + n) * 2 + 64; m->b = realloc(m->b, m->cap); }
	memcpy(m->b + m->len, d, n); m->len += n; return 0;
}
static intptr_t mem_read(uintptr_t ud, uint8_t *d, uintptr_t n)
{
	membuf *m = (membuf *)ud;
	uintptr_t avail = m->len - m->pos; if (n > avail) n = avail;
	memcpy(d, m->b + m->pos, n); m->pos += n; return (intptr_t)n;
}

typedef int (MB_GUEST_ABI *intfn)(void);
typedef void (MB_GUEST_ABI *voidfn)(void);
typedef int32_t (MB_GUEST_ABI *memaddfn)(int32_t, int32_t, uint64_t);
typedef void (MB_GUEST_ABI *memremfn)(int32_t, int32_t, uint64_t);
typedef void (MB_GUEST_ABI *memsetfn)(uint64_t);
typedef void (MB_GUEST_ABI *regsetfn)(int32_t, int64_t);
typedef void (MB_GUEST_ABI *framefn)(uint64_t);
typedef void (MB_GUEST_ABI *setfn)(int32_t, int32_t);
typedef void (MB_GUEST_ABI *voidfn_i)(int);
typedef uintptr_t (MB_GUEST_ABI *ptrfn)(void);
typedef uintptr_t (MB_GUEST_ABI *ptrfn_i)(int);
typedef int (MB_GUEST_ABI *intfn_i)(int);
typedef int64_t (MB_GUEST_ABI *i64fn_i)(int);
typedef int32_t (MB_GUEST_ABI *i32fn)(void);
typedef int32_t (MB_GUEST_ABI *i32fn_i)(int32_t);
typedef uintptr_t (MB_GUEST_ABI *ptrfn_i32)(int32_t);
typedef int64_t (MB_GUEST_ABI *i64fn_i32)(int32_t);
typedef uint64_t (MB_GUEST_ABI *u64fn)(void);

static mb_host *g_host;
static intfn g_Init;
static ptrfn g_GetLoadError;
static setfn g_SetButton;
static intfn_i g_IsButtonActive;
static ptrfn_i g_GetButtonName;
static intfn g_GetButtonCount;
static intfn g_InputWasRead;
static intfn_i g_IsAxisActive;
static setfn g_SetAxis;
static intfn g_GetAxisCount;
static ptrfn g_DescribeDips;
static i32fn g_SaveCount;
static ptrfn_i32 g_SaveName, g_SaveBuffer;
static i64fn_i32 g_SaveSize;
static framefn g_FrameAdvance;
static ptrfn g_GetVideoBgra;
static intfn g_GetVideoWidth, g_GetVideoHeight;
static ptrfn g_GetAudio;
static intfn g_GetAudioSampleCount;
static intfn g_GetMemoryDomainCount;
static ptrfn_i g_GetMemoryDomainName, g_GetMemoryDomainPtr;
static i64fn_i g_GetMemoryDomainSize;
static int g_rerecord;
static int g_session;
static int g_rewind;
static long g_sessionAt;
static long g_frameNo;
static membuf g_state;
static const char *g_wbxPath;
static const char *g_workdir;
static void build_host(void);
static void resolve_exports(void);

static uintptr_t proc(mb_host *h, const char *n)
{
	mb_return r;
	wbx_get_proc_addr(h, n, &r);
	if (r.error_message[0]) { fprintf(stderr, "proc %s: %s\n", n, r.error_message); exit(2); }
	if (!r.data) { fprintf(stderr, "missing required export %s\n", n); exit(2); }
	return r.data;
}

/* an export the core may not have: 0 when it has none */
static uintptr_t opt_proc(mb_host *h, const char *n)
{
	mb_return r;
	wbx_get_proc_addr(h, n, &r);
	return r.error_message[0] || !r.data ? 0 : r.data;
}

static int core_init(void) { return g_Init(); }
static int core_init_done(void) { return 1; } /* boot happens before Seal, not in gate_run */
static const char *core_load_error(void) { return (const char *)g_GetLoadError(); }
static int core_button_count(void) { return g_GetButtonCount(); }
static int core_input_was_read(void) { return g_InputWasRead(); }
static int core_axis_count(void) { return g_GetAxisCount(); }
static int core_axis_active(int32_t i) { return g_IsAxisActive(i); }
static void core_set_axis(int32_t i, int32_t v) { g_SetAxis(i, v); }
static int core_button_active(int32_t i) { return g_IsButtonActive(i); }
static const char *core_button_name(int32_t i) { return (const char *)g_GetButtonName(i); }
static const char *core_describe(void) { return (const char *)g_DescribeDips(); }
static int core_save_count(void) { return g_SaveCount(); }
static const char *core_save_name(int i) { return (const char *)g_SaveName(i); }
static int64_t core_save_size(int i) { return g_SaveSize(i); }
static const uint8_t *core_save_data(int i) { return (const uint8_t *)g_SaveBuffer(i); }
static void core_set_button(int32_t i, int32_t s) { g_SetButton(i, s); }
static void core_frame(void) { g_FrameAdvance(0); }
static const uint32_t *core_video(int *w, int *h)
{
	*w = g_GetVideoWidth();
	*h = g_GetVideoHeight();
	return (const uint32_t *)g_GetVideoBgra();
}
static const int16_t *core_audio(int *n)
{
	*n = g_GetAudioSampleCount();
	return (const int16_t *)g_GetAudio();
}
static int core_domain_count(void) { return g_GetMemoryDomainCount(); }
static const char *core_domain_name(int i) { return (const char *)g_GetMemoryDomainName(i); }
static const uint8_t *core_domain_ptr(int i) { return (const uint8_t *)g_GetMemoryDomainPtr(i); }
static int64_t core_domain_size(int i) { return g_GetMemoryDomainSize(i); }
typedef uintptr_t (MB_GUEST_ABI *busrangesfn)(int32_t);
typedef uintptr_t (MB_GUEST_ABI *busreadfn)(int32_t, int64_t, int32_t);
static busrangesfn g_GetBusRanges;
static busreadfn g_ReadBus;
static const int64_t *core_bus_ranges(void) { return (const int64_t *)g_GetBusRanges(0); }
static const uint8_t *core_bus_read(int64_t addr, int32_t len) { return (const uint8_t *)g_ReadBus(0, addr, len); }
typedef void (MB_GUEST_ABI *buspokefn)(int32_t, int32_t, int32_t);
static buspokefn g_PokeBus;
static void core_bus_poke(int32_t addr, int32_t value) { g_PokeBus(0, addr, value); }

/* the debugger tooling, resolved optionally: a core without it runs as
 * before, and the harness options that need it say so */
static voidfn_i g_TraceSetEnabled;
static i32fn g_TraceLines, g_TraceUsed, g_TraceOverflow;
static ptrfn g_TraceBuffer, g_TraceHeader;
static voidfn g_TraceClear;
static i32fn g_RegCount;
static ptrfn_i g_RegName;
static intfn_i g_RegBits;
static i64fn_i g_RegValue;
static regsetfn g_RegSet;
static u64fn g_Cycles;
static void core_trace_set_enabled(int32_t on) { g_TraceSetEnabled(on); }
static int32_t core_trace_lines(void) { return g_TraceLines(); }
static const char *core_trace_buffer(void) { return (const char *)g_TraceBuffer(); }
static int32_t core_trace_used(void) { return g_TraceUsed(); }
static void core_trace_clear(void) { g_TraceClear(); }
static int32_t core_trace_overflow(void) { return g_TraceOverflow(); }
static const char *core_trace_header(void) { return (const char *)g_TraceHeader(); }
static int32_t core_reg_count(void) { return g_RegCount(); }
static const char *core_reg_name(int32_t i) { return (const char *)g_RegName(i); }
static int32_t core_reg_bits(int32_t i) { return g_RegBits(i); }
static int64_t core_reg_value(int32_t i) { return g_RegValue(i); }
static void core_reg_set(int32_t i, int64_t v) { g_RegSet(i, v); }
static int64_t core_cycles(void) { return (int64_t)g_Cycles(); }

/* the memory callbacks: the guest calls slot 4 (as the engine hands it
 * over), which lands in this host function and counts the hit */
static ptrfn g_MemScopes;
static memsetfn g_MemSet;
static memaddfn g_MemAdd;
static memremfn g_MemRemove;
static i32fn g_MemReplaceable;
static uint64_t g_memcbAddr;
static uintptr_t MB_GUEST_ABI wbx_memcb_dispatch(uintptr_t kind, uintptr_t scope, uintptr_t address,
                                                uintptr_t value, uintptr_t size, uintptr_t replacement)
{
	return gate_memcb_dispatch(kind, scope, address, value, size, replacement);
}
static const char *core_memcb_scopes(void) { return (const char *)g_MemScopes(); }
static void core_memcb_set(uint64_t fn) { g_MemSet(fn); }
static int32_t core_memcb_add(int32_t kind, int32_t scope, uint64_t address) { return g_MemAdd(kind, scope, address); }
static void core_memcb_remove(int32_t kind, int32_t scope, uint64_t address) { g_MemRemove(kind, scope, address); }
static int32_t core_memcb_replaceable(void) { return g_MemReplaceable(); }
static uint64_t core_memcb_addr(void) { return g_memcbAddr; }
static ptrfn g_MemPc;
static const uint64_t *core_memcb_pc(void) { return (const uint64_t *)(uintptr_t)g_MemPc(); }

static void core_pre_frame(void)
{
	const long frame = g_frameNo++;
	mb_return r;
	if (g_session && frame == g_sessionAt)
	{
		/* the machine leaves in a state and arrives in a new host */
		g_state.len = 0;
		wbx_save_state(g_host, mem_write, (uintptr_t)&g_state, &r);
		if (r.error_message[0]) { fprintf(stderr, "save_state: %s\n", r.error_message); exit(1); }
		wbx_deactivate_host(g_host, &r);
		wbx_destroy_host(g_host, &r);
		g_host = NULL;
		build_host();
		resolve_exports();
		if (g_Init() != 1)
		{
			fprintf(stderr, "Init failed in the second host: %s\n", (const char *)g_GetLoadError());
			exit(1);
		}
		wbx_deactivate_host(g_host, &r);
		wbx_seal(g_host, &r);
		if (r.error_message[0]) { fprintf(stderr, "seal: %s\n", r.error_message); exit(1); }
		wbx_activate_host(g_host, &r);
		g_state.pos = 0;
		wbx_load_state(g_host, mem_read, (uintptr_t)&g_state, &r);
		if (r.error_message[0]) { fprintf(stderr, "load_state (session): %s\n", r.error_message); exit(1); }
		return;
	}
	if (g_rewind && frame == g_sessionAt)
	{
		/* a state is kept here, and the machine comes back to it later */
		g_state.len = 0;
		wbx_save_state(g_host, mem_write, (uintptr_t)&g_state, &r);
		if (r.error_message[0]) { fprintf(stderr, "save_state: %s\n", r.error_message); exit(1); }
		return;
	}
	if (g_rewind && frame == g_sessionAt + g_sessionAt / 2)
	{
		g_state.pos = 0;
		wbx_load_state(g_host, mem_read, (uintptr_t)&g_state, &r);
		if (r.error_message[0]) { fprintf(stderr, "load_state (rewind): %s\n", r.error_message); exit(1); }
		return;
	}
	if (!g_rerecord)
		return;
	g_state.len = 0;
	wbx_save_state(g_host, mem_write, (uintptr_t)&g_state, &r);
	if (r.error_message[0]) { fprintf(stderr, "save_state: %s\n", r.error_message); exit(1); }
	g_state.pos = 0;
	wbx_load_state(g_host, mem_read, (uintptr_t)&g_state, &r);
	if (r.error_message[0]) { fprintf(stderr, "load_state: %s\n", r.error_message); exit(1); }
}

/* the host: the core loaded, every file of the work dir mounted, activated */
static void build_host(void)
{
	FILE *wf = fopen(g_wbxPath, "rb");
	if (!wf) { perror(g_wbxPath); exit(1); }

	/* matches waterbox.config memoryLayoutMiB */
	mb_memory_layout_template layout = { 512u << 20, 8u << 20, 16u << 20, 64u << 20, 1024u << 20 };
	freader fr = { wf };
	mb_return r;
	wbx_create_host(&layout, "core.wbx", file_read, (uintptr_t)&fr, &r);
	fclose(wf);
	if (r.error_message[0]) { fprintf(stderr, "create: %s\n", r.error_message); exit(1); }
	g_host = (mb_host *)r.data;

	/* mount the whole work dir: images under their real names + slots +
	 * settings. Harness outputs (.tga, .txt) are the driver's, not the guest's. */
	DIR *d = opendir(g_workdir);
	if (!d) { perror(g_workdir); exit(1); }
	struct dirent *de;
	while ((de = readdir(d)) != NULL)
	{
		char path[4096];
		snprintf(path, sizeof path, "%s/%s", g_workdir, de->d_name);
		struct stat st;
		if (stat(path, &st) != 0 || !S_ISREG(st.st_mode))
			continue;
		const char *dot = strrchr(de->d_name, '.');
		if (dot && (!strcmp(dot, ".raw") || !strcmp(dot, ".txt")))
			continue;
		FILE *f = fopen(path, "rb");
		if (!f) { perror(path); exit(1); }
		freader rd = { f };
		wbx_mount_file(g_host, de->d_name, file_read, (uintptr_t)&rd, false, &r);
		fclose(f);
		if (r.error_message[0]) { fprintf(stderr, "mount %s: %s\n", de->d_name, r.error_message); exit(1); }
	}
	closedir(d);

	wbx_activate_host(g_host, &r);

	/* the guest-callable address of the memory callback slot (4, as
	 * the engine uses), refreshed for every host built */
	{
		mb_return cr;
		wbx_get_callback_addr(g_host, wbx_memcb_dispatch, 4, &cr);
		g_memcbAddr = cr.error_message[0] ? 0 : cr.data;
	}
}

static void resolve_exports(void)
{
	g_Init = (intfn)proc(g_host, "Init");
	g_GetLoadError = (ptrfn)proc(g_host, "GetLoadError");
	g_SetButton = (setfn)proc(g_host, "SetButton");
	g_IsButtonActive = (intfn_i)proc(g_host, "IsButtonActive");
	g_GetButtonName = (ptrfn_i)proc(g_host, "GetButtonName");
	g_GetButtonCount = (intfn)proc(g_host, "GetButtonCount");
	g_InputWasRead = (intfn)proc(g_host, "InputWasRead");
	g_IsAxisActive = (intfn_i)proc(g_host, "IsAxisActive");
	g_SetAxis = (setfn)proc(g_host, "SetAxis");
	g_GetAxisCount = (intfn)proc(g_host, "GetAxisCount");
	g_DescribeDips = (ptrfn)proc(g_host, "DescribeDips");
	g_SaveCount = (i32fn)proc(g_host, "GetSaveDataFileCount");
	g_SaveName = (ptrfn_i32)proc(g_host, "GetSaveDataFileName");
	g_SaveSize = (i64fn_i32)proc(g_host, "GetSaveDataFileSize");
	g_SaveBuffer = (ptrfn_i32)proc(g_host, "GetSaveDataFileBuffer");
	g_FrameAdvance = (framefn)proc(g_host, "FrameAdvance");
	g_GetVideoBgra = (ptrfn)proc(g_host, "GetVideoBgra");
	g_GetVideoWidth = (intfn)proc(g_host, "GetVideoWidth");
	g_GetVideoHeight = (intfn)proc(g_host, "GetVideoHeight");
	g_GetAudio = (ptrfn)proc(g_host, "GetAudio");
	g_GetAudioSampleCount = (intfn)proc(g_host, "GetAudioSampleCount");
	g_GetMemoryDomainCount = (intfn)proc(g_host, "GetMemoryDomainCount");
	g_GetMemoryDomainName = (ptrfn_i)proc(g_host, "GetMemoryDomainName");
	g_GetMemoryDomainPtr = (ptrfn_i)proc(g_host, "GetMemoryDomainPtr");
	g_GetMemoryDomainSize = (i64fn_i)proc(g_host, "GetMemoryDomainSize");
	g_GetBusRanges = (busrangesfn)proc(g_host, "GetBusRanges");
	g_ReadBus = (busreadfn)proc(g_host, "ReadBus");
	g_PokeBus = (buspokefn)proc(g_host, "PokeBus");
	g_TraceSetEnabled = (voidfn_i)opt_proc(g_host, "TraceSetEnabled");
	g_TraceLines = (i32fn)opt_proc(g_host, "TraceGetLineCount");
	g_TraceBuffer = (ptrfn)opt_proc(g_host, "TraceGetBuffer");
	g_TraceUsed = (i32fn)opt_proc(g_host, "TraceGetUsedBytes");
	g_TraceClear = (voidfn)opt_proc(g_host, "TraceClear");
	g_TraceOverflow = (i32fn)opt_proc(g_host, "TraceGetOverflow");
	g_TraceHeader = (ptrfn)opt_proc(g_host, "TraceGetHeader");
	g_RegCount = (i32fn)opt_proc(g_host, "GetRegisterCount");
	g_RegName = (ptrfn_i)opt_proc(g_host, "GetRegisterName");
	g_RegBits = (intfn_i)opt_proc(g_host, "GetRegisterBits");
	g_RegValue = (i64fn_i)opt_proc(g_host, "GetRegisterValue");
	g_RegSet = (regsetfn)opt_proc(g_host, "SetRegisterValue");
	g_Cycles = (u64fn)opt_proc(g_host, "GetExecutedCycles");
	g_MemScopes = (ptrfn)opt_proc(g_host, "GetMemoryCallbackScopes");
	g_MemSet = (memsetfn)opt_proc(g_host, "SetMemoryCallback");
	g_MemAdd = (memaddfn)opt_proc(g_host, "AddMemoryWatch");
	g_MemRemove = (memremfn)opt_proc(g_host, "RemoveMemoryWatch");
	g_MemReplaceable = (i32fn)opt_proc(g_host, "GetMemoryCallbackReplaceable");
	g_MemPc = (ptrfn)opt_proc(g_host, "GetMemoryCallbackPc");
}

int main(int argc, char **argv)
{
	if (argc < 3)
	{
		fprintf(stderr, "usage: run-wbx <core.wbx> <workdir> [options] [--rerecord]\n");
		return 2;
	}
	g_wbxPath = argv[1];
	g_workdir = argv[2];
	for (int i = 3; i < argc; i++)
	{
		if (!strcmp(argv[i], "--rerecord")) g_rerecord = 1;
		if (!strcmp(argv[i], "--session")) g_session = 1;
		if (!strcmp(argv[i], "--rewind")) g_rewind = 1;
	}
	int suggest = argc > 3 && !strcmp(argv[3], "--suggest");
	if (suggest)
		argc = 3;

	struct gate_opts o;
	if (!gate_parse_opts(argc, argv, 3, &o))
		return 2;
	g_sessionAt = o.frames / 2;

	build_host();
	resolve_exports();

	/* what the New Project window is told about the game, and nothing run */
	if (suggest)
	{
		puts((const char *)((ptrfn)proc(g_host, "SuggestSettings"))());
		return 0;
	}

	struct gate_core c = {
		.init = core_init,
		.load_error = core_load_error,
		.set_button = core_set_button,
		.button_count = core_button_count,
		.button_active = core_button_active,
		.button_name = core_button_name,
		.describe = core_describe,
		.frame = core_frame,
		.input_was_read = core_input_was_read,
		.axis_count = core_axis_count,
		.axis_active = core_axis_active,
		.set_axis = core_set_axis,
		.video = core_video,
		.audio = core_audio,
		.domain_count = core_domain_count,
		.domain_name = core_domain_name,
		.domain_ptr = core_domain_ptr,
		.domain_size = core_domain_size,
		.bus_ranges = core_bus_ranges,
		.bus_read = core_bus_read,
		.bus_poke = core_bus_poke,
		.pre_frame = core_pre_frame,
		.save_count = core_save_count,
		.save_name = core_save_name,
		.save_size = core_save_size,
		.save_data = core_save_data,
		.trace_set_enabled = g_TraceSetEnabled ? core_trace_set_enabled : NULL,
		.trace_line_count = g_TraceLines ? core_trace_lines : NULL,
		.trace_buffer = g_TraceBuffer ? core_trace_buffer : NULL,
		.trace_used_bytes = g_TraceUsed ? core_trace_used : NULL,
		.trace_clear = g_TraceClear ? core_trace_clear : NULL,
		.trace_overflow = g_TraceOverflow ? core_trace_overflow : NULL,
		.trace_header = g_TraceHeader ? core_trace_header : NULL,
		.register_count = g_RegCount ? core_reg_count : NULL,
		.register_name = g_RegName ? core_reg_name : NULL,
		.register_bits = g_RegBits ? core_reg_bits : NULL,
		.register_value = g_RegValue ? core_reg_value : NULL,
		.register_set = g_RegSet ? core_reg_set : NULL,
		.executed_cycles = g_Cycles ? core_cycles : NULL,
		.memcb_scopes = g_MemScopes ? core_memcb_scopes : NULL,
		.memcb_set_callback = g_MemSet ? core_memcb_set : NULL,
		.memcb_add = g_MemAdd ? core_memcb_add : NULL,
		.memcb_remove = g_MemRemove ? core_memcb_remove : NULL,
		.memcb_replaceable = g_MemReplaceable ? core_memcb_replaceable : NULL,
		.memcb_dispatch_addr = core_memcb_addr,
		.memcb_pc = g_MemPc ? core_memcb_pc : NULL,
	};

	/* Init runs before Seal - the loaded machine is the sealed baseline */
	if (c.init() != 1)
	{
		fprintf(stderr, "Init failed: %s\n", c.load_error());
		return 1;
	}

	mb_return r;
	wbx_deactivate_host(g_host, &r);
	wbx_seal(g_host, &r);
	if (r.error_message[0]) { fprintf(stderr, "seal: %s\n", r.error_message); return 1; }
	wbx_activate_host(g_host, &r);

	c.init = core_init_done;
	int ret = gate_run(&c, &o);
	if (g_rerecord || g_session)
		fprintf(stderr, "stateBytes=%zu\n", g_state.len);

	wbx_deactivate_host(g_host, &r);
	wbx_destroy_host(g_host, &r);
	free(g_state.b);
	return ret;
}
