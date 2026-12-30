-- Single local inventory slot. Only the capture-only visual is moved here.
-- The original model is masked in the stereo captures, never globally hidden.
local G,S,Motion,Prop,Sweep=require("grasp"),require("support"),require("motion"),require("prop"),require("sweep")
local H=require("holster_vr")
local Surface,Fingers=require("surface_grip"),require("grip_fingers")
local M={}
local current,pending,lastNotice,retry
local function notice(line)
    if line~=lastNotice then print("[RCVR2] WEAPON "..line.."\n");lastNotice=line end
end
local function valid(o) return o~=nil and o:IsValid()==true end
local function same(a,b)
    return a==b or (valid(a) and valid(b) and a:GetAddress()==b:GetAddress())
end
local function engine(name)
    local o=StaticFindObject("/Script/Engine."..name)
    if valid(o) then return o end
end
local function identity()
    return {Translation={X=0,Y=0,Z=0},Rotation={X=0,Y=0,Z=0,W=1},Scale3D={X=1,Y=1,Z=1}}
end
local function vec(x,y,z) return {x=x,y=y,z=z} end
local function xyz(p) return {X=p.x,Y=p.y,Z=p.z} end
local function d2(a,b) return (a.x-b.x)^2+(a.y-b.y)^2+(a.z-b.z)^2 end
local zero,id=vec(0,0,0),{x=0,y=0,z=0,w=1}
local function inv(q) return {x=-q.x,y=-q.y,z=-q.z,w=q.w} end
local function unit(q)
    local n=math.sqrt(q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w)
    assert(n>.97 and n<1.03,"invalid rotation")
    return {x=q.x/n,y=q.y/n,z=q.z/n,w=q.w/n}
end
-- Convert a world quaternion using the same UE axis signs as rig.director.
local function rotation(q)
    local f=G.axes(q)
    local u=f.up
    local yaw=math.atan(f.y,f.x)
    local pitch=math.atan(f.z,math.sqrt(f.x*f.x+f.y*f.y))
    local c,s=math.cos(yaw),math.sin(yaw)
    local roll=math.atan(u.y*c-u.x*s,u.z*math.cos(pitch)-(u.x*c+u.y*s)*math.sin(pitch))
    local degrees=math.deg(pitch)
    return {Pitch=degrees,pitch=degrees,Yaw=math.deg(yaw),Roll=math.deg(roll)}
end
-- Bind pose gives the offset from UE's wrist bone to our calibrated palm.
-- The four centimetre offset agrees with ArmTarget in native/core/arms.hpp.
local function offsets(d,arm)
    local qi=d and d.palmInverse
    if not qi then
        local h,f=arm.hand.p,arm.finger
        local dir=vec(f.x-h.x,f.y-h.y,f.z-h.z)
        dir.up=arm.edge
        qi=inv(G.hand({axes=dir,palm_world=h},false).q)
    end
    local reverse={p=vec(-4,0,0),q=G.place({p=zero,q=qi},arm.hand).q}
    return G.relative(reverse,{p=zero,q=id}),reverse
end
local function dispose(w)
    if not w then return end
    w.held,w.supported=false,false
    pcall(function() if valid(w.visual) then w.visual:SetVisibility(false,false) end end)
    pcall(function() if valid(w.owner) then w.owner:K2_DestroyActor() end end)
end
local function release()
    local w=current
    current=nil
    dispose(w)
end
function M.reset()
    H.reset()
    release()
    pending,lastNotice,retry=nil,nil,nil
end
local function clearVelocity(sim)
    sim.l.history:reset()
    sim.r.history:reset()
    sim.actual:reset()
end
function M.suspend()
    H.suspend()
    local w=current
    if not w or w.resume then return end
    local sim=w.sim
    clearVelocity(sim)
    sim.l.now,sim.r.now,sim.l.fresh,sim.r.fresh=nil,nil,0,0
    w.rotation,w.drawSpin,w.resume,w.outgoing=nil,nil,true,nil
end
local function source(pawn)
    local item=H.current(pawn)
    if not valid(item) or item.bActorIsBeingDestroyed==true or item.bHidden==true then return end
    local mesh=item.WeaponMesh
    if not valid(mesh) or mesh.bHiddenInGame==true or mesh.bVisible==false or mesh.bIsBeingDestroyed==true then return end
    local asset=mesh.SkinnedAsset
    if not valid(asset) then asset=mesh.SkeletalMesh end
    if not valid(asset) and mesh.GetSkeletalMeshAsset then asset=mesh:GetSkeletalMeshAsset() end
    if valid(asset) then return item,mesh,asset end
end
local function allowed(s,item)
    if H.officer(s,item) then return true end
    local wc=s.pawn.WeaponComponent
    if valid(wc) then
        if wc.IsNoWeaponModeEnabled and wc:IsNoWeaponModeEnabled()==true then return false end
        if wc.HasWeaponEquipped and wc:HasWeaponEquipped()==false then return false end
    end
    return true
end
local function socketPose(mesh,key)
    if not key or not mesh:DoesSocketExist(key) then return end
    local t=mesh:GetSocketTransform(key,2)
    local v,r=t.Translation,t.Rotation
    local p=vec(v.X,v.Y,v.Z)
    if not (d2(p,zero)<175^2) then return end
    return {p=p,q=unit({x=r.X,y=r.Y,z=r.Z,w=r.W})}
end
local function muzzle(w)
    local item,mesh=w.actor,w.mesh
    local key=item.MuzzleAttachPoint
    if item.bUseMuzzleAttachPointFromWeaponComponent==true then
        local wc=w.pawn.WeaponComponent
        local other=valid(wc) and wc.MuzzleAttachPoint
        if other and mesh:DoesSocketExist(other) then key=other end
    end
    w.key=key
    return socketPose(mesh,key)
