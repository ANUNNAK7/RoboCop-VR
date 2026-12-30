-- Stateless pose math. Angles in degrees, time in seconds, UE world axes in cm.
local Pose = {}
local abs, min, max, sqrt = math.abs, math.min, math.max, math.sqrt

local function finite(n)
    return type(n) == "number" and n > -math.huge and n < math.huge
end

local function vector(v)
    return type(v) == "table" and finite(v.x) and finite(v.y) and finite(v.z)
end

local function wrap(yaw)
    local angle = yaw % 360.0
    return angle >= 180 and angle - 360 or angle
end

-- view is the absolute post-turn HMD yaw. Apply stick/snap turns immediately,
-- then close only the gap outside the free head turn, never moving the HMD.
function Pose.follow_body_yaw(body, view, base_delta, dt, free_yaw, speed)
    if free_yaw == nil then free_yaw = 55 end
    if speed == nil then speed = 120 end
    if not (finite(body) and finite(view) and finite(base_delta) and finite(dt)
            and finite(free_yaw) and free_yaw >= 0 and free_yaw <= 180
            and finite(speed) and speed >= 0) then
        return nil, "invalid yaw input"
    end
    local start = wrap(body) + wrap(base_delta)
    local delta = wrap(wrap(view) - start)
    local max_step = speed * min(0.1, max(0, dt)) -- bound the first frame after pause
    if delta > free_yaw then
        return wrap(start + min(delta - free_yaw, max_step))
    elseif delta < -free_yaw then
        return wrap(start - min(-free_yaw - delta, max_step))
    end
    return wrap(start)
end

local function unit(x, y, z)
    local length = sqrt(x*x + y*y + z*z)
    if length > 0 and finite(length) then
        return {x = x/length, y = y/length, z = z/length}
    end
end

-- Reject poles nearly parallel to the reach axis. At those angles controller
-- jitter can flip the apparent bend by 180 degrees in a single frame.
local function project(direction, axis)
    if not vector(direction) then return nil end
    local x, y, z = direction.x, direction.y, direction.z
    local dot = x*axis.x + y*axis.y + z*axis.z
    local u, v, w = x - dot*axis.x, y - dot*axis.y, z - dot*axis.z
    if u*u + v*v + w*w <= 0.0004 * (x*x + y*y + z*z) then return nil end
    return unit(u, v, w)
end

local down, lateral = {x=0, y=0, z=-1}, {x=0, y=1, z=0}

-- pole is a preferred direction, not a world point. Pass the previous result
-- for this arm only. Discard history after tracking loss or a pawn change.
function Pose.arm_ik(shoulder, target, pole, upper, lower, previous, bend_step)
    if not (vector(shoulder) and vector(target) and (pole == nil or vector(pole))
            and finite(upper) and upper > 0 and finite(lower) and lower > 0) then
        return nil, "invalid arm input"
    end
    if type(previous) ~= "table" then previous = nil end
    local x, y, z = target.x - shoulder.x, target.y - shoulder.y, target.z - shoulder.z
    local distance = sqrt(x*x + y*y + z*z)
    local near, far = abs(upper - lower), upper + lower
    if not (finite(distance) and finite(far*far)) then return nil, "arm out of range" end
    local reach = max(near, min(distance, far))
    local axis
    if distance > 0 then
        axis = {x=x/distance, y=y/distance, z=z/distance}
    else
        local last = previous and previous.axis
        axis = vector(last) and unit(last.x, last.y, last.z) or {x=1, y=0, z=0}
    end
    local prior = project(previous and previous.bend, axis)
    local bend = project(pole, axis) or prior
        or project(down, axis) or project(lateral, axis)
    -- Crossing the pole reverses its projection. Limit only the elbow's
    -- swivel, leaving the instantaneous wrist position untouched.
    if prior and finite(bend_step) and bend_step>=0 and bend~=prior then
        local x=axis.y*prior.z-axis.z*prior.y
        local y=axis.z*prior.x-axis.x*prior.z
        local z=axis.x*prior.y-axis.y*prior.x
        local dot=prior.x*bend.x+prior.y*bend.y+prior.z*bend.z
        local s=x*bend.x+y*bend.y+z*bend.z
        local angle=math.atan(s,dot)
        if dot<0 and abs(s)<1e-7 then angle=pole and pole.y<0 and -math.pi or math.pi end
        if abs(angle)>bend_step then
            local step=angle<0 and -bend_step or bend_step
            local ca,sa=math.cos(step),math.sin(step)
            bend={x=prior.x*ca+x*sa,y=prior.y*ca+y*sa,z=prior.z*ca+z*sa}
        end
    end

    -- Intersect the two rigid-link spheres. Exact folds and full extension
    -- are valid poses, including the coincident equal-length case.
    local along
    if reach == 0 then
        along = 0
    elseif reach == far then
        along = upper
    elseif reach == near then
        along = upper >= lower and upper or -upper
    else
        along = 0.5 * (reach + (upper - lower) * far / reach)
    end
    local height = sqrt(max(0, (upper - along) * (upper + along)))
    local elbow = {
        x = shoulder.x + axis.x*along + bend.x*height,
        y = shoulder.y + axis.y*along + bend.y*height,
        z = shoulder.z + axis.z*along + bend.z*height
    }
    local wrist = {
        x = shoulder.x + axis.x*reach,
        y = shoulder.y + axis.y*reach,
        z = shoulder.z + axis.z*reach
    }
    return {
        elbow = elbow, wrist = wrist, axis = axis, bend = bend,
        error = abs(distance - reach), clamped = distance ~= reach
    }
end

return Pose
