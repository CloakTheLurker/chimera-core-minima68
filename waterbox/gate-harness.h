/* gate-harness.h - the run both harnesses share: run-native (the exports
 * compiled for the host) and run-wbx (core.wbx in the sandbox) parse the same
 * options, press the same controls on the same frames and print the same
 * digests, so their outputs diff directly. A difference between the flavors
 * is then the sandbox's doing, never the harness's.
 *
 * options: --frames N          run length (default 60)
 *          --report N          a digest line every N frames, and the last
 *          --press I:FIRST:N   hold panel control I for N frames from FIRST
 *          --axis I:V:FIRST:N  hold analog axis I at V for N frames from FIRST
 *          --exercise          a deterministic wander over the active
 *                              player controls (never Reset/Test/Service)
 *          --list-panel        print the panel, and which controls are live
 *          --list-dips         print the game's dip switches and their values
 *          --dump-domain NAME FILE   write a memory domain after the run;
 *                              NAME "bus:ADDRESS:LENGTH" is a part of the bus;
 *                              up to 8 may be given
 *          --watch ADDRESS:LENGTH  add those bytes of the bus, in hex, to
 *                              each report line (up to 64)
 *          --inputs FILE       the controls held on each frame, a line a
 *                              frame (the first line is frame 1): their
 *                              names, separated by '|'; held as well as
 *                              any --press
 *          --poke ADDRESS:LENGTH:VALUE:FIRST:N  write VALUE to LENGTH bytes
 *                              of the bus before each of N frames from FIRST
 *          --vid-out FILE      the last picture: "W H\n" then BGRA rows
 *          --savedata-out DIR  the game's save data after the run, a file each
 *          --av-stream DIR     every frame's picture (BGRA rows) appended to
 *                              DIR/frames.raw and its sound (16-bit pairs)
 *                              to DIR/audio.raw, to compare with another
 *                              emulator's
 *          --trace-out FILE    the CPU trace, drained every frame exactly
 *                              as the engine drains it (one line a record)
 *          --trace-from N      trace from frame N (default 1)
 *          --trace-frames N    trace for N frames, then stop (0 = to the end)
 *          --trace-hold        do not drain between frames; drain once at
 *                              the end (to fill the core's trace buffer)
 *          --dump-registers    print the register count, each register and
 *                              the executed-cycle count after the run
 *          --set-register INDEX:VALUE[:FRAME]
 *                              write a register before FRAME (default 1)
 *          --memcb-scopes      print the core's memory callback scopes
 *          --memwatch KIND:SCOPE:ADDR[:FRAME]
 *                              watch an address (KIND exec/read/write or
 *                              0/1/2, ADDR a number or any) from FRAME
 *          --memwatch-remove KIND:SCOPE:ADDR:FRAME
 *                              stop watching it before FRAME
 *          --memwatch-fill KIND:SCOPE:COUNT[:BASE]
 *                              try to add COUNT watches from BASE (the
 *                              table-full refusal, printed per attempt)
 *          --memreplace KIND:SCOPE:ADDR:VALUE
 *                              when a hit matches, answer with VALUE
 *                              as the access's replacement byte
 *                              Hits are counted and printed at the end.
 * SPDX-License-Identifier: MIT
 */
#ifndef GATE_HARNESS_H
#define GATE_HARNESS_H

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct gate_core
{
	int (*init)(void);
	const char *(*load_error)(void);
	void (*set_button)(int32_t index, int32_t state);
	int (*button_count)(void);
	int (*button_active)(int32_t index);
	const char *(*button_name)(int32_t index);
	const char *(*describe)(void);   /* the game's dip switches, one per line */
	void (*frame)(void);
	int (*input_was_read)(void);
	int (*axis_count)(void);
	int (*axis_active)(int32_t index);
	void (*set_axis)(int32_t index, int32_t value);
	const uint32_t *(*video)(int *w, int *h);
	const int16_t *(*audio)(int *n);
	int (*domain_count)(void);
	const char *(*domain_name)(int i);
	const uint8_t *(*domain_ptr)(int i);
	int64_t (*domain_size)(int i);
	void (*pre_frame)(void); /* run-wbx's rerecord / session hook, or NULL */
	/* the first bus, for a machine whose memory is read through one: its live
	 * ranges as (address, length) pairs ended by a length of 0, and a read of
	 * up to 65536 bytes. Either may answer NULL: no bus. */
	const int64_t *(*bus_ranges)(void);
	const uint8_t *(*bus_read)(int64_t addr, int32_t len);
	void (*bus_poke)(int32_t addr, int32_t value);
	int (*save_count)(void);
	const char *(*save_name)(int i);
	int64_t (*save_size)(int i);
	const uint8_t *(*save_data)(int i);
	/* the debugger tooling (registers and trace); any may be NULL when the
	 * core has no such export, and the options that need one then fail */
	void (*trace_set_enabled)(int32_t on);
	int32_t (*trace_line_count)(void);
	const char *(*trace_buffer)(void);
	int32_t (*trace_used_bytes)(void); /* NULL: walk the lines instead */
	void (*trace_clear)(void);
	int32_t (*trace_overflow)(void);
	const char *(*trace_header)(void);
	int32_t (*register_count)(void);
	const char *(*register_name)(int32_t i);
	int32_t (*register_bits)(int32_t i);
	int64_t (*register_value)(int32_t i);
	void (*register_set)(int32_t i, int64_t value);
	int64_t (*executed_cycles)(void);
	/* the memory callbacks (breakpoints and watchpoints); any may be
	 * NULL when the core has no such export */
	const char *(*memcb_scopes)(void);
	void (*memcb_set_callback)(uint64_t fn);
	int32_t (*memcb_add)(int32_t kind, int32_t scope, uint64_t address);
	void (*memcb_remove)(int32_t kind, int32_t scope, uint64_t address);
	int32_t (*memcb_replaceable)(void);
	uint64_t (*memcb_dispatch_addr)(void);
	const uint64_t *(*memcb_pc)(void); /* the accessing instruction's address, or NULL */
};