end
-- Component-space cm, checked on the actual LOD0 rings in both games.
-- Left column is a guard for stock socket positions. Some sockets are
-- aim references inside the receiver (Barrett) or past the gun (Sterling).
-- Keep the stock orientation and all original grip landmarks. Only the
-- emitted ray and effects move to the centre of the physical opening.
local mouths={}
local function mouth(names,mx,my,mz,x,y,z)
    local row={stock=vec(mx,my,mz),tip=vec(x,y,z)}
    for name in names:gmatch("%S+") do mouths["wp_"..name:lower().."_c"]=row end
end
mouth("AKM",                    .08, 76.13, 7.48,   0, 71.16, 4.66) -- slanted brake at bore height
mouth("ATGM",                     0, 50.91,14.93, .06, 50.42,14.17)
mouth("BarrettM82_Sniper BarrettM82_explosive",
                                .05, 23.18, 9.33, .34,126.08,10.08)
mouth("BerettaAuto9",          1.22, 32.12, 7.41, .01, 31.55, 7.03)
mouth("BrowningM60",              0,113.03,12.15, .09,112.86,11.06)
mouth("Cryo",                     0,109.75,-2.00,-.06,103.58,-2.00) -- recessed nozzle
mouth("DesertEagle",              0, 25.87, 8.70,-.08, 25.37, 8.58)
mouth("FnMinimi",               .05, 73.53,12.93,   0, 73.04,12.77)
mouth("GrenadeLauncher GrenadeLauncherM79",
                                  0,-10.00,60.00,   0,-10.50,55.10)
mouth("Hecklerkoch",            .05, 82.86, 9.33,   0, 82.57, 9.47)
mouth("HK21",                   .10, 77.50, 9.47,   0, 77.33, 9.49)
mouth("HKG11",                 -.29, 40.21, 8.86,   0, 39.40, 9.34)
mouth("IntraTec",              -.07, 31.69, 7.89,   0, 31.59, 7.75)
mouth("Minigun",                  0,135.66,-6.76,   0,135.07,-6.85) -- upper active tube
mouth("MM1GL",                 -.35, 65.70, 7.93,   0, 69.37, 7.82)
mouth("Mossberg",                 0, 64.41, 8.70,   0, 63.68, 9.35)
mouth("MossbergBullpup",        .64, 77.64,13.92,   0, 77.58,13.96)
mouth("Pistol",                 .05,-15.12,36.85,-.05,-14.84,36.48)
mouth("RocketLauncher",           0, 49.90,14.19,   0, 49.83,14.17)
mouth("ShotgunRemington",      2.61, -9.69,83.43,2.57, -9.64,82.21)
mouth("SigSauer SigSauer_SQUlysses",
                               -.07, 17.89, 7.77,   0, 17.62, 7.71)
mouth("SmgUzi",                -.02, 32.42, 7.31,   0, 34.65, 6.96)
mouth("SniperRifle",            .18,-17.07,106.63,.17,-17.15,107.02)
mouth("Spas12",                 .17, 88.05, 9.33,   0, 88.02, 9.96)
mouth("SterlingMk6",              0, 63.87, 6.99,   0, 43.47, 8.43)
mouth("SteyrAUG",             -1.53, 54.82, 8.17,-1.35,54.61, 7.92)
function M.bore(class,socket)
    local row=mouths[class:lower()]
    if not row or d2(socket.p,row.stock)>.35^2 then return socket end
    return {p=row.tip,q=socket.q}
end
-- Adapt UE4SS FNames for the 0.0.49 landmark reader. Cached only on equip.
local function keyView(k)
    return {raw=k,to_string=function()return k:ToString()end}
end
local function raw(k) return type(k)=="table" and k.raw or k end
local function socketView(mesh)
    return {
        GetNumBones=function()return mesh:GetNumBones()end,
        GetBoneName=function(_,i)return keyView(mesh:GetBoneName(i))end,
        GetSocketTransform=function(_,k,space)return mesh:GetSocketTransform(raw(k),space)end,
        DoesSocketExist=function(_,k)return mesh:DoesSocketExist(raw(k))end
    }
end
local probe={field=function(obj,key)
    local v=obj[key]
    if v and (key=="VRGripSocketName" or key=="VRSocketName") then return keyView(v) end
    return v
end}
local kinds={pistol="pistol",compact="smg",pump="shotgun",automatic="shotgun",bullpup="shotgun",
    heavy="heavy",launcher="launcher",tube="launcher",rotary="heavy",power="heavy"}
-- Use the same component frame, dimensions and hand pocket as insertion.
-- Cache both primary hands. The mesh rotates with the weapon, not the wrist.
-- L04 service pistol, measured in weapon_root space. Fit the ALS palm
-- axes to the stock supporting knuckles with hand_l fixed, then reflect
-- the frame for a left-handed shooter. The ALS palm is 4 cm past hand_l.
local function officerBrace(a,m,primary)
    local side=primary=="r" and "l" or "r"
    local sign=side=="l" and 1 or -1
    local wrist=G.hand({palm_world=vec(3.347*sign,-7.442,-4.133),
        axes={x=.023*sign,y=.994,z=.111,up=vec(.276*sign,-.113,.954)}})
    local palm=G.place(wrist,{p=vec(4,0,0),q=id})
    local model=S.world(a,G,{p=zero,q=id},primary)
    local pose=G.place(model,palm)
    -- On smaller hands the floor plate can be behind the armoured
    -- grip's x>1 cm guard. Measure it directly from the seated magazine.
    local plate=G.place(m[primary],{p=vec(0,0,-m.spec.tip),q=id})
    local pad=G.relative(pose,plate).p
    if primary=="r" then a.cup.p=plate.p end
    a.pads[side],a.cup[side]=pad,pose.q
    return {p=plate.p,q=pose.q,pad=pad}
