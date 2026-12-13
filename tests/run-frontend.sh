#!/bin/bash
# The package in Chimera's own window (run headless: it needs no display),
# which the headless runner cannot show:
#  - the test program (tests/make-testprog.py) runs in the window and
#    leaves the RAM domain the headless runner leaves at the same frame,
#    with Fire and Down pressed, at the Minima68's picture size (128x208);
#  - a game of yours (tests/games-local/, each .bin) runs in the window
#    and leaves the headless runner's RAM.
#
# Two frontends are driven, by what the checkout has: the Qt window
# (build/meson-linux/source/ui/chimera) or CSX (build/Chimera.exe under
# mono, with an Xvfb when no display answers). Projects are made the way
# each frontend reads them: the Qt window takes the zip make-project.py
# writes; CSX takes the plain project chimera-run --new-project writes
# from a movie text file (tests/movie-txt.py).
#
# Usage: tests/run-frontend.sh --chimera-root <chimera checkout> [--frames N] [--keep]
#   --keep   leave the work folder (logs, configurations, projects) and say where it is
# Needs: Chimera built with its window, and the package installed in that
# checkout (waterbox/build-package.sh -r <chimera>).
set -u

here="$(cd "$(dirname "$0")" && pwd)"
root="$(cd "$here/.." && pwd)"
wb="$root/waterbox"
frames=300
chimera_root=""
keep=""
while [ $# -gt 0 ]; do
	case "$1" in
		--keep) keep=1 ;;
		--chimera-root) chimera_root="$2"; shift ;;
		--frames) frames="$2"; shift ;;
		-*) echo "unknown option: $1" >&2; exit 2 ;;
		*) break ;;
	esac
	shift
done
[ -n "$chimera_root" ] && [ -d "$chimera_root" ] || { echo "say where Chimera is: --chimera-root <chimera checkout>" >&2; exit 2; }
chimera_root="$(cd "$chimera_root" && pwd)"

qt_exe="$chimera_root/build/meson-linux/source/ui/chimera"
csx_exe="$chimera_root/build/Chimera.exe"
if [ -x "$qt_exe" ]; then
	frontend=qt
elif [ -f "$csx_exe" ] && command -v mono >/dev/null; then
	frontend=csx
else
	echo "Chimera's window is not built: neither $qt_exe nor $csx_exe (with mono)" >&2
	exit 1
fi
package="$chimera_root/build/Cores/minima68.chimeraCore"
runwbx="$root/build/meson-native/run-wbx"
nativebin="$root/build/meson-native/run-native"
core="$root/build/meson-guest/core.wbx"
runner="$chimera_root/build/meson-linux/chimera-run"
[ -f "$package" ] || { echo "the package is not installed: $package (run waterbox/build-package.sh -r $chimera_root)" >&2; exit 1; }
[ -x "$runwbx" ] && [ -x "$nativebin" ] && [ -f "$core" ] || { echo "the sandbox build is not there: $runwbx, $nativebin, $core" >&2; exit 1; }
[ -x "$runner" ] || { echo "Chimera's headless runner is not built: $runner" >&2; exit 1; }

work="$(mktemp -d)"
xvfb_pid=""
cleanup() {
	[ -n "$xvfb_pid" ] && kill "$xvfb_pid" 2>/dev/null
	if [ -n "$keep" ]; then echo "work folder kept: $work"; else rm -rf "$work"; fi
}
trap cleanup EXIT

if [ "$frontend" = qt ]; then
	export LD_LIBRARY_PATH="$chimera_root/build/dll${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
	export ALSOFT_DRIVERS=null CHIMERA_CORES_DIR="$chimera_root/build/Cores" CHIMERA_QT_CACHE="$work/qt-cache" CHIMERA_QT_RECOVERY="$work/qt-recovery" \
		CHIMERA_QT_HASHES="$work/qt-file-hashes.txt" CHIMERA_QT_CHIMERA_SETTINGS="$work/no-chimera-config.ini"
	base_cfg="$work/settings.base.json"
	python3 "$here/settings-config.py" "$base_cfg" '{}'
