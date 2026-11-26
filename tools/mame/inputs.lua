-- MAME autoboot script: play an input script (tools/make_inputs.py) and save
-- the screen at chosen frames.
--   HOOK_INPUTS=file HOOK_SNAP_FRAMES=a,b HOOK_SNAP_DIR=dir [HOOK_INPUT_DELAY=n]
--   mame hook -autoboot_script tools/mame/inputs.lua -nothrottle -sound none
local script = {}
for line in io.lines(os.getenv("HOOK_INPUTS")) do
	local f, a, b, c = string.match(line, "^(%d+) (%x+) (%x+) (%x+)")
	if f then script[#script + 1] = { tonumber(f), tonumber(a, 16), tonumber(b, 16), tonumber(c, 16) } end
end
local delay = tonumber(os.getenv("HOOK_INPUT_DELAY") or "0")
local frames, last = {}, 0
for f in string.gmatch(os.getenv("HOOK_SNAP_FRAMES") or "", "%d+") do
	frames[tonumber(f)] = true
	if tonumber(f) > last then last = tonumber(f) end
end
local dir = os.getenv("HOOK_SNAP_DIR") or "."
local ports = manager.machine.ioport.ports
local function apply(portname, raw, mask)
	local port = ports[portname]
	for name, field in pairs(port.fields) do
		local m = field.mask
		if (m & mask) ~= 0 and field.type_class ~= "dipswitch" and field.type_class ~= "config" and (m & (m - 1)) == 0 then
			field:set_value(((raw & m) == 0) and 1 or 0)
		end
	end
end
local pos = 1
local screen = manager.machine.screens[":screen"]
emu.register_frame_done(function()
	local n = screen:frame_number()
	-- the port's frame k is MAME's frame k - 1; inputs for the next frame
	while pos <= #script and script[pos][1] <= n + 1 + delay do
		apply(":P1_P2", script[pos][2], 0xffff)
		apply(":COINS_DSW3", script[pos][3], 0x003f)
		apply(":P3_P4", script[pos][4], 0xffff)
		pos = pos + 1
	end
	if frames[n] then screen:snapshot(dir .. "/mame_" .. n .. ".png") end
	if last > 0 and n >= last then manager.machine:exit() end
end)
