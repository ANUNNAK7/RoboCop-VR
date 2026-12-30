-- One private Chaos constraint on the VR actor. No interaction dispatch,
-- collision overrides, actor movement, weak hit references or level hooks.
local G,Motion=require("grasp"),require("motion")
local hasGlass,Glass=pcall(require,"glass_vr")
local M={}
local clear={R=0,G=0,B=0,A=0}
local function xyz(p)return {X=p.x,Y=p.y,Z=p.z} end
local function vec(p)return {x=p.X,y=p.Y,z=p.Z} end
local function sub(a,b)return {x=a.x-b.x,y=a.y-b.y,z=a.z-b.z} end
local function len(d)return math.sqrt(d.x*d.x+d.y*d.y+d.z*d.z) end
local function valid(o)return o:IsValid()==true end
local function live(o)
    if o then local ok,v=pcall(valid,o);if ok and v then return o end end
end
local function same(a,b)return live(a) and live(b) and (a==b or a:GetAddress()==b:GetAddress()) end
local function name(n)return type(n)=="string" and n or n:ToString():gsub("%z+$","") end
local portable,throwable={},{}
for item in ([[
BigCan Bottle Brick Bucket Can CardboardBox CardboardBoxes Cardboard Cereal Chair ChairKong ChipsPack
Clipboard ConcreteBag Crate Cup Electronic FileCardboardBox GlassCup Guitar Headphones Jam Keyboard
MetalPot PhotoFrame PizzaBox Plant PlantBoxPot SandBag SpeakerSmall SprayCan Stereo Tableware Toolbox
TrafficCone TrashBag TrashBin VHSTape WateringCan WoodenBox
]]):gmatch("%S+") do portable[item]=true end
-- Cooked furniture and loose props only. No spline, quest, suspended,
-- missile, mine or chained throwables even with a receiver.
for item in ([[
BP_ThrowableObject_Base BP_ThrowableSkeletalMesh BP_ThrowableBreakableSkeletalMesh BP_ThrowableBaseball
BP_DSTR_Throwable_Chair1 BP_DSTR_Throwable_Chair2 BP_DSTR_Throwable_OfficeChair01
BP_DSTR_Throwable_OfficeChair02 BP_DSTR_Throwable_ComputerChair BP_DSTR_Throwable_LampComputer
BP_DSTR_Throwable_Armchair BP_ThrowableObject_Trash BP_Speaker BP_Speaker_Prison BP_ThrowableGuitar
BP_ExplosiveMonitor_Throwable BP_Police_TV_Throwable_01 BP_Police_TV_Throwable_02 BP_Old_TV_Throwable
BP_DSTR_StereoSpeakers BP_SM_Chair_01a_Throwable BP_SM_chair_02_Throwable BP_PlasticChairExpo_Throwable
BP_MetalChairExpo_Throwable BP_Basketball_Throwable BP_PlasticDrum_Throwable BP_DSTR_Radio_01a
BP_Explosive_KitchenMicrowave_Throwable BP_DSTR_CarBattery_01a BP_DSTR_CarBattery_01b
]]):gmatch("%S+") do throwable[item]=true end
local function approved(a,native)
    local path,cl,instance=a:GetClass():GetFullName():gsub("%z+$",""):match(
        "^BlueprintGeneratedClass /Game/Blueprints/MapObjects/([%w_/]+)/([%w_]+)%.([%w_]+)_C$")
    if not cl or instance~=cl then return end
    if native then
        return (path=="Interactives/Throwable" or path=="Interactives/Throwable/Exploding") and throwable[cl]
    end
    return path=="Physical" and portable[cl:match("^BP_DSTR_([%a]+)_%d%d$")]
end
local function free(s,a)
    return live(a) and a.bHidden~=true and a.bActorIsBeingDestroyed~=true
        and not live(a:GetAttachParentActor()) and not live(a:GetOwner())
        and same(s.lib:GetPlayerController(a,0),s.pc)
