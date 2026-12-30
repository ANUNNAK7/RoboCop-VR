-- Game-thread only. Use 0.0.49's exact map manifest and our existing
-- palm/weapon sweeps. Never read an FHitResult weak pointer, issue point
-- damage, call a death strategy or force a quest flag.
local Manifest,Glass,G=require("impact"),require("glass_vr"),require("grasp")
local M={}
local clear={R=0,G=0,B=0,A=0}
local function xyz(p)return {X=p.x,Y=p.y,Z=p.z} end
local function vec(p)return {x=p.X,y=p.Y,z=p.Z} end
local function copy(p)return {x=p.x,y=p.y,z=p.z} end
local function add(p,v,n)return {x=p.x+v.x*n,y=p.y+v.y*n,z=p.z+v.z*n} end
local function dot(a,b)return a.x*b.x+a.y*b.y+a.z*b.z end
local function d2(a,b)return (a.x-b.x)^2+(a.y-b.y)^2+(a.z-b.z)^2 end
local function valid(v)return v and v.x and v.y and v.z and dot(v,v)<1e17 end
local function unit(v)return valid(v) and math.abs(dot(v,v)-1)<.025 end
local function name(n)return (type(n)=="string" and n or n:ToString()):gsub("%z+$",""):lower() end
local function live(o)return o and o:IsValid()==true end
local function same(a,b)return live(a) and live(b) and (a==b or a:GetAddress()==b:GetAddress()) end
local function owned(c,a)return live(c) and c.bIsBeingDestroyed~=true and same(c:GetOwner(),a) end
local function state(s)
    if not s.impactState then s.impactState={groups={},retry={},effects={},pending={},nextFx=0} end
    return s.impactState
end
local function log(text)print("[RCVR2] IMPACT "..text.."\n") end
-- Fire and hand dispatchers isolate optional modules with pcall. Keep
-- useful failures visible without writing a line on every trigger poll.
local function note(s,id,reason)
    local k=state(s)
    k.notes=k.notes or {}
    if s.time<(k.notes[id] or 0) then return end
    k.notes[id]=s.time+2
    log(id.." "..tostring(reason):gsub("[\r\n]"," "):sub(1,180))
end
local function allowed(s,ctx)
    local p=ctx.p
    return p.armInput and not (p.preview or p.leftLost or p.rightLost or p.questWheel or ctx.noTouch)
        and ctx.dt>0 and ctx.dt<=.055 and live(s.pc) and live(s.pawn) and live(s.lib) and live(s.sys)
        and same(s.pc,s.pawn.Controller) and same(s.pc:GetViewTarget(),s.pawn)
        and s.pc:IsLookInputIgnored()==false and s.pc:IsLocalPlayerController()==true
        and s.pawn.bInputEnabled~=false and s.pawn.bIsLocalViewTarget~=false
        and s.pc.bShowMouseCursor~=true and s.pc.bIsPaused~=true and s.pc.bCinematicMode~=true
        and s.pc.bInCinematicMode~=true and s.pawn.bInCinematicMode~=true
