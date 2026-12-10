-- Multi-Window Multi-Hop SSH Orchestration inside a Single Scenario Session
-- Usage:
--   autoterm new-session -s ssh-lab -n vm1
--   autoterm session run -t ssh-lab examples/session_multiwindow_ssh.lua --timeout 60
local autoterm = require("autoterm")

local config = {
    user = (autoterm.vars and autoterm.vars.user) or "bodhi",
    pass = (autoterm.vars and autoterm.vars.ssh_password) or "bodhi",
    sudo_pass = (autoterm.vars and autoterm.vars.sudo_password) or "bodhi",
    hop1 = "192.168.1.12",
    hop2 = "192.168.1.13",
    hop3 = "192.168.1.14",
    prompt = ":~$",
    root_prompt = ":~#"
}

local function ssh_hop(win, host, user, password, prompt)
    autoterm.log(string.format("[%s] Connecting to %s@%s...", win:window_name(), user, host))
    win:sendline(string.format("ssh -o StrictHostKeyChecking=accept-new %s@%s", user, host))

    local _, idx = win:expect({ "Are you sure", "assword:", prompt }, 20000)
    if idx == 1 then
        autoterm.log(string.format("[%s] Accepting host key for %s...", win:window_name(), host))
        win:sendline("yes")
        local _, idx2 = win:expect({ "assword:", prompt }, 20000)
        if idx2 == 1 then
            win:sendline(password)
            win:expect(prompt, 20000)
        end
    elseif idx == 2 then
        win:sendline(password)
        win:expect(prompt, 20000)
    end
    win:wait_quiescence(150, 5000)
    autoterm.log(string.format("[%s] Reached %s", win:window_name(), host))
end

local function sudo_elevate(win, password, root_prompt)
    autoterm.log(string.format("[%s] Elevating to root via sudo su -...", win:window_name()))
    win:sendline("sudo su -")
    local _, idx = win:expect({ "assword", root_prompt }, 15000)
    if idx == 1 then
        win:sendline(password)
        win:expect(root_prompt, 15000)
    end
    win:wait_quiescence(150, 5000)
    autoterm.log(string.format("[%s] Root prompt ready (%s)", win:window_name(), root_prompt))
end

-- 1. Window 'vm1' (initial bound window): 1-hop to VM1
local vm1 = session or autoterm.window()
vm1:wait_quiescence(200, 5000)
ssh_hop(vm1, config.hop1, config.user, config.pass, config.prompt)

-- 2. Window 'vm2': 2-hop chain VM1 -> VM2
local vm2 = autoterm.new_window({ name = "vm2", detached = true })
vm2:wait_quiescence(200, 5000)
ssh_hop(vm2, config.hop1, config.user, config.pass, config.prompt)
ssh_hop(vm2, config.hop2, config.user, config.pass, config.prompt)

-- 3. Window 'vm3': 3-hop chain VM1 -> VM2 -> VM3 + root elevation
local vm3 = autoterm.new_window({ name = "vm3", detached = true })
vm3:wait_quiescence(200, 5000)
ssh_hop(vm3, config.hop1, config.user, config.pass, config.prompt)
ssh_hop(vm3, config.hop2, config.user, config.pass, config.prompt)
ssh_hop(vm3, config.hop3, config.user, config.pass, config.prompt)
sudo_elevate(vm3, config.sudo_pass, config.root_prompt)

autoterm.log("All 3 SSH-hopped windows established and held active!")