#define GATE_MAX_PRESS 32
struct gate_opts
{
	long frames;
	long report;
	int presses;
	struct { int index; long first, count; } press[GATE_MAX_PRESS];
	int axes;
	struct { int index, value; long first, count; } axis[GATE_MAX_PRESS];
	int pokes;
	struct { long address, length; int value; long first, count; } poke[GATE_MAX_PRESS];
	int exercise;
	int listPanel;
	int listDips;
	int dumps;
	const char *dumpDomain[8], *dumpPath[8];
	const char *inputs;
	long watchAddr;
	int watchLen;
	const char *vidOut;
	const char *savedataOut;
	const char *avStream;
	const char *traceOut;
	long traceFrom;
	long traceFrames;
	int traceHold;
	int dumpRegisters;
	int regSets;
	struct { int index; int64_t value; long frame; } regSet[16];
	int listMemcbScopes;
	int memActs;
	struct { int kind, scope; uint64_t addr; long frame; int add; } memAct[80];
	int memReplaces;
	struct { int kind, scope; uint64_t addr, value; } memReplace[16];
};

static uint64_t gate_fnv(uint64_t h, const void *p, size_t n)
{
	const uint8_t *b = (const uint8_t *)p;
	if (!h) h = 1469598103934665603ULL;
	for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 1099511628211ULL; }
	return h;
}

/* A memory watch kind: exec/read/write or 0/1/2, then *end at the rest. */
static int gate_memcb_parse_kind(const char *s, const char **end)
{
	if (!strncmp(s, "exec", 4)) { *end = s + 4; return 0; }
	if (!strncmp(s, "read", 4)) { *end = s + 4; return 1; }
	if (!strncmp(s, "write", 5)) { *end = s + 5; return 2; }
	char *e;
	long v = strtol(s, &e, 0);
	*end = e;
	return (int)v;
}

/* KIND:SCOPE:ADDR[:FRAME], ADDR a number or "any". */
static int gate_memcb_parse_spec(const char *s, int *kind, int *scope, uint64_t *addr, long *frame)
{
	const char *p = s;
	int k = gate_memcb_parse_kind(s, &p);
	if (p == s || *p != ':')
		return 0;
	char *e;
	long sc = strtol(p + 1, &e, 10);
	if (e == p + 1 || *e != ':')
		return 0;
	p = e + 1;
	uint64_t ad;
	if (!strncmp(p, "any", 3) && (p[3] == ':' || p[3] == '\0'))
	{
		ad = UINT64_MAX;
		p += 3;
	}
	else
	{
		ad = strtoull(p, &e, 0);
		if (e == p)
			return 0;
		p = e;
	}
	long fr = 0;
	if (*p == ':')
	{
		fr = strtol(p + 1, &e, 0);
		p = e;
	}
	if (*p != '\0')
		return 0;
	*kind = k;
	*scope = (int)sc;
	*addr = ad;
	*frame = fr;
	return 1;
}

