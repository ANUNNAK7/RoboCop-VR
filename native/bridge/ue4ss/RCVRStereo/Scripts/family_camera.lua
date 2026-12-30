-- Game thread. Unreal's stereo device makes both views from this ONE camera.
-- Leave possession, view target, controller rotation and FOV to the game.
-- Never use a previous HMD position as a fresh tracking origin.
local M={}
local lease,released
local classes={CH_FPPCharacter_C=true,CH_FPPCharacter_DLC_C=true,CH_FPPCharacter_DLC_Murphy_C=true}
local sin,cos,rad=math.sin,math.cos,math.rad
local function live(o) return o and o:IsValid()==true end
local function same(a,b)
    return a and b and (a==b or a:GetAddress()==b:GetAddress())
end
local function sane(v) return type(v)=="number" and math.abs(v)<1e10 end
local function xyz(p) return p and sane(p.x) and sane(p.y) and sane(p.z) end
local function pose(p)
    return xyz(p) and sane(p.pitch) and sane(p.yaw) and sane(p.roll)
end
local function wrap(a) return (a+180)%360-180 end
local function quat(p)
    -- UE: yaw about +Z, pitch about -Y, roll about -X.
    local y,t,r=rad(p.yaw)*.5,rad(p.pitch)*.5,rad(p.roll)*.5
    local cy,sy,cp,sp,cr,sr=cos(y),sin(y),cos(t),sin(t),cos(r),sin(r)
    return {X=cr*sp*sy-sr*cp*cy,Y=-cr*sp*cy-sr*cp*sy,
            Z=cr*cp*sy-sr*sp*cy,W=cr*cp*cy+sr*sp*sy}
end
local function vec(v) return {X=v.X,Y=v.Y,Z=v.Z} end
local function copy(t)
    local q=t.Rotation
    return {Translation=vec(t.Translation),Scale3D=vec(t.Scale3D),
            Rotation={X=q.X,Y=q.Y,Z=q.Z,W=q.W}}
end
local function distance(a,b)
    return math.sqrt((a.x-b.x)^2+(a.y-b.y)^2+(a.z-b.z)^2)
end
local function angle(a,b)
    local dot=math.abs(a.X*b.X+a.Y*b.Y+a.Z*b.Z+a.W*b.W)
    return math.deg(2*math.acos(math.min(1,dot)))
end
local function component(pawn)
    local c=pawn.Camera
    if not live(c) then c=pawn.MyCameraComponent end
    -- UE4SS can expose an unreflected native flag as a truthy
    -- TrivialObject. Only an explicit true denotes a retiring component.
    if not live(c) then return nil,"family_camera_missing" end
    if c.bIsBeingDestroyed==true then return nil,"family_camera_destroying" end
    if c.bIsActive~=true then return nil,"family_camera_inactive" end
    if not same(c:GetOwner(),pawn) then return nil,"family_camera_owner" end
    return c
end
local function own(s,t)
    local pc,pawn=s.pc,s.pawn
    if not (live(pc) and live(pawn) and live(s.world) and live(s.camera)
        and pc:IsLocalPlayerController()==true and same(pc.Pawn,pawn) and same(pawn.Controller,pc)
        and same(pc:GetWorld(),s.world) and same(pc.PlayerCameraManager,s.camera)) then return false end
    if t and not (same(pc,t.pc) and same(pawn,t.pawn) and same(s.world,t.world)
        and same(s.camera,t.camera) and same(component(pawn),t.c)) then return false end
    return same(pc:GetViewTarget(),pawn) and pawn.bIsLocalViewTarget~=false
        and pc.bShowMouseCursor~=true and pc.bCinematicMode~=true
        and pc.bInCinematicMode~=true and pawn.bInCinematicMode~=true
end
local function root(s)
    local p=s.pawn:K2_GetActorLocation()
    -- UE4SS can reuse the storage of a reflected struct on the next call.
    -- Keep the capsule sample as three values, shared with this tick's IK.
    local x,y,z=p.X,p.Y,p.Z
    local r=s.pawn:K2_GetActorRotation()
    local yaw=r.Yaw or r.yaw
    local ctrl=s.pc:GetControlRotation()
    local theta=rad(yaw)
    return x,y,z,cos(theta),sin(theta),ctrl.Yaw or ctrl.yaw,ctrl.Pitch or ctrl.pitch
