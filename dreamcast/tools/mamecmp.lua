-- The arcade's side of mamecmp.py: after each frame, the same record as game-be -c, but with the memories whole.
-- The buttons come from the same script, by the game's own counter, so that both games read them in the same tick.
local cpu = manager.machine.devices[":maincpu"].spaces["program"]
local out = io.open(os.getenv("CMP_OUT"), "wb")
local ticks = tonumber(os.getenv("CMP_TICKS"))
local fields = {}
for tag, port in pairs({ i = ":INPUTS", e = ":EXTRA" }) do
    for name, f in pairs(manager.machine.ioport.ports[port].fields) do
        fields[#fields + 1] = { tag = tag, mask = f.mask, f = f }
    end
end
local script, at = {}, 1
if os.getenv("CMP_IN") then
    for l in io.lines(os.getenv("CMP_IN")) do
        local n, p1, p2, sys, k = l:match("(%d+) (%x+) (%x+) (%x+) (%x+)")
        if n then
            p1, p2, sys, k = tonumber(p1, 16), tonumber(p2, 16), tonumber(sys, 16), tonumber(k, 16)
            script[#script + 1] = { t = tonumber(n), i = p1 | p2 << 8 | sys << 16, e = k << 16 }
        end
    end
end
-- CMP_FORCE="fight ending": see force() in host.c
local fight, ending = (os.getenv("CMP_FORCE") or ""):match("(%d+) (%d+)")
local off = false
local function force()
    local g0, g1, g2 = cpu:read_u16(0x02015436), cpu:read_u16(0x02015438), cpu:read_u16(0x0201543A)
    if g0 == 1 and g1 == 2 and cpu:read_u8(0x02011389) ~= 0 then
        cpu:write_u16(0x02015506, tonumber(fight))
        if cpu:read_i16(0x020691A2) > 1 then cpu:write_u16(0x020691A2, 1) end
        if cpu:read_i16(0x02068D0A) >= 0 then cpu:write_u16(0x02068D0A, 160) end
    end
    if g0 == 1 and g1 == 8 and g2 < 2 then cpu:write_u8(0x02016B81, tonumber(ending)) end
    if g0 == 1 and g1 == 8 and not off then
        for _, f in ipairs(fields) do f.f:set_value(0) end
    end
    off = g0 == 1 and g1 == 8
end
local light = os.getenv("CMP_LIGHT")        -- without the video memories: much faster
local nothing = light and string.rep("\0", 0xD0000)
local n, last = 0, 0
local function frame()
    local t = cpu:read_u32(0x02007F00)
    n = n + 1
    if t == 0 or t > 0x100000 then return end
    if os.getenv("CMP_STEREO") then cpu:write_u8(0x02000008, 0) cpu:write_u8(0x02079C5B, 1) end     -- EXTERNAL, which the port starts with
    while script[at] and script[at].t < t do
        for _, f in ipairs(off and {} or fields) do
            f.f:set_value((script[at][f.tag] & f.mask) ~= 0 and 1 or 0)
        end
        at = at + 1
    end
    if t ~= last then
        last = t
        out:write(string.pack(">I4I4I4I4", n, t, cpu:read_u32(0x02007F0C), cpu:read_u32(0x02007EEC)), cpu:read_range(0x02015436, 0x0201543D, 8), cpu:read_range(0x020155E8, 0x020155EB, 8),
            cpu:read_range(0x02016AE0, 0x02016AE3, 8), cpu:read_range(0x02068C6C, 0x02068C6C + 2351, 8), cpu:read_range(0x040E0000, 0x040E01FF, 8),
            nothing or cpu:read_range(0x04000000, 0x0407FFFF, 8) .. cpu:read_range(0x04080000, 0x040BFFFF, 8) .. cpu:read_range(0x05040000, 0x0504FFFF, 8))
    end
    local every = tonumber(os.getenv("CMP_SNAP") or 0)      -- the three ticks after each multiple of it
    if every > 0 and t >= 600 and t % every < 3 then
        manager.machine.screens[":screen"]:snapshot(string.format("%05d.png", t))
    end
    if (" " .. (os.getenv("CMP_DUMP") or "") .. " "):find(" " .. t .. " ", 1, true) then
        for name, r in pairs({ spr = { 0x04000000, 0x0407FFFF }, col = { 0x04080000, 0x040BFFFF }, ss = { 0x05040000, 0x0504FFFF } }) do
            local d = io.open(string.format("%s-%05d.%s", os.getenv("CMP_OUT"), t, name), "wb")
            d:write(cpu:read_range(r[1], r[2], 8))
            d:close()
        end
    end
    if fight and t ~= 0 then force() end
    if t >= ticks then out:close() manager.machine:exit() end
end
cmp_sub = emu.add_machine_frame_notifier(frame)