end
local function magazineSeat(w,a)
    if not a.detachable then return end
    local V=require("reload_visual")
    local spec=V.dimensions(w.class)
    if not spec then return end
    local seat=V.frame(G,spec)
    if a.pistol then S.floorplate(a,G,seat,spec) end
    if not seat then
        -- Integral belt boxes have no separate magazine bone.
        seat=G.relative(a.fit,{p=a.magPoint or vec(a.port,a.volume.centre,-4),q=id})
    end
    local m={spec=spec,radius=math.max(3,math.min(5.2,.27*spec.width+.28*spec.depth))}
    for _,side in ipairs({"l","r"}) do
        m[side]=G.place(S.world(a,G,{p=zero,q=id},side),seat)
    end
    if w.murphy and w.class=="WP_SigSauer_C" and a.cup then
        m.brace={r=officerBrace(a,m,"r"),l=officerBrace(a,m,"l")}
    end
    w.magazine=m
end
local function probeMagazine(w,frame,side,hand,primary)
    local m,a=w.magazine,w.alt
    local spec,feed=m.spec,m[primary or "r"]
    local palm=G.relative(frame,hand)
    if m.brace and not w.carry and w.sim.mode~="free" then
        local p=palm.p
        local front=p.x>=10 and p.x<21 and p.z>=-7 and p.z<13
        local low=p.x>=-7 and p.x<15 and p.z< -3 and p.z> -22
        -- With two Quest grips side by side the supporting wrist often
        -- trails the firing wrist slightly. Keep the high rear approach
        -- free for the slide, and the centreline free for a direct pass.
        local wrap=p.x>=-3 and p.x<10 and p.z>=-3 and p.z<3 and p.y*(side=="l" and -1 or 1)>2.5
        -- Keep same-height passes and slide pulls at the rear independent.
        if not (front or low or wrap) or math.abs(p.y-feed.p.y)>13 or w.alt.staged
            or w.reloadHand or (hand.index or 0)>.45 then return end
        local c=m.brace[primary]
        return {side=side,face="cup",magazine=true,brace=true,pad=c.pad,radius=3,
            center=c.p,q=c.q,start=p,age=0}
    end
    if a.cup then
        if palm.p.z>=-4 then return end
        local delta=G.relative(a.fit,{p=a.cup.p,q=a.cup[side]})
        local pt=G.place(S.world(a,G,{p=zero,q=id},primary),delta)
        if d2(pt.p,palm.p)>9^2 then return end
        return {side=side,face="cup",magazine=true,pad=a.pads[side],radius=3,
            center=pt.p,q=pt.q,start=palm.p,age=0}
    end
    local p=G.relative(feed,palm).p
    -- Only grab the exposed part. Leave the receiver, trigger and slide
    -- to their own gestures, including a pass through the firing grip.
    if p.z>1 or p.z< -spec.tip-6 or math.abs(p.x)>spec.width*.5+5
        or math.abs(p.y)>spec.depth*.5+6 then return end
    if d2(palm.p,zero)<8^2 then return end
    local z=math.max(-spec.tip+math.min(3,spec.tip*.3),math.min(-.5,p.z))
    local point=G.place(feed,{p=vec(0,0,z),q=id})
    local pocket=G.reloadPocket(side,spec.token,w.class,spec)
    return {side=side,face="vertical",magazine=true,magPose=pocket.gesture,
        pad=pocket.p,radius=m.radius,center=point.p,q=point.q,start=palm.p,age=0}
end
local function fit(w,ctx)
    -- Read the hinge, feed and muzzle from the *same* component pose.
    -- The stock SIG in particular can still be in its draw montage here.
    local socket=w.barrel
    local rest=socket~=w.socket and w.visual.GetBoneName
    local alt={socket=socket,key=w.key,asset=w.asset}
    w.alt,w.sockets=alt,socketView(rest and w.visual or w.mesh)
    local rig=ctx.digits or {l={},r={}}
    local base=G.equippedFit(rig)
    if w.auto9 then
        base=Fingers.sidearm(alt,w.class,rig,base)
        alt.fit=base
        alt.class,alt.pistol,alt.detachable=w.class,true,true
        alt.profile={group="pistol",token="spare",radius=3.4,damping=130}
        alt.hull={}
        local tip=G.place(base,socket).p
        local length=math.max(18,math.min(48,tip.x))
        for i=0,4 do alt.hull[i+1]={x=i*length/4,y=tip.y,z=tip.z,r=3.6,name="body"} end
        alt.hull[6]={x=5,y=base.p.y,z=-2,r=4,name="handle"}
        alt.port,alt.span,alt.forward=3,length,12
        alt.volume={centre=base.p.y}
    else
        alt.fit=S.fit(G,base,socket,"FPP")
        Fingers.bind(S,alt,probe,w.actor,w.sockets,w.class,rig)
        alt.magKey,alt.slideKey=raw(alt.magKey),raw(alt.slideKey)
    end
    magazineSeat(w,alt)
    if alt.pistol and not alt.cup then S.floorplate(alt,G) end
    w.kind=kinds[alt.profile.group] or "rifle"
    w.forward,w.inverse={},{}
    w.forward.l,w.inverse.l=offsets(rig.l,ctx.body.bind.left)
    w.forward.r,w.inverse.r=offsets(rig.r,ctx.body.bind.right)
    w.target=function(side,palm) return G.place(palm,w.inverse[side]) end