end
local function create(s,w,h)
    if lease then return nil,"family_busy" end
    if not pose(s) or not own(s) then return nil,"family_foreign_view" end
    local name=s.pawn:GetClass():GetFName():ToString()
    if not classes[name] then return nil,"family_pawn" end
    local c,why=component(s.pawn)
    if not c then return nil,why end
    local kind=c:GetFullName():match("^(%S+) ")
    if kind~="MyCameraComponent" then return nil,"family_camera_class "..tostring(kind) end
    -- These are the reflected UFunction names. Check rollback methods as
    -- well as setters before borrowing any part of the component.
    for _,key in ipairs({"GetAttachParent","GetAttachSocketName","GetRelativeTransform",
            "K2_GetComponentToWorld","K2_SetRelativeTransform","K2_SetWorldTransform","SetAbsolute"}) do
        if not c[key] then return nil,"family_method "..key end
    end
    local parent=c:GetAttachParent()
    if not live(parent) then return nil,"family_mount_parent" end
    if same(c,s.pawn.RootComponent) then return nil,"family_mount_root" end
    local t={family=true,light="viewport",rgb=true,width=w,height=h,world=s.world,pc=s.pc,pawn=s.pawn,
        camera=s.camera,worldId=s.worldId,pawnId=s.pawnId,pawnClass=name,c=c,parent=parent,
        socket=c:GetAttachSocketName():ToString(),relative=copy(c:GetRelativeTransform()),
        scale=vec(c:K2_GetComponentToWorld().Scale3D),loc=c.bAbsoluteLocation,rot=c.bAbsoluteRotation,
        use=c.bUsePawnControlRotation,cameraReady=false,cameraMisses=0,familyFrame=0,
        response=1,responseCount=0}
    if type(t.loc)~="boolean" or type(t.rot)~="boolean" or type(t.use)~="boolean" then
        return nil,("family_camera_flags loc=%s rot=%s pawn=%s"):format(type(t.loc),type(t.rot),type(t.use))
    end
    local px,py,pz,a,b,yaw,pitch=root(s)
    -- During a fast reconnect the player camera manager can still contain
    -- our last view for one tick after the component itself was restored.
    if released and os.clock()-released.at<.5 and same(c,released.c)
        and same(s.pawn,released.pawn) and distance(s,released.last)<.25
        and angle(quat(s),released.last.q)<.2 then
        t.dx,t.dy,t.dz=released.dx,released.dy,released.dz
        t.yaw,t.pitch,t.roll=released.yaw,released.pitch,released.roll
    else
        local x,y=s.x-px,s.y-py
        t.dx,t.dy,t.dz=a*x+b*y,-b*x+a*y,s.z-pz
        t.yaw,t.pitch,t.roll=wrap(s.yaw-yaw),wrap(s.pitch-pitch),s.roll
    end
    if not (t.dx*t.dx+t.dy*t.dy+t.dz*t.dz<=240^2) then return nil,"family_distance" end
    released=nil
    lease=t
    return t
end
function M.create(s,w,h)
    local ok,t,err=pcall(create,s,w,h)
    if not ok then return nil,"family_init "..tostring(t) end
    return t,err
end
-- These reflected fields are optional on shipping builds. They are only
-- read during diagnostics, never used to override the camera manager.
local function xyzLog(p)
    return ("%.2f,%.2f,%.2f"):format(p.X,p.Y,p.Z)
end
local function readLog(fn,t)
    local ok,v=pcall(fn,t)
    return ok and v or "-"
end
local function componentPosition(t) return xyzLog(t.c:K2_GetComponentToWorld().Translation) end
local function relativePosition(t) return xyzLog(t.c:GetRelativeTransform().Translation) end
local function cachePosition(t) return xyzLog(t.camera.CameraCachePrivate.POV.Location) end
local function targetPosition(t) return xyzLog(t.camera.ViewTarget.POV.Location) end
-- The FPP pawn damps camera translation toward its default local position.
-- Estimate one *bounded* scale, only from collinear displacements observed
-- at rest. Never integrate positional errors or infer a new neutral point.
local function measure(t,last,ex,ey,ez,movement,turn)
    if movement>.25 or turn>.5 then return end
    local x,y,z=last.dx,last.dy,last.dz
    local len2=x*x+y*y+z*z
    if len2<1 or len2>40^2 then return end
    local relative=(ex*x+ey*y+ez*z)/len2
    local k=(1+relative)/last.gain
    if k<.6 or k>1.05 or (ex-relative*x)^2+(ey-relative*y)^2+(ez-relative*z)^2>.18^2 then return end
    t.responseCount=t.responseCount+1
    t.response=t.response+.16*(math.min(1,k)-t.response)
end
-- Damage shake is applied to the manager POV *after* the tracked component.
-- Only sample that component again during a small, moving angular excursion.
local function stillTracked(t,last,s)
    local tr=t.c:K2_GetComponentToWorld()
    local q,v=tr.Rotation,tr.Translation
    local x,y,z=s.x-v.X,s.y-v.Y,s.z-v.Z
    local offset=x*x+y*y+z*z
    return offset<=3.5^2 and sane(q.X) and sane(q.Y) and sane(q.Z) and sane(q.W)
        and math.abs(q.X*q.X+q.Y*q.Y+q.Z*q.Z+q.W*q.W-1)<.00001
        and angle(q,last.q)<=.5,offset,x,y,z
end
-- Consecutive hits in UB11 can overlap at the health floor. Only start
-- another bounded interval inside a verified one, after the manager rocks
-- back across the tracked roll AND its translation changes independently.
-- Compare residuals, not world poses: HMD motion alone cannot renew this.
local function wave(t,now,pitch,yaw,roll,x,y,z)
    local a=t.shakeAnchor
    if a then
        if a.roll*roll>=0 or a.pitch*pitch+a.yaw*yaw+a.roll*roll>=0
            or (x-a.x)^2+(y-a.y)^2+(z-a.z)^2<.25^2 then return end
        t.shakeStart,t.shakeTicks=now,0
        if not t.waveSeen then
            t.waveSeen=true
            print("[RCVR2] FAMILY shake reversal verified\n")
        end
    else
        a={}
        t.shakeAnchor=a
    end
    a.pitch,a.yaw,a.roll,a.x,a.y,a.z=pitch,yaw,roll,x,y,z
