-- Native game-thread adapter for the 0.0.49 fist, grip and DataSpike.
-- All contact positions use the visible solved wrist, never controller origins.
-- UE4SS FHitResult weak handles are not read. Pick a verified enemy with
-- the same bone capsules as held.lua and veto occluded contact with a ray.
local G,Motion,Contact=require("grasp"),require("motion"),require("contact_vr")
local Props=require("props_vr")
local Armor=require("armor_vr")
local hasGlass,Glass=pcall(require,"glass_vr")
local hasImpact,Impact=pcall(require,"impact_vr")
if not hasImpact then Impact=nil end
local M,active={}
local function v(x,y,z) return {x=x,y=y,z=z} end
local zero,id=v(0,0,0),{x=0,y=0,z=0,w=1}
local blank={R=0,G=0,B=0,A=0}
local function xyz(p)return {X=p.x,Y=p.y,Z=p.z} end
local function vec(p)return v(p.X,p.Y,p.Z) end
local function sub(a,b)return v(a.x-b.x,a.y-b.y,a.z-b.z) end
local function add(a,b,f)return v(a.x+b.x*f,a.y+b.y*f,a.z+b.z*f) end
local function dot(a,b)return a.x*b.x+a.y*b.y+a.z*b.z end
local function len(d)return math.sqrt(dot(d,d)) end
local function cap(a,n)return add(zero,a,math.min(1,n/math.max(.001,len(a)))) end
local function normal(a)
    local n=len(a)
    if n>.00001 then return add(zero,a,1/n) end
end
local function smooth(t)t=math.max(0,math.min(1,t));return t*t*(3-2*t)end
local function log(fmt,...)print("[RCVR2] HANDS "..fmt:format(...).."\n")end
-- Unbound optional reflected properties can be TrivialObject instances.
local function validObject(o)return o:IsValid()==true end
local function live(o)
    if o then
        local ok,valid=pcall(validObject,o)
        if ok and valid then return o end
    end
end
local function same(a,b)return a==b or (live(a) and live(b) and a:GetAddress()==b:GetAddress())end
local function engine(name)return live(StaticFindObject("/Script/Engine."..name))end
local function transform(p,q,scale)
    return {Translation=xyz(p),Rotation={X=q.x,Y=q.y,Z=q.z,W=q.w},
        Scale3D=scale or {X=1,Y=1,Z=1}}
end
local function copy(t)
    local q=t.Rotation
    return {p=vec(t.Translation),q={x=q.X,y=q.Y,z=q.Z,w=q.W}}
end
local function invoke(o,k,...)return o[k](o,...) end
local function safe(o,k,...)
    local ok,r=pcall(invoke,o,k,...)
    if ok then return r end
end
local function frame(ctx)
    if ctx.tracked then return ctx.tracked.root end
    local t=math.rad(ctx.pose.yaw)*.5
    return {p=ctx.pose.origin,q={x=0,y=0,z=math.sin(t),w=math.cos(t)}}
end
local function restPalm(b,offset)
    local axis=b.finger and sub(b.finger,b.hand.p) or sub(b.hand.p,b.lower.p)
    axis.up=b.edge or v(0,0,1)
    if math.abs(dot(axis,axis.up))>.99*len(axis)*len(axis.up) then axis.up=v(0,1,0) end
    local ref=G.hand({palm_world=b.hand.p,axes=axis},false)
    return G.relative(b.hand,G.place(ref,{p=v(offset,0,0),q=id}))
end
local function asset(name,dir,kind)
    local pkg=(dir or "/Engine/BasicShapes/")..name
    local path=pkg.."."..name
    local obj=live(StaticFindObject(path))
    if obj then return obj end
    -- Request only known cooked assets on first use, in the game thread.
    local registry=live(StaticFindObject("/Script/AssetRegistry.Default__AssetRegistryHelpers"))
    if registry and EFindName then
        local add=EFindName.FNAME_Add
        obj=live(safe(registry,"GetAsset",{PackageName=FName(pkg,add),AssetName=FName(name,add)}))
    elseif type(LoadAsset)=="function" then
        local ok,result=pcall(LoadAsset,path)
        if ok then obj=live(result) end
    end
    if obj and obj:GetFullName():gsub("%z+$",""):lower()==((kind or "StaticMesh").." "..path):lower() then return obj end
end
local function visual(body,cls,shape)
    local obj=body.actor:AddComponentByClass(cls,false,transform(zero,id),false)
    assert(live(obj),"insert component")
    obj:SetVisibility(false,false)
    obj:SetMobility(2)
    obj:SetCollisionEnabled(0)
    obj:SetGenerateOverlapEvents(false)
    obj:SetCastShadow(false)
    obj:SetVisibleInSceneCaptureOnly(not body.family)
    assert(obj:SetStaticMesh(shape)~=false,"insert mesh")
    if body.fill then safe(obj,"SetLightingChannels",true,false,true) end
    obj:SetHiddenInGame(false,false)
    return obj
end
local function tint(obj,mat,color,roughness)
    obj:SetMaterial(0,mat)
    obj:SetVectorParameterValueOnMaterials(FName("Color"),color)
    safe(obj,"SetScalarParameterValueOnMaterials",FName("Roughness"),roughness)
