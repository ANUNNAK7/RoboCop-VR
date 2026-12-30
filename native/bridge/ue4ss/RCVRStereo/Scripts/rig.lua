-- Game-thread only, UE4SS 4.x. Loading this module performs no engine work.
-- SpawnActor has no RF_Transient option. These runtime-only actors must be
-- destroyed by the owner at shutdown and before changing levels.
local M = {}
local RGBA8, FINAL_COLOR_LDR = 2, 2 -- UE 5.2 ETextureRenderTargetFormat, ESceneCaptureSource
local active = {}
local cachedPC
local shadowPending,restoreShadows

local function valid(obj)
    return obj ~= nil and obj:IsValid() == true
end

local function finite(n)
    return type(n) == "number" and n >= -1e12 and n <= 1e12
end

local function pose(p)
    return type(p) == "table" and finite(p.x) and finite(p.y) and finite(p.z)
        and finite(p.pitch) and finite(p.yaw) and finite(p.roll)
        and finite(p.fov) and p.fov > 0 and p.fov < 180
end

local function location(p) return {X=p.x, Y=p.y, Z=p.z} end
-- UE4SS serializes FRotator using reflected FName spelling. UE 5.4 in
-- Unfinished Business returns "pitch", while the RC build uses "Pitch".
-- SpawnActor consumes the native spelling. K2 reads the reflected one.
local function rotation(p)
    return {Pitch=p.pitch, pitch=p.pitch, Yaw=p.yaw, Roll=p.roll}
end

local function sample()
    -- UEHelpers enumerates controllers. Reuse a live local PC between reads.
    local pc = cachedPC
    if not valid(pc) then pc = require("UEHelpers").GetPlayerController() end
    if not valid(pc) then return nil, "controller_unavailable" end
    if pc:IsLocalPlayerController() ~= true then return nil, "local_unconfirmed" end
    local world, pawn, camera = pc:GetWorld(), pc.Pawn, pc.PlayerCameraManager
    if not valid(world) then return nil, "world_unavailable" end
    if not valid(pawn) then return nil, "pawn_unavailable" end
    if not valid(camera) then return nil, "camera_unavailable" end
    -- These are identities only, never pointers to dereference. The scene
    -- owner checks them before reusing its labels across engine ticks.
    local s = {pc=pc, world=world, pawn=pawn, camera=camera,
        worldId=world.GetAddress and world:GetAddress(),
        pawnId=pawn.GetAddress and pawn:GetAddress()}
    local p = camera:GetCameraLocation()
    s.x, s.y, s.z = p.X, p.Y, p.Z
    local r = camera:GetCameraRotation()
    s.pitch, s.yaw, s.roll = r.Pitch or r.pitch, r.Yaw or r.yaw, r.Roll or r.roll
    s.fov = camera:GetFOVAngle()
    if not pose(s) then return nil, "camera_pose_invalid" end
    cachedPC = pc
    return s
end

function M.camera()
    local ok, s, err = pcall(sample)
    if not ok or not s then cachedPC = nil end
    if not ok then return nil, "camera_read_failed" end
    if s and shadowPending then restoreShadows(s) end
    return s, err
end

-- UE axes as matrix columns. A yaw-only offset or adding Euler angles would
-- tilt the virtual horizon and misalign the two eyes during a banked shot.
local rad,deg,cos,sin,atan=math.rad,math.deg,math.cos,math.sin,math.atan
local function axes(p,heading)
    local y,t,r=rad(p.yaw-heading),rad(p.pitch),rad(p.roll)
    local cy,sy,cp,sp,cr,sr=cos(y),sin(y),cos(t),sin(t),cos(r),sin(r)
    return cy*cp,sy*cp,sp, cy*sp*sr-sy*cr,sy*sp*sr+cy*cr,-cp*sr,
           -cy*sp*cr-sy*sr,-sy*sp*cr+cy*sr,cp*cr
end

-- Relative to one fixed origin for the sequence, not a new origin per cut.
-- Retain both actual optical axes and asymmetric projection crops. The game
-- lens's zoom would conflict with the headset FOV used in xrEndFrame.
-- Evaluate the *game* director, never the tracked eyes. While Sequencer
-- parks a camera at the floor, keep rendering the previous set-up with
-- the live head pose. Do not send a frozen texture with a newer pose ID.
local function cameraFlags(camera)
    if not camera then return false,false end
    return camera.bGameCameraCutThisFrame==true,
        camera.bEnableFading==true and (camera.FadeAmount or 0)>=.96
end
local function besideFeet(s)
    local root=s.pawn:K2_GetActorLocation()
    local h=s.pawn.CapsuleComponent:GetScaledCapsuleHalfHeight()
    if h<20 or h>210 then return false end
    return (s.x-root.X)^2+(s.y-root.Y)^2<260^2 and s.z<root.Z-h+38
end
local traceColor={R=0,G=0,B=0,A=0}
local function nearFloor(g,s)
    local lib=g.lib
    if not valid(lib) then
        lib=StaticFindObject("/Script/Engine.Default__KismetSystemLibrary")
        g.lib=lib
    end
    if not valid(lib) then return false end
    local out={}
    local top={X=s.x,Y=s.y,Z=s.z+45}
    local bottom={X=s.x,Y=s.y,Z=s.z-32}
    if not lib:LineTraceSingle(s.pawn,top,bottom,0,false,{},0,out,true,traceColor,traceColor,0) then
        return false
    end
    return out.ImpactNormal and out.ImpactNormal.Z>.55
end
local function unsafe(g,s,ns)
    -- Only query on a suspected cut, cache for 100 ms while parked.
    -- A parked camera below the floor can no longer see that floor by ray.
    local ok,feet=pcall(besideFeet,s)
    if ok and feet then return true end
    if not g.queryAt or ns>=g.queryAt or not g.query or
            (g.query.x-s.x)^2+(g.query.y-s.y)^2+(g.query.z-s.z)^2>48^2 then
        g.queryAt,g.query=ns+100000000,s
        local success,hit=pcall(nearFloor,g,s)
        g.floor=success and hit or false
    end
    return g.floor