end
local function base(t,s)
    t.shot=nil
    if not pose(s) or not own(s,t) then return false,"family_view_changed" end
    local px,py,pz,a,b,yaw,pitch=root(s)
    local bx,by,bz=px+a*t.dx-b*t.dy,py+b*t.dx+a*t.dy,pz+t.dz
    local last=t.last
    if last then
        -- s is the real manager sample read by rig.camera() on the next
        -- engine tick, not an immediate read of the component just written.
        local observed=quat(s)
        local raw,turn=distance(s,last),angle(observed,last.q)
        -- Pose was written before movement. Compare to the same requested
        -- headset offset on the newly translated pawn, not yesterday's
        -- absolute position. A paused camera cache may still be pre-move.
        local mx,my,mz=bx-last.bx,by-last.by,bz-last.bz
        local movement=math.sqrt(mx*mx+my*my+mz*mz)
        local ex,ey,ez=s.x-bx-last.dx,s.y-by-last.dy,s.z-bz-last.dz
        local localGap=math.sqrt(ex*ex+ey*ey+ez*ez)
        local gap=movement<25 and math.min(raw,localGap) or raw
        measure(t,last,ex,ey,ez,movement,turn)
        local was=t.cameraReady
        -- UB11 knockback can lift the capsule by ~28 cm in one tick. Only
        -- follow a previously locked camera when both the POV and the actual
        -- component travelled with the pawn. This cannot acquire a new lock.
        local lift,ok,tracked,offset,ox,oy,oz
        if t.liftTicks and movement<25 then t.liftTicks=nil end
        if was and movement>=25 and movement<=36 and math.abs(mz)>=20 and
            raw<=38 and localGap<=2 and turn<=9 and (t.liftTicks or 0)<2 then
            local elapsed=os.clock()-t.renderedAt
            -- The view anchor also rotates with actor yaw. Confirm the
            -- capsule itself moved the required distance independently.
            local travel=(px-last.px)^2+(py-last.py)^2+mz^2
            if travel>=25^2 and travel<=36^2 and elapsed>0 and elapsed<=.125 then
                ok,tracked,offset,ox,oy,oz=pcall(stillTracked,t,last,s)
                if ok and tracked and (ex-ox)^2+(ey-oy)^2+(ez-oz)^2<=3.5^2 then
                    gap,lift=localGap,true
                    t.liftTicks=(t.liftTicks or 0)+1
                end
            end
        end
        t.cameraGap,t.cameraAngle,t.cameraRawGap=gap,turn,raw
        -- Modest hysteresis only after the manager has confirmed tracking.
        -- A rejected pose or a cut cannot establish a fresh lock.
        t.cameraReady=gap<=(was and 3.5 or 2) and turn<=1.5
        -- During a long UB11 tick the manager's impact roll can put the
        -- observed POV just outside the limit even while the component is
        -- still in bounds. Only investigate that margin on a stationary pawn.
        local margin=gap>3.5
        if was and (gap<=3.5 or gap<=4 and movement<=.25) and turn>1.5 and turn<=9 and (t.shakeTicks or 0)<32
            and t.previousObserved and angle(observed,t.previousObserved)>.001 then
            local now=os.clock()
            local hit=t.hitFrame and t.familyFrame-t.hitFrame<=22 and now-t.hitTime<=.36
            local dp,dy,dr=wrap(s.pitch-last.pitch),wrap(s.yaw-last.yaw),wrap(s.roll-last.roll)
            local roll=math.abs(dr)
            local rocking=roll>=.6 and roll<10 and math.abs(last.pitch)<75
                and (math.abs(dp)>.15 or math.abs(dy)>.15)
            local elapsed=now-t.renderedAt
            if not lift and (not margin or rocking and elapsed>=.050 and elapsed<=.125) then
                ok,tracked,offset,ox,oy,oz=pcall(stillTracked,t,last,s)
                if margin and ok and tracked then
                    -- Remove just the measured manager displacement. The
                    -- tracked component itself must meet the original limit.
                    tracked=offset>=.20^2 and offset<=1.5^2 and
                        (ex-ox)^2+(ey-oy)^2+(ez-oz)^2<=3.5^2
                end
            end
            -- The POV modifier can precede health polling and keep running
            -- at the health floor. A blast may also roll a stationary
            -- camera about its optical centre, with no translation at all.
            if not t.shakeTicks or t.shakeTicks==0 then t.shakeStart=now end
            local coupled=ok and tracked and offset>=.20^2 and (t.shakeTicks or 0)>=2
            if coupled or rocking then t.shakeUntil=now+.10 end
            local strong=hit or (t.shakeUntil and now<t.shakeUntil)
            if ok and tracked and now-t.shakeStart<=.45
                and (strong or (turn<=5 and (t.shakeTicks or 0)<16)) then
                -- Neither exception can renew its own acceptance window.
                if not lift and not margin and rocking and offset>=.20^2 then wave(t,now,dp,dy,dr,ox,oy,oz) end
                t.cameraReady=true
                t.shakeTicks=(t.shakeTicks or 0)+1
                if margin and not t.marginSeen then
                    t.marginSeen=true
                    print(("[RCVR2] FAMILY slow impact gap_cm=%.3f offset_cm=%.3f elapsed_ms=%.1f\n")
                        :format(gap,math.sqrt(offset),elapsed*1000))
                end
                if not t.shakeSeen or (turn>5 and not t.strongSeen) then
                    t.shakeSeen=true
                    if turn>5 then t.strongSeen=true end
                    print(("[RCVR2] FAMILY shake tracked gap_cm=%.3f turn_deg=%.3f hit=%d roll=%.3f\n"):format(gap,turn,hit and 1 or 0,roll))
                end
            end
        else
            t.shakeTicks,t.shakeUntil,t.shakeAnchor=0,nil,nil
        end
        if lift and t.cameraReady and not t.liftSeen then
            t.liftSeen=true
            print(("[RCVR2] FAMILY capsule impact move=%.3f vertical=%.3f local=%.3f turn_deg=%.3f\n")
                :format(movement,mz,localGap,turn))
        end
        t.previousObserved=observed
        t.cameraMisses=t.cameraReady and 0 or t.cameraMisses+1
        if t.familyFrame<=2 or t.familyFrame%240==0 or t.cameraMisses==1 or t.cameraMisses==6 or was~=t.cameraReady then
            print(("[RCVR2] FAMILY camera frame=%d ready=%d gap_cm=%.3f turn_deg=%.3f misses=%d "
                .."dXYZ=%.3f,%.3f,%.3f dPYR=%.3f,%.3f,%.3f want=%.2f,%.2f,%.2f seen=%.2f,%.2f,%.2f "
                .."pawn=%s comp=%s rel=%s cache=%s target=%s raw=%.3f local=%.3f move=%.3f gain=%.3f\n")
                :format(t.familyFrame,t.cameraReady and 1 or 0,gap,turn,t.cameraMisses,
                    s.x-last.x,s.y-last.y,s.z-last.z,wrap(s.pitch-last.pitch),wrap(s.yaw-last.yaw),
                    wrap(s.roll-last.roll),last.x,last.y,last.z,s.x,s.y,s.z,("%.2f,%.2f,%.2f"):format(px,py,pz),
                    readLog(componentPosition,t),readLog(relativePosition,t),readLog(cachePosition,t),
                    readLog(targetPosition,t),raw,localGap,movement,last.gain))
        end
        if gap>350 or t.cameraMisses>=6 then return false,"family_camera_diverged" end
    end
    s.x,s.y,s.z=bx,by,bz
    s.yaw,s.pitch,s.roll=wrap(yaw+t.yaw),wrap(pitch+t.pitch),t.roll
    if not pose(s) then return false,"family_base_invalid" end
    s.capsuleX,s.capsuleY,s.capsuleZ=px,py,pz
    t.shot=s
    return true,nil,t.cameraReady
