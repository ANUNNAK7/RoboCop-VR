-- Poll health on the game thread. No delegates, hit callbacks or HP writes.
-- Prefer native hits. Only supplement a confirmed through-shot once, after
-- giving the game time to deliver damage to the held skeletal mesh.
local Shell,G=require("armor"),require("grasp")
local M={}
local function valid(o)return o:IsValid()==true end
local function live(o)
    if o then local ok,v=pcall(valid,o);if ok and v then return o end end
end
local function same(a,b)return live(a) and live(b) and (a==b or a:GetAddress()==b:GetAddress())end
local function sub(a,b)return {x=a.x-b.x,y=a.y-b.y,z=a.z-b.z}end
local function add(a,b,k)return {x=a.x+b.x*k,y=a.y+b.y*k,z=a.z+b.z*k}end
local function xyz(p)return {X=p.x,Y=p.y,Z=p.z}end
local function dot(a,b)return a.x*b.x+a.y*b.y+a.z*b.z end
local function number(n)return type(n)=="number" and n>=0 and n<1e7 end
local function log(fmt,...)print("[RCVR2] ARMOR "..fmt:format(...).."\n")end

-- Game/Config/DefaultEngine.ini, RC 19262433 and UB 27096891:
-- ECC_GameTraceChannel3 Weapon (trace), GameTraceChannel4 Projectile
-- (object). These are ECollisionChannel indices, NOT trace query ordinals.
-- Leave Pawn, Visibility, capsule, overlaps and body simulation alone.
local channels={16,17}
local function custom(name)return name=="Custom" or name=="None" end
local function owns(g)
    local a,m=g.actor,g.mesh
    return live(a) and live(m) and a.bActorIsBeingDestroyed~=true
        and same(m:GetOwner(),a) and same(a.Mesh,m)
end
local function restore(g,k)
    local old=g[k]
    if old==nil or not owns(g) then return end
    local m=g.mesh
    -- Death / a cutscene can hand the collision profile back to the game.
    -- Do not overwrite another owner's subsequent edits.
    if m:GetCollisionResponseToChannel(k)==2 and m:GetCollisionObjectType()==g.objectType
        and custom(m:GetCollisionProfileName():ToString()) then
        m:SetCollisionResponseToChannel(k,old)
    end
end
function M.release(s)
    local g=s.guard
    s.guard=nil
    if g then for _,k in ipairs(channels) do pcall(restore,g,k) end end
end
local function enable(s,g)
    if not owns(g) or not live(g.hp) or not same(g.actor.HealthComponent,g.hp)
        or g.actor:GetActorEnableCollision()~=true or g.mesh.bHiddenInGame==true then return end
    local m=g.mesh
    local mode=m:GetCollisionEnabled()
    if mode~=1 and mode~=3 then return end
    g.objectType=m:GetCollisionObjectType()
    -- CharacterMesh (GameTraceChannel15), PhysicsBody for ragdoll.
    if g.objectType~=28 and g.objectType~=6 then return end
    g.profile=m:GetCollisionProfileName():ToString()
    local ray,round=m:GetCollisionResponseToChannel(16),m:GetCollisionResponseToChannel(17)
    if not (number(ray) and ray<=2 and number(round) and round<=2) then return end
    s.guard=g
    -- Editing a named profile would convert it to Custom. Only the two
    -- verified shot responses of an already custom mesh may be changed.
    if custom(g.profile) then
        for _,k in ipairs(channels) do
            local old=k==16 and ray or round
            if old~=2 then
                g[k]=old
                m:SetCollisionResponseToChannel(k,2)
                if m:GetCollisionResponseToChannel(k)~=2 then M.release(s);return end
            end
        end
    end
    g.ray,g.round=m:GetCollisionResponseToChannel(16)==2,m:GetCollisionResponseToChannel(17)==2
    g.before=g.hp.Health
    log("hold weapon=%s projectile=%s changed=%s hp=%s profile=%s",tostring(g.ray),tostring(g.round),
        tostring(g[16]~=nil or g[17]~=nil),tostring(g.before),g.profile)
end
function M.acquire(s,hold)
    M.release(s)
    if hold~=s.hold then return end
    local row=hold.row
    local ok=pcall(enable,s,{hold=hold,actor=row.actor,mesh=row.mesh,hp=row.hp})
    if not ok then M.release(s) end
end

