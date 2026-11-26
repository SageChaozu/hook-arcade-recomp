-- MAME autoboot script: save the screen at chosen frames, then exit.
--   mame hook -autoboot_script tools/mame/snap_frames.lua -nothrottle -sound none
-- Frames from HOOK_SNAP_FRAMES (comma separated), files to HOOK_SNAP_DIR.
local frames = {}
for f in string.gmatch(os.getenv("HOOK_SNAP_FRAMES") or "600", "%d+") do frames[tonumber(f)] = true end
local dir = os.getenv("HOOK_SNAP_DIR") or "."
local last = 0
for f, _ in pairs(frames) do if f > last then last = f end end
local screen = manager.machine.screens[":screen"]
emu.register_frame_done(function()
	local n = screen:frame_number()
	if frames[n] then screen:snapshot(dir .. "/mame_" .. n .. ".png") end
	if n >= last then manager.machine:exit() end
end)
