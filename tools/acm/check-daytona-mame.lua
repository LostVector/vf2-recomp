local machine = manager.machine
local screen = machine.screens[":screen"]
local ports = machine.ioport.ports
local coin = ports[":IN0"].fields["Coin 1"]
local start = ports[":IN0"].fields["1 Player Start"]
local gas = ports[":ACCEL"].fields["P1 Pedal 1"]
local brake = ports[":BRAKE"].fields["P1 Pedal 2"]
local wheel = ports[":STEER"].fields["Paddle"]
local neutral = ports[":GEARS"].fields["GEAR N"]
local out = os.getenv("DAYTONA_CAPTURE_DIR") or "/replay/snap"
local origin = screen:frame_number()
local function within(tick, first, length)
    return tick >= first and tick < first + length
end
emu.register_frame_done(function()
    local tick = screen:frame_number() - origin
    coin:set_value(within(tick, 350, 8) and 1 or 0)
    start:set_value(within(tick, 380, 8) and 1 or 0)
    local throttle = within(tick, 420, 12) or within(tick, 510, 12) or tick >= 690
    gas:set_value(throttle and 224 or 0)
    brake:set_value(32)
    neutral:set_value(1)
    local left = within(tick, 1580, 24) or within(tick, 1810, 30)
    wheel:set_value(left and 0 or 128)
    if tick % 30 == 0 or (tick >= 1100 and tick <= 1790) then
        local name = string.format("%s/frame.%06d.png", out, tick)
        local err = screen:snapshot(name)
        if err then print("SNAPSHOT ERROR", tick, err) end
        if tick % 30 == 0 then
            print("FRAME", tick, ports[":IN0"]:read(), ports[":ACCEL"]:read())
        end
    end
end, "frame")