end
local function spawn(w,ctx)
    local owner=ctx.s.world:SpawnActor(assert(engine("Actor")),{X=ctx.s.x,Y=ctx.s.y,Z=ctx.s.z},{Pitch=0,pitch=0,Yaw=0,Roll=0})
    assert(valid(owner) and not same(owner,w.pawn) and not same(owner,w.actor),"spawn")
    w.owner=owner
    owner:SetActorEnableCollision(false)
    local obj=owner:AddComponentByClass(assert(engine("PoseableMeshComponent")),false,identity(),false)
    assert(valid(obj) and not same(obj,w.mesh),"component")
    w.visual=obj
    obj:SetVisibility(false,false)
    obj:SetMobility(2)
    obj:SetCollisionEnabled(0)
    obj:SetGenerateOverlapEvents(false)
    obj:SetSimulatePhysics(false)
    obj:SetCastShadow(false)
    if ctx.body.fill then pcall(function() obj:SetLightingChannels(true,false,true) end) end
    local captureOnly=not ctx.body.family
    if engine("PrimitiveComponent:SetVisibleInSceneCaptureOnly") then
        obj:SetVisibleInSceneCaptureOnly(captureOnly)
    else
        assert(obj.bVisibleInSceneCaptureOnly~=nil,"capture flag")
        obj.bVisibleInSceneCaptureOnly=captureOnly
        assert(obj.bVisibleInSceneCaptureOnly==captureOnly,"capture flag")
    end
    if engine("SkinnedMeshComponent:SetSkinnedAssetAndUpdate") then obj:SetSkinnedAssetAndUpdate(w.asset,true)
    else obj:SetSkeletalMesh(w.asset,true) end
    assert(obj:GetNumBones()>0,"empty copy")
    if w.montage then return end
    -- Reject an uninitialised component transform before binding the copy.
    local ok,socket=pcall(socketPose,obj,w.key)
    w.barrel=w.socket
    if ok and socket and d2(socket.p,w.socket.p)<10^2 then
        local a,b=socket.q,w.socket.q
        if math.abs(a.x*b.x+a.y*b.y+a.z*b.z+a.w*b.w)>.99 then w.barrel=socket end
    end
end
-- Sweep's narrow phase, overlap rejection and sliding are shared with 0.0.49.
-- UE4SS accepts an output table instead of UEVR's owned FHitResult storage.
local function collision(w)
    local lib=engine("Default__KismetSystemLibrary")
    if not (lib and engine("KismetSystemLibrary:SphereTraceSingle")) then return end
    local scene=setmetatable({
        live=valid,owner=w.owner,pawn=w.pawn,ignore={w.pawn,w.owner,w.actor},
        a={},b={},hit={},color={R=0,G=0,B=0,A=0},sys=lib,
        queries=0,casts=0,hits=0,box=false
    },Sweep)
    if engine("KismetSystemLibrary:BoxTraceSingle") then scene.box={half={},rot={},pitchAlias=true} end
    scene:shape(w.alt.hull,true)
    w.scene=scene
    -- Only on a new contact. Testing the whole hull here would reject a
    -- hand reaching the stock when the muzzle touches an unrelated wall.
    w.clear=function(a,b)
        if d2(a,b)<1 then return true end
        local c=scene.color
        local ok,hit=pcall(function()
            return lib:SphereTraceSingle(w.pawn,xyz(a),xyz(b),.65,0,false,scene.ignore,0,{},true,c,c,0)
        end)
        return ok and hit==false
    end
    w.cast=function(a,b,hint)
        if w.cast then
            local ok,hit=pcall(Sweep.cast,scene,a,b,hint)
            if ok then return hit end
            -- Missing trace fields on another build must not deactivate the rig.
            w.cast=nil
            notice("collision disabled "..tostring(hit))
        end
    end
end
-- A grip already spent on a fist or NPC cannot become a weapon catch
-- just because the trigger opened or the target moved out of reach.
local function occupied(ctx,side)
    return ctx.blockDraw==side or ctx.blockDraw==true
end
local function claimed(ctx,side,grip,index,prior)
    return grip>=.34 and (prior or occupied(ctx,side) or index>=.62)
end
local function returning(ctx,hip)
    local q,p,s=ctx.resumeGrip,ctx.p,ctx.s
    if not q or q.done then return end
    -- A deliberate new slot gesture wins even during a slow equip.
    if current or p.preview or not p.armInput or not q.world or not q.pawn
        or q.token~=p.token or q.world~=s.worldId or q.pawn~=s.pawnId
        or (q.untilNs and p.ns>q.untilNs)
        or (q.side~=false and (q.side~="l" and q.side~="r" or not q.class))
        or (hip and (hip.request or hip.draw or hip.recover or hip.pressed)) then
        q.done=true
        return
    end
    return q