end
local function angleDelta(a,b) return math.abs((a-b+180)%360-180) end
function M.directorFrame(g,s,ns,kind,target)
    -- The gameplay heading is yaw-only, just like stream.world. Initial
    -- pitch/roll belong to the headset, not to the mouse camera.
    if not g.good and g.game then
        local h=g.game
        g.good={x=h.x,y=h.y,z=h.z,yaw=h.yaw,pitch=0,roll=0,fov=h.fov}
        g.game=nil
    end
    local old=g.last or g.good
    local was=g.kind
    local dt=math.max(.004,math.min(.1,(ns-(g.ns or ns-14000000))*1e-9))
    local ok,cut,fade=pcall(cameraFlags,s.camera)
    if not ok then cut,fade=false,false end
    local edge=(cut and not g.native) or (target and g.target and target~=g.target)
    local swapped=was~=kind
    g.last,g.kind,g.target,g.ns,g.native=s,kind,target,ns,cut
    if not old then
        -- A session can start in a cutscene with no previous view. Avoid
        -- inventing a world origin or an eye separation for the first pair.
        g.good=s
        return s,true
    end
    local dz=old.z-s.z
    local xy=(old.x-s.x)^2+(old.y-s.y)^2
    local speed2=(xy+dz*dz)/(dt*dt)
    local turn=math.max(angleDelta(old.yaw,s.yaw),angleDelta(old.pitch,s.pitch),angleDelta(old.roll,s.roll))
    local jump=xy+dz*dz>75^2 or turn>26 or math.abs(s.fov-old.fov)>12
    local down=kind=="CINEMA" and dz>math.max(.85,dt*96) and dz*dz>xy*.16
    -- Slow drops can be under one centimetre per frame. Measure the
    -- accumulated descent independently of frame rate. Ignore head motion.
    local peak=g.peak or old
    if not g.peakNs or s.z>=peak.z or swapped or ns-g.peakNs>180000000 then
        peak,g.peakNs=old,ns
    end
    g.peak=peak
    if kind=="CINEMA" and peak.z-s.z>6 and dz>0 and
            (peak.z-s.z)^2>.16*((s.x-peak.x)^2+(s.y-peak.y)^2) then down=true end
    local racing=kind=="CINEMA" and speed2>1150^2 and xy+dz*dz>10^2
    -- A genuine first-person interaction may intentionally bend down.
    -- The actual hand/lever shot must stay in sync with its animation.
    if kind=="ACTION" and not fade then
        local reset=g.since~=nil or swapped or jump or edge
        g.good,g.since,g.still,g.dive,g.exit,g.parked=s,nil,nil,nil,nil,nil
        return s,reset
    end
    if kind==nil then
        g.exit=g.exit or ns
        if ns-g.exit>=240000000 and not fade and
                (not unsafe(g,s,ns) or ns-g.exit>=2500000000) then return s,true,"game" end
    else g.exit=nil end
    if not g.since and (swapped or jump or edge or down or racing or fade) then
        g.since,g.still,g.dive=ns,0,false
        g.cause=fade and "fade" or down and "descent" or racing and "travel" or "cut"
    end
    if not g.since then g.good=s;return s,false end
    local held=ns-g.since
    local low=unsafe(g,s,ns)
    if down or low or (g.good.z-s.z>55 and not jump and dz>0) then g.dive=true end
    local moving=jump or edge or swapped or down or racing or speed2>270^2 or math.abs(dz)>math.max(.7,dt*44)
    if g.dive and math.abs(dz)>math.max(.15,dt*19) then moving=true end
    if moving or fade or low then g.still=0 else g.still=g.still+1 end
    -- A change into another room may legitimately be lower in world Z.
    -- A descent which actually reached the floor stays held until the
    -- camera clears the floor, even if it is stationary for several seconds.
    if low then g.parked=s end
    if g.parked and (s.z>g.parked.z+42 or (s.x-g.parked.x)^2+(s.y-g.parked.y)^2>135^2) then
        g.parked=nil
    end
    local clear=not fade and not low and not g.parked
    local ready=clear and g.still>=(g.dive and 3 or 1)
    if not ready and clear and not g.dive and not racing and not jump and held>=80000000 then
        ready=true
    end
    if ready then
        g.good,g.since,g.dive,g.still=s,nil,nil,nil
        g.peak,g.peakNs=s,ns
        return s,true,"resume",held
    end
    return g.good,false,held==0 and g.cause or nil
end

function M.director(camera,packet,origin)
    local ax,ay,az,bx,by,bz,cx,cy,cz=axes(camera,0)
    local h=rad(origin.yaw)
    local co,si=cos(h),sin(h)
    local function rotate(x,y,z)
        return ax*x+bx*y+cx*z,ay*x+by*y+cy*z,az*x+bz*y+cz*z
    end
    local function eye(p)
        local dx,dy=p.x-origin.x,p.y-origin.y
        local x,y,z=rotate(dx*co+dy*si,dy*co-dx*si,p.z-origin.z)
        local a,b,c,d,e,f,g,j,k=axes(p,origin.yaw)
        local fx,fy,fz=rotate(a,b,c)
        local rx,ry,rz=rotate(d,e,f)
        local uz=az*g+bz*j+cz*k
        local planar=math.sqrt(fx*fx+fy*fy)
        local yaw,roll
        if planar>1e-10 then yaw,roll=atan(fy,fx),atan(-rz,uz)
        else yaw,roll=atan(-rx,ry),0 end
        return {x=camera.x+x,y=camera.y+y,z=camera.z+z,
            yaw=deg(yaw),pitch=deg(atan(fz,planar)),roll=deg(roll),fov=p.fov}
    end
    return eye(packet.pose[2]),eye(packet.pose[3])
end

local function resolve(path)
    local result = StaticFindObject("/Script/Engine." .. path)
    if valid(result) then return result end
end

local function same(a, b)
    if a==b then return true end
    if a.GetAddress and b.GetAddress then return a:GetAddress()==b:GetAddress() end
    return a:GetFullName() == b:GetFullName()
end

-- Rogue City can leave black strips on the first SceneCapture with
-- the VSM page cache enabled. Changes are process-wide, so each setting
-- has separate ownership and is touched only on entry or teardown.
local virtual={name="r.Shadow.Virtual.Enable",tag="enable",from=1,limit=0,label="off"}
local shadowOptions={
    virtual,
    {name="r.Shadow.Virtual.Cache",tag="cache",from=1,limit=0,label="off"},
    {name="r.Shadow.Virtual.SMRT.RayCountLocal",tag="local-rays",profile="lite",limit=4},
    {name="r.Shadow.Virtual.ResolutionLodBiasLocal",tag="local-bias",float=true,from=0,limit=-1,rcOnly=true}
}
local function shadowValue(lib,field)
    -- Never query the fractional bias through the integer accessor.
    -- A custom value such as -0.5 must not look like the default zero.
    if field.float then return lib:GetConsoleVariableFloatValue(field.name) end
    return lib:GetConsoleVariableIntValue(field.name)
end
local function setShadow(lib,world,pc,tx,value)
    lib:ExecuteConsoleCommand(world,tx.name..string.format(tx.float and " %.9g" or " %d",value),pc)
    return shadowValue(lib,tx)==value