static int gate_parse_opts(int argc, char **argv, int first, struct gate_opts *o)
{
	memset(o, 0, sizeof *o);
	o->frames = 60;
	o->report = 10;
	o->traceFrom = 1;
	for (int i = first; i < argc; i++)
	{
		if (!strcmp(argv[i], "--frames") && i + 1 < argc) o->frames = strtol(argv[++i], 0, 0);
		else if (!strcmp(argv[i], "--report") && i + 1 < argc) o->report = strtol(argv[++i], 0, 0);
		else if (!strcmp(argv[i], "--press") && i + 1 < argc && o->presses < GATE_MAX_PRESS)
		{
			int idx; long f, c;
			if (sscanf(argv[++i], "%d:%ld:%ld", &idx, &f, &c) != 3)
			{
				fprintf(stderr, "--press wants INDEX:FIRST:COUNT\n");
				return 0;
			}
			o->press[o->presses].index = idx;
			o->press[o->presses].first = f;
			o->press[o->presses].count = c;
			o->presses++;
		}
		else if (!strcmp(argv[i], "--axis") && i + 1 < argc && o->axes < GATE_MAX_PRESS)
		{
			int idx, val; long f, c;
			if (sscanf(argv[++i], "%d:%d:%ld:%ld", &idx, &val, &f, &c) != 4)
			{
				fprintf(stderr, "--axis wants INDEX:VALUE:FIRST:COUNT\n");
				return 0;
			}
			o->axis[o->axes].index = idx;
			o->axis[o->axes].value = val;
			o->axis[o->axes].first = f;
			o->axis[o->axes].count = c;
			o->axes++;
		}
		else if (!strcmp(argv[i], "--poke") && i + 1 < argc && o->pokes < GATE_MAX_PRESS)
		{
			long addr, len, f, c; int val;
			if (sscanf(argv[++i], "%li:%li:%i:%ld:%ld", &addr, &len, &val, &f, &c) != 5)
			{
				fprintf(stderr, "--poke wants ADDRESS:LENGTH:VALUE:FIRST:COUNT\n");
				return 0;
			}
			o->poke[o->pokes].address = addr;
			o->poke[o->pokes].length = len;
			o->poke[o->pokes].value = val;
			o->poke[o->pokes].first = f;
			o->poke[o->pokes].count = c;
			o->pokes++;
		}
		else if (!strcmp(argv[i], "--exercise")) o->exercise = 1;
		else if (!strcmp(argv[i], "--list-panel")) o->listPanel = 1;
		else if (!strcmp(argv[i], "--list-dips")) o->listDips = 1;
		else if (!strcmp(argv[i], "--dump-domain") && i + 2 < argc && o->dumps < 8) { o->dumpDomain[o->dumps] = argv[++i]; o->dumpPath[o->dumps++] = argv[++i]; }
		else if (!strcmp(argv[i], "--inputs") && i + 1 < argc) o->inputs = argv[++i];
		else if (!strcmp(argv[i], "--watch") && i + 1 < argc)
		{
			char *end;
			o->watchAddr = strtol(argv[++i], &end, 0);
			o->watchLen = *end == ':' ? (int)strtol(end + 1, 0, 0) : 1;
			if (o->watchLen > 64) o->watchLen = 64;
		}
		else if (!strcmp(argv[i], "--vid-out") && i + 1 < argc) o->vidOut = argv[++i];
		else if (!strcmp(argv[i], "--savedata-out") && i + 1 < argc) o->savedataOut = argv[++i];
		else if (!strcmp(argv[i], "--av-stream") && i + 1 < argc) o->avStream = argv[++i];
		else if (!strcmp(argv[i], "--trace-out") && i + 1 < argc) o->traceOut = argv[++i];
		else if (!strcmp(argv[i], "--trace-from") && i + 1 < argc) o->traceFrom = strtol(argv[++i], 0, 0);
		else if (!strcmp(argv[i], "--trace-frames") && i + 1 < argc) o->traceFrames = strtol(argv[++i], 0, 0);
		else if (!strcmp(argv[i], "--trace-hold")) o->traceHold = 1;
		else if (!strcmp(argv[i], "--dump-registers")) o->dumpRegisters = 1;
		else if (!strcmp(argv[i], "--set-register") && i + 1 < argc && o->regSets < 16)
		{
			char *s = argv[++i], *end;
			long idx = strtol(s, &end, 0);
			long long val = 0;
			long frame = 1;
			int ok = end != s && *end == ':';
			if (ok)
			{
				char *v = end + 1;
				val = strtoll(v, &end, 0);
				ok = end != v;
			}
			if (ok && *end == ':') frame = strtol(end + 1, &end, 0);
			if (!ok || *end != '\0')
			{
				fprintf(stderr, "--set-register wants INDEX:VALUE[:FRAME]\n");
				return 0;
			}
			o->regSet[o->regSets].index = (int)idx;
			o->regSet[o->regSets].value = (int64_t)val;
			o->regSet[o->regSets].frame = frame;
			o->regSets++;
		}
		else if (!strcmp(argv[i], "--memcb-scopes")) o->listMemcbScopes = 1;
		else if (!strcmp(argv[i], "--memwatch") && i + 1 < argc && o->memActs < 80)
		{
			struct { int kind, scope; uint64_t addr; long frame; int add; } *a = &o->memAct[o->memActs];
			if (!gate_memcb_parse_spec(argv[++i], &a->kind, &a->scope, &a->addr, &a->frame))
			{
				fprintf(stderr, "--memwatch wants KIND:SCOPE:ADDR[:FRAME]\n");
				return 0;
			}
			a->add = 1;
			o->memActs++;
		}
		else if (!strcmp(argv[i], "--memwatch-remove") && i + 1 < argc && o->memActs < 80)
		{
			struct { int kind, scope; uint64_t addr; long frame; int add; } *a = &o->memAct[o->memActs];
			if (!gate_memcb_parse_spec(argv[++i], &a->kind, &a->scope, &a->addr, &a->frame))
			{
				fprintf(stderr, "--memwatch-remove wants KIND:SCOPE:ADDR:FRAME\n");
				return 0;
			}
			a->add = 0;
			o->memActs++;
		}
		else if (!strcmp(argv[i], "--memwatch-fill") && i + 1 < argc)
		{
			const char *p = argv[++i];
			int kind = gate_memcb_parse_kind(p, &p);
			long scope = 0, count = 0;
			uint64_t base = 0;
			char *e = NULL;
			int ok = p != argv[i] && *p == ':';
			if (ok) { scope = strtol(p + 1, &e, 10); ok = e != p + 1 && *e == ':'; }
			if (ok) { count = strtol(e + 1, &e, 0); ok = e != NULL; }
			if (ok && *e == ':') base = strtoull(e + 1, &e, 0);
			if (!ok || !e || *e != '\0' || count < 0 || o->memActs + count > 80)
			{
				fprintf(stderr, "--memwatch-fill wants KIND:SCOPE:COUNT[:BASE]\n");
				return 0;
			}
			for (long k = 0; k < count; k++)
			{
				struct { int kind, scope; uint64_t addr; long frame; int add; } *a = &o->memAct[o->memActs++];
				a->kind = kind;
				a->scope = (int)scope;
				a->addr = base + (uint64_t)k;
				a->frame = 0;
				a->add = 1;
			}
		}
		else if (!strcmp(argv[i], "--memreplace") && i + 1 < argc && o->memReplaces < 16)
		{
			struct { int kind, scope; uint64_t addr, value; } *r = &o->memReplace[o->memReplaces];
			long value = 0;
			if (!gate_memcb_parse_spec(argv[++i], &r->kind, &r->scope, &r->addr, &value))
			{
				fprintf(stderr, "--memreplace wants KIND:SCOPE:ADDR:VALUE\n");
				return 0;
			}
			r->value = (uint64_t)value; /* the spec's last field */
			o->memReplaces++;
		}
		else if (!strcmp(argv[i], "--rerecord") || !strcmp(argv[i], "--session") || !strcmp(argv[i], "--rewind")) ; /* run-wbx's */
		else
		{
			fprintf(stderr, "unknown option %s\n", argv[i]);
			return 0;
		}
	}
	if (o->report <= 0) o->report = o->frames;
	return 1;
}

