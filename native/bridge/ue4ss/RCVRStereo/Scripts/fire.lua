-- Native game thread only. Reuse 0.0.49's gesture, clip and view solvers.
-- The game's weapon component owns cadence, damage, ammunition and reloads.
local G,Motion=require("grasp"),require("motion")
local Reload,Inventory=require("reload"),require("inventory")
local Visual=require("reload_visual")
local Aim=require("view_aim")
local Rack,Cartridge=require("rack_vr"),require("cartridge_vr")
local H=require("holster_vr")
local F={}
local state,correction,failed
local function live(o)
    if o and o:IsValid()==true then return o end
end
local function same(a,b)
    if not a or not b then return false end
    return a==b or (live(a) and live(b) and a:GetAddress()==b:GetAddress())
end
local function murphySIG(w)
    return w.murphy==true and w.nativeClass=="WP_SigSauer_MetaHuman_C"
end
local function try(fn)
    local ok,v=pcall(fn)
    if ok then return v end
end
local function count(n)
    if type(n)=="number" and n>=0 and n%1==0 and n<1000000 then return n end
end
local function say(msg) print("[RCVR2] FIRE "..msg.."\n") end
local function vec(x,y,z) return {x=x,y=y,z=z} end
local function xyz(p) return vec(p.X,p.Y,p.Z) end
-- view_aim edits the canonical fields between get/set. Rebuild pitch on
-- each write so the accelerated aim and its rollback both reach UE 5.4.
local function rotation(r)
    return {Pitch=r.Pitch or r.pitch,Yaw=r.Yaw or r.yaw,Roll=r.Roll or r.roll}
end
local function wrap(x) return (x+180)%360-180 end
local function owned(t)
    return live(t.item) and live(t.pawn) and t.item.bActorIsBeingDestroyed~=true
        and same(t.item,H.current(t.pawn))
end
-- UE4SS produces fresh wrappers and borrowed UStruct values. Keep identity
-- stable for the original Lua transaction checks and copy rotation values.
local function probe(t)
    local pc,pawn={},{}
    local function raw(o)
        if o==pc then return t.pc end
        if o==pawn then return t.pawn end
        return o
    end
    function pc:GetViewTarget()
        local a=t.pc:GetViewTarget()
        return same(a,t.pawn) and pawn or a
    end
    function pc:GetControlRotation() return rotation(t.pc:GetControlRotation()) end
    function pc:SetControlRotation(r) r.pitch=r.Pitch;t.pc:SetControlRotation(r) end
    function pawn:K2_GetActorRotation() return rotation(t.pawn:K2_GetActorRotation()) end
    function pawn:K2_SetActorRotation(r,tp) r.pitch=r.Pitch;return t.pawn:K2_SetActorRotation(r,tp) end
    local function field(o,k)
        local obj=raw(o)
        if k=="Weapon" then return same(H.current(obj),t.item) and t.item or nil end
        local v=obj[k]
        if k=="Controller" then return same(v,t.pc) and pc or nil end
        return v
    end
    t.localPawn=pawn
    return {field=field,flag=field,live=function(o)return live(raw(o))end,
        name=function(o)return o:GetFullName()end,xyz=xyz,try=try}
end
local function vector(v) return {X=v.X,Y=v.Y,Z=v.Z} end
local function unit() return {X=1,Y=1,Z=1} end
local function tr(p)
    local q=p.Rotation
    return {Translation=vector(p.Translation),Rotation={X=q.X,Y=q.Y,Z=q.Z,W=q.W},Scale3D=vector(p.Scale3D)}
end
-- As in 0.0.49 visor.followMesh, the game spawns flash and trail from
-- WeaponMesh, whereas both stereo eyes see a separate poseable mesh.
-- Borrow only the equipped mesh's transform during a trigger transaction.
-- Never edit the pawn, weapon attachment, bones, spread or damage here.
local origin={p=vec(0,0,0),q={x=0,y=0,z=0,w=1}}
local function equalPoint(p,v)
    return p and p.X==v.X and p.Y==v.Y and p.Z==v.Z
end
local function setTrace(pc,v,fields)
    if fields then
        local p=pc.WeaponTraceEnd
        p.X,p.Y,p.Z=v.X,v.Y,v.Z
    else pc.WeaponTraceEnd=v end
end
local function restoreTrace(t)
    local borrowed=t.traceEnd
    if not borrowed then return end
    t.traceEnd=nil
    pcall(function()
        if not live(t.pc) or not live(t.pawn) or not same(t.pawn.Controller,t.pc) then return end
        local p,v=t.pc.WeaponTraceEnd,borrowed.set
        -- The controller may already have published its next native trace.
        if equalPoint(p,v) then
            setTrace(t.pc,borrowed.old,t.traceFields)
        elseif borrowed.pending and p then
            -- Handle a build accepting only part of a borrowed struct.
            for _,axis in ipairs({"X","Y","Z"}) do
                if p[axis]==v[axis] then p[axis]=borrowed.old[axis] end
            end
        end
    end)
end
local function matchTrace(t,w,hit)
    -- One optical ray drives the cross, the rifle's muzzle and the endpoint
    -- consumed by its beam/trail effects. Never write a hit array or actor.
    local a,d=w.muzzle,w.dir
    local x,y,z=hit.x-a.x,hit.y-a.y,hit.z-a.z
    local dist=x*d.x+y*d.y+z*d.z
    if not (dist>.09 and dist<=15001 and (x-d.x*dist)^2+(y-d.y*dist)^2+(z-d.z*dist)^2<.01) then return end
    local p=t.pc.WeaponTraceEnd
    if not (p and type(p.X)=="number" and type(p.Y)=="number" and type(p.Z)=="number") then
        t.noEndpoint=true
        return
    end
    local v={X=hit.x,Y=hit.y,Z=hit.z}
    if equalPoint(p,v) then return end
    t.traceEnd={old=vector(p),set=v,pending=true}
    if not t.traceTest then
        if not pcall(setTrace,t.pc,v,false) or not equalPoint(t.pc.WeaponTraceEnd,v) then
            t.traceFields=true
            setTrace(t.pc,v,true)
        end
        assert(equalPoint(t.pc.WeaponTraceEnd,v),"trace readback")
        t.traceTest=true
        say("trace endpoint verified "..t.side.." "..(t.traceFields and "fields" or "vector"))
    else setTrace(t.pc,v,t.traceFields) end
    t.traceEnd.pending=nil
end
local function restoreMuzzle(t)
    restoreTrace(t)
    local b=t.borrowed
    if not b then return end
    t.borrowed=nil
    local m=b.mesh
    if b.velocity or b.direct or b.ownSocket then
        pcall(function()
            local item=t.item
            if not live(item) or item.bActorIsBeingDestroyed==true then return end
            if b.ownSocket and item.bUseMuzzleAttachPointFromWeaponComponent==false then
                item.bUseMuzzleAttachPointFromWeaponComponent=true
            end
            if b.direct and item.bUseMuzzleAsAimDir==true then item.bUseMuzzleAsAimDir=false end
            if b.velocity and item.VelocityImpactOnProjectileSpawningLocation==0 then
                item.VelocityImpactOnProjectileSpawningLocation=b.velocity
            end
        end)
    end
    local ok,err=pcall(function()
        if not live(m) or m.bIsBeingDestroyed==true then return end
        local sameMount=same(b.parent,m:GetAttachParent()) and b.name==m:GetAttachSocketName():ToString()
        if b.absolute and m.bAbsoluteLocation==true and m.bAbsoluteRotation==true then
            m:SetAbsolute(b.loc,b.rot,m.bAbsoluteScale)
        end
        if sameMount then m:K2_SetRelativeTransform(b.relative,false,{},true) end
    end)
    if not ok then say("muzzle restore "..tostring(err)) end