end
-- Avatar meshes can contain the DataSpike joints but no corresponding
-- skin. Always use one tapered insert on that visual actor.
local function insert(body)
    local mesh=body.mesh
    local names=body.digits and body.digits.keys or {}
    local function joint(key)
        local k=FName(names[key] or key)
        if not names[key] and mesh:GetBoneIndex(k)<0 then return end
        return copy(mesh:GetBoneTransformByName(k,1))
    end
    local hand,base,needle=joint("hand_r"),joint("dataspike_base"),joint("dataspike_needle")
    local socket,length
    if hand and base and needle then
        local b,n=G.relative(hand,base),G.relative(hand,needle)
        local span=sub(b.p,n.p)
        length=len(span)
        if length>=4 and length<=32 then
            local axis=normal(span)
            axis.up=math.abs(axis.z)<.95 and v(0,0,1) or v(0,1,0)
            socket=G.hand({palm_world=b.p,axes=axis},false)
        end
    end
    if not socket then
        -- Only when the full-body LOD lacks either joint. Same solved
        -- palm forward axis as weapon.lua, 6 cm beyond the palm centre.
        socket=restPalm(body.bind.right,10)
        length=13.41
    end
    local half=math.sqrt(.5)
    local mount=G.place(socket,{p=zero,q={x=0,y=half,z=0,w=half}})
    local cls=engine("StaticMeshComponent")
    local tip,shaft=asset("Cone"),asset("Cylinder")
    local ok,metal=pcall(asset,"MI_RoboDataSpike","/Game/Meshes/Characters/Robocop/MaterialsV2/","MaterialInstanceConstant")
    if not ok then metal=nil end
    local mat=metal or live(StaticFindObject("/Game/Meshes/Weapons/BerettaAuto9/MI_BerettaAuto9.MI_BerettaAuto9"))
    if not (cls and tip) then body.handInsert={};error("missing cone mesh") end
    local data={mount=mount,length=length*1.35}
    body.handInsert=data
    for i,shape in ipairs(shaft and {shaft,tip} or {tip}) do
        local obj=visual(body,cls,shape)
        if mat then obj:SetMaterial(0,mat) end
        if metal then
            -- Both installed MI_RoboDataSpike variants expose these names.
            -- Change only the two VR components' dynamic instances.
            safe(obj,"SetScalarParameterValueOnMaterials",FName("Roughness_Multiplier"),.38)
            safe(obj,"SetScalarParameterValueOnMaterials",FName("ClearCoatRoughness"),.075)
        elseif not mat then
            safe(obj,"SetVectorParameterValueOnMaterials",FName("Color"),{X=.6,Y=.67,Z=.75})
            safe(obj,"SetScalarParameterValueOnMaterials",FName("Roughness"),.16)
        end
        local b=safe(shape,"GetBounds")
        local e=b and b.BoxExtent
        local x,y,z,c=100,100,100,zero
        if e and e.X>0 and e.Y>0 and e.Z>0 then x,y,z,c=2*e.X,2*e.Y,2*e.Z,vec(b.Origin) end
        data[i]={obj=obj,x=1.24/x,y=1.24/y,z=z,c=c}
    end
    data.ready=true
    log("DataSpike ready parts=%d cm=%.1f material=%s",#data,data.length,metal and "DataSpike" or mat and "Auto9" or "default")
    return data
end
local function wipe(parts)
    if parts.wet then
        if live(parts.stain) then safe(parts.stain,"SetVisibility",false,false) end
        parts.wet,parts.showingStain=nil,nil
    end
end
local function releasePinHandle(s,pin)
    local h=pin and live(pin.handle)
    if pin then pin.handle=nil end
    if h and same(safe(h,"GetOwner"),s.body.actor) then
        local m=live(safe(h,"GetGrabbedComponent"))
        if m and not same(m,pin.row.mesh) then return end
        if m then safe(h,"ReleaseComponent") end
        safe(h,"SetComponentTickEnabled",false)
    end
end
local function releasePin(s)
    releasePinHandle(s,s.pin)
    s.pin=nil
end
local function hide(s)
    releasePin(s)
    local parts=s.body.handInsert
    if parts then wipe(parts) end
    if parts and parts.shown then
        for _,piece in ipairs(parts) do
            if live(piece.obj) then safe(piece.obj,"SetVisibility",false,false) end
        end
        parts.shown=false
    end
    s.phase,s.extend,s.tip,s.wall,s.latch=0,false,nil,nil,nil
end
local function draw(parts,wrist,length,now)
    local root=G.place(wrist,parts.mount)
    local shaft=#parts==2 and length*.71 or 0
    for i,piece in ipairs(parts) do
        local first=i==1
        local start,stop=first and 0 or shaft,i==#parts and length or shaft
        local z=(stop-start)/piece.z
        -- Both primitives share the same centre line, including on meshes
        -- whose import pivot is not at the centre of the base.
        local pivot=v(-piece.c.x*piece.x,-piece.c.y*piece.y,(start+stop)*.5-piece.c.z*z)
        local mid=G.place(root,{p=pivot,q=id}).p
        local t=transform(mid,root.q,{X=piece.x,Y=piece.y,Z=z})
        piece.obj:K2_SetRelativeTransform(t,false,{},true)
        if not parts.shown then piece.obj:SetVisibility(true,false) end
    end
    parts.shown=true
    if parts.wet then
        if now>=parts.wet or not live(parts.stain) then wipe(parts);return end
        -- A thin elliptical film follows the taper, leaving two polished
        -- edges. Both cones share one apex even during retraction.
        local tip=parts[#parts]
        local extent=(length-shaft)*parts.cover
        local scale=extent/tip.z
        local x,y=tip.x*parts.cover*1.05,tip.y*parts.cover*.97
        local pivot=v(-tip.c.x*x,-tip.c.y*y,length-extent*.5-tip.c.z*scale)
        local pos=G.place(root,{p=pivot,q=id}).p
        local t=transform(pos,root.q,{X=x,Y=y,Z=scale})
        if not pcall(invoke,parts.stain,"K2_SetRelativeTransform",t,false,{},true) then wipe(parts)
        elseif not parts.showingStain then
            safe(parts.stain,"SetVisibility",true,false)
            parts.showingStain=true
        end
    end
end

-- Exact cooked character classes from the two games. Deliberately omit the
-- bases, deprecated types, turret, civilians and story-specific subclasses.
local actors={}
local function include(folder,group,list)
    for suffix in list:gmatch("%S+") do
        local id="CH_Enemy_"..group..suffix
        actors["BlueprintGeneratedClass /Game/Blueprints/Enemies/"..folder..id.."."..id.."_C"]=true
    end
end
include("","GangA_","Minigun Pistol Rifle Suicide Uzi")
include("","GangB_","Biker Deagle GrenadeLauncher Hammer Minigun Pistol Rifle Rocket Shotgun SniperCobra_New Sniper_New Uzi")
include("","GangC_","IntraTec Minigun Rifle Rifle_Helmet Rocket Shotgun SniperCobra_New")
include("","Prisoner_","Axe Pistol Shotgun")
include("NewEnemyTypes/","Backup_Caller_","GangB_New GangC_New")
include("NewEnemyTypes/","Commander_","GangB GangC")
include("NewEnemyTypes/","GangB_","Fast_Mover Grenadier_New Sniper2_New")
include("DLC/","Commander_","GangC_DLC")
include("DLC/","GangC_","Deagle_DLC Spas12_DLC SuperHeavy_GatlingGun_DLC Uzi_DLC Uzi_Shield Vest_HKG11_DLC Vest_Intratec_DLC Vest_Spas12_DLC")
include("DLC/","GangC_Light_","Deagle_DLC HK21_DLC SniperRifle_DLC")
include("DLC/","GangC_Medium_","ATGM_DLC Cryo_DLC HKG11_DLC Jetpack_HKG11_DLC_ MM1GL_DLC SniperCobra_DLC Spas12_DLC")
include("DLC/","Katana_","2H_DLC")
include("DLC/","Thug_","AKM_DLC AKM_DLC_L04 Axe_DLC Baseball_DLC Knife_L06_DLC Mossberg_DLC Mossberg_DLC_L04 Pistol_DLC Pistol_DLC_L04 Uzi_DLC Uzi_DLC_L04")

local definitions={
    {"head","Head"},{"neck","neck_01","neck"},{"chest","spine_03","spine_04"},
    {"mid","spine_02"},{"lower","spine_01"},{"hips","pelvis"}}
local links={}
for _,side in ipairs({"l","r"}) do
    local suffix="_"..side
    for _,part in ipairs({"upperarm","lowerarm","hand","thigh","calf","foot"}) do
        definitions[#definitions+1]={part..suffix,part..suffix}
    end
    for _,part in ipairs({{"upperarm","lowerarm",6.4,"arm"},{"lowerarm","hand",5.5,"arm"},
        {"hand",nil,6,"arm"},{"thigh","calf",8.6,"leg"},{"calf","foot",6.5,"leg"},{"foot",nil,6.2,"leg"}}) do
        links[#links+1]={part[1]..suffix,part[2] and part[2]..suffix,part[3],part[4]}
    end
end
-- The TV station rifleman's thigh roots are only 9 cm from the pelvis.
-- Taper the lower trunk so it does not cover the front of either leg.
local torso={{"chest","mid",15.2},{"mid","lower",14.2},{"lower","hips",11.4},{"hips",nil,11.3}}
local function valid(v)
    return v and type(v.x)=="number" and type(v.y)=="number" and type(v.z)=="number"
        and v.x*v.x+v.y*v.y+v.z*v.z<1e17
end
-- Names are resolved once per held mesh. Read back the original FName
-- (in particular, RC uses "Head"). No conversion from a borrowed hit.
local function bind(m)
    local limit=m.GetNumBones and m:GetNumBones() or 1024
    local cache={mesh=m,bones={},pos={}}
    for _,aliases in ipairs(definitions) do
        for j=2,#aliases do
            local index=m:GetBoneIndex(FName(aliases[j]))
            if type(index)=="number" and index>=0 and index<limit then
                local key=m:GetBoneName(index)
                if key then
                    if type(key)~="string" then key=FName(key:ToString()) end
                    local row={id=aliases[1],key=key,index=index}
                    cache.bones[#cache.bones+1]=row
                    cache[row.id]=row
                    break
                end
            end
        end
    end
    return cache
end
local function sample(g,m,time)
    local s=g.skeleton
    if not s or not same(s.mesh,m) then s=bind(m);g.skeleton=s end
    if s.time==time and time then return s end
    local pos=s.pos
    for _,bone in ipairs(s.bones) do
        local v=vec(m:GetSocketLocation(bone.key))
        pos[bone.id]=valid(v) and v or nil
    end
    -- Head is the neck joint on some rigs. Use the actual simulated
    -- body's centre if available, otherwise extend along the neck.
    local hd=pos.head
    if hd then
        local center
        if m.GetCenterOfMass and m.IsSimulatingPhysics and m:IsSimulatingPhysics(s.head.key) then
            local cv=vec(m:GetCenterOfMass(s.head.key))
            local d=valid(cv) and sub(cv,hd)
            if d and dot(d,d)<18^2 then center=cv end
        end
        local axis=pos.neck and normal(sub(hd,pos.neck))
        s.headCenter=center or axis and add(hd,axis,5) or hd
    else s.headCenter=nil end
    s.time=time
    return s
end
-- Earliest entry on a finite segment. Inside starts count as contact
-- (the animated limb may have crossed a stationary tip between ticks).
local function quadratic(a,b,c)
    if c<=0 then return 0 end
    if a<1e-9 or b>=0 then return end
    local det=b*b-a*c
    if det>=0 then return c/(-b+math.sqrt(det)) end
end
local function capsule(ray,row,a,b,radius,zone)
    if not (row and a) then return end
    local origin,d=ray.origin,ray.d
    local v=sub(origin,a)
    local r=radius+ray.padding
    local t=quadratic(1,dot(v,d),dot(v,v)-r*r)
    local center=a
    if b then
        local axis=sub(b,a)
        local dd=dot(axis,axis)
        -- Disconnected or fast streaming bones never form long beams.
        if dd>.01 and dd<70^2 then
            local off=sub(origin,b)
            local other=quadratic(1,dot(off,d),dot(off,off)-r*r)
            if other and (not t or other<t) then t,center=other,b end
            local x,y=dot(v,axis)/dd,dot(d,axis)/dd
            local w,z=add(v,axis,-x),add(d,axis,-y)
            local hit=quadratic(dot(z,z),dot(w,z),dot(w,w)-r*r)
            if hit and (not t or hit<t) then
                local u=x+hit*y
                if u>=0 and u<=1 then t,center=hit,add(a,axis,u) end
            end
        end
    end
    if not t or t>ray.limit or ray.bone and t>=ray.limit then return end
    if ray.mesh.IsBoneHiddenByName and ray.mesh:IsBoneHiddenByName(row.key) then return end
    ray.limit,ray.center,ray.bone,ray.zone,ray.radius=t,center,row,zone,radius
    ray.axis=b and sub(b,a)
end
local function boneHit(g,from,to,radius,time)
    local delta=sub(to,from)
    local size=len(delta)
    if size<.001 then return end
    local a,m=g.actor,g.mesh
    if not (live(a) and live(m) and same(m:GetOwner(),a)) or m.bHiddenInGame==true then return end
    local s=sample(g,m,time)
    local ray={origin=from,d=normal(delta),mesh=m,padding=math.max(0,math.min(8,radius or 0)),limit=size}
    local pos=s.pos
    capsule(ray,s.head,s.headCenter,nil,10.4,"head")
    capsule(ray,s.neck,pos.neck,pos.head,6.6,"neck")
    for _,link in ipairs(links) do
        capsule(ray,s[link[1]],pos[link[1]],pos[link[2]],link[3],link[4])
    end
    for _,link in ipairs(torso) do
        capsule(ray,s[link[1]],pos[link[1]],pos[link[2]],link[3],"torso")
    end
    if not ray.bone then return end
    local at=add(from,ray.d,ray.limit)
    local n=normal(sub(at,ray.center)) or {x=-ray.d.x,y=-ray.d.y,z=-ray.d.z}
    local surface=add(at,n,-ray.padding)
    return {held=true,actor=a,component=m,bone=ray.bone.key,boneIndex=ray.bone.index,point=surface,p=surface,
        t=ray.limit/size,zone=ray.zone,normal=n,d=ray.d,direction=ray.d,row=g,
        radius=ray.radius,axis=ray.axis}
end

local holdGap=.096
local function allowed(ctx,lag)
    local p,s=ctx.p,ctx.s
    if not p.armInput or p.preview or ctx.dt<.001 or ctx.dt>(lag and holdGap or .055) or p.questWheel or
       p.a or p.b or p.y or p.l3 and p.r3 or not (ctx.eyes and ctx.eyes[1] and ctx.eyes[4] and ctx.eyes[5]) then return end
    local pc,pawn=s.pc,s.pawn
    return live(pc) and live(pawn) and live(s.world) and live(ctx.body.actor) and live(ctx.body.mesh)
        and pc.bShowMouseCursor~=true and pc.bIsPaused~=true and pc.bCinematicMode~=true
        and pc.bInCinematicMode~=true and pawn.bInCinematicMode~=true
        and pawn.bInputEnabled~=false and pawn.bIsLocalViewTarget~=false and same(pawn.Controller,pc)
        and pc:IsLocalPlayerController()==true and pc:IsLookInputIgnored()==false
        and same(pc:GetViewTarget(),pawn)
end
-- Eligibility for a new hit is stricter than continuity of an existing
-- grip. A hit reaction can temporarily disable damage and Health may
-- reach zero one or more frames before IsAlive and the body simulation.
local function eligibility(row,held)
    local a=row.actor
    local n=row.hp.Health
    if type(n)~="number" or not(n> -1e6 and n<1e6) then return nil,"health" end
    local r=live(a.AIThrowingMechanicReceiver)
    if r and r.bIsInteracting==true or live(safe(a,"GetAttachParentActor")) then return nil,"attached" end
    if n<=0 then
        if safe(row.hp,"IsFainted")==true then return nil,"fainted" end
        if safe(row.hp,"IsAlive")==false then return 0 end
        if held then return 0,"dying" end
        return nil,"dying"
    end
    if not held and (a.bCanBeDamaged==false or row.hp.bCanHealthBeDecreased==false) then return nil,"protected" end
    return n
end
-- Cached rows always need live identity checks before contact or damage.
local function health(s,row,held)
    local a=row.actor
    if not live(a) or same(a,s.pawn) or a.bActorIsBeingDestroyed==true or a.bHidden==true
        or a.bArrested==true or a.CanBeArrested==true then return nil,"actor" end
    if not live(row.mesh) or not same(a.Mesh,row.mesh) or not live(row.hp)
        or not same(a.HealthComponent,row.hp) then return nil,"component" end
    return eligibility(row,held)
end
local function location(s,row,hp)
    -- A thrown body can be metres away from the character capsule.
    if type(hp)=="number" and hp<=0 then
        local m=row.mesh
        return vec(m:IsSimulatingPhysics(s.pelvis) and m:GetSocketLocation(s.pelvis) or m:K2_GetComponentLocation())
    end
    return vec(row.actor:K2_GetActorLocation())
end
local function collect(s,a,classes)
    if not live(a) or a.bHidden==true or a.bActorIsBeingDestroyed==true then return end
    -- UClass identity is shared by the squad. Cache the expensive path lookup
    -- only within this traversal, never across level or Blueprint changes.
    local class=a:GetClass()
    local key=class.GetAddress and class:GetAddress() or class
    local allowed=classes[key]
    if allowed==nil then
        allowed=actors[class:GetFullName():gsub("%z+$","")]==true
        classes[key]=allowed
    end
    if not allowed or same(a,s.pawn) or a.bArrested==true or a.CanBeArrested==true
        or not same(s.lib:GetPlayerController(a,0),s.pc) then return end
    -- The components below were just read from this actor on the game
    -- thread. Re-reading them through reflection allocates new wrappers.
    local row={actor=a,mesh=a.Mesh,hp=a.HealthComponent}
    if not live(row.mesh) or not live(row.hp) then return end
    local id=a:GetAddress()
    local prior=s.pool[id]
    local hp=eligibility(row,prior and s.hold and s.hold.row==prior)
    if not hp then return end
    local pos=location(s,row,hp)
    if prior and same(prior.actor,a) and same(prior.hp,row.hp) and same(prior.mesh,row.mesh) then row=prior end
    row.loc=pos
    return row,id
end
-- Refresh candidates only during a fresh approach or a moving fist/tip.
-- During active contact, broad phase reads positions at most 12.5 times/s.
local function nearby(s)
    local fresh=s.time>=s.refresh
    if fresh then
        local list=FindAllOf("CH_Enemy_Base_C") or {}
        local pool,classes={},{}
        for i=1,math.min(144,#list) do
            local ok,row,id=pcall(collect,s,list[i],classes)
            if ok and row then pool[id]=row end
        end
        s.pool,s.refresh,s.nearAt=pool,s.time+.95,0
    end
    if s.time>=s.nearAt then
        s.near={}
        for key,row in pairs(s.pool) do
            local a=row.actor
            if fresh or live(a) and a.bHidden~=true and live(row.mesh) and live(row.hp) then
                local loc=fresh and row.loc or location(s,row,row.hp.Health)
                row.loc=loc
                local x,y,z=loc.x-s.eye.x,loc.y-s.eye.y,loc.z-s.eye.z
                if x*x+y*y+z*z<330*330 then
                    s.near[#s.near+1]=row
                end
            else s.pool[key]=nil end
        end
        s.nearAt=s.time+.08
    end
end
local function query(s,from,to,r)
    if not s.lib then return end
    nearby(s)
    local best
    local function consider(row)
        local ok,hit=pcall(boneHit,row,from,to,r,s.time)
        if ok and hit and (not best or hit.t<best.t) then best=hit
        elseif not ok and not s.warned then log("bone contact unavailable %s",tostring(hit));s.warned=true end
    end
    local held=s.hold and s.hold.row
    if held and len(sub(from,s.hold.last))<168 then consider(held) end
    for _,row in ipairs(s.near) do
        if row~=held and len(sub(to,row.loc))<143 and health(s,row) then consider(row) end
    end
    if not best or not s.sys then return end
    -- A wall between the eye and contact blocks grip and damage. Do not
    -- trace through the target itself or use a hit from a hidden pawn.
    if s.sys:LineTraceSingle(s.pawn,xyz(s.eye),xyz(best.point),0,false,
        {s.pawn,s.body.actor,best.actor},0,{},true,blank,blank,0)==false then return best end
end
-- Touch follows the closest capsule to the palm. A straight punch still
-- uses the independent swept ray above, never the displayed IK wrist.
-- Reuse the combat pool and bone samples across both hands. Outside reach
-- there are no per-finger traces and no continuous skeleton sampling.
local function skin(s,focus,prior,travel)
    if not s.lib or not s.eye or not s.sys or s.lag then return end
    local held=s.hold and s.hold.row
    if not held or not s.near then nearby(s) end
    local nearest,dist
    local function consider(row,p)
        if not p then return end
        local d=sub(focus,p)
        local d2=dot(d,d)
        if d2<122^2 and (not dist or d2<dist) then nearest,dist=row,d2 end
    end
    if held then consider(held,s.hold.last) end
    for _,row in ipairs(s.near or {}) do
        if row~=held then consider(row,row.loc) end
    end
    if not nearest or not health(s,nearest,nearest==held) then return end
    local m=nearest.mesh
    if m.bHiddenInGame==true or not same(m:GetOwner(),nearest.actor) then return end
    local b=nearest.skeleton
    local delay=prior and .022 or .046
    if not (b and b.time and s.time-b.time<delay) then b=sample(nearest,m,s.time) end
    local pos=b.pos
    local best,n,center,radius,axis,zone,rank
    local function near(id,a,e,r,kind)
        local bone=b[id]
        if not (a and bone) then return end
        local dx,dy,dz=focus.x-a.x,focus.y-a.y,focus.z-a.z
        local x,y,z,t=0,0,0,0
        if e then
            x,y,z=e.x-a.x,e.y-a.y,e.z-a.z
            local length=x*x+y*y+z*z
            if length>.01 and length<4900 then
                t=math.max(0,math.min(1,(dx*x+dy*y+dz*z)/length))
                dx,dy,dz=dx-x*t,dy-y*t,dz-z*t
            else e=nil end
        end
        local d=dx*dx+dy*dy+dz*dz
        if not (d<(r+15)^2) then return end
        d=math.sqrt(d)
        local samePatch=prior and prior.row==nearest and prior.boneIndex==bone.index
        local cost=d-r-(samePatch and 1.8 or 0)
        if rank and cost>=rank or m:IsBoneHiddenByName(bone.key) then return end
        local out=d>.01 and v(dx/d,dy/d,dz/d) or samePatch and prior.normal
        -- A hand can cross a wrist or ankle between 72 Hz samples.
        -- Use the entry side of a fast chord, not its far endpoint.
        if not samePatch and travel and d<r+3 then
            local incoming=travel
            if e and t>0 and t<1 then
                local u=v(x,y,z)
                incoming=add(travel,u,-dot(u,travel)/dot(u,u))
            end
            local before=sub(v(dx,dy,dz),incoming)
            if dot(before,before)>r*r and (not out or dot(before,out)<0) then
                out=normal(before)
            end
        end
        if not out then return end
        -- Do not let a palm pop out of the opposite side on a deep push.
        if samePatch and dot(out,prior.normal)<.1 and
            (d<r+1 or dot(out,prior.normal)<-.45) then out=prior.normal end
        best,n,center,radius,axis,zone,rank=bone,out,v(a.x+x*t,a.y+y*t,a.z+z*t),r,e and v(x,y,z),kind,cost
    end
    near("head",b.headCenter,nil,10.4,"head")
    near("neck",pos.neck,pos.head,6.6,"neck")
    for _,link in ipairs(links) do near(link[1],pos[link[1]],pos[link[2]],link[3],link[4]) end
    for _,link in ipairs(torso) do near(link[1],pos[link[1]],pos[link[2]],link[3],"torso") end
    if best then
        return {actor=nearest.actor,row=nearest,bone=best.key,boneIndex=best.index,normal=n,
            point=add(center,n,radius),zone=zone,radius=radius,axis=axis,time=s.time}
    end
end
local function touchGrip(s,key,h)
    local contact=s.contact and s.contact.skin
    local hit=contact and contact[key]
    if not hit or not s.eye or s.time-hit.time>.055 or not health(s,hit.row) or
        len(sub(h.p,hit.point))>23 or hit.row.mesh:IsBoneHiddenByName(hit.bone) then return end
    -- The open hand can be pressed against a body on the other side of a
    -- thin partition. Never let a cached contact grant a blind grip.
    if s.sys:LineTraceSingle(s.pawn,xyz(s.eye),xyz(hit.point),0,false,
        {s.pawn,s.body.actor,hit.actor},0,{},true,blank,blank,0)==false then return hit end
end
local function damage(s,row,amount,label)
    local hp=health(s,row)
    if not (hp and hp>0 and s.kind and s.lib and amount>0) then return end
    local threshold=row.hp.ImmortalityThreshold
    threshold=type(threshold)=="number" and math.max(0,threshold) or 0
    if hp<=threshold then return end
    if amount+.000002*hp>=hp-threshold then amount=hp-threshold end
    local dealt=s.lib:ApplyDamage(row.actor,amount,s.pc,s.pawn,s.kind)
    local after=live(row.hp) and row.hp.Health
    if s.hold and s.hold.row==row and type(after)=="number" and after<hp then
        s.hold.reaction=s.time+.30
        if after<=0 then s.hold.fatal=true end
    end
    log("%s hp=%.1f -> %s dealt=%s",label,hp,tostring(after),tostring(dealt))
    return type(after)=="number" and after<hp
end
local function strike(s,hit,dir,power)
    local row=hit.row
    local hp=health(s,row)
    if not hp then return end
    local m=row.mesh
    if hp==0 then
        if m:IsSimulatingPhysics(hit.bone)==true then
            if power>0 then s.hitCue={power=math.min(1,power/550)} end
            if power>0 and not (s.hold and s.hold.row==row) and not (s.pin and s.pin.row==row) then
                -- A fixed impulse on a hand used to accelerate it many times
                -- faster than the trunk. Bound the kick by local bone mass.
                local mass=safe(m,"GetBoneMass",hit.bone,true)
                mass=type(mass)=="number" and math.min(8,math.max(.25,mass)) or 1
                local dv=480*power/math.sqrt(power*power+280*280)
                safe(m,"AddImpulseAtLocation",xyz(add(zero,dir,mass*dv)),xyz(hit.point),hit.bone)
            end
            if Impact then pcall(Impact.hit,s,hit,dir,power,power>0 and "punch" or "spike") end
            return true
        end
        return
    end
    if power>0 then
        local speed=1490*power/math.sqrt(power*power+402*402)
        local impulse=add(zero,dir,speed)
        impulse.z=math.max(188,math.min(455,impulse.z*.58+80))
        if s.hold and s.hold.row==row or s.pin and s.pin.row==row then impulse=nil end
        if impulse then row.actor:LaunchCharacter(xyz(impulse),true,true) end
        local ok=damage(s,row,math.min(335,62+power*.47),"punch")
        if ok then
            -- This branch was entered on a living character. A lethal
            -- blow may have reduced Health to zero in ApplyDamage already.
            local alive=live(row.hp) and row.hp.Health>0
            s.hitCue={power=math.min(1,power/550),hp=alive and row.hp or nil,final=not alive}
        end
        if ok and impulse and live(row.hp) and row.hp.Health<=0 then
            s.kick={row=row,v=impulse,untilTime=s.time+.3}
        end
        return ok
    end
    local full=row.hp.MaxHealth
    if not (type(full)=="number" and full>=hp and full<1e6) then full=math.max(hp,row.max or 0) end
    row.max=full
    local count=({head=1,neck=1,torso=3,arm=7,leg=7})[hit.zone] or 3
    return damage(s,row,full/count,"spike "..hit.zone)
end
local function thrown(s,row,hp,force,pos,samples)
    s.flight={row=row,hp=hp,dir=normal(force),power=len(force),pos=pos,start=s.time,force=force,
        flat=normal(v(force.x,force.y,0)) or zero,peak=0,down=0,travel=0,forward=0,samples=samples}
    if hasGlass and not samples then pcall(Glass.sampleBody,s.flight) end
end
local function pushBody(s,m,force,limit)
    local old=vec(m:GetPhysicsLinearVelocity(s.pelvis))
    local axis=normal(force)
    if not axis or len(old)>=6000 then return end
    -- Preserve transverse momentum. Ragdoll activation can already carry
    -- the entire launch, or only part of it. Never apply the impulse twice.
    local dv=len(force)-dot(old,axis)
    if dv>15 then m:AddImpulseToAllBodiesBelow(xyz(add(zero,axis,math.min(dv,limit))),s.pelvis,true,true) end
end
local function inherit(s)
    local k=s.kick
    if not k then return end
    local m=k.row.mesh
    if s.time>k.untilTime or s.hold and s.hold.row==k.row then
        if k.thrown then log("throw end %s",s.time>k.untilTime and "no-pelvis" or "caught") end
        s.kick=nil;return
    end
    local hp,reason=health(s,k.row,true)
    if hp~=0 then
        if k.thrown then log("throw end %s",reason or "state") end
        s.kick=nil;return
    end
    if reason=="dying" then return end
    if m:IsSimulatingPhysics(s.pelvis) then
        s.kick=nil
        if s.pin and s.pin.row==k.row then return end
        pushBody(s,m,k.v,k.thrown and 2800 or 1080)
        if hasGlass and k.thrown then thrown(s,k.row,0,k.v,k.pos or vec(m:GetCenterOfMass(s.pelvis)),k.samples) end
    end
end
-- A live enemy follows through CharacterMovement. Simulate only its free
-- limbs, retaining the game's own collision responses and animation root.
local limbs={"upperarm_l","upperarm_r","thigh_l","thigh_r"}
local function unswing(s,g)
    if not g.limbs then return end
    local body=g.limbs
    g.limbs=nil
    local m=g.row.mesh
    if not live(m) or not live(g.row.actor) or not same(m:GetOwner(),g.row.actor)
        or m:IsSimulatingPhysics(s.pelvis) then return end
    for _,key in ipairs(body) do
        safe(m,"SetAllBodiesBelowPhysicsBlendWeight",key,0,false,true)
        safe(m,"SetAllBodiesBelowSimulatePhysics",key,false,true)
    end
    if body.promoted and m:GetCollisionEnabled()==3 and m:IsAnySimulatingPhysics()==false then
        m:SetCollisionEnabled(1)
    end
end
local function swing(s,g)
    local m=g.row.mesh
    local mode=m:GetCollisionEnabled()
    if not (mode==1 or mode==3) or m:GetBoneIndex(s.pelvis)<0 or
       m:IsAnySimulatingPhysics()~=false or m.bBlendPhysics==true then return true end
    g.limbs={promoted=mode==1}
    if mode==1 then m:SetCollisionEnabled(3) end
    -- Let the other limbs swing. Simulating the chain we are gripping
    -- makes the hand chase a pendulum during each hit reaction.
    local part=g.contact and g.contact.bone
    local id=type(part)=="string" and part or part and safe(part,"ToString")
    local limb,side
    if id then limb,side=id:lower():match("^(%a+)_([lr])$") end
    local fixed=side and ((limb=="hand" or limb=="lowerarm" or limb=="upperarm") and "upperarm_" or "thigh_")..side
    for _,name in ipairs(limbs) do
        local key=FName(name)
        if name~=fixed and m:GetBoneIndex(key)>=0 then
            g.limbs[#g.limbs+1]=key
            m:SetAllBodiesBelowSimulatePhysics(key,true,true)
            m:SetAllBodiesBelowPhysicsBlendWeight(key,1,false,true)
        end
    end
    return #g.limbs>=2
end
local function releaseHandle(s,g)
    local handle=g.handle
    g.handle,g.bone=nil,nil
    if not (live(handle) and live(s.body.actor) and same(handle:GetOwner(),s.body.actor)) then return end
    local grabbed=live(handle:GetGrabbedComponent())
    if grabbed and not same(grabbed,g.row.mesh) then return end
    if grabbed then safe(handle,"ReleaseComponent") end
    safe(handle,"SetComponentTickEnabled",false)
end
local function detach(s,reason)
    local g=s.hold
    if not g then return end
    log("grip end side=%s reason=%s mode=%s elapsed=%.3f hp=%s",g.side,reason or "reset",
        g.handle and "physics" or g.waiting and "pending" or "live",s.time-g.start,tostring(g.hp))
    Armor.release(s)
    s.hold=nil
    pcall(unswing,s,g)
    if g.handle then releaseHandle(s,g) end
end
-- A death montage can move the mesh for ~270 ms before Chaos owns the
-- torso. Keep the actual surface contact, not a new projection onto the
-- centre of mass of the already falling body. Capture numbers by value.
local function anchorFrame(m,bone)
    local t=safe(m,"GetSocketTransform",bone,0)
    if not (t and t.Translation and t.Rotation) then return end
    local joint=copy(t)
    local scale=t.Scale3D and vec(t.Scale3D) or v(1,1,1)
    if not (valid(joint.p) and valid(joint.q) and valid(scale)
        and math.abs(scale.x)>.001 and math.abs(scale.y)>.001 and math.abs(scale.z)>.001) then return end
    return joint,scale
end
local function gripAnchor(m,bone,point,skin)
    local frame,scale=anchorFrame(m,bone)
    if not frame then return end
    local p=G.relative(frame,{p=point,q=id}).p
    if not valid(p) or len(p)>65 then return end
    local anchor={bone=bone,p=v(p.x/scale.x,p.y/scale.y,p.z/scale.z)}
    if skin then
        local origin={p=zero,q=frame.q}
        anchor.normal=G.relative(origin,{p=skin.normal,q=id}).p
        if skin.axis then anchor.axis=G.relative(origin,{p=skin.axis,q=id}).p end
        anchor.radius=skin.radius
    end
    return anchor
end
local function anchorWorld(m,contact)
    local frame,scale=anchorFrame(m,contact.bone)
    if not frame then return end
    local p=contact.p
    local at=G.place(frame,{p=v(p.x*scale.x,p.y*scale.y,p.z*scale.z),q=id}).p
    if valid(at) then return at,frame.q end
end
local function carryTarget(g)
    local p=g.last
    return {X=p.x,Y=p.y,Z=p.z+(g.height or 0)}
end
local function ragdoll(s,g,bone,point,name)
    local m=g.row.mesh
    if not live(m) or not m:IsSimulatingPhysics(bone) or not same(m:GetOwner(),g.row.actor) then return end
    local handle=live(s.body.handHandle)
    if not handle then
        local cls=engine("PhysicsHandleComponent")
        if not cls then return end
        handle=live(s.body.actor:AddComponentByClass(cls,false,transform(zero,id),false))
        if not handle then return end
        s.body.handHandle=handle
        handle:SetComponentTickEnabled(false)
        handle:SetInterpolationSpeed(95)
        handle:SetLinearStiffness(135000)
        handle:SetLinearDamping(6500)
    end
    if not same(handle:GetOwner(),s.body.actor) or live(handle:GetGrabbedComponent()) then return end
    g.handle,g.bone=handle,bone
    handle:SetComponentTickEnabled(true)
    safe(handle,"GrabComponentAtLocation",m,bone,xyz(point))
    if not same(handle:GetGrabbedComponent(),m) then releaseHandle(s,g);return end
    local target=carryTarget(g)
    handle:SetTargetLocation(target)
    -- Brake only downward velocity inherited during the first handoff.
    -- Never repeat on a rebind, alter a throw, or force an upward kick.
    local brake=0
    if g.adjust and g.hp==0 and not g.transferred and m:IsSimulatingPhysics(s.pelvis) then
        local velocity=safe(m,"GetPhysicsLinearVelocity",s.pelvis)
        if velocity and velocity.Z< -50 and velocity.Z> -1800 then
            brake=math.max(0,math.min(280,math.min(0,g.velocity.z)-velocity.Z))
            if brake>0 then safe(m,"AddImpulseToAllBodiesBelow",xyz(v(0,0,brake)),s.pelvis,true,true) end
        end
    end
    g.transferred=true
    log("ragdoll grip %s bone=%s delay=%.3f anchor=%s dz=%.1f brake=%.1f supports=%d peak=%.1f",
        g.side,name or "contact",s.time-(g.waiting or s.time),g.contact and "local" or "fallback",
        target.Z-point.z,brake,g.supports or 0,g.maxDrift or 0)
    g.waiting,g.retry=nil,nil
    return true
end
-- The death montage can disable CharacterMovement for a quarter second.
-- During that gap LaunchCharacter does nothing. Sweep the non-physical
-- root by the error at the original bone, not by the pelvis displacement.
-- Don't change the montage or any velocities. Never move a physics root.
local function supportContact(s,g)
    if not g.contact or g.noSweep then return end
    local a,m=g.row.actor,g.row.mesh
    if not same(m:GetOwner(),a) or safe(m,"IsBoneHiddenByName",g.contact.bone) then return end
    local at=anchorWorld(m,g.contact)
    if not at then return end
    local delta=sub(g.last,at)
    delta.z=delta.z+(g.height or 0)
    local distance=len(delta)
    if distance>76 then return end
    if distance<.36 then return true end
    local shift=cap(delta,math.min(12,650*s.dt))
    -- If the game disabled capsule collision, a swept actor movement alone
    -- is insufficient. Verify the patch of space around the gripped joint.
    if safe(a,"GetActorEnableCollision")~=true then
        if not s.sys or safe(s.sys,"SphereTraceSingle",s.pawn,xyz(at),xyz(add(at,shift,1)),
            4,0,false,{s.pawn,s.body.actor,a},0,{},true,blank,blank,0)~=false then return end
    end
    if not pcall(invoke,a,"K2_AddActorWorldOffset",xyz(shift),true,{},true) then g.noSweep=true;return end
    g.supports=(g.supports or 0)+1
    g.maxDrift=math.max(distance,g.maxDrift or 0)
    -- All subsequent hand, spike and cover tests need the corrected pose.
    if g.row.skeleton then g.row.skeleton.time=nil end
    return true
end
local function supportPending(s,g)
    if not g.adjust or g.transferred or s.time-g.waiting>.55 then return end
    if supportContact(s,g) then return end
    local a=g.row.actor
    local movement=live(a.CharacterMovement)
    if not movement or not same(safe(movement,"GetOwner"),a) or safe(movement,"IsActive")~=true
        or safe(movement,"IsFalling")~=true then return end
    local origin=vec(a:K2_GetActorLocation())
    local want=add(g.last,g.liveOffset or g.offset,1)
    local delta=sub(want,origin)
    if len(delta)>65 then return end
    local force=add(zero,delta,math.min(23,.65/s.dt))
    force.z=force.z+490*math.min(.04,s.dt)
    safe(a,"LaunchCharacter",xyz(cap(force,450)),true,true)
end
-- Live limb simulation belongs to the grip. Only a native torso body
-- proves the transition. A replacement constraint must be on the same
-- actor and mesh, never a new candidate selected by a second query.
local function bindTorso(s,g,reason)
    if not g.waiting then
        g.waiting=s.time
        log("grip waiting side=%s reason=%s",g.side,reason or "torso")
    elseif s.time-g.waiting>1.15 then detach(s,"torso-timeout");return end
    if g.retry and s.time<g.retry then return end
    g.retry=s.time-g.waiting>.38 and s.time+.024 or nil
    s.torso=s.torso or {spine_03=FName("spine_03"),spine_02=FName("spine_02"),
        spine_01=FName("spine_01"),pelvis=s.pelvis}
    local m=g.row.mesh
    if not same(m:GetOwner(),g.row.actor) then detach(s,"mesh-owner");return end
    local chosen,at,label,nearest,physical
    for name,key in pairs(s.torso) do
        local i=m:GetBoneIndex(key)
        if i and i>=0 and m:IsSimulatingPhysics(key) then
            -- UE owns the simulated body and its limbs now.
            physical,g.limbs=true,nil
            if not safe(m,"IsBoneHiddenByName",key) then
                local center=vec(m:GetCenterOfMass(key))
                local d=sub(g.last,center)
                local dist=len(d)
                if dist<=116 and (not nearest or nearest>dist) then
                    chosen,at,label,nearest=m:GetBoneName(i),add(center,cap(d,14),1),name,dist
                end
            end
        end
    end
    if not physical and g.adjust then
        supportPending(s,g)
        return
    end
    local saved=g.contact
    if saved and m:GetBoneIndex(saved.bone)>=0 and m:IsSimulatingPhysics(saved.bone)
        and not safe(m,"IsBoneHiddenByName",saved.bone) then
        local point=anchorWorld(m,saved)
        if point and len(sub(point,g.last))<=116 and len(sub(point,vec(m:GetCenterOfMass(saved.bone))))<55 then
            local name=type(saved.bone)=="string" and saved.bone or safe(saved.bone,"ToString")
            if not ragdoll(s,g,saved.bone,point,name) then g.retry=s.time+.052 end
            return
        end
    end
    if chosen then
        local outward=normal(sub(at,vec(m:GetCenterOfMass(chosen)))) or normal(sub(s.eye,at))
        g.contact,g.height=gripAnchor(m,chosen,at,outward and {normal=outward,radius=13}),nil
        if not ragdoll(s,g,chosen,at,label) then g.retry=s.time+.052 end
    end
end
local function grip(s,key,h,hit)
    local row=hit.row
    local hp=health(s,row)
    if not hp or len(sub(hit.point,h.p))>25 then return end
    local offset=sub(vec(row.actor:K2_GetActorLocation()),h.p)
    if hp>0 and (len(offset)>132 or row.mesh:IsSimulatingPhysics(s.pelvis)) then return end
    local g={side=key,row=row,start=s.time,offset=offset,last=h.p,velocity=zero,history=Motion.new(),next=0,hp=hp}
    g.contact=gripAnchor(row.mesh,hit.bone,hit.point,hit)
    g.visible=hit.visible
    g.history:push(s.dt,{p=sub(h.p,s.anchor),q=h.q})
    s.hold=g
    if hp==0 then
        if not ragdoll(s,g,hit.bone,hit.point) then bindTorso(s,g,"contact") end
        if not s.hold then return end
    else
        -- Ease the actual patch of skin/armour into the palm. A fixed
        -- "18 cm ahead of the chest" offset pulls an arm grip sideways.
        g.adjust=cap(sub(h.p,hit.point),21)
        g.original=sub(hit.point,add(h.p,offset,1))
        g.height=math.max(-6,math.min(23,hit.point.z-h.p.z))
        local ok,done=pcall(swing,s,g)
        if not ok or not done then unswing(s,g) end
        log("grip %s swing=%s hp=%.1f zone=%s bone=%s r=%.1f",key,tostring(g.limbs and #g.limbs or 0),hp,
            hit.zone,tostring(type(hit.bone)=="string" and hit.bone or safe(hit.bone,"ToString")),hit.radius or 0)
    end
    if s.flight and s.flight.row==row then s.flight=nil end
    Armor.acquire(s,g)
end
local function throwVector(v,gain)
    -- A fast overarm throw finishes well below horizontal. Captured
    -- swings had downward / planar ratios of 1.62 and 2.27 and stopped
    -- within 60 cm. Keep the horizontal heading and true vertical slams.
    local planar=math.sqrt(v.x*v.x+v.y*v.y)
    local slope=-v.z/math.max(1,planar)
    local reach=math.max(0,math.min(1,(planar-75)/85))
    local assist=math.max(0,math.min(1,(1.18+1.8*reach-slope)/.8))
    assist=assist*assist*(3-2*assist)
    gain=gain*(1+.38*math.max(0,1-planar/190)*assist)
    local z=v.z*gain
    local arc=math.max(415,planar*gain*.26)
    z=z+math.max(0,arc-z)*assist
    return cap({x=v.x*gain,y=v.y*gain,z=z},2520),assist
end
-- Grip-up can arrive after the wrist has stopped. Cache only a sustained
-- swing of the actual palm relative to player movement. Do not retain
-- one noisy sample, a push against scenery or a change of direction.
local function sustained(history,v,speed)
    local moving=false
    for i=#history,1,-1 do
        local s=history[i]
        if s.x*v.x+s.y*v.y+s.z*v.z>speed*70*s.dt then
            if moving then return true end
            moving=true
        end
    end
end
local function trackSwing(g,h,now)
    local history,peak=g.history,g.peak
    local step=history[#history]
    if h.sceneBlocked or not step then g.peak=nil;return end
    if peak and now-peak.at>.108 then g.peak=nil;peak=nil end
    if peak then
        local p,o,d=history.p,peak.origin,peak.v
        if (p.x-o.x)*d.x+(p.y-o.y)*d.y+(p.z-o.z)*d.z< -3.5*peak.speed then
            -- A deliberate reversal starts a fresh stroke. Otherwise a
            -- brief backswing can leak into a forward release.
            g.peak=nil
            history:reset()
            history:push(step.dt,g.tracked)
            return
        end
    end
    if not h.grip or history.elapsed<.032 or step.x^2+step.y^2+step.z^2<(90*step.dt)^2 then return end
    local v=history:velocity()
    local speed=len(v)
    if speed<145 or peak and speed<peak.speed*.97 or speed*math.min(history.elapsed,.075)<9
        or v.x*step.x+v.y*step.y+v.z*step.z<=0 then return end
    if sustained(history,v,speed) then
        peak=peak or {}
        peak.v,peak.speed,peak.at,peak.origin=v,speed,now,history.p
        g.peak=peak
    end
end
local function releaseVelocity(g,now)
    local v=g.history:velocity()
    local speed=len(v)
    local peak=g.peak
    if peak then
        local d,age=peak.v,now-peak.at
        local scale=math.min(1,1-(age-.065)*8)
        if age>=0 and age<=.108 and speed<peak.speed*scale*.9
            and (speed<65 or d.x*v.x+d.y*v.y+d.z*v.z>.4*speed*peak.speed) then
            return {x=d.x*scale,y=d.y*scale,z=d.z*scale},age
        end
    end
    if g.history.elapsed>=.032 and speed>95 and sustained(g.history,v,speed) then return v end
    return {x=0,y=0,z=0}
end

local function move(s,h)
    local g=s.hold
    local hp,reason=health(s,g.row,true)
    if not hp or not h or h.busy then detach(s,reason or "busy");return end
    if hp<g.hp then g.reaction=s.time+.30 end
    g.hp=hp
    local a,m=g.row.actor,g.row.mesh
    -- Subtract capsule travel, not HMD motion. A stationary hand while
    -- sprinting is a release, not a throw. Any gap resets the history.
    g.tracked={p=sub(h.p,s.anchor),q=h.q}
    local last=g.history.p
    if s.lag then g.history:reset() end
    if not g.history:push(s.dt,g.tracked) then
        -- IK can abruptly change the wrist roll on contact. It must not
        -- become a throw or detach a hand whose position is continuous.
        local limit=s.lag and 35 or math.min(28,1100*s.dt)
        if not (last and g.history.p and len(sub(last,g.tracked.p))<=limit) then
            detach(s,"tracking-jump");return
        end
        g.peak,g.velocity,g.last=nil,zero,h.p
    end
    trackSwing(g,h,s.time)
    local dt=s.dt
    if g.handle and (not live(g.handle) or not same(g.handle:GetGrabbedComponent(),m)
        or not m:IsSimulatingPhysics(g.bone) or safe(m,"IsBoneHiddenByName",g.bone)
        or len(sub(vec(m:GetCenterOfMass(g.bone)),h.p))>125) then
        releaseHandle(s,g)
        reason=reason or "constraint-lost"
    end
    local physics=g.handle or hp==0 or m:IsSimulatingPhysics(s.pelvis)
    if physics and h.grip then
        g.last=h.p
        if g.handle then g.handle:SetTargetLocation(carryTarget(g)) else bindTorso(s,g,reason) end
        return
    end
    local pos=vec(a:K2_GetActorLocation())
    if not physics and (not g.adjust or len(sub(sub(pos,g.offset),h.p))>112) then
        detach(s,"range");return
    end
    if h.grip then
        g.waiting,g.retry,g.transferred=nil,nil,nil
        g.liveOffset=sub(pos,g.last)
        local reaction=g.reaction and s.time<g.reaction
        -- Separate animation from root motion. Damp only the changing
        -- skeletal offset. Controller translation remains unfiltered.
        local at
        if g.contact then
            at,g.surfaceQ=anchorWorld(m,g.contact)
            g.surface,g.surfaceTime=at,s.time
        end
        if at and len(sub(at,pos))<150 then
            local shift=cap(sub(sub(at,pos),g.original),38)
            local old=g.shift or zero
            g.shift=add(old,sub(shift,old),1-math.exp(-dt*(reaction and 36 or 21)))
            if not reaction and len(g.velocity)<95 and s.time>=(g.measure or 0) then
                g.measure=s.time+.045
                g.height=math.max(-6,math.min(23,at.z-g.last.z))
            end
        end
        local wanted=add(add(h.p,g.offset,1),g.adjust,smooth((s.time-g.start)/.19))
        if g.shift then wanted=sub(wanted,g.shift) end
        local delta=sub(wanted,pos)
        local alpha=1-math.exp(-dt/.03)
        g.velocity=add(add(g.velocity,g.velocity,-alpha),sub(h.p,g.last),alpha/dt)
        g.last=h.p
        local moving=reaction or len(g.velocity)>18 or len(delta)>1.5
        if not moving and s.time<g.next then return end
        local interval=moving and dt or math.max(.036,dt)
        local force=add(add(zero,delta,(1-math.exp(-dt*27))/dt),g.velocity,.6)
        force.z=force.z+490*interval
        a:LaunchCharacter(xyz(cap(force,1280)),true,true)
        g.next=s.time+interval
        return
    end
    local velocity=releaseVelocity(g,s.time)
    detach(s,"grip-up")
    if s.pin and s.pin.row==g.row then return end
    if len(velocity)<=95 then log("release %s",g.side);return end
    local force=throwVector(velocity,9.6)
    if physics then
        s.kick={row=g.row,hp=0,v=force,untilTime=s.time+.48,thrown=true,
            pos=hasGlass and m:IsSimulatingPhysics(s.pelvis) and vec(m:GetCenterOfMass(s.pelvis)) or nil}
        if s.kick.pos then pcall(Glass.sampleBody,s.kick) end
    else
        a:LaunchCharacter(xyz(force),true,true)
        thrown(s,g.row,hp,force,pos)
    end
    log("throw %s speed=%.1f",g.side,len(force))
end
local function flight(s)
    local f=s.flight
    if not f then return end
    local function finish(reason)
        log("throw end %s travel=%.0f age=%.3f peak=%.0f panes=%d",reason,f.travel,s.time-f.start,f.peak,
            f.glass and f.glass.pool and #f.glass.pool or 0)
        s.flight=nil
    end
    local hp,reason=health(s,f.row,true)
    if not hp or hp>f.hp or s.time-f.start>4.8 then return finish(reason or "expired") end
    if s.hold and s.hold.row==f.row or s.pin and s.pin.row==f.row then return finish("caught") end
    local rag=f.hp==0
    local m=f.row.mesh
    if hp==0 and not rag then
        -- NPCs can take a bullet in mid-air. Never count the animation
        -- transition from capsule to pelvis as a collision or a sweep.
        if not m:IsSimulatingPhysics(s.pelvis) then return end
        f.pos=vec(m:GetCenterOfMass(s.pelvis))
        f.radius,f.axis,f.samples,f.stop,f.peak,f.down=nil,nil,nil,nil,0,0
        rag=true
    end
    f.hp=hp
    if rag and (s.time-f.start>1.3 or not m:IsSimulatingPhysics(s.pelvis)) then return finish("rest") end
    local pos=vec(rag and m:GetCenterOfMass(s.pelvis) or f.row.actor:K2_GetActorLocation())
    local prev=f.pos
    local d=sub(pos,prev)
    f.pos=pos
    -- A physics sample can straddle two XR frames. Do not lose an
    -- entire throw on a repeated pose followed by a double-length step.
    local dist=len(d)
    if not valid(d) or dist>math.min(210,3900*math.max(s.dt,.04)) then return finish("jump") end
    local dt=math.max(s.dt,dist/math.max(2000,f.power*1.22))
    local along=dot(d,f.flat)/dt
    local down=-d.z/dt
    f.travel=f.travel+math.max(0,dot(d,f.flat))+math.abs(d.z)
    f.forward=f.forward+math.max(0,dot(d,f.dir))
    if hasGlass and (f.pane or f.power>230 and (f.stop or along>160 or f.peak>160 or s.time-f.start<.07)) then
        local direction=along>160 and normal(d) or f.dir
        local result=Glass.body(s,f,xyz(prev),xyz(add(pos,direction,rag and 24 or 49)),xyz(pos))
        if result=="wait" then
            -- The pane owns this stop until Chaos removes its collision.
            -- A refused break must not become a second wall hit.
            f.peak=math.max(f.peak,along)
            return
        elseif result=="blocked" then
            return finish("blocked")
        elseif result=="clear" then
            if along<math.max(f.peak,f.power*dot(f.dir,f.flat))*.65 then
                local force=cap(v(f.force.x,f.force.y,f.force.z-980*(s.time-f.start)),f.power*.87)
                if rag then pushBody(s,m,force,2460)
                else f.row.actor:LaunchCharacter(xyz(force),true,true) end
            end
            f.stop,f.peak,f.down=nil,0,0
            log("throw pane clear")
            return
        end
    end
    if f.stop then
        local current=f.wall and along or down
        if current<f.stop*.55 then
            if s.time-f.stopped<.022 then return end
            finish(f.wall and "wall" or "floor")
            if rag then return end
            local carried=math.min(f.forward*24,f.power*.72,1360)
            damage(s,f.row,math.min(440,78+math.max(f.stop,carried)*.265),"throw contact")
            return
        end
        f.stop=nil
    end
    if f.travel>=6 then
        if f.peak>160 and along<f.peak*.40 then f.stop,f.wall,f.stopped=f.peak,true,s.time
        elseif f.down>95 and down<f.down*.40 then f.stop,f.wall,f.stopped=f.down,false,s.time end
    elseif s.time-f.start>.18 then return finish("stationary") end
    f.peak=math.max(f.peak-1200*s.dt,along)
    f.down=math.max(f.down-450*s.dt,down)
end
local function palm(ctx,root,w,key)
    local right=key=="r"
    local side=right and "right" or "left"
    local b=ctx.body.bind[side]
    local wrist=ctx.tracked and ctx.tracked[key] or G.place(root,ctx.pose[side].hand)
    local p=ctx.p
    local base=w and w[key]
    local h={wrist=wrist,grip=(right and p.rightGrip or p.leftGrip),trigger=right and p.rightTrigger or p.leftTrigger}
    if not b.handSocket then b.handSocket=restPalm(b,4) end
    if base then h.p,h.q=base.p,base.q
    else
        local t=G.place(wrist,b.handSocket)
        h.p,h.q,h.contactPalm=t.p,t.q,t
    end
    -- A spin or an old visual target on the other side cannot claim
    -- this wrist. Still yield to a real support hand or reload grip.
    local held=active and active.hold and active.hold.side==key
    h.busy=w and (w.held and (w.side==key or w.supported) or w.reloadHand==key or
        not held and (w.held and w.spinning or w[side.."Target"]~=nil or base and base.gesture))
    return h
end
local function contacts(s,ctx,w,l,r)
    if s.contact==nil then s.contact=Contact.new(s,engine,live) or false end
    if not l then
        local root=frame(ctx)
        l,r=palm(ctx,root,w,"l"),palm(ctx,root,w,"r")
        l.grip,r.grip=false,false
    end
    s.eye=ctx.eyes and ctx.eyes[1]
    -- Display the hand on the same local point during hits and physics.
    -- A visual correction never enters LaunchCharacter or throw history.
    local held=s.hold
    if held and held.contact and held.surfaceTime~=s.time and ctx.digits then
        held.surface,held.surfaceQ=anchorWorld(held.row.mesh,held.contact)
        held.surfaceTime=s.time
    end
    -- A missing reflected field must not disable punching, grabs or the spike.
    if s.contact then
        local ok,err=pcall(Contact.step,s.contact,s,ctx,w,l,r,skin)
        if not ok then
            ctx.wallWrist,ctx.wallHit=nil,nil
            s.contact=false
            log("palm contacts disabled %s",tostring(err))
        end
    end
    if ctx.s.murphy then return end
    if Props.frame and s.eye then Props.frame(s,ctx,w,l,r,allowed) end
    Armor.step(s,ctx,w,boneHit,allowed,Impact)
    if Impact and s.eye then
        local ok,err=pcall(Impact.impact,s,ctx,w,l,r,query,strike,boneHit)
        if not ok and not s.impactWarn then log("impact skipped %s",tostring(err));s.impactWarn=true end
    end
    ctx.hitCue,s.hitCue=s.hitCue,nil
end
-- One diagnostic per approach, using only the sampled pool. Relative
-- offsets let a desktop replay line up a controller without a headset.
local function approach(s,key,h)
    if not s.pool or s.time<(s.traceAt or 0) then return end
    s.traceAt=s.time+1.5
    local nearest,dist,count=nil,nil,0
    for _,row in pairs(s.pool) do
        if row.loc then
            count=count+1
            local d=sub(row.loc,s.eye)
            local n=dot(d,d)
            if not dist or n<dist then nearest,dist=d,n end
        end
    end
    if not nearest then log("approach %s pool=0",key);return end
    local yaw=math.rad(s.yaw)
    local c,b=math.cos(yaw),math.sin(yaw)
    local p=sub(h.p,s.eye)
    log("approach %s pool=%d nearest-eye=%.1f,%.1f,%.1f palm-eye=%.1f,%.1f,%.1f",key,count,
        c*nearest.x+b*nearest.y,c*nearest.y-b*nearest.x,nearest.z,c*p.x+b*p.y,c*p.y-b*p.x,p.z)
end
local function handStep(s,key,h,ctx)
    local last=s[key]
    local edge=h.grip and last and not last.grip and not h.busy
    local wants=last and last.untilTime or 0
    if edge and not h.fist then wants=s.time+.23 end
    if h.busy or h.fist or not h.grip or s.hold or s.prop then wants=0 end
    h.untilTime=wants
    if h.busy or s.hold and s.hold.side==key or key=="r" and (s.extend or s.phase>0 or ctx.spikeWrist) then return end
    local axis=G.axes(h.q)
    h.front=add(h.p,axis,5)
    if h.fist then
        if not last or not (last.fist and last.front) or s.time<(s.punch[key] or 0) then return end
        local delta=sub(sub(h.front,last.front),s.travel)
        local speed=len(delta)/s.dt
        if speed<115 or speed>1200 or len(delta)>40 then return end
        local dir=normal(delta)
        local hit=query(s,last.front,add(h.front,dir,2),6)
        if hit and -dot(dir,hit.normal)>.2 then
            s.punch[key]=s.time+.25
            if strike(s,hit,dir,speed) and ctx.pulse then ctx.pulse(key,"impact") end
        end
    elseif wants>=s.time and s.time>=s.try[key] then
        s.try[key]=s.time+.029
        local choice=s.reserve and s.reserve[key]
        local hit,prop
        if choice and choice.ns==s.ns then
            hit,prop=choice.hit,choice.prop
            choice.hit,choice.prop=nil,nil
        else
            hit=touchGrip(s,key,h) or query(s,add(h.p,axis,-8),add(h.p,axis,13),7.5)
            if edge and not hit then prop=Props.pick(s,h) end
        end
        if edge then approach(s,key,h) end
        if hit then grip(s,key,h,hit);h.untilTime=0
        elseif prop and Props.take(s,key,h,prop) then h.untilTime=0 end
    end
end
local function gesture(s,key,h)
    local last=s[key]
    h.grip=h.grip>=(last and last.grip and .34 or .56)
    h.fist=h.grip and h.trigger>=(last and last.fist and .42 or .62)
end
-- As in 0.0.49 puncture.lua, attach a small stock wound to the struck
-- bone. Restrict any fallback geometry to the VR actor. Neither path
-- changes enemy materials, collision, damage or physics simulation.
local function releaseInset(slot)
    if not slot.attached then return end
    for _,obj in ipairs(slot) do
        if live(obj) and live(slot.owner) and same(safe(obj,"GetOwner"),slot.owner) then
            safe(obj,"SetVisibility",false,false)
            safe(obj,"K2_DetachFromComponent",1,1,1,false)
        end
    end
    slot.attached=nil
end
local function cleanMarks(s,now)
    local parts=s.body.handInsert
    if not (parts and parts.checkMarks) or now and now<parts.checkMarks then return end
    parts.checkMarks=nil
    for _,slot in ipairs(parts.marks) do
        if slot.attached then
            if not now or now>=slot.expires then releaseInset(slot)
            else parts.checkMarks=math.min(slot.expires,parts.checkMarks or math.huge) end
        end
    end
end
local function stain(s,parts)
    if parts.dry then return end
    if not live(parts.stain) then
        local cone,mat=asset("Cone"),asset("BasicShapeMaterial",nil,"Material")
        local cls=engine("StaticMeshComponent")
        if not (cone and mat and cls) then return end
        local obj=visual(s.body,cls,cone)
        tint(obj,mat,{X=.31,Y=.006,Z=.004},.14)
        parts.stain=obj
    end
    parts.cover=math.min(.92,(parts.wet and parts.cover or .49)+.15)
    parts.wet=s.time+12
    return true
end
local function decal(s,hit)
    if hit.component.bReceivesDecals==false or not engine("GameplayStatics:SpawnDecalAttached") then return end
    local mat=live(StaticFindObject("/Game/Meshes/Characters/Gore/GoreMeshDecals/M_GoreshotDecal_01.M_GoreshotDecal_01"))
    if not mat then return end
    local n=hit.normal
    local rot={Pitch=math.deg(math.atan(-n.z,math.sqrt(n.x*n.x+n.y*n.y))),
        Yaw=math.deg(math.atan(-n.y,-n.x)),Roll=0}
    rot.pitch=rot.Pitch
    -- KeepWorldPosition, no permanent decals. The game owns their lifetime.
    local obj=s.lib:SpawnDecalAttached(mat,{X=3.5,Y=2.15,Z=2.6},hit.component,hit.bone,xyz(hit.point),rot,1,18)
    if live(obj) then return "decal" end
end
local function inset(s,hit,slot)
    local shape,mat=asset("Sphere"),asset("BasicShapeMaterial",nil,"Material")
    local cls=engine("StaticMeshComponent")
    if not (shape and mat and cls) then return end
    local n=hit.normal
    n.up=math.abs(n.z)<.96 and v(0,0,1) or v(0,1,0)
    local q=G.hand({palm_world=hit.point,axes=n},false).q
    -- Two flattened surfaces give the dark entry depth and a narrow rim.
    for i=1,2 do
        local obj=live(slot[i])
        if obj and not same(safe(obj,"GetOwner"),s.body.actor) then obj=nil end
        if not obj then
            obj=visual(s.body,cls,shape)
            tint(obj,mat,i==1 and {X=.21,Y=.004,Z=.003} or {X=.013,Y=.001,Z=.001},i==1 and .18 or .71)
            slot[i]=obj
        end
        if not obj:K2_AttachToComponent(hit.component,hit.bone,1,1,1,false) then return end
        slot.attached=true
        local point=add(hit.point,n,i==1 and .015 or .15)
        local size=i==1 and {X=.006,Y=.018,Z=.021} or {X=.005,Y=.011,Z=.014}
        obj:K2_SetWorldTransform(transform(point,q,size),false,{},true)
        obj:SetVisibility(true,false)
    end
    return "inset"
end
local function mark(s,hit)
    local parts=s.body.handInsert
    local a,m=hit.actor,hit.component
    if not (parts and live(a) and live(m) and live(s.body.actor) and same(a.Mesh,m)
        and same(m:GetOwner(),a) and m:GetBoneIndex(hit.bone)==hit.boneIndex)
        or a.bActorIsBeingDestroyed==true or m.bIsBeingDestroyed==true or a.bHidden==true
        or m.bHiddenInGame==true or a.ArmoredBoneHit==true or safe(m,"IsBoneHiddenByName",hit.bone) then return end
    local ok,wet=pcall(stain,s,parts)
    if not ok then parts.dry=true end
    parts.marks=parts.marks or {}
    local pool=parts.marks
    local slot=pool[1]
    if slot and s.time<slot.expires and #pool>=12 then return end
    if slot and s.time>=slot.expires then table.remove(pool,1);releaseInset(slot) else slot={} end
    slot.expires,slot.owner=s.time+18,s.body.actor
    pool[#pool+1]=slot
    local success,method=pcall(decal,s,hit)
    if not (success and method) then
        success,method=pcall(inset,s,hit,slot)
        if success and method then parts.checkMarks=math.min(slot.expires,parts.checkMarks or math.huge)
        else releaseInset(slot);method=nil end
    end
    log("puncture %s wound=%s tip=%s",hit.zone,method or "unavailable",ok and wet and "wet" or "dry")
end

-- Sweep the whole visible shaft and the tip's path. Only an approach
-- from the solved hand can hurt a target; extension itself has no speed.
local function probe(s,base,tip,axis,length,ctx)
    local old=s.tip
    s.tip={point=tip,length=length}
    if not old then return end
    local delta=sub(sub(tip,old.point),s.travel)
    delta=add(delta,axis,old.length-length)
    local speed=len(delta)/s.dt
    if speed<70 or speed>=1250 or len(delta)>42 then return end
    local dir=normal(delta)
    if dot(axis,dir)<.38 then return end
    local hit=query(s,old.point,tip,.78) or query(s,base,tip,.78)
    if not hit or -dot(axis,hit.normal)<.35 or -dot(dir,hit.normal)<.4 then return end
    if s.latch and same(s.latch.actor,hit.actor) then return end
    local hp=health(s,hit.row,s.hold and s.hold.row==hit.row)
    if not hp then return end
    -- Death can switch the mesh to Chaos synchronously. Capture local
    -- coordinates before ApplyDamage, not in the displaced death pose.
    local contact=gripAnchor(hit.component,hit.bone,hit.point)
    s.latch={actor=hit.actor,point=hit.point,axis=axis}
    if not strike(s,hit,dir,0) then return end
    local audio=package.loaded.audio_vr
    if audio and audio.stab then pcall(audio.stab,hp>0,s.ns,hit.row.hp) end
    if ctx.pulse then ctx.pulse("r","spike") end
    if not contact or not live(hit.component) then return end
    local depth=({head=5.1,neck=4.4,torso=7.6,arm=3.7,leg=4.8})[hit.zone] or 5
    s.pin={row=hit.row,bone=hit.bone,contact=contact,axis=axis,entry=hit.point,depth=depth,max=0}
    if s.kick and s.kick.row==hit.row then s.kick=nil end
    local ok,why=pcall(mark,s,hit)
    if not ok and not s.warnMark then log("puncture skipped %s",tostring(why));s.warnMark=true end
end
-- A soft, positional constraint at the puncture supports a free ragdoll.
-- It must never compete with the other hand, pull from a distance, or
-- move the victim with the full unconstrained controller displacement.
local function supportPin(s,pin,hit)
    local m=pin.row.mesh
    if s.hold and s.hold.row==pin.row then
        if pin.handle then
            releasePinHandle(s,pin)
            pin.tried=nil
        end
        return
    end
    if pin.handle or pin.tried or not m:IsSimulatingPhysics(pin.bone) then return end
    pin.tried=true
    local h=live(s.body.spikeHandle)
    if not h then
        local cls=engine("PhysicsHandleComponent")
        if not cls then return end
        h=live(safe(s.body.actor,"AddComponentByClass",cls,false,transform(zero,id),false))
        if not h then return end
        s.body.spikeHandle=h
        safe(h,"SetInterpolationSpeed",45)
        safe(h,"SetLinearStiffness",45000)
        safe(h,"SetLinearDamping",2700)
    end
    if not same(safe(h,"GetOwner"),s.body.actor) or live(safe(h,"GetGrabbedComponent")) then return end
    pin.handle=h
    safe(h,"SetComponentTickEnabled",true)
    safe(h,"GrabComponentAtLocation",m,pin.bone,xyz(hit))
    if same(safe(h,"GetGrabbedComponent"),m) then
        safe(h,"SetTargetLocation",xyz(hit))
    end
end
-- Follow only the same bone, at bounded wrist reach. A backward hand
-- motion, a changed target, or a discontinuity releases without a throw.
local function pinned(s,tip,axis,length)
    local pin=s.pin
    if not pin then return end
    local hp=health(s,pin.row,true)
    if not hp or dot(axis,pin.axis)<.32 or safe(pin.row.mesh,"IsBoneHiddenByName",pin.bone) then
        releasePin(s);return
    end
    local hit=anchorWorld(pin.row.mesh,pin.contact)
    if not hit then releasePin(s);return end
    local d=sub(tip,hit)
    local depth=dot(d,axis)
    local reach=dot(sub(tip,pin.entry),pin.axis)
    pin.max=math.max(reach,pin.max)
    -- Retraction, not a flinch of the wound, unlocks the tip. Retain the
    -- pin while pushing deeper. A hard reach limit guards tracking loss.
    if len(d)>80 or len(add(d,axis,-depth))>36 or depth< -25 or
       (pin.max-reach>3 and (depth< -1.5 or reach< -2)) then
        releasePin(s);return
    end
    if hp==0 then supportPin(s,pin,hit) end
    local limit=math.min(pin.depth,length*.62)
    local lock=limit*(.65+.35*smooth(depth/math.max(.1,limit)))
    return sub(add(hit,axis,lock),tip)
end
local function surface(s,base,tip,axis)
    if not s.sys then return end
    local old=s.wall
    if old and len(sub(tip,old.tip))<.2 and s.time<old.next then return old.bias end
    local out={}
    local block=s.sys:SphereTraceSingle(s.pawn,xyz(base),xyz(tip),.78,0,false,
        {s.pawn,s.body.actor},0,out,true,blank,blank,0)
    local bias
    if block==true and type(out.Time)=="number" and out.Time>=0 and out.Time<1 then
        local at=add(base,sub(tip,base),out.Time)
        local n=out.Normal and vec(out.Normal) or add(zero,axis,-1)
        n=normal(n)
        if n then
            local distance=math.max(0,dot(sub(at,tip),n)+.07)
            bias=add(zero,n,math.min(18,distance))
        end
    end
    s.wall={tip=tip,next=s.time+.05,bias=bias}
    return bias
end
local function spike(s,ctx,h,root)
    local p=ctx.p
    local y,x=p.ry,p.rx
    local free=not h.busy and not (s.hold and s.hold.side=="r")
    local edge=false
    if not y or not x then s.up=nil
    elseif math.abs(y)<.335 then s.up=false
    elseif y>.645 then
        edge=s.up==false and math.abs(x)<.78*y and not(p.x or p.l3 or p.r3)
        s.up=true
    end
    local old=s.extend
    if not (free and h.fist) then s.extend=false
    elseif edge then s.extend=not s.extend end
    if not free then hide(s);return end
    if not s.extend and s.phase==0 then return end
    local parts=ctx.body.handInsert or insert(ctx.body)
    if not parts.ready then hide(s);return end
    if old~=s.extend then
        ctx.spikeCue=s.extend and "spikeExtend" or "spikeRetract"
        log(ctx.spikeCue)
    end
    ctx.spikeActive=s.extend
    s.phase=math.max(0,math.min(1,s.phase+(s.extend and 9 or -9)*s.dt))
    if s.phase<=0 then hide(s);return end
    local length=parts.length*smooth(s.phase)
    local socket=G.place(h.wrist,parts.mount)
    local base=socket.p
    local axis=G.axes(socket.q).up
    local tip=add(base,axis,length)
    if s.latch and not s.pin then
        local delta=sub(tip,s.latch.point)
        if dot(delta,s.latch.axis)<-4 or len(delta)>38 then s.latch=nil end
    end
    local bias
    if s.extend and length>.5 then
        if not s.pin then probe(s,base,tip,axis,length,ctx) end
        local old=s.wall
        bias=pinned(s,tip,axis,length) or surface(s,base,tip,axis)
        if ctx.pulse and not s.pin and bias and not (old and old.bias) then ctx.pulse("r","wall") end
    else releasePin(s);s.tip=nil end
    local wrist=h.wrist
    if bias then
        wrist={p=add(wrist.p,bias,1),q=wrist.q}
        ctx.spikeWrist=wrist
    end
    if s.extend and s.phase>=.92 and not s.pin and not s.latch then
        ctx.spikeTip=bias and add(tip,bias,1) or tip
    end
    draw(parts,G.relative(root,wrist),length,s.time)
end
function M.reset(reason)
    local s=active
    active=nil
    if s then
        if s.flight or s.kick and s.kick.thrown then log("throw end reset=%s",reason or "unknown") end
        Props.reset(s);detach(s,reason)
        if Impact then pcall(Impact.reset,s) end
        hide(s);cleanMarks(s)
    end
end
local relaxed,occupied={grip=false},{grip=true,busy=true}
local function start(ctx)
    local s=ctx.s
    return {pawn=s.pawn,body=ctx.body,world=s.world,pc=s.pc,token=ctx.p.token,
        pool={},refresh=0,nearAt=0,punch={},try={l=0,r=0},phase=0,extend=false,
        pelvis=FName("pelvis"),sys=engine("Default__KismetSystemLibrary"),
        lib=engine("Default__GameplayStatics"),kind=engine("DamageType")}
end
function M.step(ctx,w)
    local p=ctx.p
    local s=active
    -- The idle path still checks geometry, without any enemy scans.
    if not p.armInput or p.preview or p.leftLost or p.rightLost or ctx.dt<.001 or ctx.dt>holdGap then M.reset("input");return end
    if s and (s.body~=ctx.body or s.token~=p.token or not same(s.pawn,ctx.s.pawn) or
        not same(s.world,ctx.s.world) or not same(s.pc,ctx.s.pc) or p.ns<=s.ns) then M.reset("session");s=nil end
    if not s then s=start(ctx);active=s end
    local time=p.ns*1e-9
    local anchor=v(ctx.s.x,ctx.s.y,ctx.s.z)
    local travel=s.anchor and sub(anchor,s.anchor) or zero
    if s.ns and (p.ns-s.ns>holdGap*1e9 or len(travel)>45 or
        math.abs((ctx.s.yaw-s.yaw+180)%360-180)>16) then M.reset("discontinuity");return end
    local lag=ctx.dt>.055 or s.ns and p.ns-s.ns>55000000
    if lag then
        if s.lag or not (s.hold or s.pin or s.flight or s.kick and s.kick.thrown) then M.reset("frame-gap");return end
        -- Discard hand sweeps on a single hitch. Preserve verified anchors
        -- and the independent world-space trajectory, which checks its
        -- own distance budget. An XR stall alone is not a wall impact.
        s.tip,s.l,s.r=nil,nil,nil
        if s.flight then s.flight.stop=nil end
        if s.kick and not s.kick.thrown then s.kick=nil end
        s.up=nil
    end
    s.lag=lag
    s.time,s.dt,s.ns,s.anchor,s.travel,s.yaw=time,ctx.dt,p.ns,anchor,travel,ctx.s.yaw
    if ctx.s.murphy then
        -- Preserve the same palm and pistol sweeps, without robot-only
        -- spike, powered punches, armour impacts or ragdoll grabs.
        contacts(s,ctx,w)
        return
    end
    cleanMarks(s,time)
    if s.reserve then
        if p.leftGrip<.34 then s.reserve.l=nil end
        if p.rightGrip<.34 then s.reserve.r=nil end
    end
    if not(s.hold or s.prop or s.flight or s.kick or s.extend or s.phase>0) and
       (p.rightGrip<.34 or w and w.held and (w.side=="r" or w.supported)) and
       (p.leftGrip<.34 or w and w.held and (w.side=="l" or w.supported)) then
        s.l=p.leftGrip<.34 and relaxed or occupied
        s.r=p.rightGrip<.34 and relaxed or occupied
        s.up=p.ry and math.abs(p.ry)>=.335
        contacts(s,ctx,w)
        return
    end
    if not allowed(ctx,lag) then M.reset("gameplay");return end
    s.eye=ctx.eyes[1]
    local root=frame(ctx)
    local l,r=palm(ctx,root,w,"l"),palm(ctx,root,w,"r")
    gesture(s,"l",l);gesture(s,"r",r)
    inherit(s);flight(s)
    if s.hold then move(s,s.hold.side=="l" and l or r) end
    if s.prop then Props.step(s,s.prop.side=="l" and l or r) end
    local ok,err=pcall(spike,s,ctx,r,root)
    if not ok then
        hide(s)
        if not s.failed then log("spike disabled %s",tostring(err));s.failed=true end
    end
    handStep(s,"l",l,ctx);handStep(s,"r",r,ctx)
    if s.hold or s.prop then ctx.handGrab=(s.hold or s.prop).side end
    contacts(s,ctx,w,l,r)
    -- If the hit created the ragdoll synchronously, anchor it now,
    -- before the next physics step can carry it away from the hand.
    local g=s.hold
    if g and g.fatal then
        g.fatal=nil
        local hp,reason=health(s,g.row,true)
        if hp==0 and not g.handle then g.hp=hp;bindTorso(s,g,reason) end
    end
    s.l,s.r=l,r
end

-- Reserve the squeezing hand before testing weapon catches. Query only on
-- an actual edge and reuse the exact hit in handStep on this same tick.
local function claim(s,ctx,w,key,grip,trigger)
    if grip<.34 then
        if s.reserve then s.reserve[key]=nil end
        return false
    end
    if (s.hold and s.hold.side==key) or (s.prop and s.prop.side==key)
        or (key=="r" and (s.extend or s.phase>.03)) then return true end
    if w and (w.held and (w.side==key or w.supported or w.spinning) or w.reloadHand==key) then return false end
    local prev=s[key]
    local choice=s.reserve and s.reserve[key]
    if choice then return choice.claimed end
    if grip<.56 or not prev or prev.grip or not allowed(ctx) then return false end
    local h=palm(ctx,frame(ctx),nil,key)
    local axis=G.axes(h.q)
    s.time,s.eye=ctx.p.ns*1e-9,ctx.eyes[1]
    local hit=trigger<.62 and touchGrip(s,key,h) or query(s,add(h.p,axis,-8),add(h.p,axis,13),7.5)
    local prop=not hit and trigger<.62 and Props.pick(s,h) or nil
    local claimed=hit~=nil or prop~=nil
    s.reserve=s.reserve or {}
    s.reserve[key]={ns=ctx.p.ns,hit=trigger<.62 and hit or nil,prop=prop,claimed=claimed}
    return claimed
end
function M.blockDraw(ctx,w)
    local s,p=active,ctx.p
    if not s or s.body~=ctx.body or p.token~=s.token or p.leftLost or p.rightLost or not s.ns
       or p.ns<=s.ns or p.ns-s.ns>(s.hold and holdGap*1e9 or 55000000) or not same(ctx.s.pawn,s.pawn) then return end
    if p.leftGrip<.34 and p.rightGrip<.34 and not s.hold and not s.prop and not s.extend then s.reserve=nil;return end
    local left=claim(s,ctx,w,"l",p.leftGrip,p.leftTrigger)
    local right=claim(s,ctx,w,"r",p.rightGrip,p.rightTrigger)
    return left and right or left and "l" or right and "r" or nil
end
return M