end
function M.base(t,s)
    if not t or t~=lease then return false,"family_inactive",false end
    local ok,done,err,ready=pcall(base,t,s)
    if not ok or not done then
        t.cameraReady=false
        return false,ok and err or "family_base "..tostring(done),false
    end
    return done,nil,ready
end
local function mounted(t)
    local c=t.c
    return live(c) and c.bIsBeingDestroyed~=true and live(t.pawn) and same(c:GetOwner(),t.pawn)
        and live(t.parent) and same(c:GetAttachParent(),t.parent)
        and c:GetAttachSocketName():ToString()==t.socket
end
-- SceneCapture has its own post process settings. In Family the local pawn's
-- one camera feeds both eyes. Change just the three blur/noise effects, and
-- never increase BlendWeight (which would alter unrelated game effects).
local clarityFields={"MotionBlurAmount","SceneFringeIntensity","FilmGrainIntensity"}
local function restoreEffect(c,f)
    if not live(c) or c.bIsBeingDestroyed==true then return true end
    local settings=c.PostProcessSettings
    local value,enabled=settings[f.name],settings[f.flag]
    -- Don't undo a subsequent game override, even if just the flag changed.
    -- A failed setter can also leave only half of our own pair in place.
    if f.applied and (value~=0 or enabled~=true) then return true end
    if value~=0 and value~=f.value or enabled~=true and enabled~=f.enabled then return true end
    f.applied=false
    if enabled~=f.enabled then settings[f.flag]=f.enabled end
    if value~=f.value then settings[f.name]=f.value end
    settings=c.PostProcessSettings
    return settings[f.name]==f.value and settings[f.flag]==f.enabled
end
local function restoreClarity(t)
    if not t.effects then return true end
    for k,f in pairs(t.effects) do
        local ok,done=pcall(restoreEffect,t.c,f)
        if ok and done then t.effects[k]=nil end
    end
    return not next(t.effects)
end
local function applyClarity(t)
    local c=t.c
    local weight=c.PostProcessBlendWeight
    if not sane(weight) or weight<.99 or weight>1 then return "blend" end
    local settings=c.PostProcessSettings
    local fields={}
    for i,name in ipairs(clarityFields) do
        local flag="bOverride_"..name
        local value,enabled=settings[name],settings[flag]
        if not sane(value) or type(enabled)~="boolean" then return "unsupported" end
        fields[i]={name=name,flag=flag,value=value,enabled=enabled}
    end
    t.effects={}
    for i,f in ipairs(fields) do
        if f.value~=0 or not f.enabled then
            t.effects[i]=f
            if f.value~=0 then settings[f.name]=0 end
            if not f.enabled then settings[f.flag]=true end
            local check=c.PostProcessSettings
            if check[f.name]~=0 or check[f.flag]~=true then return "readback" end
            f.applied=true
        end
    end
    return "on"
end
-- ScreenPercentage affects the process, unlike the per-camera fields above.
-- Touch only the supported TAAU path. Never compete with a subsequent game
-- setting and never hold up camera recovery for an unavailable console API.
local scaleName="r.ScreenPercentage"
local function kismet()
    local lib=StaticFindObject("/Script/Engine.Default__KismetSystemLibrary")
    if live(lib) then return lib end