end
local function enabled(r,a)
    return live(r) and same(r:GetOwner(),a) and r.bEnableInteractionPossibility==true
        and r.bIsInteracting==false and r.bPerformSkillCheck==false and r.bCheckAttributeLevel==false
        and not live(r:GetThrowInstigatorController())
end
local function input(s)
    local i=live(s.pawn.PawnInteractionComponent)
    if i and i.bIsInteracting==false and i.bAttemptingInteraction~=true
        and i:AreInteractionsBlocked()==false and s.pawn:CanInteract()==true then return i end
end
local function prompt(s,a,r,i)
    -- Do not dereference CurrentInteractionCandidate (weak on shipping).
    return i.bInteractionCandidateInActivationRange==true and
        (same(s.pc.AimingTarget,a) or same(i.InteractionWith,r) or same(i.InteractionWith,a))
end
local function simulated(c,bone)
    return c:IsAnySimulatingPhysics()==true and c:IsSimulatingPhysics(bone)==true
end
local function near(s,h,i,o,native,limit,passive)
    if not live(o) then return end
    local a,r=o
    if native then r,a=o,o:GetOwner() end
    if not live(a) or len(sub(vec(a:K2_GetActorLocation()),h.p))>145
        or not approved(a,native) or not free(s,a) or r and not enabled(r,a) then return end
    local key=r and r.MeshName and name(r.MeshName) or "None"
    -- Unnamed components never opt into physics. They can still be
    -- carried if the game itself has already put them into simulation.
    local named=key~="None"
    if not named then key="StaticMesh" end
    if key~="StaticMesh" and key~="SkeletalMesh" and key~="Mesh" then return end
    local c=live(a[key])
    if not c or not same(c:GetOwner(),a) or c.Mobility~=2 or c.bHiddenInGame==true then return end
    local bone=FName(r and r.PhysicalBodyGrabBone and name(r.PhysicalBodyGrabBone) or "None")
    if not simulated(c,bone) and (passive or not (named and r and prompt(s,a,r,i))) then return end
    if not r then
        local mass=c:GetMass()
        if not (mass>0 and mass<=350) then return end
    end
    local out={}
    local d=c:GetClosestPointOnCollision(xyz(h.p),out,bone)
    -- A scripted monitor can lack simple collision until its own
    -- receiver enables the body. The pivot must still be within reach.
    local at
    if d<0 and not passive and named and r and prompt(s,a,r,i) then
        at=vec(c:K2_GetComponentLocation())
        d=len(sub(at,h.p))
    else
        if not (d>=0 and d<limit) then return end
        at=d==0 and h.p or vec(out)
    end
    if not (len(sub(at,h.p))<limit) then return end
    if s.sys:LineTraceSingle(s.pawn,xyz(passive or s.eye),xyz(at),0,false,
        {s.pawn,s.body.actor,a},0,{},true,clear,clear,0)~=false then return end
    return {actor=a,c=c,r=r,bone=bone,at=at,d=d,key=named and key}