end
local function receive(w,ctx)
    local p=ctx.p
    local tracked=ctx.tracked
    local root=tracked and tracked.root
    if not root then
        local t=math.rad(ctx.pose.yaw)*.5
        root={p=ctx.pose.origin,q={x=0,y=0,z=math.sin(t),w=math.cos(t)}}
    end
    -- IK joints are chest-local, but aim history must be player-local.
    -- The chest follows HMD tilt and leans away when looking down; using
    -- that moving frame here would drag a stationary gun along with it.
    local s=ctx.s
    if s.yaw then
        local anchor=w.trackingRoot
        if not anchor then
            anchor={p={},q={x=0,y=0}}
            w.trackingRoot=anchor
        end
        local half=math.rad(s.yaw)*.5
        anchor.p.x,anchor.p.y,anchor.p.z=s.x,s.y,s.z
        anchor.q.z,anchor.q.w=math.sin(half),math.cos(half)
        w.root=anchor
    else w.root=root end
    local function hand(side,j,grip,index)
        local wrist=tracked and tracked[side] or G.place(root,j.hand)
        local pose=G.place(wrist,w.forward[side])
        pose.q=unit(pose.q)
        local previous=w[side]
        pose.grip=grip>=(previous and previous.grip and .34 or .56)
        pose.index,pose.gesture=index,w.reloadHand==side
        if w.sim.mode=="free" and not (ctx.hip and (ctx.hip.dock or ctx.hip.recover)) then
            pose.claimed=claimed(ctx,side,grip,index,previous and previous.claimed)
            if pose.claimed then pose.grip=false end
        elseif occupied(ctx,side) and w.sim.side~=side and not pose.gesture then
            pose.busy=true
        end
        return pose
    end
    if p.leftLost then
        w.leftBlocked=true
    elseif w.leftBlocked and p.leftGrip<.22 and p.leftTrigger<.15 then
        w.leftBlocked=nil
    end
    w.l=hand("l",ctx.pose.left,p.leftGrip,p.leftTrigger)
    if w.leftBlocked then
        -- The rig's resting wrist is a display pose only. Do not feed it
        -- to support, hand-off, catch, magazine or slide gestures.
        w.l.grip,w.l.index,w.l.tracked=false,0,false
        w.l.reserved,w.l.sceneBlocked=true,true
        w.sim.l.now,w.sim.l.fresh=nil,0
        w.sim.l.history:reset()
    end
    w.r=hand("r",ctx.pose.right,p.rightGrip,p.rightTrigger)
    if w.sceneTrigger then
        local side=w.sceneTrigger
        if w[side].index<.14 then w.sceneTrigger=nil else w[side].index=0 end
    end
    if w.resume then
        -- No sweeps, catches or hand-off edges across untracked space.
        w.sim.l.down,w.sim.r.down=w.l.grip,w.r.grip
        local row=w.alt.support
        if row then row.l,row.r=w.l.grip,w.r.grip end
    end
    -- Use the raw controller for intentional pickup when IK stops short.
    if ctx.eyes then
        local l,r=ctx.eyes[4],ctx.eyes[5]
        if l and not w.leftBlocked then w.l.pickup=vec(l.x,l.y,l.z) end
        if r then w.r.pickup=vec(r.x,r.y,r.z) end
    end
end
local function fingerPlan(w,side)
    return function(plan)
        local d=w.digits and w.digits[side]
        if not d then return plan end
        local c=w.contact and side==w.contact.side and w.contact or w.carry and w.carry.second
        if c and side==c.side and (w.carry or w.supported) then
            local brace=G.fore(G.plan(d,.78,{index=.72,thumb=true},w.dt,true),w.alt)
            if w.carry and c==w.carry.second then local u=c.age/.085;brace.assist=u*u*(3-2*u) end
            if c.brace and d.digits and d.digits[1] and d.digits[1][1] and d.digits[1][1].murphyBrace then
                brace.gesture="murphyBrace"
                return brace
            end
            return Fingers.fit(brace,d,side,w.alt,c)
        end
        local out=w.outgoing
        if out and out.side==side and out.gesture and type(plan)=="table" then
            -- Preserve the analogue curls computed for this new open hand.
            -- As with Grasp.support, never edit a cached collision plan.
            local result={}
            for key,v in pairs(plan) do result[key]=v end
            result.gesture,result.assist=out.gesture,out.assist*out.weight
            return result
        end
        if side==w.side then
            if w.spinning then
                local twist=G.plan(d,.36,{index=.85,thumb=false},w.dt,true)
                twist.gesture,twist.assist="twirl",1
                return twist
            end
            local hold=G.plan(d,1,{index=Fingers.index(d,side,w.alt,w[side].index)},w.dt,true)
            local pass=w.alt.receiving and w.alt.support.pass
            if pass and pass.wrapFrom and type(hold)=="table" then
                hold.gesture,hold.assist="murphyBrace",pass.wrapWeight*(1-w.alt.receiving)
            end
            return hold
        end
        return plan
    end
end
local function target(w,side,pose)
    local goal=w.target(side,pose)
    if side=="r" then w.rightTarget=goal else w.leftTarget=goal end
end
local function closePose(a,b,p,r,eps)
    return a and b and math.abs(p.X-a.X)<eps and math.abs(p.Y-a.Y)<eps and math.abs(p.Z-a.Z)<eps
        and math.abs((r.Pitch-(b.Pitch or b.pitch)+180)%360-180)<eps
        and math.abs((r.Roll-(b.Roll or b.roll)+180)%360-180)<eps
        and math.abs((r.Yaw-(b.Yaw or b.yaw)+180)%360-180)<eps
end
local function draw(w)
    local pose=w.pose
    assert(d2(pose.p,zero)<1e18,"invalid position")
    pose.q=unit(pose.q)
    local p,r=xyz(pose.p),rotation(pose.q)
    if not closePose(w.lastPos,w.lastRot,p,r,.001) then
        -- UE may return false when nothing moved. Only accept that result
        -- when the actor is actually where the hand asked it to be.
        if not w.owner:K2_SetActorLocationAndRotation(p,r,false,{},true) then
            assert(closePose(w.owner:K2_GetActorLocation(),w.owner:K2_GetActorRotation(),p,r,.02),"move")
        end
        w.lastPos,w.lastRot=p,r
    end
    if not w.shown then
        w.visual:SetHiddenInGame(false,false)
        w.visual:SetVisibility(true,false)
        w.shown=true
    end
