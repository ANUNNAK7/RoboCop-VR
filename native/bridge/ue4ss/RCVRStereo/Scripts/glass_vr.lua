-- Close pane fallback from impact.lua. UE4SS does not expose a safe
-- persistent hit owner here. Prove the first blocker by tracing the
-- same short segment with and without that single actor, never via
-- FHitResult weak references. A changed, unknown or unmeasurable pane
-- belongs entirely to the game.
local Glass={}
local clear={R=0,G=0,B=0,A=0}
local classes={}
local arch="/Game/Blueprints/MapObjects/Physical/Arch/"
local base="BP_Destructible_GlassWallBASE_01"
local basePath=arch..base.."."..base.."_C"
local breakPath=basePath..":BreakGlas"
local office={
    ["BlueprintGeneratedClass "..basePath]=true,
    ["BlueprintGeneratedClass "..arch.."BP_DSTR_GlassWall_08.BP_DSTR_GlassWall_08_C"]=true
}
local function include(path)
    local id=path:match("[^/]+$")
    classes["BlueprintGeneratedClass /Game/Blueprints/MapObjects/"..path.."."..id.."_C"]=true
end
include("BP_PhysicalDestructibleGlass_Base")
include("Physical/Arch/BP_Destructible_GlassWallBASE_01")
include("Physical/Arch/BP_DSTR_GlassPaneFractured_01")
include("Physical/BP_DSTR_GlassDisplay_01")
include("Physical/DLC/BP_DSTR_GlassWall_01")
for i=1,9 do include("Physical/Arch/BP_DSTR_GlassWall_0"..i) end
for i=1,2 do
    include("Physical/Arch/BP_DSTR_GlassWallLobby_0"..i)
    include("Physical/DLC/BP_DSTR_Lab_Glass_0"..i.."_DLC")
end
local function live(o)return o and o:IsValid()==true end
local function same(a,b)return live(a) and live(b) and (a==b or a:GetAddress()==b:GetAddress())end
local function health(s,t,a,body)
    if not live(a) or a.bHidden~=false or a.bCanBeDamaged~=true or a.bActorIsBeingDestroyed==true
        or not classes[a:GetClass():GetFullName():gsub("%z+$","")] or live(a:GetOwner())
        or live(a:GetAttachParentActor()) or not same(s.lib:GetPlayerController(a,0),t.pc)
        or not live(a.RootComponent) or not same(a.RootComponent:GetOwner(),a)
        or a.bBroken==true or a.Broken==true or a.bDestroyed==true then return end
    local hc=a.HealthComponent
    -- The architectural blueprints name the component Health. NPCs
    -- instead expose HealthComponent. A scalar is never a component.
    if not live(hc) then
        local named=a.Health
        if named and type(named)~="number" and live(named) then hc=named end
    end
    -- Some authored glass has only a damage event. A real body contact
    -- can request it like a fist. A delayed bullet still requires HP.
    if body and hc==nil and not live(a.Controller) then return true,false end
    if not live(hc) or not same(hc:GetOwner(),a) or hc.bCanHealthBeDecreased==false then return end
    local hp=hc.Health
    if type(hp)=="number" and hp>0 and hp<1e8 then return hp,hc end
end
local function isolated(s,t,row,verify)
    local sys=s.sys
    if verify then
        local hit={}
        if sys:LineTraceSingle(t.pawn,row.from,row.to,0,true,{t.item},0,hit,true,clear,clear,0)~=true
            or hit.bStartPenetrating==true or type(hit.Time)~="number" or not (hit.Time>0 and hit.Time<=1)
            or math.abs(hit.Time*(row.d+2)-row.d)>.65 then return false end
    end
    return sys:LineTraceSingle(t.pawn,row.from,row.to,0,true,{t.item,row.actor},0,{},true,clear,clear,0)==false
end

-- Only numeric identities and times survive a handoff. No world objects
-- cross Fire.reset. Keep a single cooldown for the whole pane and burst.
local cooldown={}
-- Shared with impact_vr. Claim the target before entering a reflected
-- event, including when a melee contact and a shot arrive in one tick.
function Glass.reserve(id,now)
    if not id then return false end
    for key,untilNs in pairs(cooldown) do
        if now>=untilNs or untilNs-now>300000000 then cooldown[key]=nil end
    end
    if cooldown[id] then return false end
    cooldown[id]=now+300000000
    return true