/* The widest panel the harness drives (MAME knows about a thousand controls). */
#define GATE_MAX_BUTTONS 4096

/* Is this panel control one the exercise may press: a player's, a coin slot
 * or a start button (not the cabinet's Service, Tilt or volume switches)? */
static int gate_is_player(const struct gate_core *c, int i)
{
	const char *n = c->button_name(i);
	if (!n) return 0;
	const size_t len = strlen(n);
	return (n[0] == 'P' && n[1] >= '1' && n[1] <= '9' && n[2] == ' ')
		|| !strncmp(n, "Coin ", 5) || (len > 6 && !strcmp(n + len - 6, " Start"));
}

/* The exercise: an LCG picks, every 6 frames, one live control and holds it
 * for 3. Coins and Start are among them, so a run that exercises long
 * enough also starts a game. */
static void gate_exercise(const struct gate_core *c, long frame, uint8_t *held)
{
	static uint32_t seed = 12345;
	const int count = c->button_count();
	if (frame % 6 == 0)
	{
		memset(held, 0, GATE_MAX_BUTTONS);
		seed = seed * 1103515245u + 12345u;
		for (int tries = 0; tries < count; tries++)
		{
			const int i = (int)((seed >> 8) % (uint32_t)count);
			seed = seed * 1103515245u + 12345u;
			if (c->button_active(i) && gate_is_player(c, i)) { held[i] = 1; break; }
		}
	}
	else if (frame % 6 == 3)
		memset(held, 0, GATE_MAX_BUTTONS);
}

