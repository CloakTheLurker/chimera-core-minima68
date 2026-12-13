-- For the window test (run-frontend.sh): open the Trace Logger from Lua,
-- trace a fixed number of frames into a log file, then stop. The script
-- compares that file with the harness runner's trace of the same frames
-- (with the tab between the two columns written as the window writes it
-- to a file: two spaces).
--
-- Where the frontend has no scriptable Trace Logger (no trace library:
-- the Qt window's Lua has none as of 2026-12), the meta says SKIPTRACE
-- and the leg is skipped rather than failed.
--
-- Job description comes from the file named by the MINIHAWK_JOB env var:
--   frames=<how many frames to advance, tracing all of them>
--   log=<path to write the trace log>
--   meta=<path to write result metadata (text)>

local function writeAll(path, data)
	local f = assert(io.open(path, "wb"))
	f:write(data)
	f:close()
end

local meta = {}
local function finish(status, detail)
	local lines = {
		"status=" .. status,
		"detail=" .. (detail or ""),
		"open=" .. tostring(meta.open),
		"start=" .. tostring(meta.start),
		"logging=" .. tostring(meta.logging),
		"file=" .. tostring(meta.file),
		"stop=" .. tostring(meta.stop),
		"stopfile=" .. tostring(meta.stopfile),
		"frames=" .. (meta.frames or 0),
	}
	if meta.metaPath then
		writeAll(meta.metaPath, table.concat(lines, "\n") .. "\n")
	end
	client.exit()
end

local function main()
	local jobPath = os.getenv("MINIHAWK_JOB") or os.getenv("CHIMERA_JOB")
	if jobPath == nil then
		error("MINIHAWK_JOB env var not set")
	end
	local job = {}
	for line in io.lines(jobPath) do
		local k, v = line:match("^([^=]+)=(.*)$")
		if k then job[k] = v end
	end
	meta.metaPath = job.meta

	-- finish() only asks the frontend to exit; it may return and let
	-- the script run on (the Qt window's client.exit does), so every
	-- early finish returns from main too.
	if emu.getcorename() ~= "Minima68" then
		finish("ERROR", "wrong core: " .. tostring(emu.getcorename()))
		return
	end
	if trace == nil then
		finish("SKIPTRACE", "this frontend's Lua has no trace library")
		return
	end

	meta.open = trace.open()
	meta.start = meta.open and trace.start() or false
	meta.logging = trace.islogging()
	meta.file = meta.start and trace.logtofile(job.log) or false
	if not (meta.open and meta.start and meta.logging and meta.file) then
		finish("ERROR", "the Trace Logger did not start (open=" .. tostring(meta.open) ..
			" start=" .. tostring(meta.start) .. " logging=" .. tostring(meta.logging) ..
			" file=" .. tostring(meta.file) .. ")")
		return
	end

	local frames = tonumber(job.frames) or 60
	for _ = 1, frames do
		emu.frameadvance()
	end
	meta.frames = emu.framecount()

	meta.stop = trace.stop()
	meta.stopfile = trace.stopfile()
	finish("OK", "")
end

local ok, err = xpcall(main, debug.traceback)
if not ok then
	finish("ERROR", (tostring(err):gsub("%s+", " ")))
end