end
-- The adapter hint comes from the actual XR device. Borrow settings
-- only for the camera lifetime. Never overwrite the game's mode,
-- force boost or touch the player's saved graphics configuration.
local function restoreLatency(tx)
    local lib=kismet()
    if not lib then return end
    local value=lib:GetConsoleVariableIntValue(tx.key)
    if not sane(value) then return end
    if value~=tx.applied then return "external" end
    local pc,world=tx.pc,tx.world
    if not (live(world) and live(pc) and pc:IsLocalPlayerController()==true and same(pc:GetWorld(),world)) then
        if live(tx.instance) then
            world,pc=tx.instance,nil
        elseif lease and live(lease.world) and live(lease.pc) and lease.pc:IsLocalPlayerController()==true
           and same(lease.pc:GetWorld(),lease.world) then
            world,pc=lease.world,lease.pc
        else return end
    end
    lib:ExecuteConsoleCommand(world,tx.key.." "..tx.before,pc)
    if lib:GetConsoleVariableIntValue(tx.key)==tx.before then return "restored" end
end
function M.retryLatency()
    local tx=M.latencyPending
    if not tx or tx.nextAt and os.clock()<tx.nextAt then return end
    -- Restore each setting independently. A failed reflection command must not
    -- keep Reflex enabled, or drop the outstanding rollback during travel.
    local pending,external=nil,tx.external
    while tx do
        local nextTx=tx.nextTx
        local ok,result=pcall(restoreLatency,tx)
        if ok and result then
            print("[RCVR2] FAMILY latency "..tx.key.." "..result.."\n")
            external=external or result=="external"
        else
            if not tx.nextAt then print("[RCVR2] FAMILY latency restore_pending "..tx.key.."\n") end
            tx.nextAt,tx.nextTx=os.clock()+.5,pending
            pending=tx
        end
        tx=nextTx
    end
    M.latencyPending=pending
    if pending then pending.external=external
    elseif lease and lease.latencyDeferred then
        local mode=lease.latencyDeferred
        lease.latencyDeferred=nil
        if not external then M.startLatency(lease,mode) end
    end
end
local function releaseLatency(t,arenaOnly)
    -- Never resume a deferred policy on a camera being destroyed.
    if not arenaOnly then t.latencyDeferred=nil end
    if not t.arenaLease and (arenaOnly or not (t.latencyLease or t.queueLease)) then return end
    if not arenaOnly and t.latencyLease then
        t.latencyLease.nextTx=M.latencyPending
        M.latencyPending,t.latencyLease=t.latencyLease,nil
    end
    if not arenaOnly and t.queueLease then
        t.queueLease.nextTx=M.latencyPending
        M.latencyPending,t.queueLease=t.queueLease,nil
    end
    if t.arenaLease then
        t.arenaLease.nextTx=M.latencyPending
        M.latencyPending,t.arenaLease=t.arenaLease,nil
    end
    if M.latencyPending then M.retryLatency() end
end
local function setting(t,key,from,to)
    local ok,instance=pcall(function()
        return StaticFindObject("/Script/Engine.Default__GameplayStatics"):GetGameInstance(t.world)
    end)
    return {key=key,before=from,applied=to,world=t.world,pc=t.pc,instance=ok and instance or nil}
end
-- Set false to disable only the UB11 optimization. No polling, quality
-- changes or persistence. Only this software Lumen path was benchmarked.
local arenaAsync=true
local function applyArena(t,lib)
    if t.pawnClass~="CH_FPPCharacter_DLC_C" or
        t.world:GetFullName()~="World /Game/Maps/DLC/DLC_L11_Final_ALL.DLC_L11_Final_ALL" then return end
    local key="r.Lumen.Reflections.AsyncCompute"
    if lib:GetConsoleVariableIntValue("r.RayTracing")~=0 or
       lib:GetConsoleVariableIntValue("r.Lumen.HardwareRayTracing")~=0 or
       lib:GetConsoleVariableIntValue("r.RDG.AsyncCompute")~=1 or
       lib:GetConsoleVariableIntValue("r.Lumen.AsyncCompute")~=1 or
       lib:GetConsoleVariableIntValue("r.Lumen.Reflections.Allow")~=1 or
       lib:GetConsoleVariableIntValue(key)~=0 then return end
    t.arenaLease=setting(t,key,0,1)
    lib:ExecuteConsoleCommand(t.world,key.." 1",t.pc)
    if lib:GetConsoleVariableIntValue(key)~=1 then return "rejected" end
    print("[RCVR2] FAMILY latency "..key.."=1\n")
end
local function applyPolicy(t,lib,mode,slot)
    local key,from,to="r.OneFrameThreadLag",1,0
    if mode==2 then
        if lib:GetConsoleVariableIntValue("t.Streamline.Reflex.Mode")~=1 or
           lib:GetConsoleVariableIntValue("t.Streamline.Reflex.Auto")~=1 then return "game policy" end
        key,from,to="t.Streamline.Reflex.Enable",0,1
    end
    local current=lib:GetConsoleVariableIntValue(key)
    if current~=from then return "unchanged",current==to and lib end
    t[slot]=setting(t,key,from,to)
    lib:ExecuteConsoleCommand(t.world,key.." "..to,t.pc)
    if lib:GetConsoleVariableIntValue(key)~=to then return "rejected" end
    return key.."="..to,lib
end
local function applyLatency(t,mode)
    local lib=kismet()
    if not lib then return "unavailable" end
    if mode~=3 then return applyPolicy(t,lib,mode,"latencyLease") end
    -- Hybrid is opt-in. If Reflex is disallowed or the second write
    -- fails, leave neither change behind. Never take ownership of an
    -- already-enabled CVar.
    local first,reflex=applyPolicy(t,lib,2,"latencyLease")
    if not reflex then return first end
    local second,short=applyPolicy(t,lib,1,"queueLease")
    if not short then return "rejected" end
    return "hybrid "..first.." "..second,lib
