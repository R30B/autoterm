-- Multi-Hop SSH Automation with Live Human Passthrough
local autoterm = require("autoterm")

-- ─── Configuration ──────────────────────────────────────────────────────────

local config = {
    user = (autoterm.vars and autoterm.vars.user) or "bodhi",
    pass = (autoterm.vars and autoterm.vars.ssh_password) or "bodhi",
    hops = {"192.168.1.5", "192.168.1.10", "192.168.1.12"},
    prompt = ":~$",
    root_prompt = "#"
}

-- ─── Reusable Helper Functions ──────────────────────────────────────────────

--- Hop from current machine to next node via SSH (spawns initial or hops through active shell)
local function ssh_hop(session, host, user, password, prompt)
    prompt = prompt or ":~$"
    autoterm.log("Connecting to " .. host)

    local cmd = string.format("ssh -o StrictHostKeyChecking=accept-new %s@%s", user, host)
    if not session then
        session = autoterm.spawn(cmd)
    else
        session:sendline(cmd)
    end

    local _, idx = session:expect({"Are you sure", "[pP]assword:", prompt}, 15000)
    if idx == 1 then
        session:sendline("yes")
        session:expect("[pP]assword:", 15000)
        session:sendline(password)
        session:expect(prompt, 15000)
    elseif idx == 2 then
        session:sendline(password)
        session:expect(prompt, 15000)
    end

    return session
end

--- Elevate permissions to root using sudo
local function sudo_elevate(session, password, root_prompt)
    root_prompt = root_prompt or "#"
    autoterm.log("Elevating to root...")

    session:sendline("sudo su -")
    local _, idx = session:expect({ "[pP]assword for", root_prompt }, 10000)
    if idx == 1 then
        session:sendline(password)
        session:expect(root_prompt, 10000)
    end
end

-- ─── Main Workflow ──────────────────────────────────────────────────────────

-- Detect if already executing inside an active persistent session
local session = session or (autoterm and autoterm.session)
local is_bound_session = (session ~= nil)

-- 1. Traverse all SSH hops sequentially in a clean loop
for _, host in ipairs(config.hops) do
    session = ssh_hop(session, host, config.user, config.pass, config.prompt)
end

-- 2. Elevate to root on final target node
sudo_elevate(session, config.pass, config.root_prompt)

-- 3. Live interactive passthrough: yields control to operator (Ctrl+] to detach)
session:interact({ escape = "^]" })

autoterm.log("Multi-hop session completed successfully!")