end
local function trace(s,from,to,gun,actor,complex)
    local ignore={s.pawn,s.body.actor}
    if actor then ignore[#ignore+1]=actor end
    if gun then ignore[#ignore+1]=gun end
    local out={}
    local ok=s.sys:LineTraceSingle(s.pawn,xyz(from),xyz(to),0,complex,ignore,0,out,true,clear,clear,0)
    return ok,out
end
-- Pass only class strings to the two read-only manifest helpers. Their
-- UEVR-only actor, reflection and damage paths must never run in Native.
local byClass={actor=function(_,path)return true,true,path end}
local doors={}
for _,id in ipairs({"BP_InteractiveDoor_Base","BP_SingleDoor","BP_DoubleDoor","BP_DoubleDoor_Industrial"}) do
    doors["BlueprintGeneratedClass /Game/Blueprints/MapObjects/Interactives/Doors/"..id.."."..id.."_C"]=true
end
local function classify(a)
    local cls=a:GetClass():GetFullName():gsub("%z+$","")
    if doors[cls] then return "door" end
    if not cls:find("BlueprintGeneratedClass /Game/Blueprints/MapObjects/",1,true) then return end
    local id=Manifest.breakable(byClass,cls)
    if id=="B_BreachableWall" or id=="B_BreachableWallCourthouse_01" then return "wall" end
    return id
end
local function eligible(s,a)
    return live(a) and not same(a,s.pawn) and a.bHidden==false and a.bActorIsBeingDestroyed~=true
        and owned(a.RootComponent,a) and not live(a:GetAttachParentActor()) and not live(a:GetOwner())
        and same(s.lib:GetPlayerController(a,0),s.pc)
end
local function interact(s,a,tag,job)
    local pc=s.pawn.PawnInteractionComponent
    if job.speed<185 or not live(pc) or pc.bIsInteracting or pc.bAttemptingInteraction
        or pc:AreInteractionsBlocked()~=false or a.bOpening then return end
    local i
    if tag=="wall" then i=a.Breachable
    elseif a.bLocked==false and a.bInteractive==true and a.bClosed~=false then i=a.Interactive end
    if not owned(i,a) or i.bEnableInteractionPossibility~=true or i.bIsInteracting
        or i.bPerformSkillCheck or i.bCheckAttributeLevel or not i.OnFPPInteraction then return end
    if not Glass.reserve(a:GetAddress(),s.ns) then return end
    state(s).used=s.time+1.15
    i:OnFPPInteraction(s.pawn)
    log("interaction "..tag)
end
local function accept(s,job,a,tag)
    if not eligible(s,a) or classify(a)~=tag then return end
    -- Removing exactly this actor must turn the same short blocking
    -- ray into a clear one. Then verify vision from the real player.
    if trace(s,job.from,job.to,job.gun,a,job.complex)~=false
        or trace(s,s.eye,job.point,job.gun,a,false)~=false then return end
    job.done=true
    if tag=="wall" or tag=="door" then
        if job.source~="thrown" and s.time>=(state(s).used or 0) then interact(s,a,tag,job) end
        return
    end
    if a.bCanBeDamaged~=true or a.bBroken or a.Broken or a.bDestroyed or live(a.Controller)
        or not live(s.kind) then return end
    local hp=a.HealthComponent
    if not live(hp) then
        local named=a.Health
        if named and type(named)~="number" and live(named) then hp=named end
    end
    if live(hp) and (not owned(hp,a) or hp.bCanHealthBeDecreased==false
        or type(hp.Health)~="number" or not (hp.Health>0 and hp.Health<1e8)) then return end
    if not Glass.reserve(a:GetAddress(),s.ns) then return end
    local amount=math.min(1000,(job.speed*1.8-70)*4)
    local path="/Game/Blueprints/Weapons/DamageTypes/DMG_Projectiles_Big.DMG_Projectiles_Big_C"
    local heavy=StaticFindObject(path)
    if not live(heavy) or heavy:GetFullName():gsub("%z+$","")~="BlueprintGeneratedClass "..path then heavy=s.kind end
    local result=s.lib:ApplyDamage(a,amount,s.pc,s.pawn,heavy)
    log(("surface %s %s speed=%.0f dealt=%s"):format(job.source,tag,job.speed,tostring(result)))
end

-- One bounded class query per active tick, only following a real contact.
-- Actor candidates come from the same UE4SS FindAllOf path used in action.
local groups={"BP_PhysicalDestructibleGlass_Base_C","BP_PhysicalBase_C","BP_SkeletalDestr_Base_C","HealthComponent",
    "B_BreachableWall_C","BP_InteractiveDoor_Base_C","BP_Destructible_GlassWallBASE_01_C",
    "BP_PhysicalDestructiblePaper_Base_C","BP_ThrowableBreakableSkeletalMesh_C","BP_DestrLight_Base_C"}
local function candidates(s,id,point)
    local k=state(s)
    local cache=k.groups[id]
    if cache and s.time<cache.untilTime and d2(point,cache.center)<85^2 then
        if d2(point,cache.center)>12^2 then
            for _,v in ipairs(cache) do v.d=d2(point,v.p) end
            table.sort(cache,function(a,b)return a.d<b.d end)
            cache.center=copy(point)
        end
        return cache
    end
    local cls=groups[id]
    local list=FindAllOf(cls) or {}
    cache={untilTime=s.time+1.25,center=copy(point)}
    k.groups[id]=cache
    local comp=cls=="HealthComponent"
    for i=1,math.min(#list,comp and 192 or cls=="BP_PhysicalBase_C" and 256 or 112) do
        local o=list[i]
        if live(o) then
            local a=o
            if comp then a=o:GetOwner() end
            if live(a) then
                local p=vec(a:K2_GetActorLocation())
                local d=d2(p,point)
                if d<950^2 then
                    local ok,tag=pcall(classify,a)
                    if ok and tag then cache[#cache+1]={a=a,tag=tag,d=d,p=p} end
                end
            end
        end
    end
    table.sort(cache,function(a,b)return a.d<b.d end)
    return cache
end
local function surface(s,k,job)
    if s.time>job.expires or job.gun and not live(job.gun) then return end
    local hit,o=trace(s,job.from,job.to,job.gun,nil,job.complex)
    if hit==false and job.complex==false and job.next==1 then
        job.complex=true
        hit,o=trace(s,job.from,job.to,job.gun,nil,true)
    end
    if hit~=true or o.bStartPenetrating or type(o.Time)~="number" or not (math.abs(o.Time*10-7)<2.5) then return end
    if job.next==1 then
        local overlap=s.pawn.BreachOverlapActor
        if live(overlap) and classify(overlap)=="wall" then accept(s,job,overlap,"wall") end
    end
    if job.done then return end
    local list=candidates(s,job.next,job.point)
    job.next=job.next+1
    local n=0
    for _,v in ipairs(list) do
        local a=v.a
        if live(a) and d2(vec(a:K2_GetActorLocation()),job.point)<850^2 then
            accept(s,job,a,v.tag)
            if job.done then return end
            n=n+1
            if n==6 then break end
        end
    end
    if job.next<=#groups then k.job=job else note(s,"surface-miss",job.source.." no confirmed breakable") end
end

-- Only rows already selected from hands_vr's exact enemy manifest may
-- supply a body contact. Death, health, AI and constraints stay native.
local branches={head="head"}
local cuts={head={"head",nil,"SK_HeadGore_01"}}
for _,side in ipairs({"l","r"}) do
    for _,v in ipairs({"upperarm_","lowerarm_","hand_"}) do branches[v..side]="arm_"..side end
    for _,v in ipairs({"thigh_","calf_","foot_"}) do branches[v..side]="leg_"..side end
    cuts["arm_"..side]={"lowerarm_"..side,"upperarm_"..side,"SK_HandGore_"..side:upper()}
    cuts["leg_"..side]={"calf_"..side,"thigh_"..side,"SK_LegGore_"..side:upper()}
end
local function protected(s,r,branch)
    if not s.hold or not same(s.hold.row.actor,r.actor) then return false end
    local key=s.hold.bone and name(s.hold.bone)
    if key and (key:match("^spine") or key=="pelvis") then return false end
    if key and key:match("^neck") then return branch=="head" end
    if key and key:match("^clavicle_[lr]$") then return branch=="arm_"..key:sub(-1) end
    return not branches[key] or branches[key]==branch
end
local function headComponent(a,m,key)
    local h=a.Head
    if not owned(h,a) or same(h,m) or not same(h:GetAttachParent(),m) then return nil,"head attachment" end
    if not h:IsVisible() or h.bHiddenInGame==true then return nil,"head hidden" end
    if not h.ComponentHasTag or not h:ComponentHasTag(key) then return nil,"head tag" end
    if not h.SetSkinnedAssetAndUpdate or not h.GetMaterialIndex or not h.GetNumMaterials
        or not h.GetMaterial or not h.SetMaterial then return nil,"head API" end
    return h
end
local function dead(s,r,key,index,visualHead)
    local a,m,h=r.actor,r.mesh,r.hp
    if not live(a) or same(a,s.pawn) or a.bHidden==true or a.bActorIsBeingDestroyed==true
        or a.bArrested==true or a.CanBeArrested==true or not same(a.Mesh,m) or not same(a.HealthComponent,h)
        or not owned(m,a) or m.bHiddenInGame==true then return false,"owner" end
    -- Negative damage overflow is possible. Never infer death from the
    -- class default (-1) or from an unconscious live physics body.
    local n=h.Health
    if type(n)~="number" or not (n<=0 and n> -1e6) or h:IsAlive()~=false
        or h.IsFainted and h:IsFainted()~=false then return false,"alive" end
    if a.bCanBeDamaged~=true or h.bCanBeDamagedAfterDeath~=true then return false,"health flags" end
    if live(a:GetAttachParentActor()) or not same(s.lib:GetPlayerController(a,0),s.pc) then return false,"world" end
    if not (index>0 and index<m:GetNumBones() and m:GetBoneIndex(key)==index) then return false,"bone index" end
    if m:IsBoneHiddenByName(key)~=false then return false,"hidden bone" end
    local physical=m:IsSimulatingPhysics(key)==true
    if not physical then
        -- Some modular heads follow their neck without an independent
        -- physics body. Only allow a cosmetic swap on an active ragdoll.
        -- Never read mass/velocity or add an impulse to such a socket.
        if not visualHead or name(key)~="head" or not m.IsAnySimulatingPhysics
            or m:IsAnySimulatingPhysics()~=true then return false,"inactive bone" end
        local h,reason=headComponent(a,m,key)
        if not h then return false,reason end
    end
    if a.LimbDetachmentSoundPlaying==true or live(h.TickableDeathStrategy) then return false,"native reaction" end
    return true,nil,physical
end
local function asset(s,kind,base,id)
    local k=state(s)
    local path=base..id.."."..id
    local a=k.effects[path]
    local expected=(kind.." "..path):lower()
    if live(a) and name(a:GetFullName())==expected then return a end
    if (k.retry[path] or 0)>s.time then return end
    k.retry[path]=s.time+3
    a=StaticFindObject(path)
    if live(a) and name(a:GetFullName())==expected then
        k.effects[path]=a
        return a
    end
end
local function burst(s,id,point,dir,scale,mesh,bone)
    local k=state(s)
    local dist=d2(point,s.eye)
    if not (dist>38^2 and dist<3000^2) then return end
    local fx=asset(s,"NiagaraSystem","/Game/Effects/Impacts/Character/",id)
    if not fx then return nil,"missing" end
    if not live(k.lib) then k.lib=StaticFindObject("/Script/Niagara.Default__NiagaraFunctionLibrary") end
    if not live(k.lib) or not k.lib.SpawnSystemAtLocation then return end
    local rot={Pitch=math.deg(math.atan(-dir.z,math.sqrt(dir.x^2+dir.y^2))),
        Yaw=math.deg(math.atan(-dir.y,-dir.x)),Roll=0}
    rot.pitch=rot.Pitch
    scale=math.min(scale,math.sqrt(dist)*.008)
    local part
    if mesh and k.lib.SpawnSystemAttached then
        part=k.lib:SpawnSystemAttached(fx,mesh,bone,xyz(point),rot,1,true,true,0,true)
        if live(part) and part.SetWorldScale3D then part:SetWorldScale3D({X=scale,Y=scale,Z=scale}) end
    else
        part=k.lib:SpawnSystemAtLocation(s.pawn,fx,xyz(point),rot,{X=scale,Y=scale,Z=scale},true,true,0,true)
    end
    return live(part) and (not part.IsActive or part:IsActive())
end
-- These are interchangeable resident variants in the stock strategy.
-- Only try another variant on a missing asset, never after culling.
local chunks={"P_ImpactMeshes_01","P_ImpactMeshes_02","P_ImpactMeshes_03"}
local function fragments(s,m,key,point,dir,start)
    for i=0,2 do
        local shown,why=burst(s,chunks[(start+i-1)%3+1],point,dir,1,m,key)
        if why~="missing" then return shown end
    end
end
local function current(c)
    if live(c.SkinnedAsset) then return c.SkinnedAsset end
    if live(c.SkeletalMesh) then return c.SkeletalMesh end
    if c.GetSkinnedAsset then return c:GetSkinnedAsset() end
    if c.GetSkeletalMeshAsset then return c:GetSkeletalMeshAsset() end
end
local face="/Game/Meshes/Characters/Heads/Head_Gore/"
local folder="/Game/Meshes/Characters/Gore/GoreMeshDecals/"
local function mark(s,m,key,point,size,life)
    if m.bReceivesDecals==false or not s.lib.SpawnDecalAttached then return end
    local mat=asset(s,"Material",folder,"M_GoreshotDecal_01")
    if mat then
        local pitch=life>0 and 180 or 0
        s.lib:SpawnDecalAttached(mat,{X=size,Y=size,Z=size},m,key,xyz(point),
            {Pitch=pitch,pitch=pitch,Yaw=0,Roll=0},1,life)
    end
end
local function head(s,r,model,key,point,dir)
    local a,m=r.actor,r.mesh
    local h,why=headComponent(a,m,key)
    if not h then return nil,why end
    local old=current(h)
    if not live(old) then return nil,"head asset" end
    if same(old,model) then return nil,"already replaced" end
    local skin=asset(s,"MaterialInstanceConstant",face.."Materials/","MI_Head_Gore_01")
    local wound=asset(s,"MaterialInstanceConstant",face.."Materials/","MI_Head_Gore_02")
    local n=h:GetNumMaterials()
    if not skin or not wound then return nil,"head materials not resident" end
    if not (n>0 and n<=24) then return nil,"head material count" end
    local save={}
    for i=0,n-1 do save[i]=h:GetMaterial(i) end
    local shown,reason=burst(s,"P_ImpactHeadshot_01",point,dir,2,h,FName("None"))
    if not shown and reason=="missing" then
        -- Same resident fallback as 0.0.49. A plain blood hit alone does
        -- not justify changing the mesh. Keep its original neck seam.
        shown=burst(s,"P_ImpactBlood_01",point,dir,1) and fragments(s,h,FName("None"),point,dir,3)
    end
    if not shown then return nil,"head FX "..(reason or "inactive") end
    local ok,done,problem=pcall(function()
        if not same(a.Head,h) or not owned(h,a) or not same(h:GetAttachParent(),m)
            or not same(current(h),old) then return nil,"head changed" end
        h:SetSkinnedAssetAndUpdate(model,true)
        if not same(current(h),model) or not same(h:GetAttachParent(),m) then return nil,"head swap" end
        local i,j=h:GetMaterialIndex(FName("Skin")),h:GetMaterialIndex(FName("Destroyed"))
        if i==j or i<0 or j<0 or i>=h:GetNumMaterials() or j>=h:GetNumMaterials() then return nil,"head slots" end
        h:SetMaterial(i,skin)
        h:SetMaterial(j,wound)
        return same(h:GetMaterial(i),skin) and same(h:GetMaterial(j),wound) and h:IsVisible()
    end)
    if not (ok and done) then
        if owned(h,a) and same(current(h),model) and live(old) then
            h:SetSkinnedAssetAndUpdate(old,true)
            for i=0,n-1 do if live(save[i]) then h:SetMaterial(i,save[i]) end end
        end
        return nil,ok and (problem or "head material verification") or tostring(done)
    end
    for _,key in ipairs({"Hat","Hair","Beard","FaceWear","Addon"}) do
        pcall(function()
            local o=a[key]
            if owned(o,a) and same(o:GetAttachParent(),h) and o:IsVisible() then o:SetVisibility(false,false) end
        end)
    end
    return true
end
local function limb(s,r,model,key,parent,point,dir)
    local a,m=r.actor,r.mesh
    local cls=StaticFindObject("/Script/Engine.SkeletalMeshComponent")
    if not live(cls) or not m.HideBoneByName or not a.AddComponentByClass
        or m:GetBoneIndex(parent)<=0 or m:IsBoneHiddenByName(parent)~=false then return end
    local c
    local ok,done,why=pcall(function()
        c=a:AddComponentByClass(cls,false,{Translation={X=0,Y=0,Z=0},Rotation={X=0,Y=0,Z=0,W=1},
            Scale3D={X=1,Y=1,Z=1}},false)
        if not owned(c,a) or same(c,m) then return end
        c:SetVisibility(false,false)
        c:SetCollisionEnabled(0)
        c:SetGenerateOverlapEvents(false)
        c:SetSkinnedAssetAndUpdate(model,true)
        if not c:K2_AttachToComponent(m,FName("None"),2,2,2,false) then return nil,"attach" end
        c:SetLeaderPoseComponent(m,true,false)
        if not same(c:GetAttachParent(),m) or not same(current(c),model) or c:GetCollisionEnabled()~=0 then
            return nil,"cover verification"
        end
        c:SetHiddenInGame(false,false)
        c:SetVisibility(true,false)
        if not c:IsVisible() or not owned(c,a) or not same(a.Mesh,m) or m:IsBoneHiddenByName(key)~=false then return end
        local shown,reason
        if r.hp.bAllowBloodyDismember==true then shown,reason=burst(s,"P_ImpactBloodDis_01",point,dir,1) end
        if r.hp.bAllowBloodyDismember~=true or reason=="missing" then
            shown=burst(s,"P_ImpactBlood_01",point,dir,1)
        end
        if not shown then return nil,"blood FX" end
        if not fragments(s,m,parent,point,dir,name(key):match("^calf") and 2 or 1) then return nil,"mesh FX" end
        -- Never hide bare geometry. No physics bodies are terminated.
        if not owned(c,a) or not c:IsVisible() or not same(current(c),model) or not same(a.Mesh,m) then return end
        m:HideBoneByName(key,0)
        return m:IsBoneHiddenByName(key)==true
    end)
    if ok and done then
        pcall(mark,s,m,parent,point,30,0)
        return true
    end
    if owned(c,a) and not same(c,m) then
        if owned(m,a) and m:IsBoneHiddenByName(key)==true and same(c:GetAttachParent(),m)
            and c:IsVisible() and same(current(c),model) then return true end
        pcall(function()c:SetVisibility(false,false) end)
        pcall(function()c:K2_DestroyComponent(c) end)
    end
    if not ok then return nil,tostring(done) end
    return nil,why or "cover inactive"
end
local function complete(s,j)
    local r=j.row
    local m=r.mesh
    if not live(m) or j.index>=m:GetNumBones() then return end
    local key=m:GetBoneName(j.index)
    if name(key)~=j.name or protected(s,r,j.branch) then return nil,"held or changed" end
    local ready,why,physical=dead(s,r,key,j.index,j.headShot)
    if not ready then return nil,why end
    local center
    if physical then
        center=vec(m:GetCenterOfMass(key))
        local mass=m:GetBoneMass(key,true)
        if not (mass>0 and mass<=90) then return nil,"mass" end
    else center=vec(m:GetSocketLocation(key)) end
    if not valid(center) or d2(center,j.point)>175^2 then return nil,"moved" end
    local cut=cuts[j.branch]
    -- Retain the actual reflected "Head" name as in 0.0.49, both for the
    -- socket and for the modular component's matching tag.
    local joint=j.branch=="head" and key or FName(cut[1])
    if m:GetBoneIndex(joint)<=0 or m:IsBoneHiddenByName(joint)~=false then return nil,"no visible joint" end
    local point=vec(m:GetSocketLocation(joint))
    if not valid(point) or d2(center,point)>108^2 then return nil,"joint moved" end
    local model=asset(s,"SkeletalMesh",j.branch=="head" and face or folder,cut[3])
    if not model then return nil,cut[3].." not resident" end
    if j.branch=="head" then return head(s,r,model,joint,point,j.dir) end
    return limb(s,r,model,joint,FName(cut[2]),point,j.dir)
end
local function process(s,k)
    k.nextCheck=nil
    for i=#k.pending,1,-1 do
        local j=k.pending[i]
        if j.due and s.time>=j.due then
            table.remove(k.pending,i)
            if s.time-j.due<.12 then
                local ok,done,why=pcall(complete,s,j)
                if ok and done then
                    j.row.released=j.row.released or {}
                    j.row.released[j.branch]=true
                    log("model "..j.branch)
                elseif ok and why=="native reaction" and s.time-j.time<.31 then
                    -- Give the game's previous limb effect time to finish.
                    j.due=s.time+.075
                    k.pending[#k.pending+1]=j
                    k.nextCheck=math.min(k.nextCheck or math.huge,j.due)
                else
                    local reason=ok and (why or "model unavailable") or tostring(done)
                    if j.branch=="head" then reason=reason:gsub("^head ","") end
                    note(s,"kept "..j.branch,reason)
                end
            else note(s,"expired",j.branch) end
        elseif s.time-j.time>=j.ttl then table.remove(k.pending,i)
        else k.nextCheck=math.min(k.nextCheck or math.huge,j.due or j.time+j.ttl) end
    end
end
local function accumulate(s,r,hit,dir,amount,b,part,shot)
    if not b then return end
    local threshold=r.hp.BoneDamageThreshold
    if not (type(threshold)=="number" and threshold>0 and threshold<1e5 and amount>0 and amount<1e5) then
        note(s,"invalid threshold",threshold)
        return
    end
    if protected(s,r,b) then note(s,"held",b);return end
    local jobs=state(s).pending
    local j
    for _,old in ipairs(jobs) do
        if old.branch==b and same(old.row.mesh,r.mesh) and same(old.row.hp,r.hp) then j=old;break end
    end
    if not j then
        if #jobs>=32 then return end
        local ttl=r.hp.TimeToClearAccumulatedDamage
        if type(ttl)~="number" or not (ttl>0 and ttl<=10) then ttl=10 end
        j={branch=b,row=r,total=0,ttl=ttl}
        jobs[#jobs+1]=j
    elseif j.due or j.time==s.time then return
    elseif s.time-j.time>j.ttl then j.total=0 end
    j.time,j.total=s.time,j.total+amount
    -- The stock limb threshold is 50. A verified Auto-9 or Uzi round
    -- can be only 21. A post-mortem headshot is its own cosmetic trigger.
    -- Don't alter actor health, native thresholds, punches or neck hits.
    j.headShot=shot and b=="head" and part=="head"
    if j.headShot then note(s,"hit head",("%.1f confirmed"):format(amount))
    else note(s,"hit",("%s %.1f/%.1f"):format(part,j.total,threshold)) end
    if j.headShot or j.total>=threshold then
        j.due,j.dir,j.point=s.time+.13,copy(dir),copy(hit.point)
        j.index,j.name=hit.boneIndex,part
    end
    local k=state(s)
    k.nextCheck=math.min(k.nextCheck or math.huge,j.due or j.time+j.ttl)
end

-- Corpses often stop blocking Visibility. The HUD can hit the floor or
-- far wall behind them. Test the segment, not the distance to the HUD.
-- Reuse the validated hand pool and sample at most two nearby skeletons.
local function alongRay(ctx,s,w,range,finish)
    if not ctx.impactBone or not s.pool then return end
    local k=state(s)
    if k.pool~=s.pool or not k.farTime or s.time>=k.farTime then
        local list={}
        for _,r in pairs(s.pool) do
            local hp=live(r.hp) and r.hp.Health
            if type(hp)=="number" and hp<=0 and live(r.mesh) and live(r.actor) then
                local p=vec(r.mesh:K2_GetComponentLocation())
                if valid(p) and d2(p,s.eye)<1800^2 then list[#list+1]={r=r,p=p} end
            end
        end
        k.pool,k.far,k.farTime=s.pool,list,s.time+.14
    end
    local first,second,nearest,nextNear=nil,nil,math.huge,math.huge
    local a,d=w.muzzle,w.dir
    for _,v in ipairs(k.far) do
        local p=v.p
        local t=math.max(0,math.min(range,(p.x-a.x)*d.x+(p.y-a.y)*d.y+(p.z-a.z)*d.z))
        local gap=(p.x-a.x-t*d.x)^2+(p.y-a.y-t*d.y)^2+(p.z-a.z-t*d.z)^2
        if gap<145^2 and live(v.r.mesh) then
            local score=t+math.sqrt(gap)
            if score<nearest then
                second,nextNear,first,nearest=first,nearest,v.r,score
            elseif score<nextNear then second,nextNear=v.r,score end
        end
    end
    if not first then return end
    local best=ctx.impactBone(first,a,finish,.4,s.time)
    if second then
        local hit=ctx.impactBone(second,a,finish,.4,s.time)
        if hit and (not best or hit.t<best.t) then best=hit end
    end
    return best
end
function M.hit(s,hit,dir,speed,kind,amount)
    local r=hit.row
    if not r or not unit(dir) or not valid(hit.point) or not same(hit.actor,r.actor)
        or not same(hit.component,r.mesh) then return end
    local ready,why,physical=dead(s,r,hit.bone,hit.boneIndex,kind=="shot")
    if not ready then
        if kind=="shot" then note(s,"debit skip",name(hit.bone).." "..why) end
        return
    end
    local part=name(hit.bone)
    local branch=branches[part]
    if r.released and r.released[branch] or r.lastContact==s.time then return end
    r.lastContact=s.time
    local k=state(s)
    if s.time>=k.nextFx and (kind~="punch" or speed>=150) then
        k.nextFx=s.time+.055
        local ok,shown=pcall(burst,s,"P_ImpactBlood_01",hit.point,dir,.88)
        if ok and shown and kind=="shot" and (part=="pelvis" or part:match("^spine_%d+$"))
            and r.actor.ArmoredBoneHit~=true and s.time>=(k.torsoAt or 0) then
            k.torsoAt=s.time+.22
            pcall(mark,s,r.mesh,hit.bone,hit.point,15,18)
        end
    end
    -- The spike already owns its wound and latch. hands_vr owns the
    -- punch impulse. Only supplement missing momentum on a native shot.
    if kind=="spike" then return end
    if kind=="shot" then
        local m,key=r.mesh,hit.bone
        if type(amount)=="number" and amount>0 and amount<1e5 then
            accumulate(s,r,hit,dir,amount,branch,part,true)
        else note(s,"damage unavailable",part) end
        -- The hand joint already drives this body. A second impulse
        -- against the anchor creates a feedback loop on repeated shots.
        if not physical or s.hold and s.hold.row==r then return end
        local mass=m:GetBoneMass(key,true)
        local vel=vec(m:GetPhysicsLinearVelocity(key))
        if not (mass>0 and mass<=400 and valid(vel)) then return end
        local delta=math.min(540,148+2*(amount or 0))
        if protected(s,r,branch) then delta=math.min(delta,80) end
        delta=delta-math.max(0,dot(vel,dir))
        if delta>0 then m:AddImpulseAtLocation(xyz(add({x=0,y=0,z=0},dir,math.min(18000,mass*delta))),xyz(hit.point),key) end
    elseif speed>=175 then accumulate(s,r,hit,dir,math.min(230,34+speed*.37),branch,part) end
end

-- A body must already be dead in the sample before the ammo debit.
-- Neither killing shots, trigger edges nor hand extraction qualify.
local function fire(t,ctx,w,stats,trigger)
    local old=t.corpse
    t.corpse=nil
    if stats.shots>0 and not old then return end
    local s=ctx.impactSession
    if not s or not t.real or not t.ns or t.ns~=s.ns
        or stats.locked or stats.busy or w.spinning or w.carry or not w.held or w.side~=t.side
        or not unit(w.dir) or not valid(w.muzzle) then return end
    if stats.shots==0 and not valid(stats.hit) then return end
    if not allowed(s,ctx) or not same(t.pawn,s.pawn) or not same(t.item,w.actor)
        or not same(t.slot,s.pawn.WeaponComponent) then return end
    local token=w.alt and w.alt.profile and w.alt.profile.token
    if not t.auto and (not token or token=="round" or token=="cell" or token=="tube"
        or t.class=="WP_BarrettM82_explosive_C") then return end
    if stats.shots>0 then
        if t.shooting and old and old.session==s and old.ns<t.ns and t.ns-old.ns<=70000000
            and stats.shots<=4 and old.ammo-stats.ammo==stats.shots
            and d2(w.muzzle,old.start)<12^2 and dot(w.dir,old.dir)>.982 then
            local amount=t.item.GetHitDamage and t.item:GetHitDamage(true)
            if type(amount)~="number" or not (amount>0 and amount*stats.shots<1e5) then amount=nil
            else amount=amount*stats.shots end
            M.hit(s,old.hit,old.dir,0,"shot",amount)
        else note(s,"debit rejected","stale sample or changed aim") end
        return
    end
    if stats.ammo<1 or not (t.shooting or t.neutral and trigger>=.46) then return end
    local range=math.min(1500,math.sqrt(d2(w.muzzle,stats.hit)))
    if not (range>1) then return end
    if t.shooting and s.time<(t.inspectAt or 0) then
        if old and old.session==s and t.ns-old.ns<=70000000 then t.corpse=old end
        return
    end
    t.inspectAt=s.time+.036
    local finish=add(w.muzzle,w.dir,range+5)
    local hit=ctx.impactQuery(s,w.muzzle,finish,.4)
    local fallback=not hit
    if fallback then hit=alongRay(ctx,s,w,range,finish) end
    if not hit or not hit.row or not valid(hit.point) or not (hit.t>0 and hit.t<=1)
        or d2(w.muzzle,hit.point)>(range+6)^2 then return end
    local ready,why=dead(s,hit.row,hit.bone,hit.boneIndex,true)
    if not ready then
        if why~="alive" then note(s,"skip",name(hit.bone).." "..why) end
        return
    end
    -- The hand query has already checked eye visibility for local hits.
    -- Ignore only the selected body, never props or other actors. Stop at
    -- the capsule surface, before any blocking floor beyond the target.
    if trace(s,w.muzzle,hit.point,w.actor,hit.actor,true)~=false
        or fallback and trace(s,s.eye,hit.point,w.actor,hit.actor,false)~=false then
        note(s,"blocked",name(hit.bone))
        return
    end
    t.corpse={hit=hit,session=s,ns=t.ns,ammo=stats.ammo,start=copy(w.muzzle),dir=copy(w.dir)}
end
local function checkedFire(t,ctx,w,stats,trigger)
    local sample=t.corpse
    local ok,err=pcall(fire,t,ctx,w,stats,trigger)
    -- A confirmed debit consumes its sample. The next frame must be
    -- allowed to prime the following shot, even in a short Auto-9 burst.
    if stats.shots>0 then
        t.inspectAt=nil
        -- Diagnose a silent miss even if the native trace reports only
        -- the floor. No extra traces, bone reads or world enumeration.
        local s=ctx.impactSession
        if s.ns>=(t.impactLogAt or 0) then
            t.impactLogAt=s.ns+10000000000
            local k=s.impactState
            local at=valid(stats.hit) and valid(w.muzzle) and math.sqrt(d2(w.muzzle,stats.hit)) or -1
            log(("ray cm=%.0f near=%d fallen=%d sample=%s"):format(at,s.near and #s.near or 0,
                k and k.far and #k.far or 0,sample and name(sample.hit.bone) or "none"))
        end
    end
    if not ok then
        t.corpse=nil
        note(ctx.impactSession,"fire error",err)
    end
end
local function enqueue(s,k,w,hit,speed,source)
    if not (hit and not hit.overlap and (hit.depth or 0)==0 and unit(hit.normal) and valid(hit.point)
        and speed>=120 and speed<1800 and d2(s.eye,hit.point)<(source=="thrown" and 950^2 or 215^2)) then return end
    if k.job and k.job.ns==s.ns and k.job.speed>=speed then return end
    local p,n=hit.point,hit.normal
    k.job={point=copy(p),from=add(p,n,7),to=add(p,n,-3),next=1,gun=w and w.actor,
        speed=speed,source=source,complex=hit.complex==true,ns=s.ns,expires=s.time+.53}
end
local function knuckles(s,k,w,h,id)
    if not (h and h.swing and h.fist and not h.busy and s.time>=(s.punch[id] or 0)) then return end
    local v=h.swing
    local d=math.sqrt(dot(v,v))
    if d<120*s.dt or d>math.min(40,1050*s.dt) then return end
    local p=add(h.swingTo,v,-1)
    local q=add(h.swingTo,v,8.5/d)
    local hit,o=trace(s,p,q,w and w.actor,nil,true)
    if not hit or o.bStartPenetrating or not (o.Time and o.Time>0 and o.Time<=1 and o.ImpactNormal) then return end
    local n=vec(o.ImpactNormal)
    if not unit(n) then return end
    local closing=-dot(v,n)/s.dt
    if closing<120 or closing<.45*d/s.dt then return end
    local at=add(p,v,o.Time*(d+8.5)/d)
    enqueue(s,k,w,{point=at,normal=n,complex=true},closing,"knuckle")
    if k.job then s.punch[id]=s.time+.19 end
end
local function weapon(s,ctx,w,query,strike)
    local hit=ctx.weaponContact
    local prev=s.lastWeapon
    s.lastWeapon=nil
    if not w or not w.held then s.lastItem=nil;return end
    if w.carry or w.spinning or w.reloadHand or w.fromSlot or w.shots and w.shots>0
        or not w.palm or not w.side or w.alt and w.alt.receiving then return end
    s.lastWeapon=w.palm
    local sameGrip=s.lastSide==w.side and s.lastItem==w
    s.lastSide,s.lastItem=w.side,w
    if not sameGrip or not prev or s.time<(s.weaponDelay or 0) then return end
    local speed=ctx.weaponSpeed or 0
    if hit and unit(hit.normal) and valid(hit.point) then
        speed=speed+dot(s.travel,hit.normal)/s.dt
        if speed<140 or speed>=1500 or not allowed(s,ctx) then return end
        s.weaponDelay=s.time+.22
        local dir={x=-hit.normal.x,y=-hit.normal.y,z=-hit.normal.z}
        local who=query(s,add(hit.point,dir,-9),add(hit.point,dir,2),1.5)
        if who and d2(who.point,hit.point)<10^2 then
            strike(s,who,dir,speed)
        else enqueue(s,state(s),w,hit,speed,"weapon") end
        return
    end
    -- Some character meshes do not block the weapon collision channel.
    -- Test the two moving rear pads only on a fast, deliberate swing.
    local hull=w.alt and w.alt.hull
    local p,wrist=prev.p,w.palm.p
    if not hull or d2(wrist,add(p,s.travel,1))<(95*s.dt)^2 or not allowed(s,ctx) then return end
    for i=#hull,math.max(1,#hull-1),-1 do
        local pad=hull[i]
        if pad.name=="handle" or pad.name=="rear" then
            local f={p=pad,q={x=0,y=0,z=0,w=1}}
            local a,b=add(G.place(prev,f).p,s.travel,1),G.place(w.palm,f).p
            local length=math.sqrt(d2(a,b))
            speed=length/s.dt
            if speed>=175 and speed<=1200 and length<40 then
                local who=query(s,a,b,pad.r)
                if who then
                    local dir={x=(b.x-a.x)/length,y=(b.y-a.y)/length,z=(b.z-a.z)/length}
                    if -dot(dir,who.normal)>.25 and trace(s,a,who.point,w.actor,who.actor,false)==false then
                        s.weaponDelay=s.time+.25
                        strike(s,who,dir,speed)
                        if ctx.pulse then ctx.pulse(w.side,"impact") end
                        return
                    end
                end
            end
        end
    end
end
function M.impact(s,ctx,w,l,r,query,strike,boneHit)
    -- Per-frame callback, not a retained session or hook. Idle frames
    -- need no new searches, traces, effect lookups or bone reads.
    if w and w.held and query then
        ctx.impactFire,ctx.impactSession,ctx.impactQuery,ctx.impactBone=checkedFire,s,query,boneHit
    end
    if not s.eye or not s.travel or not s.dt or s.dt<=0 then return end
    if query and strike and not ctx.p.a and not ctx.p.b then weapon(s,ctx,w,query,strike)
    else s.lastWeapon=nil end
    local k=s.impactState
    local incoming=ctx.palmContact
    local swing=l and l.swing or r and r.swing
    if not incoming and not swing and not ctx.propContact and not (k and (k.job or k.nextCheck and s.time>=k.nextCheck)) then return end
    k=k or state(s)
    if ctx.p.a or ctx.p.b or not allowed(s,ctx) then k.job,k.pending,k.nextCheck=nil,{},nil;return end
    if #k.pending>0 then process(s,k) end
    if ctx.propContact then enqueue(s,k,w,ctx.propContact,ctx.propSpeed or 0,"thrown") end
    if incoming then
        for id,info in pairs(incoming) do
            local h=id=="l" and l or r
            if h and h.fist and not h.busy and s.time>=(s.punch[id] or 0) then
                enqueue(s,k,w,info.hit,info.speed,"palm")
            end
        end
    end
    if swing and not k.job then
        knuckles(s,k,w,l,"l")
        if not k.job then knuckles(s,k,w,r,"r") end
    end
    local job=k.job
    k.job=nil
    if job and (w and w.actor or nil)==job.gun then surface(s,k,job) end
end
function M.reset(s)
    s.impactState,s.lastWeapon,s.lastItem=nil,nil,nil
end
return M