-- Same verified enemy firearm family as rcvr/feedback.lua. A stale
-- LastHitBy, fall or melee hit alone must not produce weapon effects.
local guns={}
for id in ("Pistol AKM_GangA Biker_SmgUzi SmgUzi DesertEagle Mossberg Spas12 Spas12_Gang_C "..
    "HKG11 HKG11_GangC IntraTec IntraTec_Gang_C IntraTec_Gang_C_Shield_DLC SteyrAUG HK21_GangB HK21_GangC "..
    "SniperRifle SniperRifle_GangC SniperRifleCobra SniperRifleCobra_Gang_C Gatlinggun EvilAuto9"):gmatch("%S+") do
    guns["wpe_"..id:lower().."_c"]=true
end
local function shooter(s,who)
    local pc=live(who.LastHitBy)
    if not pc or same(pc,s.pc) then return end
    local a=live(pc:K2_GetPawn())
    if not a or same(a,s.pawn) or same(a,who) or a.bActorIsBeingDestroyed==true
        or not same(a.Controller,pc) or not same(s.lib:GetPlayerController(a,0),s.pc)
        or not a:GetFullName():match("^CH_Enemy_[%w_]+_C ") then return end
    local wc=live(a.WeaponComponent)
    if not wc or wc:IsShooting()~=true then return end
    local gun=live(wc:GetCurrentWeapon(false))
    local id=gun and gun:GetFullName():match("^(%S+) ")
    if not id or not guns[id:lower()] then return end
    local p=a:K2_GetActorLocation()
    return {x=p.X,y=p.Y,z=p.Z+39},pc,a,gun
end
local function view(eye)
    local y,p,r=math.rad(eye.yaw or 0)*.5,math.rad(eye.pitch or 0)*.5,math.rad(eye.roll or 0)*.5
    local cy,sy,cp,sp,cr,sr=math.cos(y),math.sin(y),math.cos(p),math.sin(p),math.cos(r),math.sin(r)
    return {x=cr*sp*sy-sr*cp*cy,y=-cr*sp*cy-sr*cp*sy,z=cr*cp*sy-sr*sp*cy,w=cr*cp*cy+sr*sp*sy}
end
local function geometry(ctx,w)
    local b,pose=ctx.body.bind,ctx.pose
    local eye=ctx.eyes[1]
    local base=b.footL and b.footR and math.min(b.footL.z,b.footR.z)-8 or 0
    local rig={eye=eye,viewQ=view(eye),origin=pose.origin,rotation=pose.yaw,
        offset=(ctx.bodyYaw or pose.yaw)-pose.yaw,base=base,gait=ctx.body.gait,lean=ctx.p.lean}
    local y=math.rad(pose.yaw)*.5
    local root={p=pose.origin,q={x=0,y=0,z=math.sin(y),w=math.cos(y)}}
    for _,key in ipairs({"l","r"}) do
        local side=key=="l" and "left" or "right"
        local arm=pose[side]
        local wrist=(key=="r" and ctx.spikeWrist) or w and w[side.."Target"]
            or ctx.wallWrist and ctx.wallWrist[key]
        if wrist then arm={upper=arm.upper,lower=arm.lower,hand=G.relative(root,wrist)} end
        local socket=b[side].handSocket
        local axes=socket and G.axes(G.place(G.place(root,arm.hand),socket).q)
        rig[key]={upper=b[side].upper,last=arm,axes=axes}
    end
    return rig
end
-- The torso fallback is for visual effects. For a missed shield hit it
-- must also be confirmed by an independent trace against this exact mesh.
local function project(ctx,w,from,pc,shield)
    local rig=geometry(ctx,w)
    local to={x=rig.origin.x,y=rig.origin.y,z=rig.origin.z+rig.base+135}
    local d=sub(to,from)
    if not (dot(d,d)>15^2 and dot(d,d)<200000^2) then return end
    local r=pc:GetControlRotation()
    local y,p=math.rad(r.Yaw or r.yaw),math.rad(r.Pitch or r.pitch)
    local f={x=math.cos(y)*math.cos(p),y=math.sin(y)*math.cos(p),z=math.sin(p)}
    local span=dot(f,d)
    if span>15 then
        local hit=Shell.project(rig,add(from,f,span),f)
        if hit and dot(sub(hit.p,from),f)>0 then return hit,"aim" end
    end
    if not shield or span>math.sqrt(dot(d,d))*.975 then return Shell.project(rig,to,d),"torso" end