else
	export LD_LIBRARY_PATH="$chimera_root/build/dll:$chimera_root/build:/usr/lib/x86_64-linux-gnu${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
	export MONO_CRASH_NOFILE=1 MONO_WINFORMS_XIM_STYLE=disabled ALSOFT_DRIVERS=null
	export XDG_DATA_HOME="$work/data-home"
	if [ -n "${DISPLAY:-}" ] && command -v xdpyinfo >/dev/null && ! timeout 5 xdpyinfo >/dev/null 2>&1; then
		echo "DISPLAY=$DISPLAY does not answer; starting an Xvfb instead" >&2
		unset DISPLAY
	fi
	if [ -z "${DISPLAY:-}" ]; then
		command -v Xvfb >/dev/null || { echo "Xvfb not found (apt install xvfb)" >&2; exit 1; }
		for n in 90 91 92 93 94; do
			if [ ! -e "/tmp/.X11-unix/X$n" ]; then
				Xvfb ":$n" -screen 0 640x480x24 -nolisten tcp & xvfb_pid=$!
				export DISPLAY=":$n"; break
			fi
		done
		sleep 1
	fi
	base_cfg="$work/config.ini"
fi

ok=0
failed=0
skipped=0
report() {
	printf '%-16s %-5s %s\n' "$1" "$2" "$3"
	case "$2" in PASS) ok=$((ok + 1)) ;; SKIP) skipped=$((skipped + 1)) ;; *) failed=$((failed + 1)) ;; esac
}

launch_window() {
	local cfg="$1" proj="$2" lua="$3" job="$4" logf="$5"
	local pargs=()
	[ -n "$proj" ] && pargs+=("--project=$proj")
	if [ "$frontend" = qt ]; then
		( cd "$chimera_root" && MINIHAWK_JOB="$job" timeout 900 "$qt_exe" --headless \
			"--config=$cfg" "${pargs[@]}" "--lua=$lua" ) >> "$logf" 2>&1
	else
		( cd "$chimera_root" && MINIHAWK_JOB="$job" timeout 900 mono "$csx_exe" --headless \
			"--config=$cfg" "${pargs[@]}" "--lua=$lua" ) >> "$logf" 2>&1
	fi
}

if [ "$frontend" = csx ]; then
	launch_window "$base_cfg" "" "$here/frontend-exit.lua" "$work/job.bootstrap.txt" "$work/bootstrap.log"
	[ -f "$base_cfg" ] || { echo "CSX did not write a base config (see $work/bootstrap.log)" >&2; exit 1; }
fi

# make_project <tag> <frames> <game> [<setting>=<value> | press=...]...
make_project() {
	local tag="$1" nframes="$2" gamefile="$3"; shift 3
	local dir="$work/$tag"
	mkdir -p "$dir"
	cp "$gamefile" "$dir/"
	if [ "$frontend" = qt ]; then
		python3 "$here/make-project.py" "$package" "$dir/$tag.chimeraProject" "$nframes" "panel=$work/panel.out" "$@" \
			-- "game=$dir/$(basename "$gamefile")" > "$work/$tag.log" 2>&1
	else
		local settings_args=() presses=() settings_json movie="$dir/$tag.movie.txt" o
		for o in "$@"; do
			case "$o" in
				press=*) presses+=("$o") ;;
				*=*) settings_args+=("$o") ;;
			esac
		done
		settings_json="$(python3 -c 'import json, sys
d = {}
for a in sys.argv[1:]:
    k, v = a.split("=", 1)
    try:
        d[k] = json.loads(v)
    except Exception:
        d[k] = v