end
local function socketPose(m,key,space)
    local a=m:GetSocketTransform(key,space)
    local r=a.Rotation
    local q={x=r.X,y=r.Y,z=r.Z,w=r.W}
    local n=q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w
    assert(n>.998 and n<1.002,"muzzle rotation")
    return {p=xyz(a.Translation),q=q}
end
local function muzzleError(m,w)
    local out=socketPose(m,w.key,0)
    local a,b=out.p,w.emitter.p
    local d=G.axes(out.q)
    local dot=d.x*w.dir.x+d.y*w.dir.y+d.z*w.dir.z
    return math.sqrt((a.x-b.x)^2+(a.y-b.y)^2+(a.z-b.z)^2),math.deg(math.acos(math.min(1,math.max(-1,dot))))
end
local function alignMuzzle(t,w,starting)
    local m=w.mesh
    assert(live(m) and m.bIsBeingDestroyed~=true and same(t.item.WeaponMesh,m),"retired mesh")
    local b=t.borrowed
    if not b then
        local parent=m:GetAttachParent()
        assert(live(parent) and not same(m,w.visual) and m:DoesSocketExist(w.key),"socket mount")
        local scale=vector(m:K2_GetComponentToWorld().Scale3D)
        assert(scale.X>.1 and scale.X<4 and scale.Y>.1 and scale.Y<4 and scale.Z>.1 and scale.Z<4,"socket scale")
        b={mesh=m,parent=parent,name=m:GetAttachSocketName():ToString(),relative=tr(m:GetRelativeTransform()),
            loc=m.bAbsoluteLocation,rot=m.bAbsoluteRotation,scale=m.bAbsoluteScale,
            out={Translation={},Rotation={},Scale3D=scale}}
        assert(type(b.loc)=="boolean" and type(b.rot)=="boolean" and type(b.scale)=="boolean","mount flags")
        t.borrowed=b
        if not (b.loc and b.rot) then
            b.absolute=true
            m:SetAbsolute(true,true,b.scale)
        end
        -- Game.Rifle extrapolates the FPP muzzle when walking. The fitted
        -- VR pose already includes this displacement. Never change speed.
        local v=t.item.VelocityImpactOnProjectileSpawningLocation
        if type(v)=="number" and v>0 and v<=1 then
            b.velocity=v
            t.item.VelocityImpactOnProjectileSpawningLocation=0
        end
    else
        assert(same(m,b.mesh) and same(b.parent,m:GetAttachParent()),"mount changed")
    end
    -- Invert the current animated socket offset instead of assuming the
    -- native right-hand receiver is at the same pivot as the VR copy.
    local localFrame=socketPose(m,w.key,2)
    local p,scale=localFrame.p,b.out.Scale3D
    assert(p.x*p.x+p.y*p.y+p.z*p.z<175^2,"socket offset")
    p.x,p.y,p.z=p.x*scale.X,p.y*scale.Y,p.z*scale.Z
    local pose=G.place(w.emitter,G.relative(localFrame,origin))
    local a,q=b.out.Translation,b.out.Rotation
    a.X,a.Y,a.Z=pose.p.x,pose.p.y,pose.p.z
    q.X,q.Y,q.Z,q.W=pose.q.x,pose.q.y,pose.q.z,pose.q.w
    m:K2_SetWorldTransform(b.out,false,{},true)
    if starting and not b.verified then
        local gap,angle=muzzleError(m,w)
        assert(gap<2 and angle<2,"socket mismatch")
        b.verified=true
        local item=t.item
        -- Game.Weapon normally requests its muzzle from the flat FPP
        -- component. Use the actual weapon socket only after confirming
        -- that the exact same name exists on the aligned weapon mesh.
        if item.bUseMuzzleAttachPointFromWeaponComponent==true then
            local key=item.MuzzleAttachPoint
            if key and (key==w.key or key.ToString and key:ToString()==w.key:ToString()) then
                b.ownSocket=true
                item.bUseMuzzleAttachPointFromWeaponComponent=false
            end
        end
        if item.bUseMuzzleAsAimDir==false then
            b.direct=true
            item.bUseMuzzleAsAimDir=true
        end
        if not t.measured then
            say(string.format("muzzle side=%s %s gap=%.3fcm angle=%.3fdeg at=%.1f,%.1f,%.1f own=%s direct=%s",t.side,t.class,
                gap,angle,w.muzzle.x,w.muzzle.y,w.muzzle.z,tostring(b.ownSocket==true),tostring(item.bUseMuzzleAsAimDir)))
            t.measured=true
        end
    end
end
local function sync(t,w,starting)
    if not w.emitter or not w.mesh or not w.key or t.noSync then return end
    local ok,err=pcall(alignMuzzle,t,w,starting)
    if not ok then
        restoreMuzzle(t)
        t.noSync=true
        say("muzzle fallback "..tostring(err))
    end
end
-- Some weapons cache a free-standing flash rather than attaching it to
-- the muzzle socket. Correct only the active effect owned by this item
-- during the short ignition pulse. Never move a weapon root or a pooled
-- world effect. Attached emitters already follow the aligned socket.
local function flash(t,w,key)
    local fx=t.item[key]
    if not live(fx) or fx.bIsBeingDestroyed==true or not same(fx:GetOwner(),t.item)
       or fx:IsActive()~=true or live(fx:GetAttachParent()) or same(fx,t.item.RootComponent) then return end
    local a=tr(fx:K2_GetComponentToWorld())
    local p,q=w.emitter.p,w.emitter.q
    local v,r=a.Translation,a.Rotation
    if (v.X-p.x)^2+(v.Y-p.y)^2+(v.Z-p.z)^2<.01^2 and
       math.abs(q.x*r.X+q.y*r.Y+q.z*r.Z+q.w*r.W)>.999999 then return end
    a.Translation={X=p.x,Y=p.y,Z=p.z}
    a.Rotation={X=q.x,Y=q.y,Z=q.z,W=q.w}
    fx:K2_SetWorldTransform(a,false,{},true)
end
local function effects(t,w,shot)
    local b=t.borrowed
    if not (b and b.verified) then return end
    -- Niagara can become active a tick after the ammo count changes.
    -- Also follow the first few frames of recoil on that same weapon.
    if shot then b.ignition=t.ns+55000000
    elseif not b.ignition or t.ns>b.ignition then return end
    if not t.noNSC and not pcall(flash,t,w,"MuzzleNSC") then t.noNSC=true end
    if not t.noPSC and not pcall(flash,t,w,"MuzzlePSC") then t.noPSC=true end