end
-- Capture a hand-local fit, never a world-space pose from before the cut.
-- Reuse the normal weapon geometry for either hand, without recoil or spin.
function M.sceneFit(side)
    local w=current
    if not w or not w.held or w.docked or w.side~=side or not w.forward[side] then return end
    return S.world(w.alt,G,w.forward[side],side)
end
function M.endMontage(t)
    dispose(t.model)
    t.model=nil
end
-- Only used if the original weapon has separated from a visible animated
-- wrist and its first-person component has already been masked. The copy
-- has no collision, callbacks, ammo or input. It lives with the scene mask.
function M.montage(t,s,body,key,grip)
    if not body:DoesSocketExist(key) then return end
    local hand=body:GetSocketTransform(key,0)
    local p,q=hand.Translation,hand.Rotation
    local wrist={p=vec(p.X,p.Y,p.Z),q=unit({x=q.X,y=q.Y,z=q.Z,w=q.W})}
    if not (d2(wrist.p,s)<165^2) then return end
    local w=t.model
    if not w then
        local item,mesh,asset=source(s.pawn)
        if not item or not same(mesh,t.source) or item:GetClass():GetFName():ToString()~=grip.class then return end
        w={pawn=s.pawn,actor=item,asset=asset,mesh=mesh,montage=true}
        t.model=w
        spawn(w,{s=s,body={family=t.family}})
    elseif not valid(w.owner) or not valid(w.visual) or not valid(w.actor)
        or w.actor.bHidden==true or w.mesh.bHiddenInGame==true or w.mesh.bVisible==false then return end
    w.pose=G.place(wrist,grip.fit)
    draw(w)
    return true
end
local function show(w,ctx)
    draw(w)
    assert(ctx.hide(w.mesh)~=false,"mask")
    local front=G.place(w.pose,w.barrel)
    w.dir,w.muzzle,w.emitter=G.axes(front.q),front.p,front
    local mode=w.docked and "docked" or w.held and (w.carry and "carry " or w.supported and "two " or "held ")..w.side or "free"
    if w.supported and w.contact and w.contact.magazine then mode="two magazine "..w.side end
    if mode~=w.mode then
        w.mode=mode
        local a=front.p
        notice(string.format("%s %s grip=%s trace=%s muzzle=%.1f,%.1f,%.1f dir=%.2f,%.2f,%.2f tipShift=%.2fcm",
            w.class,mode,w.alt.gripKey or "palm",tostring(w.cast~=nil),a.x,a.y,a.z,w.dir.x,w.dir.y,w.dir.z,
            math.sqrt(d2(w.barrel.p,w.alt.socket.p))))
    end
    return w
end
-- Apply a short translational response to a tap by an open hand.
-- Move the hand, muzzle, sight and collision hull together.
local function deflect(w,pose,side,dt)
    local t=w.tap
    local grip=w[side]
    if t.side~=side or w.blocked or w.reloadHand or w.resume or w.fromSlot or
        w.alt.receiving or (grip.index or 0)>.12 or w.rotation or w.drawSpin then
        w.tap=nil
        return pose
    end
    local p=pose.p
    local shifted={p=vec(p.x+t.x,p.y+t.y,p.z+t.z),q=pose.q}
    local k=math.exp(-28*dt)
    t.x,t.y,t.z=t.x*k,t.y*k,t.z*k
    if t.x*t.x+t.y*t.y+t.z*t.z<.0004 then w.tap=nil end
    return shifted
end
-- The clip delta belongs to the previous tick. Apply a critically damped
-- impulse in palm space before sweeping, never to the camera or the raw
-- controllers. The sight, mesh and firing ray then share one rotation.
local function recoil(w,pose,side,assist,dt,shots)
    if w.kickSide~=side then w.kickSide,w.kick,w.speed=side,0,0 end
    local x,v=w.kick,w.speed
    if shots>0 and shots<=4 then
        local gain=w.kind=="shotgun" and 1.65 or w.kind=="pistol" and 1 or .78
        v=v+math.min(2,shots)*gain*(assist and .52 or 1)*40*math.exp(1)
    elseif x==0 and v==0 then return pose end
    local b=v+40*x
    local decay=math.exp(-40*dt)
    x,v=(x+dt*b)*decay,(v-40*dt*b)*decay
    if x>2.25 then x,v=2.25,math.min(0,v) end
    if x<.001 and math.abs(v)<.05 then w.kick,w.speed=0,0;return pose end
    w.kick,w.speed=x,v
    local tilt=math.rad(x)*.5
    return G.place(pose,{p=vec(-.72*x,0,.08*x),q={x=0,y=-math.sin(tilt),z=0,w=math.cos(tilt)}})
end
-- The stock 0.0.49 Prop curve supplies eased rotations and its queue.
-- Feed only the animated palm goal to the portable collision solver.
-- Its release history still samples the real wrist, not the flourish.
local function twirl(w,ctx,pose,side,assist,drop)
    local p=ctx.p
    if not (p.armInput and not p.preview and w.auto9 and side=="r" and w.r.grip)
        or drop or assist or w.alt.receiving or w.reloadHand or w.spinLocked or w.blocked
        or p.b or p.a or p.questWheel or w.l.grip or w.l.index>.35 then
        w.rotation,w.drawSpin=nil,nil
        return pose
    end
    if w.fromSlot or w.relax then return pose end
    local dir=w.drawSpin and -1 or not w.resume and p.turn
    w.drawSpin=nil
    if not w.rotation then
        if not dir then return pose end
        local curve=Prop.new(Motion)
        curve.pose,curve.mode,curve.side=pose,"held","r"
        w.rotation=curve
        if not w.pivot then
            local arm=w.digits and w.digits.r
            local ok,pivot=pcall(G.indexPivot,arm or {},"r")
            w.pivot=ok and pivot or G.indexPivot({},"r")
        end
        notice("Auto-9 spin "..dir)
    end
    local hand={p=pose.p,q=pose.q,grip=true}
    local out=w.rotation:step(w.dt,{home=pose,r=hand,l=w.l,turn=dir,
        pivot=w.pivot,floor=ctx.pose.origin.z,passBlocked=true})
    if out.mode~="spin" then w.rotation=nil;return pose end
    w.spinning=true
    return out.pose