print(json.dumps(d))' "${settings_args[@]}")"
		python3 "$here/movie-txt.py" "$work/panel.out" "$nframes" "$movie" "${presses[@]}" > "$work/$tag.log" 2>&1 || return 1
		"$runner" --new-project "$dir/$tag.chimeraProject" "$package" "$dir/$(basename "$gamefile")" "$movie" \
			--settings "$settings_json" >> "$work/$tag.log" 2>&1
	fi
}
run_frontend() {
	local tag="$1" cfg="$2" nframes="$3" domain="$4" job="$work/job.$1.txt"
	{
		echo "frames=$nframes"
		echo "out=$work/$tag.ram.bin"
		echo "meta=$work/$tag.meta.txt"
		echo "shot="
		echo "domain=$domain"
	} > "$job"
	if [ "$frontend" = csx ] && [ "$cfg" != "$work/config.$tag.ini" ]; then
		cp "$cfg" "$work/config.$tag.ini"; cfg="$work/config.$tag.ini"
	fi
	launch_window "$cfg" "$work/$tag/$tag.chimeraProject" "$here/frontend-ram.lua" "$job" "$work/$tag.log"
	[ -f "$work/$tag.meta.txt" ] && grep -q "^status=OK" "$work/$tag.meta.txt"
}
value() { sed -n "s/^$2=//p" "$work/$1.meta.txt" 2>/dev/null; }
r() { python3 "$here/results.py" "$1" "$2" 2> /dev/null; }

# ---- the test program: needs no file of anyone's
mkdir -p "$work/progs" "$work/probe"
python3 "$here/make-testprog.py" "$work/progs/testprog.bin"
board="$work/probe"; cp "$work/progs/testprog.bin" "$board/testprog.bin"
printf '{"game":["testprog.bin"]}' > "$board/slots"; printf '{}' > "$board/settings"
"$runwbx" "$core" "$work/probe" --frames 1 --list-panel > "$work/panel.out" 2> /dev/null

make_project tt $((frames + 100)) "$work/progs/testprog.bin" "press=Fire:99:$frames" "press=Down:149:$frames"
"$runner" --project "$work/tt/tt.chimeraProject" "$package" --files "$work/tt" --frames "$frames" \
	--dump "RAM=$work/engine.ram.bin" > "$work/engine.log" 2>&1
seen="$(r "$work/engine.ram.bin" padSeen)"
if ! run_frontend tt "$base_cfg" "$frames" "RAM"; then
	report "window:program" FAIL "Chimera did not finish the run: $(value tt detail) $(tail -2 "$work/tt.log" | tr '\n' ' ' | cut -c1-200)"
elif [ "$(value tt frames)" != "$frames" ] || [ "$(value tt width)" != 128 ] || [ "$(value tt height)" != 208 ]; then
	report "window:program" FAIL "frames $(value tt frames) of $frames, picture $(value tt width)x$(value tt height) and not 128x208"
elif [ -s "$work/engine.ram.bin" ] && cmp -s "$work/engine.ram.bin" "$work/tt.ram.bin" && [ "$seen" = 24 ]; then
	report "window:program" PASS "the test program ran $frames frames in Chimera's window ($frontend), 128x208, with Fire held from frame 100 and Down from 150 (the program saw $seen: Fire and Down); its RAM ($(wc -c < "$work/tt.ram.bin") bytes) is what the headless runner leaves"
else
	report "window:program" FAIL "the memory differs from the headless runner's (or one of the two is missing), or Fire and Down did not reach the program ($seen)"
fi