end
local function stop(t,immediate)
    t.windup,t.primed,t.retryPress,t.takeUp=nil,nil,nil,nil
    if immediate then t.tail,t.released=0,nil;restoreMuzzle(t) end
    if not t.shooting then return end
    t.shooting=nil
    if live(t.slot) and live(t.pawn) and same(t.pawn.WeaponComponent,t.slot) then
        t.slot:StopShooting(immediate)
        if not immediate then t.released=t.ns end
        say(immediate and "release (guard)" or "release")
    end
end
function F.finish()
    local t=state
    if not t or not t.aim.active then return end
    restoreTrace(t)
    local shot=t.aim.active
    t.aim:finish()
    local draw=t.aim.draw
    if draw and draw.final then
        correction={pc=t.pc,pawn=t.pawn,yaw=shot.yaw,base=draw.final}
    end
    local r=t.aim.report
    if t.tracePending and r then
        t.tracePending=nil
        say(string.format("view yaw=%.1f trace=%s actor=%s",shot.yaw,
            r.trace_yaw and string.format("%.1f",r.trace_yaw) or "n/a",
            r.actor_yaw and string.format("%.1f",r.actor_yaw) or "n/a"))
    end
    if t.aim.failed then
        pcall(stop,t,true)
        say("aim suspended "..t.aim.failed)
    end
end
-- The manager may still expose the last gameplay yaw for this frame.
-- Only remove the borrowed rotation on the same actor, before VR turning.
function F.heading(s)
    local c=correction
    correction=nil
    if c and same(s.pc,c.pc) and same(s.pawn,c.pawn)
       and math.abs(wrap(s.yaw-c.yaw))<math.abs(wrap(s.yaw-c.base))
       and math.abs(wrap(s.yaw-c.yaw))<35 then s.yaw=c.base end
end
local function fire(t,ctx,w,stats,trigger,locked)
    if trigger<.19 then t.neutral=true end
    if locked or not stats.hit or not t.real or t.aim.failed then
        stop(t,true)
        if trigger>=.19 then t.neutral=false end
        t.tail=0
        return
    end
    -- Start the borrowed view during trigger take-up. A partial squeeze
    -- only prepares the native aim, never fires. The first shot still
    -- requires a complete game step for the controller's weapon trace.
    local down=t.neutral and trigger>=((t.windup or t.shooting) and .25 or .46)
    local prep=not down and not t.shooting and t.neutral and trigger>=.27
    if prep then
        t.takeUp=t.takeUp or t.ns
        prep=t.ns-t.takeUp<80000000
    else t.takeUp=nil end
    if not down then
        if t.shooting then stop(t,false) end
        t.windup,t.retryPress=nil,nil
        t.tail=math.max(0,(t.tail or 0)-ctx.dt)
        if not prep and t.tail<=0 then t.primed=nil;restoreMuzzle(t);return end
    else t.tail=.16 end
    local s=ctx.s
    local c=t.controls
    c.rt,c.lt=w.side=="r" and 1 or 0,w.side=="l" and 1 or 0
    local k=t.kit
    k.visor.endpoint=stats.hit
    k.rig.eye=vec(s.x,s.y,s.z)
    t.aim:prepare(k,true)
    t.aim:begin(math.min(ctx.dt,H.maxStep))
    if not t.aim.active then
        stop(t,true)
        t.neutral=false
        if not t.warned then say("view unavailable "..tostring(t.aim.failed));t.warned=true end
        return
    end
    local warm=t.primed and t.ns>t.primed and t.ns-t.primed<=55000000
    t.primed=t.ns
    sync(t,w,down and (t.windup or warm) and not t.shooting)
    if t.borrowed and t.borrowed.verified and (down or t.tail>0) and not t.noEndpoint then
        local ok,err=pcall(matchTrace,t,w,stats.hit)
        if not ok then
            restoreTrace(t)
            t.noEndpoint=true
            say("trace endpoint unavailable "..tostring(err))
        end
    end
    effects(t,w,stats.shots>0)
    if not down or t.shooting then return end
    -- Give the FPP controller a full game step to trace the borrowed view
    -- before StartShooting can consume the previous (head-centred) trace.
    if not t.windup and not warm then t.windup=true;return end
    if t.slot:IsShooting()==true then
        -- A previous native burst may still be winding down. Keep this
        -- new press only while held, on the same actor, for at most 120 ms.
        if t.released and t.ns-t.released<=160000000 then
            t.retryPress=t.retryPress or t.ns
            if t.ns-t.retryPress<=120000000 then t.windup=true;return end
        end
        t.neutral=false;stop(t,true);return
    end
    t.windup,t.retryPress,t.released=nil,nil,nil
    t.shooting,t.tracePending=true,true
    local a=t.aim.active
    say(string.format("press %s clip=%d base=%.1f yaw=%.1f pitch=%.1f",t.class,stats.ammo,a.base,a.yaw,a.pitch))
    if t.slot:StartShooting()==false then stop(t,true);t.neutral=false
    else effects(t,w,true) end
end

-- Magazine and slide animation still use only the mod's uncollidable copies.
local function visual(t,w)
    local m=w.visual
    if not (live(m) and not same(m,w.mesh)) then return end
    t.mesh=m
    local n=m:GetNumBones()
    if n<1 or n>150 then return end
    local spec=t.spec
    local a=t.alt
    local selected=a and a.slideKey and a.slideKey:ToString():lower()
    local fallback
    for i=0,n-1 do
        local key=m:GetBoneName(i)
        local k=key:ToString():lower()
        if spec and t.magazine and k==spec.key then
            local bone=tr(m:GetBoneTransformByName(key,1))
            t.mag={key=key,scale=bone.Scale3D}
        elseif t.auto and k=="weapon_zamek" or a and selected==k then
            local bone=tr(m:GetBoneTransformByName(key,1))
            local axis=t.auto and vec(0,1,0) or a.slideAxis
            if axis then t.slide={key=key,bone=bone,base=xyz(bone.Translation),axis=axis} end
        elseif a and i>0 then
            if a.shotgun and (k=="weapon_pompa" or k=="weapon_pump" or k=="pump"
                or k=="weapon_loader" and a.profile.group=="bullpup") then
                fallback=key
            elseif not fallback and not a.shotgun and (k=="weapon_zamek" or k=="weapon_bolt"
                or k=="weapon_charging_handle" or k=="bolt" or k=="weapon_slide" or k=="slide") then
                fallback=key
            end
        end
    end
    if not t.slide and fallback and a.fit then
        local q=a.fit.q
        local bone=tr(m:GetBoneTransformByName(fallback,1))
        t.slide={key=fallback,bone=bone,base=xyz(bone.Translation),axis=G.axes({x=-q.x,y=-q.y,z=-q.z,w=q.w})}
    end
    say("moving part "..t.class.." "..(t.slide and t.slide.key:ToString() or "unbound"))