static uint64_t gate_ram_hash(const struct gate_core *c)
{
	uint64_t h = 0;
	for (int i = 0; i < c->domain_count(); i++)
		h = gate_fnv(h, c->domain_ptr(i), (size_t)c->domain_size(i));
	/* and what the bus's live ranges hold */
	const int64_t *ranges = c->bus_ranges ? c->bus_ranges() : NULL;
	for (; ranges && ranges[1] != 0; ranges += 2)
		for (int64_t at = 0; at < ranges[1]; at += 0x10000)
		{
			int32_t const len = (int32_t)(ranges[1] - at < 0x10000 ? ranges[1] - at : 0x10000);
			const uint8_t *bytes = c->bus_read(ranges[0] + at, len);
			if (bytes) h = gate_fnv(h, bytes, (size_t)len);
		}
	return h;
}

/* Drain the core's trace buffer into the file, one line a record, and
 * clear it - what the engine does once a frame. Returns the line count. */
static long gate_trace_drain(const struct gate_core *c, FILE *traceFile, int *overflow)
{
	const int32_t lines = c->trace_line_count();
	const char *buf = lines > 0 ? c->trace_buffer() : NULL;
	const int32_t used = buf && c->trace_used_bytes ? c->trace_used_bytes() : -1;
	long written = 0;
	if (buf && used > 0)
	{
		const char *p = buf, *end = buf + used;
		while (p < end)
		{
			const char *z = memchr(p, '\0', (size_t)(end - p));
			const char *recEnd = z ? z : end;
			fwrite(p, 1, (size_t)(recEnd - p), traceFile);
			fputc('\n', traceFile);
			written++;
			p = recEnd + 1;
		}
	}
	else if (buf)
	{
		const char *p = buf;
		for (int32_t i = 0; i < lines; i++)
		{
			const size_t n = strlen(p);
			fwrite(p, 1, n, traceFile);
			fputc('\n', traceFile);
			written++;
			p += n + 1;
		}
	}
	if (c->trace_overflow && c->trace_overflow()) *overflow = 1;
	c->trace_clear();
	return written;
}

/* The memory callbacks' other end: the runners hand this function's
 * address to the core (native directly, the sandbox through miniBox's
 * callback slot 4, as the engine does), and it counts hits per watch
 * the run registered, so native and sandbox print the same lines. */
#define GATE_MEMCB_MAXW 80
struct gate_memcb_watch { int kind, scope, active; uint64_t addr, firstValue, lastValue, lastPc; long hits; int hasValue; };
static struct gate_memcb_watch gate_memcb_watches[GATE_MEMCB_MAXW];
static int gate_memcb_nwatches;
static long gate_memcb_total;
static const uint64_t *gate_memcb_pcPtr;
static struct { int kind, scope; uint64_t addr, value; } gate_memcb_replaces[16];
static int gate_memcb_nreplaces;

static uintptr_t gate_memcb_dispatch(uintptr_t kind, uintptr_t scope, uintptr_t address, uintptr_t value, uintptr_t size, uintptr_t replacement)
{
	(void)size;
	gate_memcb_total++;
	for (int i = 0; i < gate_memcb_nwatches; i++)
	{
		struct gate_memcb_watch *w = &gate_memcb_watches[i];
		if (w->active && w->kind == (int)kind && w->scope == (int)scope &&
		    (w->addr == UINT64_MAX || w->addr == address))
		{
			w->hits++;
			if (!w->hasValue) { w->firstValue = value; w->hasValue = 1; }
			w->lastValue = value;
			if (gate_memcb_pcPtr)
				w->lastPc = *gate_memcb_pcPtr;
		}
	}
	/* a replacement rule: answer with its value in the caller's slot
	 * (a guest pointer in the sandbox, as the engine writes it there) */
	if (replacement)
		for (int i = 0; i < gate_memcb_nreplaces; i++)
		{
			const struct { int kind, scope; uint64_t addr, value; } *r = &gate_memcb_replaces[i];
			if (r->kind == (int)kind && r->scope == (int)scope &&
			    (r->addr == UINT64_MAX || r->addr == address))
			{
				*(uint64_t *)(uintptr_t)replacement = r->value;
				return 1;
			}
		}
	return 0;
}

static void gate_memcb_register(int kind, int scope, uint64_t addr)
{
	for (int i = 0; i < gate_memcb_nwatches; i++)
		if (gate_memcb_watches[i].kind == kind && gate_memcb_watches[i].scope == scope &&
		    gate_memcb_watches[i].addr == addr)
		{
			gate_memcb_watches[i].active = 1;
			return;
		}
	if (gate_memcb_nwatches < GATE_MEMCB_MAXW)
	{
		struct gate_memcb_watch *w = &gate_memcb_watches[gate_memcb_nwatches++];
		memset(w, 0, sizeof *w);
		w->kind = kind;
		w->scope = scope;
		w->addr = addr;
		w->active = 1;
	}
}