# ---- the trace in the window: Lua's trace library, where there is one
# (CSX 1.8.1+). The log must be the harness runner's trace of the same
# frames word for word. A frontend whose Lua has no trace library
# answers SKIPTRACE from the script instead.
tframes=10
make_project trt "$tframes" "$work/progs/testprog.bin"
"$nativebin" "$work/probe" --frames "$tframes" --trace-out "$work/trc-harness.txt" > "$work/trc-harness.log" 2>&1
sed 's/\t/  /g' "$work/trc-harness.txt" > "$work/trc-harness.flat.txt"
printf 'frames=%s\nlog=%s\nmeta=%s\n' "$tframes" "$work/trc.log" "$work/trc.meta.txt" > "$work/job.trace.txt"
trc_cfg="$base_cfg"
if [ "$frontend" = csx ]; then cp "$base_cfg" "$work/config.trc.ini"; trc_cfg="$work/config.trc.ini"; fi
launch_window "$trc_cfg" "$work/trt/trt.chimeraProject" "$here/frontend-trace.lua" "$work/job.trace.txt" "$work/trc.log.run"
trc_status="$(sed -n 's/^status=//p' "$work/trc.meta.txt" 2>/dev/null)"
if [ "$trc_status" = SKIPTRACE ]; then
	report "window:trace" SKIP "this frontend's Lua has no trace library (CSX 1.8.1+ has one); the trace is covered by the gate's trace legs"
elif [ "$trc_status" = OK ] && [ "$(sed -n 's/^open=//p' "$work/trc.meta.txt")" = true ] \
	&& [ "$(sed -n 's/^start=//p' "$work/trc.meta.txt")" = true ] \
	&& [ "$(sed -n 's/^logging=//p' "$work/trc.meta.txt")" = true ] \
	&& [ "$(sed -n 's/^file=//p' "$work/trc.meta.txt")" = true ] \
	&& [ "$(sed -n 's/^stop=//p' "$work/trc.meta.txt")" = true ] \
	&& [ "$(sed -n 's/^stopfile=//p' "$work/trc.meta.txt")" = true ] \
	&& cmp -s "$work/trc-harness.flat.txt" "$work/trc.log"; then
	report "window:trace" PASS "Lua opened the Trace Logger ($frontend), started it, logged $tframes frames to a file and stopped: $(wc -l < "$work/trc.log") lines, word for word the harness runner's trace of the same frames"
else
	report "window:trace" FAIL "the trace run did not finish cleanly: $(sed -n 's/^detail=//p' "$work/trc.meta.txt" 2>/dev/null) $(tail -2 "$work/trc.log.run" 2>/dev/null | tr '\n' ' ' | cut -c1-200)"
fi

# ---- the programs of yours
found=0
for g in "$root/tests/games-local"/*.bin; do
	[ -f "$g" ] || continue
	found=1
	n="$(basename "$g")"
	tag="g$(echo "$n" | tr -c 'a-zA-Z0-9' '_')"
	# the panel for this game in the harness folder (all six buttons are
	# live on the one machine, so the test program's panel serves)
	cp "$work/panel.out" "$work/panel.$tag.out"
	panel_save="$work/panel.out"; cp "$work/panel.$tag.out" "$work/panel.out"
	make_project "$tag" $((frames + 100)) "$g" "press=Fire:99:$frames"
	cp "$panel_save" "$work/panel.out" 2> /dev/null || true
	"$runner" --project "$work/$tag/$tag.chimeraProject" "$package" --files "$work/$tag" --frames "$frames" \
		--dump "RAM=$work/$tag.engine.ram.bin" > "$work/$tag.engine.log" 2>&1
	if ! run_frontend "$tag" "$base_cfg" "$frames" "RAM"; then
		report "window:$n" FAIL "Chimera did not finish the run: $(value "$tag" detail) $(tail -2 "$work/$tag.log" | tr '\n' ' ' | cut -c1-200)"
	elif [ "$(value "$tag" frames)" = "$frames" ] && [ -s "$work/$tag.engine.ram.bin" ] && cmp -s "$work/$tag.engine.ram.bin" "$work/$tag.ram.bin"; then
		report "window:$n" PASS "$n ran $frames frames in Chimera's window ($frontend) with Fire held; its RAM is what the headless runner leaves"
	else
		report "window:$n" FAIL "frames $(value "$tag" frames) of $frames, or its RAM differs from the headless runner's"
	fi
done
[ "$found" = 1 ] || report "window:game" SKIP "no .bin program in tests/games-local"

echo
echo "$ok passed, $failed failed, $skipped skipped"
[ "$failed" -eq 0 ]