end
local function asset(id)
    local path="/Game/Effects/MilitaryWeaponSilver/"..id.."."..id
    local obj=live(StaticFindObject(path))
    if obj and obj:GetFullName():gsub("%z+$","")=="ParticleSystem "..path then return obj end
end
local function metal(s,ctx,hit,amount,head)
    local at=hit.display or hit.p
    if head and not hit.display and hit.depth and hit.depth>0 and hit.depth<10 then return end
    local d=sub(at,ctx.eyes[1])
    local big=not head and amount>=24
    local k=head and .046 or math.min(big and .47 or .34,math.sqrt(dot(d,d))*.0038)
    if k<.025 then return end
    local fx=big and asset("P_Impact_Metal_Medium_01") or asset("P_Impact_Metal_Small_01")
    if not fx then return end
    local n=hit.normal
    local rot={Yaw=math.deg(math.atan(n.y,n.x)),Pitch=math.deg(math.asin(math.max(-1,math.min(1,n.z)))),Roll=0}
    rot.pitch=rot.Pitch
    return live(s.lib:SpawnEmitterAtLocation(s.pawn,fx,xyz(at),rot,{X=k,Y=k,Z=k},true,0,true))~=nil
end
local function shell(s,ctx,w,amount)
    local from,pc=shooter(s,s.pawn)
    if not from then return end
    local hit,kind=project(ctx,w,from,pc,false)
    if not hit then return end
    local zone=hit.zone
    local head=zone=="helmet" or zone=="face"
    s.armorNext=s.time+(head and .34 or .125)
    local hand=zone:match("^([lr])_hand$") or zone:match("^([lr])_forearm$") or zone:match("^([lr])_upper$")
    if hand and ctx.pulse then ctx.pulse(hand,"impact") end
    local ok,fx=pcall(metal,s,ctx,hit,amount,head)
    log("hp_loss=%.2f estimated=%s zone=%s fx=%s",amount,kind,zone,tostring(ok and fx==true))
end
local function shield(s,ctx,w,g,boneHit,amount)
    if not g.ray or not owns(g) or g.mesh:GetCollisionResponseToChannel(16)~=2 then return end
    local from,pc=shooter(s,g.actor)
    if not from then return end
    local hit=project(ctx,w,from,pc,true)
    if not hit then return end
    local body=boneHit(g.hold.row,from,hit.p,.6,s.time)
    if not (body and body.t>0 and body.t<1 and same(body.actor,g.actor)) then return end
    -- Actual loss on the held actor, with an estimated line crossing
    -- that body before the armour. No inference of damage "saved".
    if ctx.pulse then ctx.pulse(g.hold.side,"impact") end
    log("held_hp_loss=%.2f estimated_cover=%s before=%s",amount,body.zone,hit.zone)
end
local blank={R=0,G=0,B=0,A=0}
local function localBody(m,from,to,body)
    local point={}
    if m:K2_LineTraceComponent(xyz(from),xyz(to),false,false,false,point,{},{},{})~=true then return end
    if not (type(point.X)=="number" and type(point.Y)=="number" and type(point.Z)=="number") then return end
    local delta=sub({x=point.X,y=point.Y,z=point.Z},body.point)
    return dot(delta,delta)<14*14
