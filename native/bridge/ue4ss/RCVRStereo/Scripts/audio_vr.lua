-- Game-thread handling sounds. Only the VR body owns components. No new
-- shot or full reload sounds: those still belong to the stock weapon.
local M={}
local state
local function log(msg) print("[RCVR2] AUDIO "..msg.."\n") end
local function live(v) return v and v:IsValid()==true end
local function same(a,b) return live(a) and live(b) and (a==b or a:GetAddress()==b:GetAddress()) end
local function asset(folder,id,at,root)
    local pkg="/Game/Sound/"..(root and "" or "Robocop/")..(folder~="" and folder.."/" or "")..id
    local path=pkg.."."..id
    local class=(id:sub(-4)=="_Cue" or id:sub(1,3)=="SC_") and "SoundCue" or "SoundWave"
    return {path=path,pkg=pkg,id=id,name=(class.." "..path):lower(),at=at or 0}
end
-- Individual sounds and leading silence measured for 0.0.49 in both
-- editions (.qa/run-048/handling/timings.json). Leave a little pre-roll.
local movement="Robo_movement"
local pistol="Weapons/Auto9/Handling"
local pump="Weapons/Mossberg/Handling_Reload"
local common={
    -- Both games ship this randomised impact mixer and the short,
    -- non-dialogue soldier vocal. No audio is copied into the mod.
    punch=asset("","SC_BodyMeleeImpact",0,true),
    pain=asset("DLC1/SoldiersShouts","S_Grunt01",0,true),
    puncture=asset("Impacts/Enemy","Hit_EnemyBody_BloodSplatter_03"),
    edge=asset("Impacts/Enemy","Hit_Click_Sweetener_02"),
    cry=asset("DLC1/SoldiersShouts","S_Grunt02",0,true),
    magOut=asset(pistol,"S_Auto9_Reload_MagOut"),
    magIn=asset(pistol,"S_Auto9_Reload_MagIn",.555),
    rack=asset(pistol,"S_Auto9_Reload_Cock",.185),
    shellIn=asset(pump,"S_Mossberg_Reload_anim_Bullet_in_01",.20),
    pumpBack=asset(pump,"S_Mossberg_Reload_anim_Pomp_slide_01",.205),
    pumpHome=asset(pump,"S_Mossberg_Reload_anim_Cock",.105),
    arm=asset(movement,"S_Robo_arm_movement_subtle_01_500ms_Cue"),
    head=asset(movement,"S_Robo_head_movement_subtle_01_500ms_Cue"),
    spin=asset(movement,"S_Robo_Gun_Show_Cue"),
    spikeExtend=asset(movement,"S_RoboAvatar_DataSpike_Computer_IN_Cue"),
    spikeRetract=asset(movement,"S_RoboAvatar_DataSpike_Computer_OUT_Cue"),
    pickup=asset(movement,"S_Robo_PickUp_Gun_default_Cue"),
    drop=asset(movement,"S_Robo_Gun_drop_default_Cue")
}
local order={"magOut","magIn","rack","arm","spikeExtend","spikeRetract",
    "shellIn","pumpBack","pumpHome","punch","pain","spin","head","pickup","drop","puncture","edge","cry"}