end
local function move(t,hidden,offset)
    local m=t.mesh
    if not live(m) then return end
    local mag=t.mag
    if mag and mag.hidden~=hidden then
        m:SetBoneScaleByName(mag.key,hidden and {X=.001,Y=.001,Z=.001} or mag.scale,1)
        mag.hidden=hidden
    end
    local slide=t.slide
    if slide and math.abs(offset-(slide.last or 0))>.001 then
        local p,b,d=slide.bone.Translation,slide.base,slide.axis
        p.X,p.Y,p.Z=b.x-offset*d.x,b.y-offset*d.y,b.z-offset*d.z
        m:SetBoneTransformByName(slide.key,slide.bone,1)
        slide.last=offset
    end
end
local zero={p=vec(0,0,0),q={x=0,y=0,z=0,w=1}}
local function destroy(token)
    if live(token.mesh) then token.mesh:SetVisibility(false,false) end
    if live(token.owner) then token.owner:K2_DestroyActor() end
end
-- As in reload_visual.lua, keep only the known rigid payload branch of
-- a copy. Invalid skeletons, loose assets or failed readbacks stay hidden.
local function isolate(token,t,s)
    local spec=t.spec
    local asset=t.w.asset or t.mesh:GetSkeletalMeshAsset()
    assert(live(asset) and asset:GetFullName():lower()==spec.asset,"different asset")
    local cls=StaticFindObject("/Script/Engine.Actor")
    local poseable=StaticFindObject("/Script/Engine.PoseableMeshComponent")
    assert(live(cls) and live(poseable))
    local owner=s.world:SpawnActor(cls,{X=s.x,Y=s.y,Z=s.z},{Pitch=0,pitch=0,Yaw=0,Roll=0})
    assert(live(owner) and not same(owner,t.item) and not same(owner,t.pawn))
    token.owner=owner
    owner:SetActorEnableCollision(false)
    local m=owner:AddComponentByClass(poseable,false,{Translation={X=0,Y=0,Z=0},
        Rotation={X=0,Y=0,Z=0,W=1},Scale3D=unit()},false)
    assert(live(m) and not same(m,t.mesh) and same(m:GetOwner(),owner))
    token.mesh=m
    m:SetVisibility(false,false)
    m:SetMobility(2)
    m:SetCollisionEnabled(0)
    m:SetGenerateOverlapEvents(false)
    m:SetSimulatePhysics(false)
    m:SetCastShadow(false)
    pcall(function() m:SetLightingChannels(true,false,true) end)
    local captureOnly=not t.family
    if m.SetVisibleInSceneCaptureOnly then m:SetVisibleInSceneCaptureOnly(captureOnly)
    elseif m.bVisibleInSceneCaptureOnly~=nil then
        m.bVisibleInSceneCaptureOnly=captureOnly
        assert(m.bVisibleInSceneCaptureOnly==captureOnly)
    else error("capture visibility") end
    if m.SetSkinnedAssetAndUpdate then m:SetSkinnedAssetAndUpdate(asset,true)
    else m:SetSkeletalMesh(asset,true) end
    assert(m:GetNumBones()==spec.count)
    local root,key=m:GetBoneName(0),m:GetBoneName(spec.index)
    assert(root:ToString():lower()==spec.root and key:ToString():lower()==spec.key)
    m:SetForcedLOD(1)
    local kept=tr(m:GetBoneTransformByName(key,1))
    local base=tr(m:GetBoneTransformByName(root,1))
    base.Translation={X=spec.center.x,Y=spec.center.y,Z=spec.center.z}
    base.Scale3D={X=.00025,Y=.00025,Z=.00025}
    m:SetBoneTransformByName(root,base,1)
    m:SetBoneTransformByName(key,kept,1)
    local small=tr(m:GetBoneTransformByName(root,1))
    local got=tr(m:GetBoneTransformByName(key,1))
    for _,k in ipairs({"X","Y","Z"}) do
        assert(math.abs(small.Scale3D[k])<.0005 and kept.Scale3D[k]>.7
            and math.abs(kept.Scale3D[k]-got.Scale3D[k])<.002)
    end
    token.localPose=G.relative(t.seat,zero)
    token.out={Translation={},Rotation={},Scale3D=unit()}
    m:SetHiddenInGame(false,false)
    say("visual "..spec.key)
end
local function place(token,t,s,pose)
    if not pose then
        if token.visible and live(token.mesh) then token.mesh:SetVisibility(false,false);token.visible=false end
        return
    end
    if not token.owner then isolate(token,t,s) end
    assert(live(token.owner) and live(token.mesh))
    if token.last~=pose or not pose.sleeping then
        local a=G.place(pose,token.localPose)
        local p,q=token.out.Translation,token.out.Rotation
        p.X,p.Y,p.Z=a.p.x,a.p.y,a.p.z
        q.X,q.Y,q.Z,q.W=a.q.x,a.q.y,a.q.z,a.q.w
        token.mesh:K2_SetWorldTransform(token.out,false,{},true)
        token.last=pose
    end
    if not token.visible then token.mesh:SetVisibility(true,false);token.visible=true end
    return true
end
local function token(t,id,s,pose,loaded)
    if not (t.mesh and t.spec) then return end
    local detail=t[id]
    if not detail then
        if not pose then return end
        detail={}
        t[id]=detail
    end
    if detail.failed then return end
    local ok,res
    if t.spec.asset and not detail.composite then
        ok,res=pcall(place,detail,t,s,pose)
        if not ok and pose and loaded~=nil then
            pcall(destroy,detail)
            detail={}
            t[id]=detail
            say("visual fallback "..t.class.." "..tostring(res))
        end
    end
    if not ok and loaded~=nil then ok,res=pcall(Cartridge.payload,t,detail,s,pose) end
    if ok then
        if t.magazine and (loaded~=nil or detail.loaded) then
            Cartridge.loaded(t,detail,not not (res and loaded))
        end
        return res
    end
    pcall(destroy,detail)
    detail.failed=true
    say("token hidden "..tostring(res))
end
local function apply(t,ctx,w,stats,a,hide,stroke)
    t.travel=stroke
    stats.tokenVisible=token(t,"spare",ctx.s,stats.spare,stats.reserve~=0)
    token(t,"drop",ctx.s,stats.drop,not t.feed or t.feed.loaded)
    stats.noMagazine=hide and (t.auto or (t.alt and t.alt.detachable)) or false
    stats.portHint=a.portHint and a.portHint.p
    stats.slideHint=a.slideHint and a.slideHint.p
    -- Preserve the solver's actual insertion and travel axes for the
    -- stereo chevrons, including a side feed and the forward pump stroke.
    stats.portFrame,stats.slideFrame=a.portHint,a.slideHint
    stats.sideFeed,stats.pumpReturn=a.feedRoll~=nil,a.pump and a.pump.back==true
    local id=t.other
    local active=stats.locked or a.grabbing or a.grasp or a.pump
    w.reloadHand=active and id or nil
    if id=="l" and (ctx.p.leftLost or w.leftBlocked) then
        w.reloadHand=nil
    elseif a.grasp and a.free==id then
        local left=id=="l"
        w[left and "leftPlan" or "rightPlan"]=function(plan)return G.support(plan,a,id) end
        if a.hand and w.target then w[left and "leftTarget" or "rightTarget"]=w.target(id,a.hand) end
    end
end