end
local function advance(w,ctx,hip)
    local dt=math.min(ctx.dt,H.maxStep)
    local alt,sim=w.alt,w.sim
    local prior=w.supported and not w.carry and not w.resume and w.contact
    local raw=prior and w[prior.side]
    local shots=w.shots or 0
    w.shots=0
    w.leftPlan,w.rightPlan,w.leftTarget,w.rightTarget=nil,nil,nil,nil
    w.supported,w.held,w.side=false,false,nil
    w.spinning,w.steady=false,false
    if ctx.dt>dt then
        -- Consume the newest wrist pose, retaining grip, wall and flight
        -- state. A capped interval would overestimate throw velocity.
        clearVelocity(sim)
    end
    w.dt=dt
    receive(w,ctx)
    w.docked=H.park(hip,w)
    if w.docked then
        w.outgoing=nil
        w.aim,w.tap=nil,nil
        w.resume=nil
        w.rotation,w.drawSpin=nil,nil
        w.kickSide,w.fromSlot,w.shots,w.relax=nil,nil,0,nil
        if hip.hip.amount>.08 then
            w.pose=hip.slot
            return show(w,ctx)
        end
        if w.shown then w.visual:SetVisibility(false,false);w.shown=false;w.mode=nil end
        ctx.hide(w.mesh)
        return
    end
    local l,r=w.l,w.r
    w.probeMagazine=w.magazine and not (w.noMagazine or ctx.p.b) and probeMagazine or nil
    if not w.probeMagazine and w.contact and w.contact.magazine and not w.carry then
        w.magReleased=w.contact.side
        w.contact,alt.assist,alt.blend=nil,nil,0
    end
    if not w.probeMagazine and w.carry and w.carry.second and w.carry.second.magazine then
        w.magReleased=w.carry.second.side
        w.carry.second=nil
    end
    if w.magReleased then
        local off=w[w.magReleased]
        if off.grip then off.gesture=true else w.magReleased=nil end
    end
    local loose=sim.mode=="free"
    local pose,side,assist,releaseGrip
    if loose and Surface.catch(w) then loose=false end
    if not loose then
        pose,side,assist,releaseGrip=Surface.step(w,dt)
        assert(side and pose,"hold")
    end
    if loose or releaseGrip or w.carry or assist or ctx.dt>dt then w.tap=nil end
    if loose or releaseGrip or w.carry then
        w.kickSide,w.rotation,w.drawSpin,w.aim=nil,nil,nil,nil
    else
        if ctx.dt>dt or w.resume or w.fromSlot or alt.receiving or w.blocked or sim.recover>0 or w.relax
            or w.reloadHand or w.rotation or w.drawSpin or (w.auto9 and ctx.p.turn) then
            w.aim=nil
        else
            pose=Surface.stabilize(w,pose,side,assist,dt)
        end
        if w.tap then pose=deflect(w,pose,side,dt) end
        pose=recoil(w,pose,side,assist,dt,shots)
    end
    if pose and w.auto9 and not w.carry and not releaseGrip then pose=twirl(w,ctx,pose,side,assist,releaseGrip) end
    local state=sim:portableStep(dt,l,r,pose,side,releaseGrip,w.cast,ctx.pose.origin.z)
    w.resume=nil
    w.blocked,w.impact=state.blocked,state.impact
    -- One pulse from the swept surface, including the stock and grip.
    -- Never infer a strike from a hand held against a blocked weapon.
    ctx.weaponContact,ctx.weaponSpeed=state.contact,state.contactSpeed
    if state.mode=="free" then
        alt.support,alt.blend=nil,nil
        w.contact,w.carry,w.relax=nil,nil,nil
        w.pose,w.palm=S.world(alt,G,state.pose,alt.primary),state.pose
    else
        if loose then
            alt.primary,alt.taken,alt.remaining=state.side,true,0
            alt.support=nil
            local model
            model,side,assist,pose=S.step(alt,G,dt,l,r)
            sim.pose=pose
        else
            pose=state.pose
        end
        w.pose,w.palm=S.world(alt,G,pose,w.carry and alt.primary or side),pose
        if alt.support then alt.support.world=w.pose end
        w.side,w.held=side,true
        w.leftPlan,w.rightPlan=w.planL,w.planR
        if w.leftBlocked then w.leftPlan=nil end
        if not w.carry and not w.spinning and (w.steady or w.tap or state.blocked or sim.recover>0 or alt.receiving or assist or w.relax or (w.kickSide and w.kick>0)) then
            local pass=alt.receiving and alt.support.pass
            local hand=pass and pass.wrapFrom and Motion.blend(G.place(pose,pass.wrapFrom),pose,alt.receiving) or pose
            target(w,side,hand)
        end
        if w.contact and (assist or w.carry) then
            local fitted=Surface.target(w,pose,dt)
            target(w,w.contact.side,fitted)
            if w.carry and w.carry.second then
                local c=w.carry.second
                target(w,c.side,Surface.target(w,pose,dt,c))
            end
            w.supported=assist~=nil
        end
    end
    if prior or w.outgoing then
        if w.resume or ctx.p.b or ctx.dt>dt then w.outgoing=nil
        else Surface.release(w,prior,raw,dt) end
    end
    if w.fromSlot then
        if w.held then H.blend(w,dt) else w.fromSlot=nil end
    end
    return show(w,ctx)
