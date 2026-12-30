-- Developer diagnostic only. One request per script load, no retained UObjects.
local prefix = "RCVR_CAMERA_V1 status="
local consumed = false

local function valid(object)
    return object ~= nil and object:IsValid() == true
end

-- Limit output to plain class identifiers. No object paths, ids or addresses.
local function class_name(object)
    if not valid(object) then return "na" end
    local class = object:GetClass()
    if not valid(class) then return "na" end
    local name = class:GetFName():ToString()
    if type(name) == "string" and #name <= 96 and name:match("^[A-Za-z0-9_]+$") then
        return name
    end
    return "na"
end

local function optional_classes(pc)
    local pawn = pc.Pawn
    local name = class_name(pawn)
    if name ~= "CH_FPPCharacter_C" and name ~= "CH_FPPCharacter_DLC_C" then
        return name, "na"
    end
    local ok, weapon = pcall(function() return class_name(pawn.Weapon) end)
    if ok and weapon:match("^WP_[A-Za-z0-9_]+_C$") then return name, weapon end
    return name, "na"
end

local function finite(n)
    return type(n) == "number" and n >= -1e12 and n <= 1e12
end

local function sample()
    local ok, helpers = pcall(require, "UEHelpers")
    if not ok or type(helpers) ~= "table" or type(helpers.GetPlayerController) ~= "function" then
        return "helpers_unavailable"
    end
    local found, pc = pcall(helpers.GetPlayerController)
    if not found or not valid(pc) then return "controller_unavailable" end
    -- UEHelpers may return the first player controller, including a remote one.
    local checked, is_local = pcall(function() return pc:IsLocalPlayerController() end)
    if not checked or is_local ~= true then return "local_unconfirmed" end

    local got, camera = pcall(function() return pc.PlayerCameraManager end)
    if not got or not valid(camera) then return "camera_unavailable" end

    -- Copy numbers before any subsequent UFunction can reuse return storage.
    local position_ok, x, y, z = pcall(function()
        local p = camera:GetCameraLocation()
        return p.X, p.Y, p.Z
    end)
    if not position_ok or not (finite(x) and finite(y) and finite(z)) then
        return "location_invalid"
    end
    local rotation_ok, pitch, yaw, roll = pcall(function()
        local r = camera:GetCameraRotation()
        return r.Pitch, r.Yaw, r.Roll
    end)
    if not rotation_ok or not (finite(pitch) and finite(yaw) and finite(roll)) then
        return "rotation_invalid"
    end
    local fov_ok, fov = pcall(function() return camera:GetFOVAngle() end)
    if not fov_ok or not finite(fov) or fov < 0.000001 or fov > 179.999999 then
        return "fov_invalid"
    end

    local available, pawn, weapon = pcall(optional_classes, pc)
    if not available then pawn, weapon = "na", "na" end
    local line = string.format("ok units=cm angles=deg x=%.6f y=%.6f z=%.6f " ..
        "pitch=%.6f yaw=%.6f roll=%.6f fov=%.6f pawn=%s weapon=%s",
        x, y, z, pitch, yaw, roll, fov, pawn, weapon)
    return (line:gsub(",", "."))
end

local function once()
    if consumed then return end
    consumed = true
    local ok, result = pcall(sample)
    print(prefix .. (ok and result or "sample_failed") .. "\n")
end

local queued = pcall(ExecuteInGameThread, once)
if not queued and not consumed then
    consumed = true
    print(prefix .. "game_thread_unavailable\n")
end