local function request(t)
    if not t.real or not owned(t) or t.item.bIsReloading or not live(t.slot)
        or t.slot:IsReloading() or not same(t.pawn.WeaponComponent,t.slot) then return end
    stop(t,true)
    t.wait=.28
    t.requestAmmo=t.item.CurrentAmmoInClip
    say("reload request "..t.class)
    return t.slot:Reload()~=false
end
local function auto(t,ctx,w,stats,eject,shoulder,free)
    local f={active=true,side=t.side,pose=w.palm,l=w.l,r=w.r,world=w.pose,
        magFrame=t.seat,ammo=stats.ammo,shots=stats.shots,shoulder=shoulder,
        intent=free.pickup,eject=eject,busy=stats.busy,floor=ctx.pose.origin.z}
    -- Feed only the explicit reload gestures to the legacy loader. The
    -- native stroke recogniser handles the rest (including an empty gun).
    local stage=t.loader.stage
    if stage=="seated" and t.loader.received then
        -- Use the same receiver-relative charge solver as the other
        -- profiles after a confirmed insert. Keep legacy drop/seat FX.
        f[t.other]={p=free.p,q=free.q,reserved=true}
    elseif stage=="ready" or stage=="empty" then
        local d=free.p
        local function nearby(p)
            return p and (p.x-shoulder.x)^2+(p.y-shoulder.y)^2+(p.z-shoulder.z)^2<=39^2
        end
        if stage=="ready" or not (nearby(d) or nearby(free.pickup)) then
            f[t.other]={p=d,q=free.q,grip=free.grip,index=free.index,reserved=true}
        end
    end
    if free.tracked==false then f[t.other]=nil end
    local a=t.loader:step(math.min(ctx.dt,H.maxStep),f)
    if t.real and not stats.busy then
        -- The Auto-9 solver emits the edge on the first 0.55 cm of travel,
        -- not on trigger release. Never infer a rack from recoil/slide pose.
        stats.cue=a.cue
        if a.cue=="magIn" and a.stage=="seated" then
            local after,how=Inventory.insert(t.p,t.pawn,t.item,false,stats.ammo,t.capacity)
            if after then
                t.loader.received={item=t.item,ammo=after}
                stats.ammo=after
            elseif how~="unavailable" then stats.cue=nil end
            say(how.." "..stats.ammo)
        elseif a.request and owned(t) then
            local method=t.loader:commit(a,t.p,t.item,stats.ammo)
            if not method then request(t) end
            if a.ammo then stats.ammo=a.ammo end
            if a.manual and method~="item changed" then t.loader:submitted(method) end
        elseif a.fallback then request(t) end
    end
    stats.reload,stats.locked=a.stage,a.locked
    stats.spare,stats.drop,stats.spent,stats.slide=a.spare,a.drop,a.spent,a.slide
    local start=a.cue=="magOut" and a.drop
    if start then t.loader.drop=nil end
    if start or t.feed then
        Cartridge.eject(t,w,stats,start,math.min(ctx.dt,H.maxStep),ctx.pose.origin.z)
    end
    apply(t,ctx,w,stats,a,a.hideMag,a.slide*G.slideTravel)
end
local function other(t,ctx,w,stats,eject,shoulder,free)
    local a,dt=t.alt,math.min(ctx.dt,H.maxStep)
    local prev,credited=a.staged or 0,a.credited
    if credited and prev>0 and not a.carry then
        -- Preserve the receipt across tracking loss and route only the
        -- next shell pickup to Inventory. Rack.charge owns the rail.
        free={p=free.p,q=free.q,grip=false,index=a.shotgun and not free.reserved and not free.grip and free.index or 0,
            intent=free.intent,sceneBlocked=free.sceneBlocked}
    end
    local cycle,previousDrag,start
    if stats.busy then
        Inventory.cancel(a)
        a.empty=nil
    elseif a.shotgun then
        local limit=t.capacity and (math.max(0,t.capacity-stats.ammo)+(credited and prev or 0)) or 8
        local _
        _,cycle=Inventory.shellStep(a,G,dt,t.side,free,shoulder,w.palm,false,limit,w.pose)
    else
        previousDrag=a.pick and a.pick.drag
        if a.detachable and (a.drop or eject) then
            local result=Inventory.eject(a,G,Motion,t.side,w.palm,dt,eject and not a.empty,ctx.pose.origin.z,nil,w.pose)
            if result==false and a.drop then
                start,a.drop=a.drop.pose,nil
                if t.real then stats.cue="magOut" end
            end
        end
        local _
        _,_,cycle=Inventory.step(a,dt,t.side,free,shoulder,w.palm,false,G,Motion,w.pose)
        if a.insertion then Cartridge.insert(t,a) end
        -- RetroSnake can start with an empty, still seated magazine.
        -- Point out the feed immediately, without marking the magazine
        -- as ejected, disabling its support grip or starting a montage.
        if t.emptyGuide and stats.ammo==0 and not (a.staged or a.portHint or a.spare) then
            a.portHint=G.place(w.pose,t.emptyGuide)
        end
    end
    if t.real and not stats.busy then
        if (a.staged or 0)>prev or cycle and prev==0 then
            local after,why=Inventory.insert(t.p,t.pawn,t.item,a.shotgun,stats.ammo,t.capacity)
            if after then
                stats.ammo,credited=after,after
                stats.cue=a.shotgun and "shellIn" or "magIn"
                if a.staged then a.credited=after end
            elseif why~="unavailable" then
                if prev>0 and credited then a.staged=prev
                else
                    Inventory.cancel(a)
                    if a.detachable then a.empty=true end
                end
                cycle=false
            end
            say(why.." "..stats.ammo)
        end
        -- One sound per physical stroke. A shotgun return is a separate
        -- sample, and only follows a full rear stop and an accepted shell.
        -- A fast release can complete a rack on the same frame the
        -- receiver clears its grab. Keep the prior latch for that edge.
        local stroke=a.pump or (a.pick and a.pick.drag) or (cycle and previousDrag)
        if stroke and not stroke.sounded and (a.shift or 0)>=.55 then
            stroke.sounded=true
            stats.cue=a.shotgun and "pumpBack" or "rack"
        elseif cycle and a.shotgun and credited then stats.cue="pumpHome" end
        if cycle then
            if not credited then request(t) end
            a.credited,a.retryState=nil,nil
        end
    end
    stats.spare,stats.drop,stats.slide=a.shell or a.spare,a.drop and a.drop.pose,a.shift or 0
    if start or t.feed then Cartridge.eject(t,w,stats,start,dt,ctx.pose.origin.z) end
    stats.reload=stats.busy and "busy" or a.pump and "pump" or a.pick and a.pick.drag and "pulling"
        or (a.spare or a.carry) and "carrying" or a.staged and "seated" or a.empty and "empty" or "ready"
    stats.locked=stats.reload~="ready"
    apply(t,ctx,w,stats,a,not not a.empty,stats.slide)