end
function M.startLatency(t,mode)
    if t~=lease or not t or t.latencyChecked or (mode~=1 and mode~=2 and mode~=3) then return end
    if M.latencyPending then t.latencyDeferred=mode;return end
    t.latencyChecked=true
    local ok,result,enabled=pcall(applyLatency,t,mode)
    if not ok or result=="rejected" then releaseLatency(t)
    elseif arenaAsync and (mode==2 or mode==3) and enabled then
        local active,why=pcall(applyArena,t,enabled)
        if not active or why=="rejected" then releaseLatency(t,true) end
    end
    print("[RCVR2] FAMILY latency "..(ok and result or "unavailable").."\n")
end
-- Both options are off unless explicitly requested by the Family host.
-- The host qualifies the GPU. Keep the game's VRAM cap, mip policy and
-- upscaler intact, and do not claim a setting it already owns.
local textures={key="r.Streaming.PoolSize",target=2560,slot="textureLease",state="textureRequest"}
local filter={key="r.TemporalAACatmullRom",target=1,slot="taaLease",state="taaRequest"}
local function applyGraphic(t,option)
    local lib=kismet()
    if not lib then return "unavailable" end
    local key=option.key
    local before=lib:GetConsoleVariableIntValue(key)
    if not sane(before) or before%1~=0 then return "unavailable" end
    if option==textures then
        if before<=0 or before>=option.target then return "unchanged" end
        if lib:GetConsoleVariableIntValue("r.TextureStreaming")~=1 or
           lib:GetConsoleVariableIntValue("r.Streaming.LimitPoolSizeToVRAM")~=1 or
           lib:GetConsoleVariableIntValue("r.Streaming.UseFixedPoolSize")~=0 then return "pool_policy" end
    else
        if before~=0 then return "unchanged" end
        if lib:GetConsoleVariableIntValue("r.AntiAliasingMethod")~=2 or
           lib:GetConsoleVariableIntValue("r.NGX.DLSS.Enable")~=0 or
           lib:GetConsoleVariableIntValue("r.FidelityFX.FSR2.Enabled")~=0 or
           lib:GetConsoleVariableIntValue("r.FidelityFX.FSR3.Enabled")~=0 then return "other_aa" end
        local scale=lib:GetConsoleVariableFloatValue(scaleName)
        if not sane(scale) or scale<99 then return "scale" end
    end
    -- Capture before executing. A reflected write may throw after it took effect.
    t[option.slot]=setting(t,key,math.floor(before),option.target)
    lib:ExecuteConsoleCommand(t.world,key.." "..option.target,t.pc)
    local value=lib:GetConsoleVariableIntValue(key)
    if value~=option.target then
        if value==before then t[option.slot]=nil end
        return "rejected"
    end
    return ("applied=%d old=%d"):format(value,before)
end
local function requestGraphic(t,option,enabled)
    local slot,state=option.slot,option.state
    if enabled then
        if t[state] then return end
        if M.graphicsPending and M.graphicsPending[slot] then
            t[state]="deferred"
            return
        end
        t[state]="checked"
        local ok,result=pcall(applyGraphic,t,option)
        print("[RCVR2] FAMILY graphics "..option.key.." "..(ok and result or "unavailable").."\n")
        if ok and result~="rejected" then return end
    else
        t[state]=nil
    end
    if t[slot] then
        M.graphicsPending=M.graphicsPending or {}
        M.graphicsPending[slot],t[slot]=t[slot],nil
    end
end
local function retryGraphic(option)
    local slot,state=option.slot,option.state
    local tx=M.graphicsPending[slot]
    if not tx or tx.nextAt and os.clock()<tx.nextAt then return end
    -- Same guarded integer rollback as the latency policy, with separate
    -- transactions so travel or a failed setter cannot block the other option.
    local ok,result=pcall(restoreLatency,tx)
    if not ok or not result then
        if not tx.nextAt then print("[RCVR2] FAMILY graphics "..tx.key.." restore_pending\n") end
        tx.nextAt=os.clock()+.5
        return
    end
    M.graphicsPending[slot]=nil
    print("[RCVR2] FAMILY graphics "..tx.key.." "..result.."\n")
    if lease and lease[state]=="deferred" then
        if result=="external" then lease[state]="checked"
        else
            lease[state]=nil
            requestGraphic(lease,option,true)
        end
    end
end
function M.retryGraphics()
    if not M.graphicsPending then return end
    retryGraphic(textures)
    retryGraphic(filter)
    if not next(M.graphicsPending) then M.graphicsPending=nil end
end
function M.startGraphics(t,texture,taa)
    if not t or t~=lease then return end
    requestGraphic(t,textures,texture==true)
    requestGraphic(t,filter,taa==true and t.familyScale~=80)
    if M.graphicsPending then M.retryGraphics() end
end
-- The host may explicitly request this only for regular RC at a verified
-- 72 Hz. t.MaxFPS is process-wide and floating point, even when integral.
local fpsName="t.MaxFPS"
local function restorePacing(tx)
    local lib=kismet()
    if not lib then return end
    local current=lib:GetConsoleVariableFloatValue(fpsName)
    if not sane(current) then return end
    if current~=tx.applied then return "external" end
    local pc,world=tx.pc,tx.world
    if not (live(world) and live(pc) and pc:IsLocalPlayerController()==true and same(pc:GetWorld(),world)) then
        if live(tx.instance) then
            world,pc=tx.instance,nil
        elseif lease and live(lease.world) and live(lease.pc) and lease.pc:IsLocalPlayerController()==true
           and same(lease.pc:GetWorld(),lease.world) then
            world,pc=lease.world,lease.pc
        else return end
    end
    lib:ExecuteConsoleCommand(world,fpsName.." 0",pc)
    if lib:GetConsoleVariableFloatValue(fpsName)==tx.before then return "restored" end