end
local function scan(s,h,i,kind,native,best)
    local ok,list=pcall(FindAllOf,kind)
    if not ok or not list then return best end
    for j=1,math.min(#list,native and 112 or 192) do
        local good,row=pcall(near,s,h,i,list[j],native,best and best.d or 20)
        if good and row then best=row;if row.d<1 then break end end
    end
    return best
end
local function pick(s,h)
    local i=input(s)
    if not i or not s.lib or not s.sys then return end
    local best=scan(s,h,i,"ThrowingMechanicReceiverComponent",true)
    if best and best.d<5 then return best end
    return scan(s,h,i,"BP_PhysicalBase_C",false,best)
end
function M.pick(s,h)
    if s.prop or s.hold or h.busy or s.time<(s.propScan or 0) then return end
    s.propScan=s.time+.4
    local ok,row=pcall(pick,s,h)
    if ok then return row end
end
local function detach(g)
    local m=g.handle
    if not live(m) or not same(m:GetOwner(),g.owner) then return end
    local ok=pcall(function()m:ReleaseComponent()end)
    m:SetComponentTickEnabled(false)
    return ok and not live(m:GetGrabbedComponent())
end
function M.reset(s)
    local g=s.prop
    s.prop,s.push,s.propFlight=nil,nil,nil
    if g then pcall(detach,g) end
end
local function private(s)
    local owner=s.body.actor
    local m=live(s.body.propHandle)
    if not m then
        local cls=live(StaticFindObject("/Script/Engine.PhysicsHandleComponent"))
        if not cls then return end
        m=live(owner:AddComponentByClass(cls,false,{Translation={X=0,Y=0,Z=0},
            Rotation={X=0,Y=0,Z=0,W=1},Scale3D={X=1,Y=1,Z=1}},false))
        if not m then return end
        s.body.propHandle=m
        m:SetComponentTickEnabled(false)
        m:SetInterpolationSpeed(65)
    end
    if same(m:GetOwner(),owner) and not live(m:GetGrabbedComponent()) then return m end
end
local function sample(s,h,g)
    local last=g.history.p
    local p=sub(h.p,s.anchor)
    if g.history:push(s.dt,{p=p,q=h.q}) then return true end
    -- A roll correction rebases throw history. Keep holding only when
    -- the wrist position itself is continuous, as for live actors.
    return h.grip and last and g.history.p and len(sub(p,last))<=math.min(28,1100*s.dt)
end
-- Keep the contact point AND the original orientation in the palm's
-- frame. Use a hard joint on our own handle, never on a level component.
local function rot(q)
    local f=G.axes(q)
    local r=f.up.x*f.y-f.up.y*f.x
    local h=math.sqrt(f.x*f.x+f.y*f.y)
    if h<.00001 then
        local sign=f.z>0 and -1 or 1
        return {Pitch=-sign*90,pitch=-sign*90,Yaw=math.deg(math.atan(sign*f.up.y,sign*f.up.x)),Roll=0}
    end
    local pitch=math.deg(math.atan(f.z,h))
    return {Pitch=pitch,pitch=pitch,Yaw=math.deg(math.atan(f.y,f.x)),
        Roll=math.deg(math.atan(-r,f.up.z))}
end
local function hardJoint(m)
    m.bSoftAngularConstraint=false
    m.bSoftLinearConstraint=false
    m.bInterpolateTarget=false
end
local function rigid(m,c,b)
    if not (m.GrabComponentAtLocationWithRotation and m.SetTargetLocationAndRotation) then return end
    local t=c:GetSocketTransform(b,0)
    local q=t.Rotation
    if not (math.abs(q.X*q.X+q.Y*q.Y+q.Z*q.Z+q.W*q.W-1)<.01) then return end
    -- Missing optional joint flags must not switch back to a pendulum.
    pcall(hardJoint,m)
    return {x=q.X,y=q.Y,z=q.Z,w=q.W}
end
local function grab(s,key,h,g)
    local c,a,r,b=g.c,g.actor,g.r,g.bone
    local i=input(s)
    if not i or not free(s,a) or not live(c) or not same(c:GetOwner(),a) or c.Mobility~=2
        or len(sub(g.at,h.p))>20 or r and not enabled(r,a) then return end
    local m=private(s)
    if not m then return end
    if not simulated(c,b) then
        if not r or not g.key or not prompt(s,a,r,i) or name(r.MeshName)~=g.key or not same(a[g.key],c) then return end
        r:EnablePhysicsOnThrowingObject()
        if not free(s,a) or not same(c:GetOwner(),a) or not simulated(c,b) then return end
    end
    local mass=c:GetMass()
    if r and mass>=0 and mass<1e6 then mass=mass==0 and 35 or math.min(1200,mass)
    elseif not (mass>0 and mass<=350) then return end
    local d=len(sub(g.at,vec(c:GetCenterOfMass(b))))
    if not (d<=140) then return end
    g.side,g.mass,g.limit,g.history=key,mass,d+72,Motion.new()
    g.extent=math.max(6,math.min(26,d))
    local ok,q=pcall(rigid,m,c,b)
    g.rigid=ok and q~=nil
    g.offset=G.relative(h,{p=g.at,q=g.rigid and q or h.q})
    sample(s,h,g)
    g.owner,g.handle,g.check=s.body.actor,m,s.time+.075
    s.prop=g
    m:SetLinearStiffness(math.min(r and 1320000 or 120000,math.max(1900,mass*1100)))
    m:SetLinearDamping(math.min(r and 69600 or 7600,math.max(80,mass*58)))
    m:SetComponentTickEnabled(true)
    if g.rigid then m:GrabComponentAtLocationWithRotation(c,b,xyz(g.at),rot(q))
    else m:GrabComponentAtLocation(c,b,xyz(g.at)) end
    if same(m:GetGrabbedComponent(),c) then
        s.propFlight=nil
        print(("[RCVR2] PROP grip=%s native=%s mass=%.1f rigid=%s\n"):format(key,tostring(r~=nil),mass,tostring(g.rigid)))
        return true
    end
end
function M.take(s,key,h,g)
    if s.prop or s.hold then return end
    local ok,held=pcall(grab,s,key,h,g)
    if ok and held then h.busy=true;return true end
    M.reset(s)
end
local function move(s,h,g)
    local c,m,b=g.c,g.handle,g.bone
    if h.busy or not sample(s,h,g) or not live(m) or not same(m:GetGrabbedComponent(),c)
        or not live(g.actor) or g.actor.bActorIsBeingDestroyed==true then return end
    local pose=G.place(h,g.offset)
    local at=pose.p
    if not h.grip or s.time>=g.check then
        if not free(s,g.actor) or not same(c:GetOwner(),g.actor) or c.Mobility~=2
            or not simulated(c,b) or g.r and not enabled(g.r,g.actor)
            or not (len(sub(at,vec(c:GetCenterOfMass(b))))<=g.limit) then return end
        g.check=s.time+.075
    end
    if h.grip then
        if g.rigid then m:SetTargetLocationAndRotation(xyz(at),rot(pose.q))
        else m:SetTargetLocation(xyz(at)) end
        h.busy=true
        return true
    end
    local v=g.history:velocity()
    local speed=len(v)
    s.prop=nil
    if not detach(g) or speed<90 or g.history.elapsed<.035 or not live(c) or not simulated(c,b) then return end
    local old=vec(c:GetPhysicsLinearVelocity(b))
    if not (len(old)<2800) then return end
    local mul=g.r and g.r.ForceMultiplier
    local ratio=type(mul)=="number" and mul>0 and mul<100 and math.min(1.5,mul) or 1
    local scale=math.min(10*ratio,2800/speed)*(g.r and 1 or math.min(1,math.sqrt(130/g.mass)))
    c:AddImpulse({X=v.x*scale-old.x,Y=v.y*scale-old.y,Z=v.z*scale-old.z},b,true)
    print(("[RCVR2] PROP throw=%s speed=%.0f\n"):format(g.side,speed*scale))
    if speed*scale>=120 and live(c) then
        s.propFlight={actor=g.actor,c=c,bone=b,from=vec(c:GetCenterOfMass(b)),at=s.time,
            row={actor=g.actor},prop=true,radius=g.extent,released=s.time,
            expires=s.time+.90,velocity={x=v.x*scale,y=v.y*scale,z=v.z*scale}}
    end
end
function M.step(s,h)
    local ok,held=pcall(move,s,h,s.prop)
    if not ok or (not held and s.prop) then M.reset(s) end
end

local function into(d,n)return -(d.x*n.x+d.y*n.y+d.z*n.z) end
local function sweep(s,w,a,b,radius,except)
    local ignore={s.pawn,s.body.actor}
    if except then ignore[#ignore+1]=except end
    if w and live(w.actor) then ignore[#ignore+1]=w.actor end
    local out={}
    if s.sys:SphereTraceSingle(s.pawn,xyz(a),xyz(b),radius,0,false,ignore,0,out,true,clear,clear,0)~=true then return end
    if out.bStartPenetrating or not (out.Time and out.Time>0 and out.Time<=1)
        or not out.ImpactPoint or not out.ImpactNormal then return false end
    local point,n=vec(out.ImpactPoint),vec(out.ImpactNormal)
    if not (math.abs(len(n)-1)<.025 and len(sub(point,a))<=len(sub(b,a))+radius+1) then return false end
    return {normal=n,point=point,depth=0}
end
-- As in world.flight, sample only the path the released body really
-- covered. Keep Chaos in charge of motion; never predict or repeat a hit.
local function flight(s,ctx,w,g)
    local dt=s.time-g.at
    if s.prop or s.time>g.expires or dt<0 or dt>.09 then return end
    if dt<.022 and not g.pane then return true end
    local a,c,b=g.actor,g.c,g.bone
    if not free(s,a) or not live(c) or not same(c:GetOwner(),a) or c.Mobility~=2 or not simulated(c,b) then return end
    local to=vec(c:GetCenterOfMass(b))
    local d=sub(to,g.from)
    local travel=len(d)
    local speed=travel/math.max(.001,dt)
    -- At 2800 cm/s the old 130 cm limit discarded a normal two-frame
    -- segment at 40 Hz. Keep the time and velocity limits independent.
    if not (speed<3650 and travel<265) then return end
    if speed<120 and not g.pane and s.time-g.released<.060 then
        g.from,g.at=to,s.time
        return true
    end
    if hasGlass and (g.pane or travel>=3 or len(g.velocity)>230) then
        local dir=speed>=120 and d or g.velocity
        local scale=math.min(g.radius,273-travel)/math.max(.01,len(dir))
        local edge={X=to.x+dir.x*scale,Y=to.y+dir.y*scale,Z=to.z+dir.z*scale}
        local result=Glass.body(s,g,xyz(g.from),edge,xyz(to))
        if result then
            -- A pane has its own cooldown and damage handler. Keep
            -- following the same moving prop beyond it, without a second
            -- generic contact or any correction to its Chaos velocity.
            g.from,g.at=to,s.time
            return result~="blocked" and (result=="wait" or speed>=120)
        end
    end
    if speed<120 then return end
    local hit=sweep(s,w,g.from,to,6,a)
    if hit then
        local closing=math.min(1750,into(g.velocity,hit.normal),into(d,hit.normal)/dt)
        if closing>=120 then ctx.propContact,ctx.propSpeed=hit,closing end
        return
    end
    g.from,g.at,g.velocity=to,s.time,{x=d.x/dt,y=d.y/dt,z=d.z/dt}
    return true
end
-- Only build a short-lived neighbourhood after a real contact. No world
-- discovery while moving through empty space or resting on a surface.
local function nearby(s,o,native,at)
    if not live(o) then return end
    local a=o
    if native then a=o:GetOwner() end
    if live(a) and len(sub(vec(a:K2_GetActorLocation()),at))<210 and approved(a,native)
        and free(s,a) then return o end
end
local function candidates(s,h,at)
    if h.near and s.time<h.refresh then return h.near end
    h.near,h.refresh={},s.time+.8
    for _,kind in ipairs({"BP_PhysicalBase_C","ThrowingMechanicReceiverComponent"}) do
        local native=kind~="BP_PhysicalBase_C"
        local ok,list=pcall(FindAllOf,kind)
        if ok and list then
            for j=1,math.min(#list,native and 112 or 192) do
                local good,o=pcall(nearby,s,list[j],native,at)
                if good and o then
                    h.near[#h.near+1]={object=o,native=native}
                    if #h.near==24 then return h.near end
                end
            end
        end
    end
    return h.near
end
local function push(s,ctx,h,hit,speed,id)
    if not hit or hit.overlap or (hit.depth or 0)>0 or not hit.normal or not hit.point
        or not (speed>10 and speed<1400 and math.abs(len(hit.normal)-1)<.025)
        or s.time<(h[id] or 0) or not input(s) then return end
    h[id]=s.time+.064
    local target={p=hit.point}
    local best,chosen
    for _,row in ipairs(candidates(s,h,hit.point)) do
        -- Revalidate ownership, simulation and surface distance on every
        -- push. Never infer a UObject from a weak trace handle.
        local ok,t=pcall(near,s,target,nil,row.object,row.native,best and best.d or 2.5,ctx.eyes[1])
        if ok and t and not (s.prop and same(s.prop.actor,t.actor)) then
            best,chosen=t,row
            if t.d<.2 then break end
        end
    end
    if not best or s.time<(chosen.untilTime or 0) then return end
    local c,b=best.c,best.bone
    local mass,n=c:GetMass(),hit.normal
    if not (mass>0 and mass<=350) then return end
    local desired=math.min(id=="body" and 135 or 420,speed*.86)
    local delta=desired-math.max(0,into(vec(c:GetPhysicsLinearVelocity(b)),n))
    if delta<=0 then return end
    local f=-delta*math.min(mass,16)
    chosen.untilTime=s.time+.09
    c:AddImpulseAtLocation({X=f*n.x,Y=f*n.y,Z=f*n.z},xyz(best.at),b)
end
local levels={118,26,75}
local function body(s,ctx,w,h,allowed)
    local at=ctx.pose.origin
    if not h.base then h.base,h.at={x=at.x,y=at.y,z=at.z},s.time;return end
    local dt=s.time-h.at
    if dt<.045 then return end
    local old=h.base
    h.base,h.at={x=at.x,y=at.y,z=at.z},s.time
    local d=sub(at,old)
    local length=len(d)
    if not (dt<=.13 and length>.85 and length<35 and length/dt<760 and math.abs(d.z)<13) then return end
    h.zone=(h.zone or 0)%3+1
    local z=levels[h.zone]
    local to={x=at.x,y=at.y,z=at.z+z}
    local prev=h[h.zone]
    h[h.zone]={p=to,at=s.time}
    local from={x=old.x,y=old.y,z=old.z+z}
    if prev and s.time-prev.at<=.21 and len(sub(to,prev.p))<=68 then from,dt=prev.p,s.time-prev.at end
    local step=sub(to,from)
    if not allowed(ctx) then return end
    local hit=sweep(s,w,from,to,h.zone==2 and 15 or 22,s.prop and s.prop.actor)
    if hit then push(s,ctx,h,hit,into(step,hit.normal)/dt,"body") end
end
local function frame(s,ctx,w,l,r,allowed)
    if not s.sys or not s.lib or not ctx.eyes or not ctx.eyes[1] or ctx.p.questWheel or ctx.p.a or ctx.p.b then
        s.push,s.propFlight=nil,nil
        return
    end
    local g=s.propFlight
    if g and (not allowed(ctx) or not flight(s,ctx,w,g)) then s.propFlight=nil end
    local h=s.push or {}
    s.push=h
    if ctx.pushContact and allowed(ctx) then
        for id,t in pairs(ctx.pushContact) do
            local hand=id=="l" and l or r
            if hand and not hand.grip and not hand.busy and len(sub(hand.p,t.surface.point))<25 then
                push(s,ctx,h,t.surface,t.surfaceSpeed,id)
            end
        end
    end
    body(s,ctx,w,h,allowed)
end
function M.frame(s,ctx,w,l,r,allowed)
    if not pcall(frame,s,ctx,w,l,r,allowed) then s.push,s.propFlight=nil,nil end
end
return M