end
local function through(s,ctx,w,g,boneHit,amount)
    if not (g.ray or g.round) or not owns(g) or not s.sys or not s.kind then return end
    local from,pc,source,gun=shooter(s,s.pawn)
    if not from or same(source,g.actor) or same(gun,g.actor) then return end
    local hit,kind=project(ctx,w,from,pc,true)
    if not hit then return end
    local body=boneHit(g.hold.row,from,hit.p,.6,s.time)
    if not (body and body.t>.001 and body.t<1 and same(body.actor,g.actor)
        and same(body.component,g.mesh) and body.row==g.hold.row) then return end
    if kind=="torso" then
        local ok,confirmed=pcall(localBody,g.mesh,from,hit.p,body)
        if not ok or not confirmed then
            if not g.warnMesh then log("shield skip unconfirmed torso mesh=%s",tostring(ok));g.warnMesh=true end
            return
        end
    end
    if s.sys:LineTraceSingle(s.pawn,xyz(from),xyz(body.point),0,true,
        {source,s.body.actor,g.actor,gun},0,{},true,blank,blank,0)~=false then return end
    -- Store only the sampled capsule intersection. Never retain a native
    -- FHitResult or move the impact to a different victim after a release.
    g.queue=g.queue or {}
    if #g.queue>=5 then return end
    g.queue[#g.queue+1]={at=s.time,source=source,pc=pc,gun=gun,amount=amount,hit=body,kind=kind}
end
local function deliver(s,ctx,g,held,impact)
    local job=table.remove(g.queue,1)
    if not job or s.time-job.at>.145 or not owns(g) or not same(g.actor.HealthComponent,g.hp)
        or g.hp.Health~=held or not live(job.source) or job.source.bActorIsBeingDestroyed==true
        or not same(job.source.Controller,job.pc) or not same(job.pc:K2_GetPawn(),job.source)
        or not same(s.lib:GetPlayerController(job.source,0),s.pc)
        or not same(job.source.WeaponComponent:GetCurrentWeapon(false),job.gun)
        or same(job.pc,s.pc) or same(job.source,g.actor) then return end
    local hit=job.hit
    if g.mesh:IsBoneHiddenByName(hit.bone)==true then return end
    if held<=0 then
        if not (g.hold.handle and impact and impact.hit and g.hp:IsAlive()==false) then return end
        impact.hit(s,hit,hit.d,0,"shot",job.amount)
        log("shield corpse zone=%s amount=%.1f path=%s",hit.zone,job.amount,job.kind)
        return
    end
    if g.actor.bCanBeDamaged==false or g.hp.bCanHealthBeDecreased==false or g.hp:IsAlive()~=true
        or g.actor.bArrested==true or g.actor.CanBeArrested==true or live(g.actor:GetAttachParentActor()) then return end
    local floor=g.hp.ImmortalityThreshold
    local amount=math.min(job.amount,held-(number(floor) and floor or 0))
    if amount<=0 then return end
    -- Generic damage with the actual enemy controller and weapon. No
    -- ApplyPointDamage re-entry, replay, scaling, refund or second attempt.
    s.lib:ApplyDamage(g.actor,amount,job.pc,job.gun,s.kind)
    local after=live(g.hp) and g.hp.Health
    g.before=after
    if type(after)=="number" and after<held then
        g.hold.reaction=s.time+.30
        if after<=0 then g.hold.fatal=true;g.queue=nil end
        if ctx.pulse then ctx.pulse(g.hold.side,"impact") end
    end
    log("shield through zone=%s path=%s full=%.1f hp=%.1f -> %s",hit.zone,job.kind,job.amount,held,tostring(after))
end
local function sample(s,ctx,w,boneHit,allowed,impact)
    local hp=live(s.pawn.HealthComponent)
    local value=hp and hp.Health
    local previous=s.armorHp
    local loss=number(value) and number(previous) and previous>value and same(s.armorComponent,hp)
    s.armorHp,s.armorComponent=value,hp
    -- One-tick signal on the same player's camera sample. Never infer a
    -- player hit from changes in the health of the held character.
    if loss and ctx.s then ctx.s.familyHit=true end
    local g=s.guard
    local held=g and g.hold==s.hold and live(g.actor) and live(g.hp)
        and same(g.actor.HealthComponent,g.hp) and g.hp.Health
    local old=g and g.before
    if g then g.before=held end
    local changed=g and held~=old
    if changed then
        if g.queue and #g.queue>0 then log("shield cancel hp=%s -> %s",tostring(old),tostring(held)) end
        g.queue=nil
        g.nativeUntil=s.time+.085
    end
    local hurt=changed and number(old) and type(held)=="number" and held<old
    local due=g and g.queue and g.queue[1] and s.time-g.queue[1].at>=.060
    if not (loss or hurt or due) then return end
    if not allowed(ctx) then if g then g.queue=nil end;return end
    if hurt then
        pcall(shield,s,ctx,w,g,boneHit,old-held)
    elseif loss and number(held) and not changed and s.time>=(g.nativeUntil or 0) then
        through(s,ctx,w,g,boneHit,previous-value)
    end
    if due and number(held) then deliver(s,ctx,g,held,impact) end
    if loss and s.time>=(s.armorNext or 0) then shell(s,ctx,w,previous-value) end
end
function M.step(s,ctx,w,boneHit,allowed,impact)
    if s.time<(s.armorPoll or 0) then return end
    s.armorPoll=s.time+(s.guard and .025 or .045)
    local ok,err=pcall(sample,s,ctx,w,boneHit,allowed,impact)
    if not ok then
        s.armorHp=nil
        if not s.armorWarn then log("sample skipped %s",tostring(err));s.armorWarn=true end
    end
end
return M