end
function M.retryPacing()
    local tx=M.pacingPending
    if not tx or tx.nextAt and os.clock()<tx.nextAt then return end
    local ok,result=pcall(restorePacing,tx)
    if not ok or not result then
        if not tx.nextAt then print("[RCVR2] FAMILY pacing restore_pending\n") end
        tx.nextAt=os.clock()+.1
        return
    end
    M.pacingPending=nil
    print("[RCVR2] FAMILY pacing "..result.."\n")
    -- Do not write during travel. A new camera needs its own confirmed
    -- gameplay pose, and a user override cancels this camera's request.
    if lease and lease.pacingState=="waiting" then
        lease.pacingState=result=="restored" and "armed" or nil
    end
end
local function releasePacing(t)
    if not t.pacingLease then return end
    M.pacingPending,t.pacingLease=t.pacingLease,nil
    M.retryPacing()
end
local function applyPacing(t)
    if t.pawnClass~="CH_FPPCharacter_C" or not t.borrowed or not mounted(t)
        or t.pawn.bIsLocalViewTarget~=true or t.pawn.bInputEnabled~=true
        or t.pc.bIsPlayingMovie==true or t.pc.bPlayingFullscreenVideo==true then return "view" end
    local world=t.world:GetFullName()
    if not world:match("^World /Game/Maps/L%d%d[_/]") or world:lower():find("menu",1,true) then return "map" end
    local statics=StaticFindObject("/Script/Engine.Default__GameplayStatics")
    if not live(statics) or statics:IsGamePaused(t.world)~=false then return "pause" end
    local lib=kismet()
    if not lib then return "unavailable" end
    if lib:GetConsoleVariableIntValue("r.VSync")~=0 then return "vsync" end
    if lib:GetConsoleVariableFloatValue(fpsName)~=0 then return "unchanged" end
    t.pacingLease=setting(t,fpsName,0,72)
    lib:ExecuteConsoleCommand(t.world,fpsName.." 72",t.pc)
    local current=lib:GetConsoleVariableFloatValue(fpsName)
    if current==72 then return "t.MaxFPS=72 old=0" end
    if current==0 then t.pacingLease=nil end
    return "rejected"
end
function M.startPacing(t,enabled)
    if not t or t~=lease then return end
    if enabled~=true then
        t.pacingRequested,t.pacingState=false,nil
        releasePacing(t)
    elseif not t.pacingRequested and t.pawnClass=="CH_FPPCharacter_C" then
        -- Called at camera creation or on an explicit host flag edge.
        -- Wait for the manager to confirm the tracked component first.
        t.pacingRequested=true
        t.pacingState=M.pacingPending and "waiting" or "armed"
    end
end
local function restoreScale(tx)
    local lib=kismet()
    if not lib then return end
    local current=lib:GetConsoleVariableFloatValue(scaleName)
    if not sane(current) then return end
    if current~=80 then return "external" end
    local pc,world=tx.pc,tx.world
    if not (live(world) and live(pc) and pc:IsLocalPlayerController()==true and same(pc:GetWorld(),world)) then
        if not live(tx.instance) then return end
        world,pc=tx.instance,nil
    end
    lib:ExecuteConsoleCommand(world,scaleName..(" %.9g"):format(tx.before),pc)
    if lib:GetConsoleVariableFloatValue(scaleName)==tx.before then return "restored" end
end
function M.retryScale()
    local tx=M.scalePending
    if not tx or tx.nextAt and os.clock()<tx.nextAt then return end
    local ok,result=pcall(restoreScale,tx)
    if ok and result then
        M.scalePending=nil
        print(("[RCVR2] FAMILY scale=%s old=%.9g\n"):format(result,tx.before))
    else
        if not tx.nextAt then print("[RCVR2] FAMILY scale=restore_pending\n") end
        tx.nextAt=os.clock()+.5
    end
end
local function releaseScale(t)
    if not t.scaleLease then return end
    M.scalePending,t.scaleLease=t.scaleLease,nil
    M.retryScale()
end
local function applyScale(t)
    if M.scalePending then return "pending" end
    local lib=kismet()
    if not lib then return "unavailable" end
    local before=lib:GetConsoleVariableFloatValue(scaleName)
    if not sane(before) or before<=80 or before>100 then return "range" end
    if lib:GetConsoleVariableIntValue("r.NGX.DLSS.Enable")~=0 then return "dlss" end
    if lib:GetConsoleVariableIntValue("r.AntiAliasingMethod")~=2 or
        lib:GetConsoleVariableIntValue("r.TemporalAA.Upsampling")~=1 then return "unsupported" end
    local ok,instance=pcall(function()
        return StaticFindObject("/Script/Engine.Default__GameplayStatics"):GetGameInstance(t.world)
    end)
    -- Save the old value before writing. A reflected setter can throw even
    -- after the engine has accepted the command.
    t.scaleLease={before=before,world=t.world,pc=t.pc,instance=ok and instance or nil}
    lib:ExecuteConsoleCommand(t.world,scaleName.." 80",t.pc)
    if lib:GetConsoleVariableFloatValue(scaleName)~=80 then return "readback" end
    return ("80 old=%.9g"):format(before)
