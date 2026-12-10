-- Cross-Window Orchestration in an Existing Hosted Scenario Session
-- Usage:
--   autoterm new-session -s demo-lab -n server
--   autoterm session run -t demo-lab examples/session_multiwindow.lua
local autoterm = require("autoterm")

local srv = autoterm.window()
autoterm.log("Initial window: " .. srv:window_name())
srv:wait_quiescence(150, 5000)

-- Create a second window in the same scenario session without changing active focus
local cli = autoterm.new_window({ name = "client", detached = true })
cli:wait_quiescence(150, 5000)

-- Run commands independently across both terminal windows
srv:sendline("echo SERVER_READY_100")
srv:expect("SERVER_READY_100", 5000)

cli:sendline("echo CLIENT_PING_200")
cli:expect("CLIENT_PING_200", 5000)

-- Inspect windows hosted in this scenario session
local wins = autoterm.list_windows()
for i, w in ipairs(wins) do
    autoterm.log(string.format("Window[%d]: %s (pid=%d, active=%s, log=%s)",
        i, w.name, w.pid, tostring(w.active), w.log_file))
end