end
local function restoreShadow(tx,shot)
    local lib=tx.lib
    if not valid(lib) then lib=resolve("Default__KismetSystemLibrary") end
    if not lib then return false end
    local current=shadowValue(lib,tx)
    if not finite(current) then return false end
    if current~=tx.applied then return true,"external" end
    local world,pc=shot.world,shot.pc
    local ok,localWorld=pcall(function()
        if not (valid(world) and valid(pc) and pc:IsLocalPlayerController()) then return false end
        local currentWorld=pc:GetWorld()
        return valid(currentWorld) and same(currentWorld,world)
    end)
    if not ok or not localWorld then
        -- GameInstance survives travel even when the pawn, player
        -- controller and world that initiated the change are gone.
        world,pc=tx.instance,nil
        if not valid(world) then return false end
    end
    return setShadow(lib,world,pc,tx,tx.old),"restored"
end
restoreShadows=function(shot)
    if not shadowPending then return true end
    shadowPending=false
    for i=#shadowOptions,1,-1 do
        local option=shadowOptions[i]
        local tx=option.tx
        if tx and tx.users==0 then
            local ok,done,status=pcall(restoreShadow,tx,shot or tx)
            -- A reflected call can throw after writing. Check ownership
            -- again before retrying and keep other restorations independent.
            if not ok then ok,done,status=pcall(restoreShadow,tx,shot or tx) end
            if ok and done then
                option.tx=nil
                if print then print("[RCVR2] VSM "..option.tag.." "..status.."\n") end
            else
                if not tx.warned and print then print("[RCVR2] VSM "..option.tag.." restore pending\n") end
                tx.warned,shadowPending=true,true
            end
        end
    end
    return not shadowPending