end
local function render(t,s,head,left,right,cinematicFX,familyScale)
    if t.shot~=s or not own(s,t) then return false,"family_view_changed" end
    t.shot=nil
    if not (xyz(left) and xyz(right) and pose(head)) or distance(left,right)>15 then
        return false,"family_eyes"
    end
    local aim={x=.5*(left.x+right.x),y=.5*(left.y+right.y),z=.5*(left.z+right.z),
               pitch=head.pitch,yaw=head.yaw,roll=head.roll,q=quat(head)}
    if distance(head,aim)>20 or distance(s,aim)>320 then return false,"family_range" end
    local c=t.c
    if not t.borrowed then
        if not mounted(t) then return false,"family_mount_changed" end
        -- Game code writes the camera's relative position during Tick. Never
        -- reinterpret it as a level coordinate. Isolate only the rotation so
        -- a subsequent pawn turn cannot be added to the tracked yaw twice.
        t.borrowed=true
        if t.use then c.bUsePawnControlRotation=false end
        if not t.rot then c:SetAbsolute(t.loc,true,c.bAbsoluteScale) end
    end
    if c.bUsePawnControlRotation~=false or c.bAbsoluteLocation~=t.loc or not c.bAbsoluteRotation
        or not same(c:GetAttachParent(),t.parent) then return false,"family_camera_reclaimed" end
    aim.bx,aim.by,aim.bz=s.x,s.y,s.z
    aim.px,aim.py=s.capsuleX,s.capsuleY
    aim.dx,aim.dy,aim.dz=aim.x-s.x,aim.y-s.y,aim.z-s.z
    local gain=1
    if t.responseCount>=4 and t.response<.99 then
        -- Cap the correction even for extreme room-scale leans. Zero HMD
        -- displacement always gives exactly the neutral camera transform.
        local radius=math.sqrt(aim.dx^2+aim.dy^2+aim.dz^2)
        gain=math.min(1/t.response,1.35,1+2/math.max(radius,1))
    end
    aim.gain=gain
    local v={X=s.x+gain*aim.dx,Y=s.y+gain*aim.dy,Z=s.z+gain*aim.dz}
    c:K2_SetWorldTransform({Translation=v,Rotation=aim.q,Scale3D=t.scale},false,{},true)
    if not t.last then
        local raw=c:K2_GetComponentToWorld()
        local v=raw.Translation
        if distance(aim,{x=v.X,y=v.Y,z=v.Z})>.15 or angle(aim.q,raw.Rotation)>.25 then
            return false,"family_readback"
        end
    end
    -- Original effects leave the game's camera untouched. A live switch
    -- only releases these fields, never the tracked camera or avatar.
    if t.cinematicFX~=cinematicFX then
        local mode="original"
        if not cinematicFX then
            local ok,result=pcall(applyClarity,t)
            mode=ok and result or "unavailable"
        end
        if mode~="on" and not restoreClarity(t) then return false,"family_clarity_restore" end
        t.cinematicFX=cinematicFX
        print("[RCVR2] FAMILY clarity="..mode.."\n")
    end
    if t.familyScale~=familyScale then
        if familyScale==80 and t.taaRequest then
            requestGraphic(t,filter,false)
            if M.graphicsPending then M.retryGraphics() end
        end
        releaseScale(t)
        t.familyScale=familyScale
        local mode="original"
        if familyScale==80 then
            local ok,result=pcall(applyScale,t)
            mode=ok and result or "unavailable"
            if not ok or result=="readback" then releaseScale(t) end
        end
        print("[RCVR2] FAMILY scale="..mode.."\n")
    end
    t.last=aim
    t.renderedAt=os.clock()
    t.familyFrame=t.familyFrame+1
    if s.familyHit==true and t.cameraReady then
        t.hitFrame,t.hitTime=t.familyFrame,t.renderedAt
    end
    if t.pacingState=="armed" and t.cameraReady then
        t.pacingState=nil
        local ok,result=pcall(applyPacing,t)
        print("[RCVR2] FAMILY pacing "..(ok and result or "unavailable").."\n")
        if not ok or result=="rejected" then releasePacing(t) end
    end
    return true
end
function M.render(t,s,head,left,right,cinematicFX,familyScale)
    if not t or t~=lease then return false,"family_inactive",false end
    local ok,done,err=pcall(render,t,s,head,left,right,cinematicFX==true,familyScale==80 and 80 or 100)
    if not ok or not done then
        t.cameraReady=false
        return false,ok and err or "family_render "..tostring(done),false
    end
    return true,nil,false
end
function M.destroy(t)
    if not t or lease~=t then return true end
    M.startPacing(t,false)
    M.startGraphics(t,false,false)
    releaseLatency(t)
    releaseScale(t)
    t.cameraReady=false
    t.shot=nil
    local c=t.c
    if t.borrowed and live(c) and live(t.pawn) and c.bIsBeingDestroyed~=true and same(c:GetOwner(),t.pawn) then
        local clean=restoreClarity(t)
        local ok,attached=pcall(mounted,t)
        local restored=pcall(function()
            if c.bAbsoluteRotation==true and not t.rot then
                c:SetAbsolute(c.bAbsoluteLocation,t.rot,c.bAbsoluteScale)
            end
            if ok and attached then c:K2_SetRelativeTransform(t.relative,false,{},true) end
        end)
        local reset=pcall(function()
            if t.use and c.bUsePawnControlRotation==false then c.bUsePawnControlRotation=true end
        end)
        if not (ok and restored and reset and clean) then return false,"family_restore" end
        if attached and t.last then
            released={at=os.clock(),last=t.last,pawn=t.pawn,c=c,dx=t.dx,dy=t.dy,dz=t.dz,
                yaw=t.yaw,pitch=t.pitch,roll=t.roll}
        end
    end
    lease=nil
    return true
end
return M