end
local function step(ctx)
    local p=ctx.p
    if not ((p.armInput or p.preview) and ctx.pose and ctx.body and ctx.body.bind and ctx.hide
        and ctx.dt>=.001 and ctx.dt<=H.maxInterval) then
        M.reset()
        return
    end
    if retry and p.ns<retry then return end
    local pawn=ctx.s.pawn
    local murphy=ctx.s.murphy==true
    local item,mesh,asset=source(pawn)
    if current and (current.body~=ctx.body or current.murphy~=murphy or not same(current.actor,item)
        or not same(current.mesh,mesh) or not same(current.asset,asset)
        or not valid(current.owner) or not valid(current.visual)) then
        release()
    end
    local hip=H.update(ctx,item,current)
    ctx.hip=hip
    local back=returning(ctx,hip)
    if not item then pending=nil;return end
    if hip and hip.block then
        if current then release() end
        -- The game's first-person mesh remains visible for several frames
        -- during a slot switch. Keep it out of both eyes until confirmed.
        if (back or hip.request) and hip.class and hip.class~="WP_NoWeapon_C" then ctx.hide(mesh) end
        return
    end
    if current then
        if p.ns>=current.storyAt then
            if not allowed(ctx.s,item) then release();pending=nil;return end
            current.storyAt=p.ns+100000000
        end
        return advance(current,ctx,hip)
    end
    -- Wait for the actor, its component and its asset to settle together.
    if not pending or not same(pending.actor,item) or not same(pending.mesh,mesh)
        or not same(pending.asset,asset) then
        pending={actor=item,mesh=mesh,asset=asset,untilNs=back and 0 or p.ns+2000000000,
            recover=hip and hip.recover,
            l=claimed(ctx,"l",p.leftGrip,p.leftTrigger),r=claimed(ctx,"r",p.rightGrip,p.rightTrigger)}
        if hip and hip.class and hip.class~="WP_NoWeapon_C" then ctx.hide(mesh) end
        return
    end
    -- A newly acquired gun gets two seconds to close the grip. Afterwards
    -- only a deliberate shoulder draw can bring it back into the hand.
    pending.l=claimed(ctx,"l",p.leftGrip,p.leftTrigger,pending.l)
    pending.r=claimed(ctx,"r",p.rightGrip,p.rightTrigger,pending.r)
    local draw=(pending.recover or hip and hip.recover) and not occupied(ctx,"r") and p.rightGrip>=.56
    pending.recover=nil
    local resume=back and back.side
    if back then
        -- Empty hands stay empty, including a long gun still selected by UE.
        -- A sidearm can bind to its dock. Suppress Murphy's normal first draw.
        pending.untilNs=0
        if resume then
            if not hip or hip.class~=back.class or occupied(ctx,resume)
                or (resume=="l" and p.leftLost) or (resume=="r" and p.rightLost)
                or not H.canResume(hip,ctx,item) then
                if hip and hip.class and hip.class~="WP_NoWeapon_C" then ctx.hide(mesh) end
                return
            end
        elseif not (hip and hip.dock) then
            back.done=true
        end
    end
    local fresh=p.ns<pending.untilNs and (p.rightGrip>=.56 and not pending.r
        or not p.leftLost and p.leftGrip>=.56 and not pending.l)
    if not (resume or hip and hip.dock or draw or fresh) then
        if hip and hip.class and hip.class~="WP_NoWeapon_C" then ctx.hide(pending.mesh) end
        return
    end
    if not allowed(ctx.s,item) then return end
    local name=item:GetClass():GetFName():ToString()
    local auto=name=="WP_BerettaAuto9_C"
    -- Murphy uses the same SK_SigSauer skeleton, socket and magazine as
    -- the police SIG. Only alias the geometry, never the equipped actor
    -- or its DLC-specific ammunition, shot and inventory callbacks.
    local class=auto and name or murphy and name=="WP_SigSauer_MetaHuman_C" and "WP_SigSauer_C"
        or S.canonical(name)
    if not class then notice("unsupported "..name);retry=p.ns+500000000;return end
    local w={actor=item,mesh=mesh,asset=asset,pawn=pawn,body=ctx.body,digits=ctx.digits,
        class=class,nativeClass=name,murphy=murphy,auto9=auto,storyAt=p.ns+100000000,sim=Prop.new(Motion)}
    local left=fresh and not draw and pending.r and not (hip and hip.dock)
    current,pending=w,nil
    w.socket=assert(muzzle(w),"missing muzzle")
    spawn(w,ctx)
    fit(w,ctx)
    w.barrel=M.bore(class,w.barrel)
    if left then w.alt.primary="l" end
    collision(w)
    w.planL,w.planR=fingerPlan(w,"l"),fingerPlan(w,"r")
    if back then
        H.resume(hip,w,resume)
        w.sceneTrigger=resume
    end
    local out=advance(w,ctx,hip)
    if back then back.done=true end
    return out
end
function M.step(ctx)
    local ok,w=pcall(step,ctx)
    if ok then return w end
    release()
    pending=nil
    retry=ctx.p.ns+1000000000
    notice("unavailable "..tostring(w))
end
return M