end
-- A full manual rear stroke extracts a round, never a shot. The game has
-- one clip counter, not a second cartridge pool. Commit only from a steady
-- frame and require an immediate readback on the same equipped weapon.
local function extract(t,w,stats)
    local n=stats.ammo
    -- The story SIG's counter belongs exclusively to the native actor.
    if murphySIG(w) or n<1 or (stats.noMagazine and t.cleared) or not t.real or not owned(t)
        or not t.spec or t.spec.token=="cell" or t.spec.token=="tube"
        or t.item.CurrentAmmoInClip~=n or t.item.bIsReloading or not live(t.slot)
        or t.slot:IsShooting() or t.slot:IsReloading() then return false end
    local ok=pcall(function() t.item.CurrentAmmoInClip=n-1 end)
    local actual=owned(t) and count(t.item.CurrentAmmoInClip)
    if not ok or actual~=n-1 then
        say("extraction declined "..t.class)
        return false
    end
    if stats.noMagazine then t.cleared=true end
    stats.ammo,t.ammo,stats.shots,w.shots=actual,actual,0,0
    say("extracted "..t.class.." clip "..n.." -> "..actual)
    return true
end
local function closeAction(t,w,stats)
    local a=t.alt
    local receipt=t.auto and t.loader.received
    if not owned(t) or stats.ammo<1 or t.item.CurrentAmmoInClip~=stats.ammo or t.item.bIsReloading
       or t.slot:IsReloading() then return false end
    if t.auto then
        if not receipt or receipt.item~=t.item or receipt.ammo~=stats.ammo then return false end
        t.loader.stage,t.loader.received,t.loader.fade="ready",nil,nil
    else
        if not a or a.credited~=stats.ammo or not a.staged then return false end
        local drop=a.drop
        Inventory.cancel(a)
        a.drop=drop
    end
    -- No reload command, second notify, ammo debit or timer here. The
    -- game counted the rounds at insertion and still owns the clip.
    stats.reload,stats.locked,stats.slideHint,stats.slideFrame,stats.pumpReturn="ready",false,nil,nil,false
    w.reloadHand=nil
    say("chambered "..t.class.." clip="..stats.ammo)
    return true
end
local function freeStroke(t,ctx,w,stats,button)
    local ready=stats.reload=="ready" or stats.reload=="empty"
    if not stats.noMagazine then t.cleared=nil end
    local braced=(w.contact and w.contact.magazine) or w.magReleased==t.other
    local valid=not (braced or t.railGuard or ctx.p.leftLost or w.leftBlocked or button or w.spinning or w.fromSlot or w.alt and w.alt.receiving
        or stats.busy or t.shooting or t.windup or stats.shots>0 or t.wait>0)
    local id=t.other
    local free=w[id]
    local pump=t.alt and t.alt.shotgun
    local loading=stats.reload=="seated" and (t.auto and t.loader.received or t.alt and t.alt.credited)
    if stats.cue=="magIn" or stats.cue=="shellIn" then
        -- The trigger holding the inserted round cannot simultaneously
        -- grab the action. An independent grip can catch it immediately.
        t.inserting=(free.index or 0)>.22
        t.charge=nil
    elseif (free.index or 0)<.22 then t.inserting=nil end
    if t.inserting and loading then
        free={p=free.p,q=free.q,pickup=free.pickup,grip=free.grip,index=0,busy=free.busy,tracked=free.tracked,
              reserved=free.reserved,sceneBlocked=free.sceneBlocked}
    end
    local charge
    local returning=ready and t.charge and t.charge.sealed
        and not (braced or w.spinning or button or ctx.p.leftLost or w.leftBlocked or stats.busy)
    if (valid and loading) or returning then
        local previous=t.charge
        charge=Rack.charge(t,ctx,w,free,loading)
        if previous and not previous.sealed and (not charge or not t.charge) then
            say(("rail %s %s peak=%.1f"):format(t.class,previous.reason or "interrupted",previous.peak or 0))
        end
    else t.charge=nil end
    -- Pump shotguns are latched until a new shell is inserted. An ordinary
    -- fore-end support grip can never extract a round or block the trigger.
    local a=charge or Rack.step(t,ctx,w,free,valid and ready and not pump)
    local ejected=false
    if loading and not charge then
        local frame=Rack.hint(t,w)
        if frame then stats.slideHint,stats.slideFrame=frame.p,frame end
    end
    if a then
        local left=id=="l"
        local sealed=charge and a.sealed
        if charge and a.cycle then
            if closeAction(t,w,stats) then
                if pump and free.grip and not a.release then w.regrip=id end
            else t.charge=nil;sealed=false end
        end
        -- Keep the grip while the slide is held home, without hiding
        -- the Auto-9's recoil on the first shot after chambering.
        if a.weight>0 then
            if not (pump and sealed and free.grip) then w.reloadHand=id end
            if a.brace and (not sealed or w.regrip==id) then
                -- Let the regular brace plan close the fingers around
                -- the same pad all the way through the pump stroke.
                -- Carry the material point into support on a held return.
                w.contact,w.supported,w.alt.blend=a.brace,true,a.weight
                if sealed then
                    a.brace.age=.085
                    a.brace.start=G.relative(w.palm,free).p
                end
            else
                w[left and "leftPlan" or "rightPlan"]=function(plan)
                    local result=G.support(plan,a,id)
                    -- The rail already eases the hand in and out. A second
                    -- finger ramp would leave the grip open at a fast stop.
                    if result~=plan then result.assist=a.weight end
                    return result
                end
            end
            if a.hand and w.target then w[left and "leftTarget" or "rightTarget"]=w.target(id,a.hand) end
        end
        t.travel=sealed and math.max(t.travel or 0,a.travel) or a.travel
        stats.slide=t.auto and t.travel/G.slideTravel or t.travel
        stats.locked=stats.locked or (not sealed and a.locked)
        if not sealed and (a.locked or charge) then
            stats.reload=a.pump and "pump" or "pulling"
            stats.slideHint,stats.slideFrame=a.slideHint.p,a.slideHint
            stats.pumpReturn=a.pump and a.pump.back or false
        end
        if t.real and a.cue then stats.cue,stats.returnCue=a.cue,a.returnCue end
        if not charge and a.eject then ejected=extract(t,w,stats) end
    end
    if not t.skipVisual then
        local ok=pcall(move,t,stats.noMagazine,t.travel or 0)
        if not ok then t.skipVisual=true;pcall(move,t,false,0) end
    end
    Cartridge.step(t,ctx,w,ejected)
end
local function reserve(t,stats)
    local gs=t.world.GameState
    if not live(gs) or not live(gs.Backpack) then return end
    local typ=t.item.AmmoItem
    if live(typ) then stats.reserve=count(gs.Backpack:GetItemsOfClassAmount(typ)) end
