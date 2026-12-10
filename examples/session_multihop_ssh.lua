-- Multi-Hop SSH in an Existing Active Session (Host -> VM1 -> VM2 -> VM3 -> Root)
-- Usage: autoterm session run --name <session_name> examples/session_multihop_ssh.lua
local autoterm = require("autoterm")

-- ─── Configuration ──────────────────────────────────────────────────────────
local config = {
    user = (autoterm.vars and autoterm.vars.user) or "bodhi",
    pass = (autoterm.vars and autoterm.vars.ssh_password) or "bodhi",
    hops = {"192.168.1.12", "192.168.1.13", "192.168.1.14"},
    prompt = ":~$",
    root_prompt = "#"
}

-- Active session automatically injected by 'autoterm session run'
local s = session or (autoterm and autoterm.session)
if not s then
    error("No active session bound. Run with: autoterm session run --name <name> examples/session_multihop_ssh.lua")
end

-- ─── Helper Functions ───────────────────────────────────────────────────────
local function ssh_hop(s, host, user, password, prompt)
    autoterm.log("Connecting to " .. host .. " as " .. user .. "...")
    s:sendline(string.format("ssh -o StrictHostKeyChecking=accept-new %s@%s", user, host))

    local _, idx = s:expect({ "Are you sure", "[pP]assword:", prompt }, 15000)
    if idx == 1 then
        autoterm.log("Accepting host key fingerprint...")
        s:sendline("yes")
        s:expect("[pP]assword:", 15000)
        s:sendline(password)
        s:expect(prompt, 15000)
    elseif idx == 2 then
        autoterm.log("Providing SSH password...")
        s:sendline(password)
        s:expect(prompt, 15000)
    end
    autoterm.log("Successfully connected to " .. host)
end

local function sudo_elevate(s, password, root_prompt)
    autoterm.log("Elevating to root on target node...")
    s:sendline("sudo su -")

    local _, idx = s:expect({ "[pP]assword for", root_prompt }, 10000)
    if idx == 1 then
        s:sendline(password)
        s:expect(root_prompt, 10000)
    end
    autoterm.log("Obtained root privileges (#)")
end

-- ─── Main Workflow ──────────────────────────────────────────────────────────

-- 1. Traverse all SSH hops sequentially
for i, host in ipairs(config.hops) do
    autoterm.log(string.format("=== Hop %d/%d: %s ===", i, #config.hops, host))
    ssh_hop(s, host, config.user, config.pass, config.prompt)
end

-- 2. Elevate to root on final target node (VM3)
sudo_elevate(s, config.pass, config.root_prompt)

-- 3. Live interactive passthrough (Ctrl+] to detach)
s:interact({ escape = "^]" })

autoterm.log("=== Multi-hop navigation complete! Session is at root prompt on VM3. ===")