end
local function takeShadow(s,lib,option)
    local old=shadowValue(lib,option)
    if not finite(old) or not option.float and old%1~=0 then return end
    local tx=option.tx
    if tx then
        if old~=tx.applied or tx.users==0 then return end
    else
        if option.from~=nil and old~=option.from or old<=option.limit then return end
        if s.shadowInstance==nil then
            local ok,instance=pcall(function()
                return resolve("Default__GameplayStatics"):GetGameInstance(s.world)
            end)
            s.shadowInstance=ok and instance or false
        end
        tx={name=option.name,float=option.float,lib=lib,world=s.world,pc=s.pc,instance=s.shadowInstance,
            old=old,applied=option.limit,users=0}
        -- Register rollback before the setter, including partial failures.
        option.tx,shadowPending=tx,true
        if not setShadow(lib,s.world,s.pc,tx,tx.applied) then return end
    end
    s.shadowLeases=s.shadowLeases or {}
    s.shadowLeases[#s.shadowLeases+1]=tx
    tx.users=tx.users+1
    s.light=s.light.." vsm-"..option.tag.."="..(option.label or option.limit)
    return true
end
local function applyShadows(s,profile)
    local class=s.pawn:GetClass():GetFName():ToString()
    if class~="CH_FPPCharacter_C" and class~="CH_FPPCharacter_DLC_C" and class~="CH_FPPCharacter_DLC_Murphy_C" then return end
    local lib=resolve("Default__KismetSystemLibrary")
    if not lib then return end
    local enabled=lib:GetConsoleVariableIntValue(virtual.name)
    -- Stable Direct uses conventional shadows for every supported pawn.
    -- On both DLC pawns disabling only the page cache leaves virtual
    -- shadows active for each capture. Verify the switch before use.
    if s.stable and s.probe then
        if enabled==0 and not virtual.tx then
            s.light=s.light.." vsm-enable=already-off"
            return
        end
        -- Reopening a live stable pair joins its lease, even though
        -- the process CVar is now zero. Do not mix in any VSM tweaks.
        local ok,applied=pcall(takeShadow,s,lib,virtual)
        if ok and applied then return end
        -- A throwing setter may already have turned VSM off. Roll it
        -- back before falling through to the usual virtual-shadow path.
        s.light=s.light.." vsm-fallback=unconfirmed"
        if not restoreShadows(s) then return end
        enabled=lib:GetConsoleVariableIntValue(virtual.name)
    end
    if enabled~=1 then return end
    local plainRC=class=="CH_FPPCharacter_C" and not s.stable and (profile=="fast" or profile=="lite")
    for i=2,#shadowOptions do
        local option=shadowOptions[i]
        if (not option.rcOnly or plainRC) and (not option.profile or option.profile==profile) then
            pcall(takeShadow,s,lib,option)
        end
    end
end
local function releaseShadows(s)
    if s.shadowLeases then
        for _,tx in ipairs(s.shadowLeases) do
            tx.users=tx.users-1
            if tx.users==0 then shadowPending=true end
        end
        s.shadowLeases=nil
    end
    return restoreShadows(s)
end
-- The native viewport owns its lighting. Only the user's stable-shadow
-- choice is shared with the per-eye implementation and rolled back on exit.
function M.familyShadows(a,on)
    if not a or not a.family then return false end
    if not on then return releaseShadows(a) end
    a.stable,a.probe=true,true
    restoreShadows(a)
    local ok=pcall(applyShadows,a,"fast")
    if not ok then releaseShadows(a) end
    return ok
end

-- Only touch the main viewport after two successful, visible stereo frames.
-- Save the owning game instance across travel and never write if the title
-- had already turned its renderer off (e.g. loading or fullscreen playback).
local muted
function M.restoreMain()
    local restored=restoreShadows()
    if not muted then return restored end
    local ok,done=pcall(function()
        local lib,ctx=muted.lib,muted.instance
        if not valid(ctx) then ctx=muted.world end
        if not valid(ctx) or not valid(lib) then return false end
        if lib:GetEnableWorldRendering(ctx)==true then return true end
        lib:SetEnableWorldRendering(ctx,true)
        return lib:GetEnableWorldRendering(ctx)==true
    end)
    if ok and done then muted=nil;return restored end
    return false
end

function M.suppressMain(rig)
    local s=active[rig]
    if not s or not s.ready or not s.rgb or muted then return false,"inactive" end
    local ok,detail=pcall(function()
        local lib,instance=s.renderLib,s.renderInstance
        if not valid(lib) or not valid(instance) then
            lib=resolve("Default__GameplayStatics")
            if not lib or not resolve("GameplayStatics:GetEnableWorldRendering") or
                not resolve("GameplayStatics:SetEnableWorldRendering") or
                not resolve("GameplayStatics:GetGameInstance") then return "unavailable" end
            instance=lib:GetGameInstance(s.world)
            if not valid(instance) then return "no_instance" end
            s.renderLib,s.renderInstance=lib,instance
        end
        if lib:GetEnableWorldRendering(instance)~=true then return "already_off" end
        -- Arm rollback before calling the setter. UE4SS may report an error
        -- even when the underlying call has already changed the property.
        muted={lib=lib,instance=instance,world=s.world,owner=s}
        lib:SetEnableWorldRendering(instance,false)
        if lib:GetEnableWorldRendering(instance)~=false then return "unconfirmed" end
        return true
    end)
    if ok and detail==true then return true end
    if not M.restoreMain() then return false,"rollback" end
    return false,ok and detail or "setter_failed"
end

-- Check actual reflected functions before creating anything. The C++ getter
-- GetCaptureComponent2D is not a UFunction. Use the reflected property.
local required = {
    "KismetRenderingLibrary:CreateRenderTarget2D",
    "KismetRenderingLibrary:ReleaseRenderTarget2D",
    "Actor:K2_DestroyActor",
    "Actor:K2_SetActorLocationAndRotation",
    "SceneCaptureComponent2D:CaptureScene",
}

local function cleanup(s)
    local failure
    local function try(stage, fn)
        if not pcall(fn) then failure = failure or stage end
    end
    for i = 2, 1, -1 do
        local c, actor, target = s.components[i], s.actors[i], s.targets[i]
        try("detach_failed", function()
            if valid(c) then c.TextureTarget = nil end
        end)
        try("destroy_failed", function()
            if valid(actor) then actor:K2_DestroyActor() end
        end)
        try("release_failed", function()
            if valid(target) and valid(s.lib) then s.lib:ReleaseRenderTarget2D(target) end
        end)
    end
    return failure == nil, failure
end

local function lighting(c)
    -- Manual CaptureScene has no exposure history unless it owns a persistent
    -- view state. The police station also needs bounced light from Lumen.
    c.bAlwaysPersistRenderingState = true
    local settings=c.PostProcessSettings
    if not settings then return end
    settings.bOverride_MotionBlurAmount=true
    settings.MotionBlurAmount=0
    settings.bOverride_SceneFringeIntensity=true
    settings.SceneFringeIntensity=0
    settings.bOverride_FilmGrainIntensity=true
    settings.FilmGrainIntensity=0
    settings.bOverride_VignetteIntensity=true
    settings.VignetteIntensity=0
    settings.bOverride_DepthOfFieldFocalDistance=true
    settings.DepthOfFieldFocalDistance=0
    settings.bOverride_DynamicGlobalIlluminationMethod=true
    settings.DynamicGlobalIlluminationMethod=1
    c.PostProcessBlendWeight=1
    if settings.bOverride_DynamicGlobalIlluminationMethod and settings.DynamicGlobalIlluminationMethod==1 then
        return "lumen"
    end
    return "scene"
end

-- A serialized show flag override is not the final FEngineShowFlags value.
-- In particular, writing a TArray on a live UE 5.2 capture would bypass
-- UpdateShowFlags. Only inspect the overrides once, without changing them.
local function override(c)
    local flags=c.ShowFlagSettings
    if not flags then return "unknown" end
    local count=#flags
    if count>256 then return "unknown" end
    local result="default"
    for i=1,count do
        local item=flags[i]
        local name=item.ShowFlagName
        if type(name)~="string" then name=name:ToString() end
        if name=="TemporalAA" and type(item.Enabled)=="boolean" then
            result=item.Enabled and "on" or "off"
        end
    end
    return result
end
local function temporalInfo(c)
    local ok,value=pcall(override,c)
    return ok and value or "unknown"
end
local function history(s,manager)
    local left,right=s.components[1],s.components[2]
    local checked,a,b=pcall(function()
        return left.bAlwaysPersistRenderingState,right.bAlwaysPersistRenderingState
    end)
    if checked and (a==true)~=(b==true) then return false end
    local canCut,paired=pcall(function()
        return type(left.bCameraCutThisFrame)=="boolean" and type(right.bCameraCutThisFrame)=="boolean"
    end)
    s.cuttable=canCut and paired
    local ok,gameCut=pcall(function() return manager.bGameCameraCutThisFrame end)
    if ok and type(gameCut)=="boolean" then s.manager=manager end
    local found,setter=pcall(resolve,"SceneCaptureComponent:SetShowFlagSettings")
    s.light=s.light..string.format(" persist=%d cut_pair=%d cut_game=%d taa_override=%s/%s taa_setter=%d",
        checked and a==true and 1 or 0,s.cuttable and 1 or 0,s.manager and 1 or 0,
        temporalInfo(left),temporalInfo(right),found and setter and 1 or 0)
    return true
end

-- UE 5.2 FPostProcessSettings, on our two private captures only. Do not
-- change the desktop AA/upscaler, hardware ray tracing or console variables.
-- Optional fields can be missing on differently cooked versions of the game.
-- Never leave just one eye with a different intensity or reflection method.
local function setting(p,flag,name,value,enabled)
    p[name]=value
    p[flag]=enabled
    return p[flag]==enabled and math.abs(p[name]-value)<.0001
end
local function pairSetting(a,b,name,value)
    local flag="bOverride_"..name
    local ok,x,y,f,g=pcall(function() return a[name],b[name],a[flag],b[flag] end)
    if not ok or not finite(x) or not finite(y) or type(f)~="boolean" or type(g)~="boolean" then
        return false
    end
    local first,done=pcall(setting,a,flag,name,value,true)
    if first and done then
        local second,also=pcall(setting,b,flag,name,value,true)
        if second and also then return true end
        pcall(setting,b,flag,name,y,g)
    end
    pcall(setting,a,flag,name,x,f)
    return false
end

-- A real viewport frame lets the engine advance effects which do not tick
-- on manual scene captures alone. In Direct mode that view is hidden. Cut
-- only its extra shading work, never resolution, particles or exposure.
-- Leave the projection, caches and postprocessing of BOTH eyes untouched.
local backgroundFields={"DynamicGlobalIlluminationMethod","ReflectionMethod",
    "AmbientOcclusionIntensity","BloomIntensity","LensFlareIntensity",
    "MotionBlurAmount","DepthOfFieldFocalDistance"}
local function backgroundCamera(s,shot)
    if not (valid(shot.pc) and valid(shot.pawn) and valid(shot.world)
        and valid(s.world) and valid(s.pc) and valid(s.pawn)
        and same(shot.world,s.world) and same(shot.pc,s.pc) and same(shot.pawn,s.pawn)
        and shot.pc:IsLocalPlayerController()) then return nil,"stale" end
    local target=shot.pc:GetViewTarget()
    if not (valid(target) and same(target,shot.pawn)) or shot.pc.bShowMouseCursor==true
        or shot.pc.bCinematicMode==true or shot.pc.bInCinematicMode==true
        or shot.pawn.bInCinematicMode==true or shot.pawn.bIsLocalViewTarget==false then return nil,"view" end
    local class=shot.pawn:GetClass():GetFName():ToString()
    if class~="CH_FPPCharacter_C" and class~="CH_FPPCharacter_DLC_C" and class~="CH_FPPCharacter_DLC_Murphy_C" then return nil,"pawn_class" end
    local c=shot.pawn.Camera
    if not valid(c) then c=shot.pawn.MyCameraComponent end
    if not (valid(c) and c:GetFullName():match("^MyCameraComponent ") and c.bIsActive==true)
        or c.bIsBeingDestroyed==true then return nil,"camera" end
    local owner=c:GetOwner()
    if not (valid(owner) and same(owner,shot.pawn)) then return nil,"owner" end
    local w=c.PostProcessBlendWeight
    if not finite(w) or math.abs(w-1)>.001 then return nil,"blend" end
    return c
end
local function budgetMatches(tx)
    local p=tx.camera.PostProcessSettings
    for _,field in ipairs(tx) do
        if p[field.name]~=0 or p[field.flag]~=true then return false end
    end
    return true
end
local function budgetField(p,name)
    local flag="bOverride_"..name
    local value,enabled=p[name],p[flag]
    if finite(value) and type(enabled)=="boolean" then
        return {name=name,flag=flag,value=value,enabled=enabled}
    end
end
local function restoreField(tx,field)
    -- The camera may have been destroyed by travel. Only undo our own
    -- value/flag pair. An intervening game override always takes priority.
    if not valid(tx.camera) then return true end
    local p=tx.camera.PostProcessSettings
    local v,f=p[field.name],p[field.flag]
    if v~=0 and v~=field.value or f~=true and f~=field.enabled then return true end
    if f~=field.enabled then p[field.flag]=field.enabled end
    if v~=field.value then p[field.name]=field.value end
    p=tx.camera.PostProcessSettings
    return p[field.name]==field.value and p[field.flag]==field.enabled
end
local function restoreBackground(s)
    local tx=s.background
    if not tx then return true end
    local clean=true
    for _,field in ipairs(tx) do
        local ok,done=pcall(restoreField,tx,field)
        if not (ok and done) then clean=false end
    end
    if clean then s.background=nil end
    return clean
end
local function budget(s,shot)
    local tx=s.background
    if tx then
        -- Re-read full settings after the first engine tick, then only
        -- periodically. Never fight an engine that owns these overrides.
        if not valid(tx.camera) then return "stale" end
        tx.frames=tx.frames+1
        if tx.frames%24~=1 then return true end
    end
    local c,why=backgroundCamera(s,shot)
    if not c then return why end
    if tx then
        if not same(c,tx.camera) then return "changed" end
        return budgetMatches(tx) or "overridden"
    end
    local p=c.PostProcessSettings
    tx={camera=c,frames=0}
    for i,name in ipairs(backgroundFields) do
        local ok,field=pcall(budgetField,p,name)
        if ok and field then tx[#tx+1]=field
        elseif i<=2 then return "methods" end
    end
    s.background=tx
    for _,field in ipairs(tx) do
        if (field.value~=0 or not field.enabled) and not setting(p,field.flag,field.name,0,true) then
            return "rejected"
        end
    end
    return budgetMatches(tx) or "readback"
end
function M.background(rig,shot,on)
    local s=active[rig]
    if not s then return false,"inactive" end
    if not (on and shot and s.ready and s.rgb and s.probe) then
        if restoreBackground(s) then s.noBudget=nil;return false,"off" end
        s.noBudget="rollback"
        return false,s.noBudget
    end
    if s.noBudget then return false,s.noBudget end
    local ok,result=pcall(budget,s,shot)
    if ok and result==true then return true,"pawn" end
    s.noBudget=restoreBackground(s) and (ok and result or "unavailable") or "rollback"
    return false,s.noBudget
end

-- The direct-only histogram loses the bounced fill that normally sets
-- exposure. Leave adaptation active and compensate for the darker histogram.
-- Applying a fixed min/max brightness would depend on the project's
-- luminance range and could blow out highlights. None of these adjustments
-- can recover surface lighting when the level has no direct light at all.
local function directLight(s)
    local a,b=s.components[1].PostProcessSettings,s.components[2].PostProcessSettings
    local ok,left,right=pcall(function() return a.AutoExposureBias,b.AutoExposureBias end)
    local bias
    if ok and finite(left) and finite(right) and math.abs(left-right)<.0001 and math.abs(left)<=2 then
        local target=math.max(-2,left-2.5)
        if pairSetting(a,b,"AutoExposureBias",target) then bias=target end
    end
    -- Independent local tone maps can brighten one side of a shadow
    -- differently as the headset moves. Keep adaptation, remove the
    -- screen-space contrast masks and AO in the direct-light profile.
    local shadow=pairSetting(a,b,"LocalExposureShadowContrastScale",1)
    if not shadow and not bias then return false end
    local highlight=shadow and pairSetting(a,b,"LocalExposureHighlightContrastScale",1)
    local ao=pairSetting(a,b,"AmbientOcclusionIntensity",0)
    -- Require both overrides on both cameras. If either is unsupported,
    -- the owner discards this pair and constructs fresh Lumen captures.
    if not pairSetting(a,b,"ReflectionMethod",0)
        or not pairSetting(a,b,"DynamicGlobalIlluminationMethod",0) then return false end
    pairSetting(a,b,"LensFlareIntensity",0)
    pairSetting(a,b,"BloomIntensity",.12)
    s.light=string.format("direct profile=lite gi=0 reflection=0 exposure=%s shadow=%d highlight=%d aoOff=%d",
        bias and string.format("%.2f",bias) or "scene",shadow and 1 or 0,highlight and 1 or 0,ao and 1 or 0)
    return true
end
local function optics(s,width,fast)
    local a,b=s.components[1].PostProcessSettings,s.components[2].PostProcessSettings
    if not a or not b then return end
    local detail=width>=1792
    -- A SceneCapture's surface cache starts at half scale. Keep both
    -- caches below full resolution and limit the extra gather work. Do
    -- not increase the lighting update speed (more noise on dark walls).
    local cache=fast and .5 or detail and .625 or .5625
    local gather=not fast and detail and 1.125 or 1
    local c=pairSetting(a,b,"LumenSurfaceCacheResolution",cache)
    local q=pairSetting(a,b,"LumenFinalGatherQuality",gather)
    local d=pairSetting(a,b,"LumenDiffuseColorBoost",1.06)
    -- Keep more of each eye's diffuse lighting history instead of increasing
    -- ray count at 2K+. Both histories are invalidated on a cut below.
    local stable=pairSetting(a,b,"LumenFinalGatherLightingUpdateSpeed",fast and .5 or .75)
    if fast then
        -- Reuse more indirect lighting between frames. Camera cuts still
        -- invalidate both histories. Keep the Lumen scene range, geometry
        -- LOD, active pixel count, frusta and exposure identical.
        local cached=pairSetting(a,b,"LumenSceneLightingUpdateSpeed",.5)
        local quality=pairSetting(a,b,"LumenSceneLightingQuality",.6875)
        pairSetting(a,b,"LensFlareIntensity",0)
        s.light=s.light..string.format(" profile=fast scene_cache=%d scene_quality=%d",
            cached and 1 or 0,quality and 1 or 0)
    end
    -- Restore highlights on polished surfaces with bounded screen-space
    -- reflections. Leave an explicit Lumen reflection path intact.
    local method=0
    local ok,reflect=pcall(function()
        return a.bOverride_ReflectionMethod and a.ReflectionMethod==1
            and b.bOverride_ReflectionMethod and b.ReflectionMethod==1
    end)
    if not fast and ok and reflect then
        method=1
    elseif pairSetting(a,b,"ScreenSpaceReflectionMaxRoughness",fast and .205 or .32)
       and pairSetting(a,b,"ScreenSpaceReflectionQuality",fast and 32 or detail and 60 or 50)
       and pairSetting(a,b,"ReflectionMethod",2) then
        method=2
        -- Limit stochastic reflections on matte walls. The two independent
        -- scene captures cannot share a temporal filter for specular noise.
        pairSetting(a,b,"ScreenSpaceReflectionIntensity",fast and 58 or 72)
    end
    -- Keep glow around bright lights without a constant veil over the scene.
    local glow=pairSetting(a,b,"BloomIntensity",fast and .30 or .45)
    s.light=s.light..string.format(" cache=%.4f gather=%.3f bounce=%d reflection=%d bloom=%d history=%d",
        c and cache or 0,q and gather or 0,d and 1 or 0,method,glow and 1 or 0,stable and 1 or 0)
end
-- Keep light timing and intensity in the hands of the level's volume and
-- Sequencer. Clear both overrides together or put both original flags back.
local function sceneValue(a,b,key)
    local f="bOverride_"..key
    local ok,x,y=pcall(function() return a[f],b[f] end)
    if not ok or type(x)~="boolean" or type(y)~="boolean" then return false end
    local done,matched=pcall(function()
        a[f]=false;b[f]=false
        return a[f]==false and b[f]==false
    end)
    if done and matched then return true end
    pcall(function() a[f]=x end)
    pcall(function() b[f]=y end)
    return false
end

function M.enableEffects(rig)
    local s=active[rig]
    if not (s and s.probe and s.rgb) then return "legacy" end
    local a,b=s.components[1].PostProcessSettings,s.components[2].PostProcessSettings
    local bloom=sceneValue(a,b,"BloomIntensity")
    local flare=sceneValue(a,b,"LensFlareIntensity")
    local scene=pairSetting(a,b,"LumenSceneLightingUpdateSpeed",1)
    local gather=pairSetting(a,b,"LumenFinalGatherLightingUpdateSpeed",1)
    local shadow=pairSetting(a,b,"LocalExposureShadowContrastScale",1)
    local bright=pairSetting(a,b,"LocalExposureHighlightContrastScale",1)
    return string.format("bloom=%d flare=%d relight=%d gather=%d contrast=%d/%d",
        bloom and 1 or 0,flare and 1 or 0,scene and 1 or 0,gather and 1 or 0,
        shadow and 1 or 0,bright and 1 or 0)
end

-- Lumen + persistent postprocessing writes zero alpha to RGBA targets in
-- Rogue City. R11G11B10 has no alpha, so sampling in a Slate brush is opaque.
-- Override the format on a new unallocated object, never on a live texture.
local function rgb(s,i,width,height)
    local statics=resolve("Default__GameplayStatics")
    local texture=resolve("TextureRenderTarget2D")
    if not statics or not texture or not resolve("KismetRenderingLibrary:ResizeRenderTarget2D") then return end
    local t=statics:SpawnObject(texture,s.world)
    if not valid(t) then return end
    s.targets[i]=t
    s.stage="rgb_format_"..i
    t.OverrideFormat=26
    if t.OverrideFormat~=26 then return end
    t.TargetGamma=1.0
    t.ClearColor=s.probe and {R=1/4096,G=3/4096,B=(i==1 and 5 or 7)/4096,A=1}
        or {R=0,G=0,B=0,A=1}
    s.stage="rgb_allocate_"..i
    s.lib:ResizeRenderTarget2D(t,width,height)
    return t
end
-- The host reserves the same asymmetric rectangle for the duration of a
-- session. Project that rectangle onto the whole target instead of spending
-- part of the target on unseen overscan and then enlarging the middle in UMG.
-- The host and the HUD still map the original rays through exactly this trim.
local function lens(t,aspect,near)
    if not t or not finite(t.x) or not finite(t.y) or not finite(t.w) or not finite(t.h)
        or t.x<0 or t.y<0 or t.w<.5 or t.h<.5 or t.x+t.w>1 or t.y+t.h>1 then return end
    -- Raster v grows down, camera up is positive. UE row-vector convention.
    return {sx=1/t.w, sy=aspect/t.h, cx=(1-2*t.x-t.w)/t.w, cy=(2*t.y+t.h-1)/t.h, near=near}
end
local function plane(p,x,y,z,w,write)
    if not p or not finite(p.X) or not finite(p.Y) or not finite(p.Z) or not finite(p.W) then return false end
    if write then p.X,p.Y,p.Z,p.W=x,y,z,w end
    return math.abs(p.X-x)<.00001 and math.abs(p.Y-y)<.00001
        and math.abs(p.Z-z)<.00001 and math.abs(p.W-w)<.00001
end
local function project(c,l,fov,write)
    local m=c.CustomProjectionMatrix
    if not m then return false end
    local focal=1/math.tan(rad(fov*.5))
    -- Infinite far plane, reversed Z. The original, wider FOVAngle still
    -- contains every visible ray if a culling path uses the default frustum.
    return plane(m.XPlane,focal*l.sx,0,0,0,write)
       and plane(m.YPlane,0,focal*l.sy,0,0,write)
       and plane(m.ZPlane,l.cx,l.cy,0,1,write)
       and plane(m.WPlane,0,0,l.near,0,write)
end
local function custom(c,on)
    c.bUseCustomProjectionMatrix=on
    return c.bUseCustomProjectionMatrix==on
end
local function configure(s,trim,fov,width,height)
    local a,b=s.components[1],s.components[2]
    if a.bUseCustomProjectionMatrix~=false or b.bUseCustomProjectionMatrix~=false then return end
    local ok,near=pcall(function() return resolve("Default__Engine").NearClipPlane end)
    if not ok or not finite(near) or near<.1 or near>25 then near=5 end
    local l,r=lens(trim[1],width/height,near),lens(trim[2],width/height,near)
    if not l or not r then return end
    if s.probe then
        -- Direct copies the centre w columns of the tagged w+2 right RT.
        -- Project both the horizontal focal length and the off-axis shift
        -- into that interval: uRT=(1+w*uEye)/(w+2). The vertical scale
        -- still comes from the original optical rectangle, not the RT.
        local scale=width/(width+2)
        r.sx,r.cx=r.sx*scale,r.cx*scale
    end
    -- A cooked build can omit FPlane fields or return a copy. Do not enable
    -- either projection until all 32 values read back through the components.
    if not project(a,l,fov,true) or not project(b,r,fov,true)
        or not project(a,l,fov,false) or not project(b,r,fov,false) then return end
    s.enabling=true
    if not custom(a,true) or not custom(b,true) then return end
    s.lenses={l,r}
    l.fov,r.fov=fov,fov
end
local function build(s, camera, width, height, flags, trim, fov, profile)
    if not (valid(camera.pc) and valid(camera.world) and valid(camera.pawn)
        and valid(camera.camera) and camera.pc:IsLocalPlayerController() == true
        and same(camera.pc:GetWorld(), camera.world)) then return nil, "stale_camera" end
    local class = resolve("SceneCapture2D")
    if not class then return nil, "missing_SceneCapture2D" end
    s.lib = resolve("Default__KismetRenderingLibrary")
    if not s.lib then return nil, "missing_KismetRenderingLibrary" end
    for _, path in ipairs(required) do
        if not resolve(path) then return nil, "missing_" .. path end
    end

    for i = 1, 2 do
        s.stage = "spawn_" .. i
        local actor = s.world:SpawnActor(class, location(camera), rotation(camera))
        if not valid(actor) then return nil, s.stage end
        s.actors[i] = actor
        if i == 2 and same(s.actors[1], actor) then
            s.actors[i] = nil
            return nil, "duplicate_actor"
        end

        s.stage = "component_" .. i
        local c = actor.CaptureComponent2D
        if not valid(c) then return nil, s.stage end
        s.components[i] = c
        c.bCaptureEveryFrame = false
        c.bCaptureOnMovement = false
        -- A smaller factor retains more detailed LODs, locally to the VR eyes.
        if width>=1536 then c.LODDistanceFactor=width>2560 and .50 or width>=2048 and .55 or width>=1792 and .72 or .88 end
        local ok,light=pcall(lighting,c)
        local mode=ok and light or "unavailable"
        s.light=(i==1 or mode==s.light) and mode or "mixed"
        c.CaptureSource = FINAL_COLOR_LDR
        if c.bCaptureEveryFrame ~= false or c.bCaptureOnMovement ~= false or
            c.CaptureSource ~= FINAL_COLOR_LDR then return nil, "capture_setup_" .. i end

        s.stage = "target_" .. i
        local target
        local targetWidth=s.probe and i==2 and width+2 or width
        if flags&4~=0 and flags&16~=0 then
            -- UE's PNG exporter accepts RGBA8. Diagnostics only, hidden from Slate.
            target=s.lib:CreateRenderTarget2D(s.world,width,height,RGBA8,{R=0,G=0,B=0,A=1},false,false)
        else
            target=rgb(s,i,targetWidth,height)
            s.rgb=true
        end
        if not valid(target) then return nil, s.stage end
        s.targets[i] = target
        if not s.rgb then target.TargetGamma=2.2 end
        if i == 2 and same(s.targets[1], target) then
            s.targets[i] = nil
            return nil, "duplicate_target"
        end
        if target.SizeX ~= targetWidth or target.SizeY ~= height then return nil, "target_size_" .. i end

        s.stage = "bind_" .. i
        c.TextureTarget = target
        if not valid(c.TextureTarget) or not same(c.TextureTarget, target) then return nil, s.stage end
    end
    -- Run once, after both components exist and before their first capture.
    -- Diagnostic RGBA exports are independent of the display profile.
    if s.rgb and s.light=="lumen" then
        if profile=="lite" then
            local ok,done=pcall(directLight,s)
            if not (ok and done) then return nil,"lite_unavailable" end
        elseif width>=1536 or profile=="fast" then
            pcall(optics,s,width,profile=="fast")
        end
    end
    if s.rgb and trim and finite(fov) and fov>=20 and fov<=165 then
        pcall(configure,s,trim,fov,width,height)
        if s.enabling and not s.lenses then
            local ok,a=pcall(custom,s.components[1],false)
            local done,b=pcall(custom,s.components[2],false)
            if not (ok and a and done and b) then return nil,"projection_reset" end
        end
        s.light=s.light..(s.lenses and " lens=packed" or " lens=umg")
    end
    if s.probe and not s.lenses then return nil,"projection_unavailable" end
    if s.probe then s.light=s.light.." probe=left/right+2" end
    if s.rgb and not history(s,camera.camera) then return nil,"asymmetric_history" end
    if s.probe and s.rgb then
        pcall(applyShadows,s,profile)
        restoreShadows(s)
    end
    -- Keep private ownership separate from the public UMG references.
    local rig = {world=s.world, width=width, height=height, light=s.light, rgb=s.rgb,
        targets={s.targets[1], s.targets[2],packed=s.lenses~=nil}, actors={s.actors[1], s.actors[2]},
        components={s.components[1], s.components[2]}}
    active[rig] = s
    return rig
end

local function dimension(n)
    return finite(n) and n >= 1 and n <= 8192 and n % 1 == 0
end

function M.create(camera, width, height, flags, trim, fov, profile, probe, retryProjection)
    if not pose(camera) then return nil, "invalid_sample" end
    if shadowPending then restoreShadows(camera) end
    if not dimension(width) or not dimension(height) then return nil, "invalid_dimensions" end
    local stable=profile=="lite-stable" or profile=="fast-stable"
    local opticsProfile=stable and profile:sub(1,4) or profile
    local s = {world=camera.world, pc=camera.pc, pawn=camera.pawn,stable=stable,
        actors={}, lastEye={}, components={}, targets={}, stage="reflection",
        probe=probe==true and ((flags or 0)&6)==0}
    if s.probe and not trim then return nil,"projection_unavailable" end
    local ok, rig, err = pcall(build, s, camera, width, height, flags or 0, trim, fov, opticsProfile)
    if ok and rig then return rig end
    releaseShadows(s)
    local cleaned, reason = cleanup(s)
    local why = ok and err or s.stage
    if cleaned and opticsProfile=="lite" and why=="lite_unavailable" then
        local fallback,failure=M.create(camera,width,height,flags,trim,fov,stable and "fast-stable" or "fast",probe,retryProjection)
        if fallback then fallback.light=fallback.light.." fallback=lite_unavailable" end
        return fallback,failure
    end
    if cleaned and trim and why=="projection_reset" and not retryProjection then
        -- Direct relies on both the asymmetric matrices and the distinct
        -- texture widths. Retry once with fresh components before giving up.
        -- Only a real UMG path can perform the projection in Slate instead.
        if s.probe then return M.create(camera,width,height,flags,trim,fov,profile,probe,true) end
        return M.create(camera,width,height,flags,nil,nil,profile)
    end
    if not cleaned then why = why .. "+" .. reason end
    return nil, why
end

-- A recenter or teleport during gameplay can bypass cinematic cut detection.
-- Invalidate both histories together on a discontinuity. Keep subpixel
-- movement, normal turning and yaw wrap continuous for temporal sampling.
-- Use relative orientation at the poles, where the same physical pose can
-- produce a 180 degree change in both yaw and roll.
local maxTurn=35
local minTrace=1+2*cos(rad(maxTurn))
local function jump(old,eye,fov)
    if not old or not fov then return false end
    local dx,dy,dz=eye.x-old.x,eye.y-old.y,eye.z-old.z
    if dx*dx+dy*dy+dz*dz>120*120 or math.abs(fov-eye.fov)>10 then return true end
    -- The three Euler differences bound the turn. No trigonometry needed
    -- during normal tracking, even when crossing the wrap at +/-180.
    if math.abs(eye.pitch-old.pitch)+math.abs((eye.yaw-old.yaw+180)%360-180)
        +math.abs((eye.roll-old.roll+180)%360-180)<=maxTurn then return false end
    local ax,ay,az,bx,by,bz,cx,cy,cz=axes(old,0)
    local fx,fy,fz,rx,ry,rz,ux,uy,uz=axes(eye,0)
    return ax*fx+ay*fy+az*fz+bx*rx+by*ry+bz*rz+cx*ux+cy*uy+cz*uz<minTrace
end
local function draw(s, left, right, cut, ns)
    s.stage = "stale_rig"
    if not valid(s.world) then return false, s.stage end
    for i = 1, 2 do
        if not valid(s.actors[i]) or not valid(s.components[i]) or not valid(s.targets[i]) then
            return false, s.stage
        end
    end
    if s.manager then
        if valid(s.manager) then
            local now=s.manager.bGameCameraCutThisFrame==true
            cut=cut or (now and not s.gameCut)
            s.gameCut=now
        else s.manager=nil end
    end
    -- OpenXR timestamps can be much larger than the bounds used for poses.
    if type(ns)~="number" or not (ns>0 and ns<math.huge) then ns=nil end
    local gap=ns and s.lastNs and (ns<=s.lastNs or ns-s.lastNs>90000000)
    cut=cut or gap or s.retry or jump(s.lastEye[1],left,s[1]) or jump(s.lastEye[2],right,s[2])
    -- A failed movement or partial pair must not leak its history if a
    -- caller retries with the same rig.
    s.retry=true
    if s.lenses and (left.fov~=s.lenses[1].fov or right.fov~=s.lenses[2].fov) then
        s.stage="projection_update"
        for i=1,2 do
            local c,l,f=s.components[i],s.lenses[i],i==1 and left.fov or right.fov
            if not project(c,l,f,true) or not project(c,l,f,false) then return false,s.stage end
            l.fov=f
        end
    end
    -- Move both first. Never capture just because a transform changed.
    for i = 1, 2 do
        local eye = i == 1 and left or right
        s.stage = i == 1 and "move_left" or "move_right"
        local old=s.lastEye[i]
        if not old or old.x~=eye.x or old.y~=eye.y or old.z~=eye.z or old.yaw~=eye.yaw
                or old.pitch~=eye.pitch or old.roll~=eye.roll then
            local moved=s.actors[i]:K2_SetActorLocationAndRotation(location(eye),rotation(eye),false,{},true)
            if moved~=true then return false,s.stage end
            old=old or {}
            old.x,old.y,old.z,old.yaw,old.pitch,old.roll=eye.x,eye.y,eye.z,eye.yaw,eye.pitch,eye.roll
            s.lastEye[i]=old
        end
        if s[i]~=eye.fov then
            s.components[i].FOVAngle = eye.fov
            s[i]=eye.fov
        end
        -- The engine clears this flag after rendering. Exclude history from
        -- the previous shot without reallocating the persistent view state.
        if cut and s.cuttable~=false and s.components[i].bCameraCutThisFrame==false then
            s.components[i].bCameraCutThisFrame=true
            if s.components[i].bCameraCutThisFrame~=true then return false,"cut_rejected" end
        end
    end
    s.stage = "capture_left"
    s.components[1]:CaptureScene()
    s.stage = "capture_right"
    s.components[2]:CaptureScene()
    s.ready,s.retry,s.lastNs=true,false,ns
    return true,nil,cut==true
end

function M.render(rig, left, right, cut, ns)
    local s = active[rig]
    if not s then return false, "inactive_rig" end
    s.ready = false
    if not pose(left) or not pose(right) then return false, "invalid_eye" end
    local ok, done, reason, reset = pcall(draw, s, left, right, cut, ns)
    if not ok then return false, s.stage end
    return done, reason, reset
end

-- Optional one-pair diagnostic. ExportRenderTarget is void. Callers must
-- check the files externally. Never call this from the normal frame loop.
function M.export(rig, dir, name)
    local s = active[rig]
    if not s then return false, "inactive_rig" end
    if not s.ready then return false, "no_frame" end
    if s.rgb then return false,"display_only" end
    if type(name) ~= "string" or #name > 64 or not name:match("^[A-Za-z0-9_-]+$") then
        return false, "invalid_name"
    end
    if type(dir) ~= "string" then return false, "invalid_directory" end
    dir = dir:gsub("\\", "/")
    if not dir:match("^[A-Za-z]:/") or dir:sub(3):find('[%c:*?"<>|]') or
        (dir .. "/"):find("/%.%./") then return false, "invalid_directory" end
    local stage = "export_unavailable"
    local ok, done = pcall(function()
        if not resolve("KismetRenderingLibrary:ExportRenderTarget") then return false end
        stage = "stale_rig"
        if not (valid(s.lib) and valid(s.world) and valid(s.targets[1]) and valid(s.targets[2])) then
            return false
        end
        stage = "export_left"
        s.lib:ExportRenderTarget(s.world, s.targets[1], dir, name .. "_L.png")
        stage = "export_right"
        s.lib:ExportRenderTarget(s.world, s.targets[2], dir, name .. "_R.png")
        return true
    end)
    if not ok or not done then return false, stage end
    return true
end

function M.destroy(rig)
    local s = active[rig]
    if not s then return restoreShadows() end
    if muted and muted.owner==s then M.restoreMain() end
    local cacheRestored=releaseShadows(s)
    local restored=restoreBackground(s)
    active[rig] = nil
    cachedPC = nil
    rig.targets, rig.actors, rig.components, rig.world = {}, {}, {}, nil
    local ok,why=cleanup(s)
    if not cacheRestored then return false,"shadow_cache_restore_pending" end
    if not restored then return false,"background_restore_failed" end
    return ok,why
end

return M