local variants={}
local function waves(classes,folder,stem,out,into,rack)
    local parts={}
    local function add(kind,s)
        if s then
            parts[#parts+1]={key=kind,spec=asset("Weapons/"..folder,stem..s[1],s[2])}
        end
    end
    add("magOut",out);add("magIn",into);add("rack",rack)
    for id in classes:gmatch("%S+") do variants["WP_"..id.."_C"]=parts end
end
waves("SteyrAUG","AUG_Steyr/Reload_Handling","S_AUG_Steyr_Reload_anim_",
    {"MagOut_01",.85},{"MagIn_01",.86},{"CockInOut_01",.10})
waves("BarrettM82_Sniper BarrettM82_explosive","SniperRifle/Reload_Handling","S_BerrettM82_Reload_anim_",
    {"MagOut_01",.17},{"MagIn_01",.75},{"Pull_01",.935})
waves("HK21","HK21/Handling","S_WP_HK21_Reload_",
    {"short_MagOut_01",.445},{"short_MagIn_01",1.185},{"Cocking_01",.465})
waves("BrowningM60","Browning_M60/Handling_Reload","S_BrowningM60_Reload_anim_",
    {"LockOut_01",.90},{"LockIn_01",1.35})
waves("SterlingMk6","SterlingMk6/Handling","S_SMG_Mk6_Reload_",nil,nil,{"cocking_01",.31})
waves("SmgUzi","Uzi","S_Uzi_Reload_anim_",nil,nil,{"Cock_back_01",1.135})
waves("DesertEagle","Desert_Eagle","S_DesertEagle_Reload_anim_",nil,nil,{"SlideCock_01",1.14})
waves("AKM","AKM_AK74","S_AKM_AK74_reloading_",nil,nil,{"cocking",.06})

local function matches(o,spec)
    return live(o) and o:GetFullName():gsub("%z+$",""):lower()==spec.name
end
-- Track only bank preparation and the first probe of a weapon variant.
-- The already-bound playback path does not read a timer or query the registry.
local function measured(b,op,key,start)
    local elapsed=os.clock()-start
    if elapsed>(b.peak or -1) then
        b.peak,b.peakOp,b.peakKey=elapsed,op,key
        if elapsed>=.005 then log(("slow op=%s clip=%s ms=%.2f"):format(op,key,elapsed*1000)) end
    end
    return elapsed
end
local function timing(b)
    return (" max_ms=%.2f op=%s clip=%s"):format((b.peak or 0)*1000,b.peakOp or "none",b.peakKey or "none")
end
local function data(spec)
    local add=EFindName.FNAME_Add
    return {PackageName=FName(spec.pkg,add),AssetName=FName(spec.id,add)}
end
local function resident(b,spec,key,known)
    local registry=b.registry
    -- For early input and optional weapon variants, never force a package
    -- load. An unsuccessful global object search can cost a whole UE tick.
    if live(registry) and EFindName and registry.IsAssetLoaded then
        local start=os.clock()
        local ready=registry:IsAssetLoaded(data(spec))
        measured(b,"IsAssetLoaded",key,start)
        if not ready then return end
    elseif not known and common[key] then return end
    local start=os.clock()
    local o=StaticFindObject(spec.path)
    measured(b,"find-ready",key,start)
    if matches(o,spec) then return o end
end
local function loadClip(b,registry,key)
    local spec=common[key]
    local obj
    -- Same FAssetData shape as UE4SS's UE5.1+ BPModLoader. Only paths in
    -- the short fixed list above may cause a package load. GetAsset already
    -- returns an existing object. Do not first try a negative global lookup.
    local start=os.clock()
    if live(registry) and EFindName then
        obj=registry:GetAsset(data(spec))
        measured(b,"GetAsset",key,start)
    elseif LoadAsset then
        obj=LoadAsset(spec.path)
        measured(b,"LoadAsset",key,start)
    else
        obj=StaticFindObject(spec.path)
        measured(b,"find-fallback",key,start)
    end
    if matches(obj,spec) then return obj end
end
local registryPath="/Script/AssetRegistry.Default__AssetRegistryHelpers"
local function inputBusy(p)
    return p.a or p.b or p.x or p.y or p.r3 or p.leftLost or p.rightLost
        or (p.leftTrigger or 0)>.15 or (p.rightTrigger or 0)>.15
        or math.abs(p.lx or 0)>.2 or math.abs(p.ly or 0)>.2
        or math.abs(p.rx or 0)>.2 or math.abs(p.ry or 0)>.2
end
-- Game thread only. Resolve at most one missing package per idle sample
-- while in the menu or during the existing pre-avatar startup window.
-- Do not retain UObjects across travel. The new body's bank must find each
-- clip again before it attaches an owned component, even after a warmup.
local warm
function M.prewarm(s,p,menu)
    if p.preview or (p.flags&10)~=0 or not s.worldId or not p.token
        or not (p.armInput or menu and p.menu) or inputBusy(p) then return end
    if menu and p.menu and ((p.menu.bits or 0)&1~=0 or (p.menu.tab or 0)~=0) then return end
    if not warm or warm.token~=p.token or warm.world~=s.worldId or warm.pawn~=s.pawnId
        or warm.menu~=menu then
        warm={token=p.token,world=s.worldId,pawn=s.pawnId,menu=menu,index=1,ready=0,known={}}
    end
    local q=warm
    if q.index>#order or q.nextAt and p.ns<q.nextAt then return end
    local key=order[q.index]
    q.index=q.index+1
    local start=os.clock()
    local registry=StaticFindObject(registryPath)
    measured(q,"registry",key,start)
    local ok,cue=pcall(loadClip,q,registry,key)
    if ok and cue then q.known[key]=true;q.ready=q.ready+1 end
    -- Never wait for this bank before starting the avatar. A slow or
    -- missing package leaves the other sounds to the existing idle pass.
    q.nextAt=p.ns+((not ok or os.clock()-start>=.005) and 35000000 or 1)
    if q.index>#order then
        log(("warm ready=%d/%d"):format(q.ready,#order)..timing(q))
    end
end
local function owns(b,v)
    return live(v.pin) and same(b.actor,v.pin:GetOwner()) and matches(v.pin.Sound,v.spec)
end
local function prepare(b,key,residentOnly)
    if b.clips[key] then return b.clips[key].pin~=nil end
    local spec=common[key]
    local cue
    if residentOnly then cue=resident(b,spec,key,b.known and b.known[key])
    else cue=loadClip(b,b.registry,key) end
    if not cue then return false end
    local entry={spec=spec,cue=cue}
    b.clips[key]=entry
    if live(b.cls) and live(b.actor) and not same(b.actor,b.pawn) then
        local t={Translation={X=0,Y=0,Z=0},Rotation={X=0,Y=0,Z=0,W=1},Scale3D={X=1,Y=1,Z=1}}
        local start=os.clock()
        local pin=b.actor:AddComponentByClass(b.cls,false,t,false)
        measured(b,"AddComponentByClass",key,start)
        if live(pin) and same(b.actor,pin:GetOwner()) then
            pin:SetAutoActivate(false)
            pin:Stop()
            start=os.clock()
            pin:SetSound(cue)
            measured(b,"SetSound",key,start)
            if matches(pin.Sound,spec) then entry.pin=pin end
        end
    end
    return entry.pin~=nil
end
local function prime(b,now)
    if not b.index or now<(b.nextAt or 0) then return end
    local key=order[b.index]
    local start=os.clock()
    local ok,pinned=pcall(prepare,b,key)
    b.nextAt=(not ok or os.clock()-start>=.005) and now+35000000 or nil
    if ok and pinned then b.count=b.count+1
    else log(key.." "..(ok and "not pinned" or tostring(pinned))) end
    if b.index<#order then b.index=b.index+1
    else
        b.index=nil
        log(("bank %d/%d pinned"):format(b.count,#order)..timing(b))
    end
end
-- Weapon-specific recordings only come from packages the game has already
-- loaded. Probe each once while idle, including failed lookups, and fall
-- back to the short common recordings if the weapon package is unloaded.
local function probe(b,class)
    local options=variants[class]
    if not options then return end
    local list=b.byClass[class]
    if not list then list={index=1};b.byClass[class]=list end
    if not list.index then return end
    local row=options[list.index]
    list.index=list.index<#options and list.index+1 or nil
    local ok,cue=pcall(resident,b,row.spec,class)
    if ok and cue then
        list[row.key]={cue=cue,spec=row.spec}
        if class=="WP_BrowningM60_C" and row.key=="magOut" then list.rack=list.magOut end
    end
end
local function stop(b,v)
    if v and v.used and v.pin and owns(b,v) then v.pin:Stop();v.used=nil end
end
local function play(b,v,gain,pitch,interruptible)
    if not v then return false end
    local pin=v.pin
    if pin then
        if not owns(b,v) then return false end
    elseif interruptible or not (matches(v.cue,v.spec) and live(b.lib) and live(b.pawn)) then
        return false
    end
    local at=v.spec.at
    if at>0 then
        local duration=v.cue.Duration
        if type(duration)=="number" and duration<at+.09 then at=0 end
    end
    if pin then
        pin:SetVolumeMultiplier(gain)
        pin:SetPitchMultiplier(pitch)
        pin:Play(at)
        v.used=true
    else
        b.lib:PlaySound2D(b.pawn,v.cue,gain,pitch,at,nil,b.pawn,false)
    end
    return true
end
local function send(s,key,gain,pitch,voice,interruptible)
    local b=s.bank
    local label=voice or key
    local alt=b.byClass[s.class]
    local v=alt and alt[key]
    local ok,sent
    if v then ok,sent=pcall(play,b,v,gain,pitch,interruptible) end
    if not (ok and sent) then
        -- A warm clip must be playable on the very first live pose, even
        -- if the idle pass has not reached it yet. Never load on an edge.
        if b.index and not b.clips[key] and common[key] and not b.tried[key] then
            b.tried[key]=true
            pcall(prepare,b,key,true)
        end
        v=b.clips[key]
        ok,sent=pcall(play,b,v,gain,pitch,interruptible)
    end
    if not b.reported[label] and (ok and sent or not b.index) then
        log(label..(ok and sent and " sent" or " unavailable"))
        b.reported[label]=true
    end
    if ok and sent then
        s.quiet=s.ns+350000000
        return v
    end
end
local function tray(s,hip)
    if s.hip~=hip then s.hip,s.edge=hip,nil end
    if not hip then return end
    local f=hip.amount
    if f==0 then s.edge="open";return end
    if f==1 then s.edge="close";return end
    if s.edge=="open" and hip.open and f>=.06 then
        send(s,"arm",.36,1.24,"open")
    elseif s.edge=="close" and not hip.open and f<=.90 then
        send(s,"arm",.32,.88,"close")
    else return end
    -- The longer Gun_Show cue belongs only to a spinning weapon.
    s.edge=nil
end
local function speaking(hp)
    return live(hp) and hp.Health>0 and hp:IsAlive()==true and (not hp.IsFainted or hp:IsFainted()~=true)
end
-- A confirmed new penetration, never the extended state or a contact tick.
-- Use the game's wet body layer and the short metallic transient separately.
-- Stopping a vocal must not truncate the impact on the very same frame.
function M.stab(alive,ns,hp)
    local s=state
    if not s or type(ns)~="number" or not s.ns or ns<s.ns or ns-s.ns>200000000
        or s.lastStab and ns<=s.lastStab then return end
    s.lastStab=ns
    pcall(stop,s.bank,s.bank.clips.cry)
    pcall(stop,s.bank,s.bank.clips.pain)
    s.voice,s.voiceEnd,s.vocal=nil,nil,nil
    local tone=s.altStab and .92 or 1.04
    s.altStab=not s.altStab
    if not send(s,"puncture",1.14,tone) then send(s,"punch",.74,.90) end
    send(s,"edge",.53,tone*1.08)
    if alive~=true then return end
    local key=s.altStab and "cry" or "pain"
    if not send(s,key,.76,tone,nil,true) then
        if key=="pain" or not send(s,"pain",.74,tone,nil,true) then return end
        key="pain"
    end
    s.voice,s.voiceEnd,s.vocal=hp,ns+890000000,key
end
local function melee(s,ctx)
    local event=ctx.hitCue
    ctx.hitCue=nil
    if s.voiceEnd then
        local ok,alive=true,true
        if s.voice then ok,alive=pcall(speaking,s.voice) end
        if not ok or not alive or s.ns>=s.voiceEnd or event then
            pcall(stop,s.bank,s.bank.clips[s.vocal or "pain"])
            s.voice,s.voiceEnd,s.vocal=nil,nil,nil
        end
    end
    if not event then return end
    send(s,"punch",.85,.96+event.power*.07)
    if event.final then
        -- Only a confirmed live-to-dead edge can emit this short grunt.
        -- A following physical contact interrupts it even on the next tick.
        if send(s,"pain",.55,1.03,nil,true) then s.voiceEnd=s.ns+380000000 end
    elseif event.hp then
        local ok,alive=pcall(speaking,event.hp)
        if ok and alive and send(s,"pain",.59,1.05-event.power*.13,nil,true) then
            s.voice,s.voiceEnd=event.hp,s.ns+900000000
        end
    end
end
local function turn(s,w)
    local rotation=w and w.held and w.spinning and w.rotation
    local serial=rotation and rotation.turnSerial
    if s.rotation==rotation and s.serial==serial then return end
    s.rotation,s.serial=rotation,serial
    if s.spin then pcall(stop,s.bank,s.spin);s.spin=nil end
    if serial then s.spin=send(s,"spin",.34,1.12,nil,true) end
end
local function movement(a,b,h,k)
    local x,y,z=a.x-b.x,a.y-b.y,a.z-b.z
    local d=x*x+y*y+z*z
    if d>86*86 then return 0 end
    x,y,z=x-h.x+k.x,y-h.y+k.y,z-h.z+k.z
    return math.min(d,x*x+y*y+z*z)/(4.8*4.8)
end
-- Sample the raw tracking-space poses at ~13 Hz. Walking, turning with
-- the stick and IK corrections do not drive these quiet servo sounds.
local function ambient(s,p)
    local now=p.ns
    if now-s.prevNs<74000000 then return end
    local dt=(now-s.prevNs)*1e-9
    local a,b=s.old,p.pose
    s.old,s.prevNs=b,now
    if not (a and b and a[1] and a[4] and a[5] and b[1] and b[4] and b[5])
        or dt>.125 or now<s.quiet then return end
    local h,k=a[1],b[1]
    local yaw=(h.yaw-k.yaw+180)%360-180
    local pitch=h.pitch-k.pitch
    if math.abs(k.pitch)>75 then yaw=0 end
    local scale=(.08/dt)^2
    local head=(yaw*yaw+pitch*pitch)*scale/(6.6*6.6)
    if head>64 then return end
    local arms=math.max(movement(a[4],b[4],h,k),movement(a[5],b[5],h,k))*scale
    local kind=head>=1 and head>=arms*.72 and "head" or arms>=1 and "arm" or nil
    if not kind or now<(s[kind] or 0) then return end
    local amount=math.min(1,(math.sqrt(kind=="arm" and arms or head)-1)*.52)
    send(s,kind,(kind=="arm" and .14 or .11)+amount*.07,.96+.10*amount)
    s[kind],s.quiet=now+780000000,now+500000000
end
function M.reset()
    local s=state
    state=nil
    if s then
        for _,v in pairs(s.bank.clips) do pcall(stop,s.bank,v) end
    end
end
function M.step(ctx,w,stats)
    local p,body=ctx.p,ctx.body
    -- Fire accepts tracked samples up to 120 ms apart. A slow render
    -- frame in this range must neither stop the voices nor eat an edge.
    if not p.armInput or p.preview or ctx.dt<.001 or ctx.dt>.12 or not body then
        if state then M.reset() end
        return
    end
    if state and (state.body~=body or state.token~=p.token) then M.reset() end
    if not state then
        local actor,pawn=body.actor,ctx.s.pawn
        if not (live(actor) and live(pawn)) or same(actor,pawn) then return end
        body.soundBank=body.soundBank or {
            actor=actor,pawn=pawn,index=1,count=0,clips={},byClass={},reported={},tried={},
            known=warm and warm.world==ctx.s.worldId and warm.pawn==ctx.s.pawnId and warm.token==p.token and warm.known,
            cls=StaticFindObject("/Script/Engine.AudioComponent"),
            lib=StaticFindObject("/Script/Engine.Default__GameplayStatics"),
            registry=StaticFindObject(registryPath)}
        state={body=body,token=p.token,bank=body.soundBank,quiet=p.ns+340000000,prevNs=p.ns}
    end
    local s=state
    if s.ns and p.ns<=s.ns then return end
    s.ns=p.ns
    local b=s.bank
    s.class=w and w.class
    local impact=ctx.hitCue or ctx.wallHit or ctx.handGrab or s.lastStab==p.ns
    if ctx.hitCue or s.voiceEnd then melee(s,ctx) end
    local reload=stats and stats.cue
    -- A sparse sample may both reach the stop and release the pump.
    -- Space the two sounds by the mechanical return, without delaying
    -- the shot or replaying a pending click after a swap or tracking loss.
    if s.home then
        local age=p.ns-s.home
        if reload or not w or w~=s.weapon or not w.held or w.class~=s.homeClass
            or not stats or p.leftLost or p.rightLost or age>120000000 then
            s.home=nil
        elseif age>=34000000 then
            s.home=nil
            send(s,"pumpHome",.96,1)
        end
    end
    if reload then send(s,reload,.96,1) end
    if reload=="pumpBack" and stats.returnCue=="pumpHome" then
        s.home,s.homeClass=p.ns,s.class
    end
    local spike=ctx.spikeCue
    if spike=="spikeExtend" or spike=="spikeRetract" then
        if s.spike then pcall(stop,b,s.spike) end
        s.spike=send(s,spike,spike=="spikeExtend" and .48 or .43,1,nil,true)
    end
    if not ctx.s.murphy then
        tray(s,ctx.hip and ctx.hip.hip)
        turn(s,w)
    end
    local loose=w and w.sim and w.sim.mode=="free"
    if w and s.weapon==w and not w.docked then
        if loose and not s.loose and s.held then send(s,"drop",.38,1)
        elseif w.held and s.loose then send(s,"pickup",.45,1) end
    end
    s.weapon,s.loose,s.held=w,loose,w and w.held
    if ctx.dt>.055 or reload or spike or s.spin or (stats and (stats.busy or (stats.shots or 0)>0)) then
        s.quiet=p.ns+350000000
    elseif b.index then
        -- An early eject must not starve the first insert and rack. The
        -- empty slot is quiet even though the gun is still locked.
        if not impact and not inputBusy(p) and (not stats or not stats.locked or stats.reload=="empty") then
            prime(b,p.ns)
        end
    elseif stats and stats.locked then s.quiet=p.ns+350000000
    else
        probe(b,s.class)
        if not ctx.s.murphy then ambient(s,p) end
    end
end
return M