static void gate_memcb_unregister(int kind, int scope, uint64_t addr)
{
	for (int i = 0; i < gate_memcb_nwatches; i++)
		if (gate_memcb_watches[i].kind == kind && gate_memcb_watches[i].scope == scope &&
		    gate_memcb_watches[i].addr == addr)
			gate_memcb_watches[i].active = 0;
}

/* The --memwatch actions due before this frame, in the order given. */
static void gate_memcb_apply(const struct gate_core *c, const struct gate_opts *o, long frame)
{
	for (int i = 0; i < o->memActs; i++)
	{
		const struct { int kind, scope; uint64_t addr; long frame; int add; } *a = &o->memAct[i];
		if (a->frame != frame)
			continue;
		if (a->add)
		{
			const int32_t r = c->memcb_add(a->kind, a->scope, a->addr);
			printf("memcb-add %d %d %llx = %d\n", a->kind, a->scope,
			       (unsigned long long)a->addr, (int)r);
			if (r == 1)
				gate_memcb_register(a->kind, a->scope, a->addr);
		}
		else
		{
			c->memcb_remove(a->kind, a->scope, a->addr);
			printf("memcb-remove %d %d %llx\n", a->kind, a->scope,
			       (unsigned long long)a->addr);
			gate_memcb_unregister(a->kind, a->scope, a->addr);
		}
		fflush(stdout);
	}
}