end
local function create(ctx,w,real)
    local s=ctx.s
    local t={w=w,pc=s.pc,pawn=s.pawn,item=w.actor,slot=s.pawn.WeaponComponent,world=s.world,
        side=w.side,other=w.side=="r" and "l" or "r",class=w.class,token=ctx.p.token,
        auto=w.auto9,simple=ctx.p.simpleReload==true,real=real,stats={},button=ctx.p.b==true,
        family=ctx.p.family==true}
    state=t
    t.p=probe(t)
    t.controls={enabled=true,quest=true,managed=true,neutral=true,side=w.side,l=true,r=true,age=0}
    t.aim=Aim.new(t.p,t.controls)
    t.kit={item=t.item,output={side=w.side},rig={pawn=t.localPawn,shown=true},visor={visible=true}}
    t.capacity=count(try(function()return t.item:GetAmmoPerClip()end))
    if t.capacity==0 then t.capacity=nil end
    t.spec=Visual.dimensions(w.class)
    t.seat=Visual.frame(G,t.spec)
    t.roundPlace,t.roundDrop=token,destroy
    local a=w.alt
    t.magazine=t.auto or a and a.detachable
    if t.auto then
        t.loader=Reload.new(G,Motion)
    elseif a and a.volume and a.profile then
        -- Never store gesture state on the support solver. A drop, a transfer
        -- or a switch to preview must have independent cancellation rules.
        t.alt={}
        for k,v in pairs(a) do t.alt[k]=v end
        a=t.alt
        a.dimensions,a.seatFrame,a.capacity=t.spec,t.seat,t.capacity
        Inventory.bindPort(a,G,w.sockets)
        if murphySIG(w) and t.seat then
            t.emptyGuide=G.place(t.seat,{p=vec(0,0,-t.spec.tip),q=zero.q})
        end
        if type(a.slideKey)=="table" and a.slideKey.raw then a.slideKey=a.slideKey.raw end
    end
    if not (t.auto or t.alt) then t.simple=true end
    if not t.simple and t.real then
        t.manual={manual=true}
        Inventory.manual(t.manual,t.p,t.item,true)
    end
    local ok=pcall(visual,t,w)
    if not ok then say("no animation for "..t.class) end
    say(string.format("bind %s %s %s clip=%s capacity=%s",w.class,t.real and "input" or "preview",
        t.simple and "simple" or "manual",tostring(t.item.CurrentAmmoInClip),tostring(t.capacity)))
    return t
end
function F.reset()
    local t=state
    failed=nil
    if t then
        pcall(stop,t,true)
        if t.aim then pcall(t.aim.reset,t.aim) end
        if t.manual then pcall(Inventory.manual,t.manual,t.p,t.item,false) end
        pcall(Cartridge.reset,t)
        if t.drop then pcall(destroy,t.drop) end
        if t.spare then pcall(destroy,t.spare) end
        pcall(move,t,false,0)
        t.w.reloadHand,t.w.shots,t.w.spinLocked,t.w.regrip=nil,0,nil,nil
        t.w.noMagazine=nil
    end
    state,correction=nil,nil
end
-- A short equipment dropout may retain a manual token, never a trigger,
-- a queued shot, a throw, or the end of a rear stroke. Nothing advances
-- until a second tracked sample from the same holding pair arrives.
function F.suspend(ns)
    local t=state
    if not t then return true end
    local a,b=t.alt,t.loader
    local stage=t.stage
    local seated=(b and b.received and b.stage=="seated") or (a and a.credited and a.staged)
    if not t.real or t.simple or not t.ns or ns<t.ns or ns-t.ns>150000000
        or t.shooting or t.windup or t.stats.busy or t.wait>0
        or not (seated or stage=="carrying" or stage=="empty") then
        F.reset()
        return true
    end
    stop(t,true)
    t.aim:reset()
    correction=nil
    t.charge,t.rack,t.glass,t.corpse,t.tracePending,t.inserting,t.feed=nil,nil,nil,nil,nil,nil,nil
    t.neutral,t.railGuard,t.travel=false,true,0
    t.gap,t.anchor=t.ns,nil
    if stage=="pulling" or stage=="pump" then stage="seated" end
    t.stage=stage
    local f=t.stats
    f.shots,f.slide,f.cue,f.returnCue,f.hit,f.pumpReturn=0,0,nil,nil,nil,false
    f.spare,f.drop,f.spent,f.tokenVisible=nil,nil,nil,nil
    f.slideHint,f.slideFrame,f.portHint,f.portFrame=nil,nil,nil,nil
    f.reload,f.locked=stage,true
    t.w.regrip,t.w.shots,t.w.reloadHand,t.w.spinLocked=nil,0,t.other,true
    if b then
        b.history:reset()
        b.spring,b.drag,b.clasp,b.fade,b.cycle,b.slide=nil,nil,nil,nil,0,0
        b.drop,b.spent,b.trail,b.cue=nil,nil,nil,nil
        b.index,b.grip=true,true
    elseif a then
        a.pump,a.prevPalm,a.shift,a.spring,a.drop=nil,nil,nil,nil,nil
        a.latch=true
        if a.pick then
            a.pick.prev,a.pick.drag,a.pick.armed=nil,nil,nil
            a.pick.input,a.pick.grip=true,true
        end
    end
    pcall(Cartridge.reset,t)
    token(t,"spare",nil,nil,false)
    token(t,"drop",nil,nil,false)
    pcall(move,t,f.noMagazine,0)
    say("hold "..stage)
    return true
end
local function restart(t,ctx,w,ammo)
    local p=ctx.p
    local hand=w[t.other]
    if p.ns<=t.ns or p.ns-t.ns>150000000 or t.ammo~=ammo or w.class~=t.class or w.spinning
        or not same(t.world,ctx.s.world) or w.leftBlocked or p.leftLost or hand.tracked==false
        or t.item.bIsReloading or t.slot:IsReloading() then F.reset();return false end
    t.ns,t.button=p.ns,p.b==true
    if t.gap then
        t.gap=nil
        -- Rebase in receiver space. No swept path or elapsed time from
        -- the missing frames may finish a magazine/shell insertion.
        t.anchor=G.relative(w.pose,hand).p
        return false
    end
    if t.stage=="carrying" then
        local v,base=G.relative(w.pose,hand).p,t.anchor
        if (v.x-base.x)^2+(v.y-base.y)^2+(v.z-base.z)^2<.55^2 then return false end
    end
    t.anchor=nil
    say("resume "..t.stage)
    return true