end
local function send(s,t,row)
    local a=row.actor
    local hp,hc=health(s,t,a)
    if not hp or hp~=row.hp or not same(hc,row.hc) or not same(row.root,a.RootComponent)
        or not same(t.pc,t.pawn.Controller) or not same(t.pc:GetViewTarget(),t.pawn)
        or t.pc:IsLookInputIgnored()~=false or not same(t.slot,t.pawn.WeaponComponent)
        or t.slot:IsNoWeaponModeEnabled()~=false or t.slot:HasWeaponEquipped()~=true
        or t.slot:IsReloading()~=false
        or not live(s.kind) or not live(s.sys) or not isolated(s,t,row,true) then return end
    local id=a:GetAddress()
    if not Glass.reserve(id,t.ns) then return end
    -- Exactly one generic event, no point damage, constraint edits,
    -- or second attempt if the game rejects/throws inside this call.
    s.lib:ApplyDamage(a,1000,t.pc,t.pawn,s.kind)
    print("[RCVR2] GLASS requested close pane\n")
end
local function gather(s,t,hit,cls,body)
    local list=FindAllOf(cls) or {}
    local placed=body and (cls==base.."_C" or cls=="BP_DSTR_GlassWall_08_C" or cls=="BP_DSTR_GlassPaneFractured_01_C")
    for i=1,math.min(#list,placed and 384 or 96) do
        local a=list[i]
        if live(a) and not (body and s.seen[a:GetAddress()]) then
            local p=a:K2_GetActorLocation()
            local d=(p.X-hit.x)^2+(p.Y-hit.y)^2+(p.Z-hit.z)^2
            if d>=850^2 and placed and live(a.StaticMesh) and a.StaticMesh.K2_GetComponentLocation then
                p=a.StaticMesh:K2_GetComponentLocation()
                d=(p.X-hit.x)^2+(p.Y-hit.y)^2+(p.Z-hit.z)^2
            end
            if d<850^2 then
                local ok,hp,hc=pcall(health,s,t,a,body)
                if ok and hp then
                    if body then s.seen[a:GetAddress()]=true end
                    s.pool[#s.pool+1]={a=a,d=d,hc=hc,root=a.RootComponent,x=p.X,y=p.Y,z=p.Z}
                end
            end
        end
    end
end
local function cache(s,t,hit,body)
    s.pool,s.next={},t.ns+1100000000
    s.lib=body and t.lib or StaticFindObject("/Script/Engine.Default__GameplayStatics")
    s.sys=body and t.sys or StaticFindObject("/Script/Engine.Default__KismetSystemLibrary")
    s.kind=body and t.kind or StaticFindObject("/Script/Engine.DamageType")
    if not live(s.lib) or not live(s.sys) or not live(s.kind) then return end
    if body then
        -- Office_01 and Office_02 place these classes. A global skeletal
        -- search often exhausts its budget on the previous streaming level.
        s.seen={}
        pcall(gather,s,t,hit,base.."_C",true)
        pcall(gather,s,t,hit,"BP_DSTR_GlassWall_08_C",true)
        pcall(gather,s,t,hit,"BP_DSTR_GlassPaneFractured_01_C",true)
        if #s.pool==0 then
            pcall(gather,s,t,hit,"BP_PhysicalDestructibleGlass_Base_C",true)
            pcall(gather,s,t,hit,"BP_SkeletalDestr_Base_C",true)
        end
    else gather(s,t,hit,"BP_PhysicalDestructibleGlass_Base_C",false) end
    table.sort(s.pool,function(a,b)return a.d<b.d end)
end
-- The character capsule stops before its centre reaches the pane.
-- Sweep that short remaining distance too. Only the thrown actor and
-- our rig are ignored. Never move a character past a blocking surface.
local function path(s,f,segment,except)
    local ignore={s.pawn,s.body.actor,f.row.actor}
    if except then ignore[4]=except end
    local o={}
    return s.sys:LineTraceSingle(s.pawn,segment.from,segment.to,0,segment.complex,ignore,0,o,true,clear,clear,0),o
end
-- The stock office wall has a parameterless custom event. Verify both
-- the declaring class and the actual reflected signature before using
-- it. Never call the level's scripted OnBroken or fake a hit structure.
local function officeEvent(a)
    if not office[a:GetClass():GetFullName():gsub("%z+$","")] or a.Broken~=false or not a.BreakGlas then return end
    local fn=StaticFindObject(breakPath)
    if not live(fn) or fn:GetFullName():gsub("%z+$","")~="Function "..breakPath then return end
    local empty=true
    fn:ForEachProperty(function() empty=false;return true end)
    return empty
end
local function request(s,f,a,segment)
    local source=f.prop and "prop" or "body"
    local ok,direct=pcall(officeEvent,a)
    segment.expires,segment.actor=s.time+.24,a
    f.pane=segment
    if not Glass.reserve(a:GetAddress(),s.ns) then return "wait" end
    local action=ok and direct and "BreakGlas" or "damage"
    local class=a:GetClass():GetFullName():gsub("%z+$",""):match("%.([^%.]+)$")
    print(("[RCVR2] GLASS requested %s contact %s %s via=%s%s\n"):format(source,tostring(class),action,
        segment.component and "mesh" or "trace",segment.part and "/"..segment.part or ""))
    -- One event per verified pane. Never retry by another route if a
    -- reflected call failed after reaching the game.
    if ok and direct then a:BreakGlas()
    else s.lib:ApplyDamage(a,1000,s.pc,s.pawn,s.kind) end
    return "wait"
end
local function ready(s,row)
    local a=row.a
    local hp,hc=health(s,s,a,true)
    return hp and (hc==false and row.hc==false or same(hc,row.hc)) and same(row.root,a.RootComponent)
end
local function capsule(f)
    if f.radius then return end
    if f.hp==0 then f.radius=24;return end
    f.radius,f.axis=49,36
    local c=f.row.actor.CapsuleComponent
    if not live(c) or not same(c:GetOwner(),f.row.actor) then return end
    local r,h=c:GetScaledCapsuleRadius(),c:GetScaledCapsuleHalfHeight()
    if r>=20 and r<=65 and h>=r and h<=140 then f.radius,f.axis=r+3,h-r end
end
-- Once released, a tumbling body is no longer represented by the pawn's
-- vertical capsule. Reuse the already resolved, case-correct grip joints.
-- Do not read all bones or run these probes on props or idle frames.
local probes={{"head",12},{"chest",18},{"hand_l",7},{"hand_r",7},{"foot_l",9},{"foot_r",9}}
function Glass.sampleBody(f)
    if f.prop or not f.row.skeleton then return end
    local sk,m=f.row.skeleton,f.row.mesh
    if not same(sk.mesh,m) then return end
    f.samples=f.samples or {}
    for i,probe in ipairs(probes) do
        local b=sk[probe[1]]
        if b and (i<=2 or f.hp==0) then
            local sample=f.samples[i] or {part=probe[1],radius=probe[2]}
            sample.from,sample.to=sample.to,nil
            if not m:IsBoneHiddenByName(b.key) then
                local p=m:GetSocketLocation(b.key)
                sample.to={X=p.X,Y=p.Y,Z=p.Z}
            end
            f.samples[i]=sample
        end
    end
end
local function bodyPart(s,f,row,c,p,q,radius,part,out,d)
    if not p or not q then return end
    local x,y,z=q.X-p.X,q.Y-p.Y,q.Z-p.Z
    local n=x*x+y*y+z*z
    if n<=1 or n>210*210 then return end
    if not out then out={};d=c:GetClosestPointOnCollision(p,out,f.none) end
    if not (d and d>.1 and d<=math.sqrt(n)+radius and out.X and out.Y and out.Z) then return end
    local u,v,w=out.X-p.X,out.Y-p.Y,out.Z-p.Z
    -- Sweep the sphere against the contact plane, then re-query the
    -- mesh there. The plane alone doesn't prove overlap with a finite
    -- pane at an oblique angle.
    local advance=(u*x+v*y+w*z)/d
    if advance<=0 or advance+radius<d then return end
    local t=math.max(0,math.min(1,(d-radius+.35)/advance))
    local at={X=p.X+x*t,Y=p.Y+y*t,Z=p.Z+z*t}
    local hit={}
    local r=c:GetClosestPointOnCollision(at,hit,f.none)
    if not (r and r>0 and r<=radius and hit.X and hit.Y and hit.Z) then return end
    local segment={from=p,to={X=hit.X+u/d,Y=hit.Y+v/d,Z=hit.Z+w/d},complex=false,component=c,part=part}
    if ready(s,row) and path(s,f,segment,row.a)==false then
        segment.complex=true
        if path(s,f,segment,row.a)==false then return segment,t end
    end
end
-- Some panes overlap the projectile channel and ignore Visibility.
-- Measure the closest point on an authored physical mesh, never its
-- trigger Box or bounds. The measured sweep must actually reach the
-- surface and there must be no intervening actor.
local function crossing(s,f,row,from,to,centre)
    local a=row.a
    if not live(a) then return end
    local dx,dy,dz=to.X-from.X,to.Y-from.Y,to.Z-from.Z
    local den=dx*dx+dy*dy+dz*dz
    if den<9 or den>275*275 then return end
    local radius=f.radius
    local cs={a.StaticMesh,a.NewGlassDestr_Base,a.SkeletalMesh}
    for i=1,3 do
        local c=cs[i]
        if live(c) and same(c:GetOwner(),a) and c.bHiddenInGame~=true and c:GetCollisionEnabled()~=0 then
            local pt={}
            f.none=f.none or FName("None")
            local distance=c:GetClosestPointOnCollision(from,pt,f.none)
            if distance and distance>.1 and distance<math.sqrt(den)+radius and pt.X and pt.Y and pt.Z then
                local x,y,z=pt.X-from.X,pt.Y-from.Y,pt.Z-from.Z
                local towards=(dx*x+dy*y+dz*z)/den
                if towards>0 and math.abs(math.sqrt(x*x+y*y+z*z)-distance)<.5 then
                    local t=math.max(0,math.min(1,((centre.X-from.X)*dx+(centre.Y-from.Y)*dy+(centre.Z-from.Z)*dz)/den))
                    t=math.min(t,towards)
                    local vertical=math.max(0,math.abs(z-t*dz)-(f.axis or 0))
                    local d2=(x-t*dx)^2+(y-t*dy)^2+vertical*vertical
                    local endPoint={X=pt.X+2*x/distance,Y=pt.Y+2*y/distance,Z=pt.Z+2*z/distance}
                    local segment={from=from,to=endPoint,complex=false,component=c}
                    if d2<=radius*radius and ready(s,row) and path(s,f,segment,a)==false then
                        segment.complex=true
                        if path(s,f,segment,a)==false then return segment,towards end
                    end
                end
            end
            if not f.prop and distance and distance>=0 and distance<math.sqrt(den)+160 then
                local part,t=bodyPart(s,f,row,c,from,centre,radius,"centre",pt,distance)
                if part then return part,t end
                if f.samples then
                    for _,b in pairs(f.samples) do
                        part,t=bodyPart(s,f,row,c,b.from,b.to,b.radius,b.part)
                        if part then return part,t end
                    end
                end
            end
        end
    end
end
local function checkBody(s,f,from,to,centre)
    if f.pane then
        local gate=f.pane
        local open=not gate.component or not live(gate.actor) or gate.actor.Broken==true or gate.actor.bBroken==true
            or not live(gate.component) or gate.component:GetCollisionEnabled()==0
        if open and path(s,f,gate)==false then
            f.pane,f.recheck,f.samples=nil,nil,nil
            return "clear"
        end
        if s.time>=gate.expires then
            f.pane=nil
            print("[RCVR2] GLASS pane blocked after contact\n")
            return "blocked"
        end
        return "wait"
    end
    if not live(s.kind) or not live(s.lib) or not live(s.sys) then return end
    local segment={from=from,to=to,complex=false}
    local hit,o=path(s,f,segment)
    if hit==false then
        segment.complex=true
        hit,o=path(s,f,segment)
    end
    local measured=hit==true and not o.bStartPenetrating and o.Time and o.Time>0 and o.Time<=1
    if not measured and not centre then return end
    local x,y,z=to.X-from.X,to.Y-from.Y,to.Z-from.Z
    local d=math.sqrt(x*x+y*y+z*z)
    if not (d>3 and d<270) then return end
    local t=measured and o.Time or 1
    local at={x=from.X+x*t,y=from.Y+y*t,z=from.Z+z*t}
    segment.to={X=at.x+2*x/d,Y=at.y+2*y/d,Z=at.z+2*z/d}
    local k=f.glass or s.paneCache or {}
    f.glass=k
    if not k.next or s.ns>=k.next or (k.x-at.x)^2+(k.y-at.y)^2+(k.z-at.z)^2>450^2 then
        k.x,k.y,k.z=at.x,at.y,at.z
        cache(k,s,at,true)
        s.paneCache=k
    elseif (k.x-at.x)^2+(k.y-at.y)^2+(k.z-at.z)^2>95^2 then
        for _,r in ipairs(k.pool) do r.d=(r.x-at.x)^2+(r.y-at.y)^2+(r.z-at.z)^2 end
        table.sort(k.pool,function(a,b)return a.d<b.d end)
    end
    if centre and not f.radius then pcall(capsule,f) end
    if #k.pool==0 then f.samples=nil
    elseif centre and not f.prop and not f.skipParts then
        local ok,err=pcall(Glass.sampleBody,f)
        if not ok then
            f.skipParts,f.samples=true,nil
            print("[RCVR2] GLASS bones skipped "..tostring(err).."\n")
        end
    end
    local best,distance
    for i=1,math.min(8,#k.pool) do
        local row=k.pool[i]
        local a=row.a
        if measured and ready(s,row)
            and path(s,f,segment,a)==false and path(s,f,segment)==true then
            return request(s,f,a,segment)
        end
        if centre then
            local ok,gate,t=pcall(crossing,s,f,row,from,to,centre)
            if ok and gate and (not distance or t<distance) then best,distance=gate,t;gate.actor=a end
        end
    end
    if best then return request(s,f,best.actor,best) end
    if (f.stop or measured) and not f.miss then
        print(("[RCVR2] GLASS %s miss candidates=%d visibility=%s\n"):format(f.prop and "prop" or "body",#k.pool,tostring(measured)))
        f.miss=true
    end
end
function Glass.body(s,f,from,to,centre)
    if f.skipGlass then return end
    local ok,result=pcall(checkBody,s,f,from,to,centre)
    if ok then return result end
    f.skipGlass=true
    print("[RCVR2] GLASS body skipped "..tostring(result).."\n")
    if f.pane then f.pane=nil;return "blocked" end
end
local function sample(s,t,w,stats)
    local p,v,h=w.muzzle,w.dir,stats.hit
    if not (p and v and h and stats.ammo>0) then return end
    local x,y,z=h.x-p.x,h.y-p.y,h.z-p.z
    local d=x*v.x+y*v.y+z*v.z
    if not (d>1 and d<=250 and math.abs(v.x^2+v.y^2+v.z^2-1)<.01
        and (x-d*v.x)^2+(y-d*v.y)^2+(z-d*v.z)^2<.01) then return end
    if not s.next or t.ns>=s.next then cache(s,t,h) end
    for i=1,math.min(3,#s.pool) do
        local candidate=s.pool[i]
        local a,hc=candidate.a,candidate.hc
        if live(a) and not cooldown[a:GetAddress()] and live(hc) then
            local hp=hc.Health
            if type(hp)=="number" and hp>0 and hp<1e8 then
                local row={actor=a,root=candidate.root,hp=hp,hc=hc,d=d,ns=t.ns,ammo=stats.ammo,
                    from={X=p.x,Y=p.y,Z=p.z},to={X=h.x+2*v.x,Y=h.y+2*v.y,Z=h.z+2*v.z}}
                -- HUD already traced this very ray with the weapon ignored.
                if isolated(s,t,row,false) then return row end
            end
        end
    end
end
local function step(s,t,w,stats,trigger)
    local now=t.ns
    for id,untilNs in pairs(cooldown) do
        if now>=untilNs or untilNs-now>300000000 then cooldown[id]=nil end
    end
    local prior=s.previous
    s.previous=nil
    if not t.real or not w.held or w.spinning or w.carry or stats.busy or stats.locked
        or t.wait>0 or t.side~=w.side or not same(t.item,w.actor) then s.pending=nil;return end
    if s.pending then
        local age=now-s.pending.debit
        if age>=45000000 then
            local row=s.pending
            s.pending=nil
            if age<140000000 then send(s,t,row) end
        end
        return
    end
    if prior and t.shooting and stats.shots>=1 and stats.shots<=4 and prior.ammo-stats.ammo==stats.shots
       and now>prior.ns and now-prior.ns<=90000000 then
        -- Let native damage and collision updates finish before deciding.
        prior.debit=now
        s.pending=prior
    elseif t.shooting or t.neutral and trigger>=.46 then
        s.previous=sample(s,t,w,stats)
    end
end
function Glass.step(t,w,stats,trigger)
    local token=t.alt and t.alt.profile and t.alt.profile.token
    if not t.auto and (not token or token=="tube" or token=="cell" or token=="round"
        or t.class=="WP_BarrettM82_explosive_C") then return end
    local s=t.glass
    if not s then s={};t.glass=s end
    if s.failed then return end
    local ok,err=pcall(step,s,t,w,stats,trigger)
    if not ok then
        t.glass={failed=true}
        print("[RCVR2] GLASS skipped "..tostring(err).."\n")
    end
end
return Glass