static int gate_run(const struct gate_core *c, const struct gate_opts *o)
{
	if (c->init() != 1)
	{
		fprintf(stderr, "Init failed: %s\n", c->load_error());
		return 1;
	}
	const int count = c->button_count();
	if (o->listPanel)
	{
		for (int i = 0; i < count; i++)
			printf("panel %d '%s' %s\n", i, c->button_name(i), c->button_active(i) ? "active" : "-");
		for (int a = 0; a < c->axis_count(); a++)
			printf("axis %d %s\n", a, c->axis_active(a) ? "active" : "-");
	}
	if (o->listDips && c->describe)
		fputs(c->describe(), stdout);
	uint8_t held[GATE_MAX_BUTTONS] = {0};
	long lag = 0;
	FILE *inputs = NULL;
	if (o->inputs && !(inputs = fopen(o->inputs, "rb"))) { fprintf(stderr, "cannot read %s\n", o->inputs); return 1; }
	/* the trace: drained after every traced frame, as the engine drains
	 * it, and written one line a record */
	FILE *traceFile = NULL;
	long traceLines = 0;
	int traceOverflow = 0, tracing = 0;
	if (o->traceOut)
	{
		if (!c->trace_set_enabled || !c->trace_line_count || !c->trace_buffer || !c->trace_clear)
		{
			fprintf(stderr, "the core has no trace exports\n");
			return 1;
		}
		traceFile = fopen(o->traceOut, "wb");
		if (!traceFile) { fprintf(stderr, "cannot write %s\n", o->traceOut); return 1; }
		if (c->trace_header)
			printf("trace-header %s\n", c->trace_header());
	}
	if (o->dumpRegisters && !c->register_count)
	{
		fprintf(stderr, "the core has no register exports\n");
		return 1;
	}
	if (o->regSets && !c->register_set)
	{
		fprintf(stderr, "the core cannot write registers\n");
		return 1;
	}
	/* the memory callbacks: hand the core the dispatch address (as the
	 * engine does before Init), list the scopes when asked, then run
	 * the frame-0 watch actions in their given order */
	int memcbInstalled = 0;
	if (o->listMemcbScopes || o->memActs || o->memReplaces)
	{
		if (!c->memcb_scopes || !c->memcb_set_callback || !c->memcb_add || !c->memcb_remove)
		{
			fprintf(stderr, "the core has no memory callback exports\n");
			return 1;
		}
		if (o->listMemcbScopes)
		{
			const char *names = c->memcb_scopes();
			int idx = 0;
			if (names)
				for (const char *p = names; *p;)
				{
					const char *nl = strchr(p, '\n');
					const size_t len = nl ? (size_t)(nl - p) : strlen(p);
					printf("memcb-scope %d %.*s\n", idx++, (int)len, p);
					p += len + (nl ? 1 : 0);
				}
			if (c->memcb_replaceable)
				printf("memcb-replaceable %d\n", c->memcb_replaceable());
		}
		c->memcb_set_callback(c->memcb_dispatch_addr ? c->memcb_dispatch_addr()
		                                            : (uint64_t)(uintptr_t)&gate_memcb_dispatch);
		if (c->memcb_pc)
			gate_memcb_pcPtr = c->memcb_pc();
		memcbInstalled = 1;
		gate_memcb_nreplaces = o->memReplaces;
		memcpy(gate_memcb_replaces, o->memReplace, sizeof gate_memcb_replaces);
		for (int i = 0; i < o->memReplaces; i++)
			printf("memcb-replace kind=%d scope=%d addr=%llx value=%llu\n",
			       o->memReplace[i].kind, o->memReplace[i].scope,
			       (unsigned long long)o->memReplace[i].addr,
			       (unsigned long long)o->memReplace[i].value);
		gate_memcb_apply(c, o, 0);
	}
	FILE *avFrames = NULL, *avAudio = NULL;
	if (o->avStream)
	{
		char path[1024];
		snprintf(path, sizeof path, "%s/frames.raw", o->avStream);
		avFrames = fopen(path, "wb");
		snprintf(path, sizeof path, "%s/audio.raw", o->avStream);
		avAudio = fopen(path, "wb");
		if (!avFrames || !avAudio) { fprintf(stderr, "cannot write in %s\n", o->avStream); return 1; }
	}
	for (long f = 1; f <= o->frames; f++)
	{
		/* after pre_frame: a state load there rewrites the guest's memory,
		 * tracing flag and register writes included */
		if (c->pre_frame) c->pre_frame();
		if (traceFile && !tracing && f >= o->traceFrom &&
		    (o->traceFrames <= 0 || f < o->traceFrom + o->traceFrames))
		{
			c->trace_set_enabled(1);
			tracing = 1;
		}
		for (int r = 0; r < o->regSets; r++)
			if (f == o->regSet[r].frame)
			{
				c->register_set(o->regSet[r].index, o->regSet[r].value);
				printf("set-register %d %lld at frame %ld\n", o->regSet[r].index,
				       (long long)o->regSet[r].value, f);
			}
		if (memcbInstalled)
			gate_memcb_apply(c, o, f);
		if (o->exercise) gate_exercise(c, f, held);
		/* the exercise moves every live axis too: a slow sweep, the same in
		 * both flavors */
		if (o->exercise)
			for (int a = 0; a < c->axis_count(); a++)
				if (c->axis_active(a))
					c->set_axis(a, (int32_t)((f * 37 + a * 311) % 2048) - 1024);
		uint8_t logged[GATE_MAX_BUTTONS] = {0};
		if (inputs)
		{
			char line[4096];
			if (fgets(line, sizeof line, inputs))
			{
				line[strcspn(line, "\r\n")] = 0;
				for (char *name = strtok(line, "|"); name; name = strtok(NULL, "|"))
					for (int i = 0; i < count && i < GATE_MAX_BUTTONS; i++)
						if (!strcmp(c->button_name(i), name))
							logged[i] = 1;
			}
		}
		for (int i = 0; i < count && i < GATE_MAX_BUTTONS; i++)
		{
			int on = held[i] || logged[i];
			for (int p = 0; p < o->presses; p++)
				if (o->press[p].index == i && f >= o->press[p].first && f < o->press[p].first + o->press[p].count)
					on = 1;
			c->set_button(i, on);
		}
		for (int a = 0; a < o->axes; a++)
		{
			const long first = o->axis[a].first, n = o->axis[a].count;
			if (f == first) c->set_axis(o->axis[a].index, o->axis[a].value);
			if (f == first + n) c->set_axis(o->axis[a].index, 0);
		}
		for (int p = 0; p < o->pokes; p++)
			if (c->bus_poke && f >= o->poke[p].first && f < o->poke[p].first + o->poke[p].count)
				for (long at = 0; at < o->poke[p].length; at++)
					c->bus_poke((int32_t)(o->poke[p].address + at), o->poke[p].value);
		c->frame();
		if (tracing && !o->traceHold)
		{
			traceLines += gate_trace_drain(c, traceFile, &traceOverflow);
			if (o->traceFrames > 0 && f - o->traceFrom + 1 >= o->traceFrames)
			{
				c->trace_set_enabled(0);
				tracing = 0;
			}
		}
		else if (tracing && o->traceFrames > 0 && f - o->traceFrom + 1 >= o->traceFrames)
		{
			/* held, but the traced frames are done: drain what fits now
			 * (disabling alone would clear the buffer) */
			traceLines += gate_trace_drain(c, traceFile, &traceOverflow);
			c->trace_set_enabled(0);
			tracing = 0;
		}
		if (!c->input_was_read()) lag++;
		if (avFrames)
		{
			int w, h, n;
			const uint32_t *v = c->video(&w, &h);
			const int16_t *a = c->audio(&n);
			fwrite(v, 4, (size_t)w * h, avFrames);
			fwrite(a, 4, (size_t)n, avAudio);
		}
		if (f % o->report == 0 || f == o->frames)
		{
			int w, h, n;
			const uint32_t *v = c->video(&w, &h);
			const int16_t *a = c->audio(&n);
			printf("frame %5ld ram %016" PRIx64 " vid %dx%d %016" PRIx64 " aud %d %016" PRIx64 " lag %ld\n", f,
			       gate_ram_hash(c), w, h, gate_fnv(0, v, (size_t)w * h * 4), n,
			       gate_fnv(0, a, (size_t)n * 4), lag);
			if (o->watchLen > 0 && c->bus_read)
			{
				const uint8_t *b = c->bus_read(o->watchAddr, o->watchLen);
				printf("watch ");
				for (int k = 0; b && k < o->watchLen; k++) printf("%02x", b[k]);
				printf("\n");
			}
			fflush(stdout);
		}
	}
	if (avFrames) { fclose(avFrames); fclose(avAudio); }
	if (inputs) fclose(inputs);
	if (traceFile)
	{
		if (tracing && o->traceHold)
			traceLines += gate_trace_drain(c, traceFile, &traceOverflow);
		if (tracing) c->trace_set_enabled(0);
		fclose(traceFile);
		printf("trace lines %ld overflow %d\n", traceLines, traceOverflow);
	}
	if (memcbInstalled)
	{
		printf("memcb hits %ld\n", gate_memcb_total);
		for (int i = 0; i < gate_memcb_nwatches; i++)
		{
			const struct gate_memcb_watch *w = &gate_memcb_watches[i];
			printf("memcb-watch kind=%d scope=%d addr=%llx hits=%ld value=%llu last=%llu lastpc=%llx\n",
			       w->kind, w->scope, (unsigned long long)w->addr, w->hits,
			       (unsigned long long)(w->hasValue ? w->firstValue : 0),
			       (unsigned long long)w->lastValue,
			       (unsigned long long)w->lastPc);
		}
		fflush(stdout);
	}
	if (o->dumpRegisters)
	{
		const int32_t n = c->register_count();
		printf("registers %d cycles %lld\n", n,
		       c->executed_cycles ? (long long)c->executed_cycles() : -1LL);
		for (int32_t i = 0; i < n; i++)
		{
			const char *name = c->register_name ? c->register_name(i) : "";
			printf("register %d '%s' %d %lld\n", i, name ? name : "",
			       c->register_bits ? c->register_bits(i) : 32,
			       (long long)c->register_value(i));
		}
		fflush(stdout);
	}
	for (int d = 0; d < o->dumps; d++)
	{
		const char *name = o->dumpDomain[d], *path = o->dumpPath[d];
		int found = 0;
		/* "bus:ADDRESS:LENGTH" is that part of the bus */
		if (!strncmp(name, "bus:", 4) && c->bus_read)
		{
			char *end;
			int64_t const addr = strtoll(name + 4, &end, 0);
			int32_t const len = *end == ':' ? (int32_t)strtol(end + 1, 0, 0) : 0;
			const uint8_t *bytes = len > 0 && len <= 0x10000 ? c->bus_read(addr, len) : NULL;
			FILE *f = bytes ? fopen(path, "wb") : NULL;
			if (f) { fwrite(bytes, 1, (size_t)len, f); fclose(f); found = 1; }
		}
		for (int i = 0; i < c->domain_count(); i++)
			if (!strcmp(c->domain_name(i), name))
			{
				FILE *f = fopen(path, "wb");
				if (f) { fwrite(c->domain_ptr(i), 1, (size_t)c->domain_size(i), f); fclose(f); }
				found = 1;
			}
		if (!found) { fprintf(stderr, "no memory domain '%s'\n", name); return 1; }
	}
	if (o->savedataOut)
		for (int i = 0; i < c->save_count(); i++)
		{
			char path[1024];
			snprintf(path, sizeof path, "%s/%s", o->savedataOut, c->save_name(i));
			FILE *f = fopen(path, "wb");
			if (f) { fwrite(c->save_data(i), 1, (size_t)c->save_size(i), f); fclose(f); }
		}
	if (o->vidOut)
	{
		int w, h;
		const uint32_t *v = c->video(&w, &h);
		FILE *f = fopen(o->vidOut, "wb");
		if (f) { fprintf(f, "%d %d\n", w, h); fwrite(v, 4, (size_t)w * h, f); fclose(f); }
	}
	return 0;
}

#endif