end
local function allowed(ctx,w)
    local s,p=ctx.s,ctx.p
    if not (w and w.held and not w.carry and w.side and w.palm and w.pose and w.l and w.r
        and (p.armInput==true or p.preview==true) and p.pose[1] and p.pose[5]
        and (p.leftLost and w.side=="r" or not p.leftLost and p.pose[4])
        and ctx.dt>=.001 and ctx.dt<=H.maxInterval and live(s.pc) and live(s.pawn)
        and live(w.actor) and same(w.actor,H.current(s.pawn)) and w.actor.bActorIsBeingDestroyed~=true
        and s.pc.bShowMouseCursor~=true and s.pc.bIsPaused~=true and s.pc.bCinematicMode~=true
        and s.pc.bInCinematicMode~=true and s.pawn.bInCinematicMode~=true
        and s.pawn.bInputEnabled~=false and s.pawn.bIsLocalViewTarget~=false) then return false end
    local slot=live(s.pawn.WeaponComponent)
    if not slot or not same(s.pawn.Controller,s.pc) then return false end
    if p.armInput and not p.preview then
        if murphySIG(w) then
            -- L04_RetroSnake reports NoWeapon=true / Equipped=false even
            -- during play. Require the actual visible SIG in both pawn and
            -- component. Track the story lock separately from hand tracking.
            local m=w.mesh
            if not (s.murphy==true and s.pawn.bInputEnabled==true and same(w.pawn,s.pawn)
                and same(s.pawn.Weapon,w.actor) and w.actor.bHidden==false
                and live(m) and same(w.actor.WeaponMesh,m) and m.bVisible==true
                and m.bHiddenInGame==false and m.bIsBeingDestroyed~=true
                and s.pc:IsLocalPlayerController()==true and s.pc:IsLookInputIgnored()==false
                and same(s.pc:GetViewTarget(),s.pawn) and not slot:IsEquipingWeapon()
                and same(slot:GetCurrentWeapon(false),w.actor)) then return false end
            local disabled,equipped=slot:IsNoWeaponModeEnabled(),slot:HasWeaponEquipped()
            return (disabled==true and equipped==false or disabled==false and equipped==true),disabled==true
        end
        -- weapon.step already checks story restrictions while carrying.
        -- Re-check them synchronously for any input, including a manual
        -- insertion that can finish after the off-hand trigger is released.
        local t=state
        if t and t.w==w and t.real and not (p.b or t.shooting or t.windup or t.stats.locked)
            and w.l.index<.19 and w.r.index<.19 and not w.reloadHand then return true end
        return s.pc:IsLocalPlayerController()==true and s.pc:IsLookInputIgnored()==false
            and slot:IsNoWeaponModeEnabled()==false and slot:HasWeaponEquipped()==true
            and same(s.pc:GetViewTarget(),s.pawn)
    end
    return true
end
local function step(ctx,w)
    local valid,storySafe=allowed(ctx,w)
    if not valid then if state then F.reset() end;return end
    local p,s=ctx.p,ctx.s
    local real=p.armInput==true and p.preview~=true
    local t=state
    if not t or w~=t.w or not same(t.item,w.actor) or w.side~=t.side or not same(s.pc,t.pc)
        or t.real~=real or not same(s.pawn,t.pawn) or not same(s.pawn.WeaponComponent,t.slot)
        or p.token~=t.token or (p.simpleReload==true)~=t.simple and (t.auto or t.alt) then
        F.reset()
        t=create(ctx,w,real)
    end
    if t.gap or t.anchor then
        if not restart(t,ctx,w,count(t.item.CurrentAmmoInClip)) then
            if state then return t.stats end
            return
        end
    elseif t.ns and p.ns<=t.ns then return t.stats end
    t.ns=p.ns
    local stats=t.stats
    stats.cue,stats.returnCue=nil,nil
    w.regrip=nil
    local ammo=count(t.item.CurrentAmmoInClip)
    if not ammo then F.reset();return end
    if t.ammo and ammo~=t.ammo then say(t.class.." clip "..t.ammo.." -> "..ammo) end
    stats.ammo,stats.busy,stats.noMagazine=ammo,t.item.bIsReloading==true,false
    stats.shots=t.ammo and t.ammo-ammo or 0
    if stats.shots>4 or stats.shots<0 or stats.busy then stats.shots=0 end
    w.shots=stats.shots
    if ammo~=t.ammo and stats.shots==0 then pcall(reserve,t,stats) end
    t.hud=t.hud or require("hud")
    -- In the courtyard the SIG is visible, but the campaign owns the
    -- safety. Do not send a false shot, trace glass, or queue held input.
    stats.storySafe=storySafe
    stats.hit=not storySafe and t.hud.trace(ctx,w) or nil
    local trigger=w[t.side].index or 0
    if not storySafe then t.safeUntil=nil
    elseif trigger>=.46 then t.safeUntil=p.ns+1100000000 end
    stats.showSafety=t.safeUntil and p.ns<t.safeUntil or false
    local down=p.b==true
    local eject=down and not w.spinning and not t.button and trigger<.19 and not t.shooting
    t.button=down
    t.wait=math.max(0,(t.wait or 0)-ctx.dt)
    if t.wait>0 and t.requestAmmo and (stats.busy or (ammo>t.requestAmmo and not t.slot:IsReloading())) then
        t.wait,t.requestAmmo=0,nil
    end
    if t.simple then
        w.reloadHand,t.travel=nil,0
        stats.slideHint,stats.slideFrame,stats.pumpReturn,stats.slide=nil,nil,false,0
        if eject and not stats.busy and t.wait==0 then request(t) end
        stats.reload=stats.busy and "busy" or t.wait>0 and "pending" or "ready"
        stats.locked=stats.reload~="ready"
    else
        local free=w[t.other]
        if w.contact and w.contact.magazine then
            free={p=free.p,q=free.q,reserved=true,index=0,grip=false}
        end
        if t.railGuard and not free.grip and (free.index or 0)<.19 then t.railGuard=nil end
        if t.other=="l" and (p.leftLost or w.leftBlocked) and free.tracked~=false then
            free={p=free.p,q=free.q,tracked=false,reserved=true,index=0,grip=false}
        end
        local head,y=ctx.eyes[1],math.rad(ctx.bodyYaw or ctx.pose.yaw)
        local d=t.other=="l" and -21 or 21
        local shoulder=vec(head.x-15*math.cos(y)-d*math.sin(y),
            head.y-15*math.sin(y)+d*math.cos(y),head.z-10)
        free.intent=free.pickup
        if t.auto then auto(t,ctx,w,stats,eject,shoulder,free)
        else other(t,ctx,w,stats,eject,shoulder,free) end
    end
    if not owned(t) then F.reset();return end
    freeStroke(t,ctx,w,stats,eject)
    -- Zero rounds is still a physical support. Only a removed magazine
    -- disables its contact in the next weapon step.
    w.noMagazine=stats.noMagazine
    if stats.reload~=t.stage then say("stage "..stats.reload);t.stage=stats.reload end
    t.ammo=stats.ammo
    w.spinLocked=stats.locked or stats.busy or t.wait>0
    if storySafe then
        t.corpse,t.glass=nil,nil
        fire(t,ctx,w,stats,trigger,true)
        return stats
    end
    if ctx.impactFire and t.real and not w.spinLocked and not w.spinning
        and (t.shooting or t.neutral and trigger>=.46 or t.corpse) then
        local ok=pcall(ctx.impactFire,t,ctx,w,stats,trigger)
        if not ok then t.corpse=nil end
    else t.corpse=nil end
    -- Sample only the actual muzzle ray, before StartShooting can affect
    -- the panel. freeStroke already excluded manual round extraction.
    if t.real and FindAllOf and (t.shooting or t.neutral and trigger>=.46
        or t.glass and (t.glass.previous or t.glass.pending)) then
        if t.glassModule==nil then
            local ok,module=pcall(require,"glass_vr")
            t.glassModule=ok and module or false
            if not ok then say("glass unavailable "..tostring(module)) end
        end
        if t.glassModule then t.glassModule.step(t,w,stats,trigger) end
    end
    fire(t,ctx,w,stats,trigger,w.spinning or w.spinLocked or stats.ammo<=0)
    return stats
end
function F.step(ctx,w)
    if failed then return end
    local ok,result=pcall(step,ctx,w)
    if ok then return result end
    F.reset()
    failed=true
    say("suspended "..tostring(result))
end
return F
