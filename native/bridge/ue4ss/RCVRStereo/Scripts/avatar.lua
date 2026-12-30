-- Game-thread only. The visual actor and its mesh belong to this module.
-- No input, file access, asset loading, animation overrides or pawn writes.
local M, owned = {}, {}
local space = 1 -- EBoneSpaces::ComponentSpace
local sides = {"left", "right"}
local joints = {"upper", "lower", "hand", "cuff"}
local function valid(o) return o ~= nil and o:IsValid() == true end
local function resolve(name)
    local o = StaticFindObject(name)
    if valid(o) then return o end
end
local function engine(name) return resolve("/Script/Engine." .. name) end

local function finite(n)
    return type(n) == "number" and n >= -1e12 and n <= 1e12
end
local function vector(v)
    return type(v) == "table" and finite(v.x) and finite(v.y) and finite(v.z)
end
local function good(j)
    if type(j) ~= "table" or not vector(j.p) or not vector(j.q) or not finite(j.q.w) then
        return false
    end
    local q = j.q
    local norm = q.x*q.x + q.y*q.y + q.z*q.z + q.w*q.w
    return norm >= .98 and norm <= 1.02
end
local function position(p) return {x=p.X, y=p.Y, z=p.Z} end
local function diff(a,b) return {x=a.x-b.x, y=a.y-b.y, z=a.z-b.z} end
local function distance(a,b)
    local d = diff(a,b)
    return math.sqrt(d.x*d.x + d.y*d.y + d.z*d.z)
end
local function identity()
    return {Translation={X=0,Y=0,Z=0}, Rotation={X=0,Y=0,Z=0,W=1}, Scale3D={X=1,Y=1,Z=1}}
end

-- Both IK paths can extend the bones while keeping a wrist exactly on
-- the fore-end. The wire pose carries positions, not segment scales.
-- Find the length axis in *bone* space once; neither mirror nor the
-- current direction of the weapon should change which axis is scaled.
local function segment(w,j,arm,from,to)
    if not w then return end
    local a,b=arm[from].p,arm[to].p
    local x,y,z=b.x-a.x,b.y-a.y,b.z-a.z
    local size=x*x+y*y+z*z
    if size<25 then return end
    local q=j.q
    local tx,ty,tz=2*(q.z*y-q.y*z),2*(q.x*z-q.z*x),2*(q.y*x-q.x*y)
    local ax=math.abs(x+q.w*tx+q.z*ty-q.y*tz)
    local ay=math.abs(y+q.w*ty+q.x*tz-q.z*tx)
    local az=math.abs(z+q.w*tz+q.y*tx-q.x*ty)
    local axis=ax>=ay and ax>=az and "X" or ay>=az and "Y" or "Z"
    local length=math.sqrt(size)
    -- A diagonal or accessory bind cannot safely be stretched with a
    -- single local scale. Still place its attachment along the forearm.
    if math.max(ax,ay,az)>=.95*length then
        w.axis,w.rest=axis,w.out.Scale3D[axis]
    end
    w.from,w.to,w.length=from,to,length
    if w.id=="cuff" then
        local p=j.p
        w.fraction=((p.x-a.x)*x+(p.y-a.y)*y+(p.z-a.z)*z)/size
    end
end
local function extend(w,arm,p)
    local a,b=arm[w.from].p,arm[w.to].p
    local x,y,z=b.x-a.x,b.y-a.y,b.z-a.z
    local size=x*x+y*y+z*z
    local ratio=math.sqrt(size)/w.length
    ratio=ratio>1.0001 and math.min(1.48,ratio) or 1
    if w.axis then w.out.Scale3D[w.axis]=w.rest*ratio end
    if w.fraction and ratio>1 then
        -- The host and weapon solvers already move the cuff by part or
        -- all of the extension during a brace. Correct only the residual
        -- axial displacement, retaining its original radial offset/roll.
        local t=w.fraction-((p.X-a.x)*x+(p.Y-a.y)*y+(p.Z-a.z)*z)/size
        p.X,p.Y,p.Z=p.X+x*t,p.Y+y*t,p.Z+z*t
    end
end

-- gait.lua writes absolute component-space targets from the immutable bind.
-- Reuse each joint's own outbound UFunction table (including its scale).
local function writeLeg(mesh,joint,target)
    local t,p,q=joint.transform,target.p,target.q
    local a,b=t.Translation,t.Rotation
    a.X,a.Y,a.Z=p.x,p.y,p.z
    b.X,b.Y,b.Z,b.W=q.x,q.y,q.z,q.w
    mesh:SetBoneTransformByName(joint.key,t,space)
end

local function prepareLegs(s,names,read,left,right,axis)
    if not (names.thigh_l and names.thigh_r and names.calf_l and names.calf_r) then return end
    local gait=require("gait")
    local rig={right=axis,read=read,mesh=s.legs or s.mesh,keys=names}
    local g=gait.new(rig,require("pose"),writeLeg,left,right)
    if not g then return end
    s.gait,s.walkFn,s.resetFn=g,gait.step,gait.reset
    s.base=s.base or math.min(left.p.z,right.p.z)-8
    s.delta={}
    print(string.format("[RCVR2] GAIT ready width=%.1f stride=%.1f\n",g.width,g.span))
end

-- Read each component-space transform before the first bone write. Keep
-- copies of scalar values, never borrowed references to a UFunction result.
local function skeleton(s,mesh)
    local names = {}
    s.stage = "bone_list"
    local n = mesh:GetNumBones()
    if not finite(n) or n < 12 or n > 768 then return nil end
    for i=0,n-1 do
        local name = mesh:GetBoneName(i):ToString()
        names[name:lower()] = name
    end
    local function read(name, side, id)
        s.stage = "bone_" .. name
        local key = FName(assert(names[name]))
        local t = mesh:GetBoneTransformByName(key, space)
        local q = t.Rotation
        local j = {p=position(t.Translation), q={x=q.X,y=q.Y,z=q.Z,w=q.W}}
        assert(good(j))
        local out = identity()
        local scale = t.Scale3D
        if scale then out.Scale3D = {X=scale.X, Y=scale.Y, Z=scale.Z} end
        j.key, j.transform = key, out
        if side then
            local w={side=side, id=id, key=key, out=out}
            s.writes[#s.writes+1] = w
            return j,w
        end
        return j
    end
    return names,read
end
-- Fit to the game's SIG hold in weapon_root space. ALS has shorter
-- metacarpals than the first-person hand and longer links on the thumb.
-- Keep the distal thumb parallel to the receiver below the moving slide.
local humanGrip={
    middle={{61,-21},{108,-11},{173,10}},
    ring={{64,-19},{107,-10},{174,9}},
    pinky={{47,-20},{97,-15},{138,0}},
    thumb={{52,21},{33,11},{24,-11}},
    index={{25,-11},{32,-9},{30,-10}},
    pressed={{26,-10},{52,-12},{70,-9}}
}
local humanBrace={
    thumb={{11.7,38.3},{16.1,4.4},{15.4,-1.1}},
    index={{57,-17.2},{87.3,-12.9},{137.1,-3.7}},
    middle={{65.9,-13.1},{111.9,-5},{156.3,5.9}},
    ring={{80.2,-9.3},{122.6,1.3},{154.4,9}},
    pinky={{88.3,-4.3},{152.7,6.9},{172.2,8.7}}
}
-- Oppose the thumb across the top of the SIG. The pads end on the
-- two flanks of the slide, not at the centre of its travel.
local humanTop={
    thumb={{35,-7},{80,-3},{79,11}},
    index={{50,-1},{92,2},{105,-7}},
    middle={{51,4},{95,-2},{106,-6}},
    ring={{35,5},{85,2},{100,-1}},
    pinky={{33,6},{33,11},{79,2}}
}
local function humanHand(g,arm,side)
    if not arm.palmInverse or #arm.digits~=5 then return end
    local q=arm.palmInverse
    local basis={p={x=0,y=0,z=0},q={x=-q.x,y=-q.y,z=-q.z,w=q.w}}
    local sign=side=="r" and -1 or 1
    local function turn(a,angle,prior)
        local y,z=math.rad(angle[1]*sign),math.rad(angle[2])
        local v={x=math.cos(y)*math.cos(z),y=math.sin(y)*math.cos(z),z=math.sin(z)}
        local b=g.place(basis,{p=v,q=q}).p
        local x,y,z=a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x
        local w=math.sqrt(a.x^2+a.y^2+a.z^2)+a.x*b.x+a.y*b.y+a.z*b.z
        local n=math.sqrt(x*x+y*y+z*z+w*w)
        if n<1e-5 then return prior end
        return {x=x/n,y=y/n,z=z/n,w=w/n}
    end
    for _,chain in ipairs(arm.digits) do
        if #chain~=3 then return end
    end
    for _,chain in ipairs(arm.digits) do
        for i,j in ipairs(chain) do
            local a=i<3 and diff(chain[i+1].p,j.p) or diff(j.p,chain[2].p)
            j.wrap=turn(a,humanGrip[chain.name][i],j.wrap)
            j.top=turn(a,humanTop[chain.name][i],j.top)
            j.murphyBrace=turn(a,humanBrace[chain.name][i],j.cup)
            if j.pressed then j.pressed=turn(a,humanGrip.pressed[i],j.pressed) end
        end
    end
    -- Rigid fit of five knuckles with the wrist fixed. Convert the
    -- palm-space turn once to the local axes of this hand bone, mirroring
    -- the rotation rather than reflecting the weapon or the actor.
    local socket=g.relative(basis,arm.hand)
    local turnPalm={p=basis.p,q={x=-sign*.01178332,y=-.11279946,z=-sign*.21715290,w=.96952672}}
    arm.sig={delta=g.relative(socket,g.place(turnPalm,socket)).q,hand={q={}},amount=0}
    -- The synthetic hinge in grip_fingers is (-.01,6.94,3.70).
    -- Seat the ALS wrist at (.03,-10.35,-2.30) in the SIG's mesh axes.
    arm.gripPoints={side=side,sign=sign,x=5.1,z=-1.04,
        handle={x=2.1,y=sign*3.1,z=0},trigger={x=13.29,y=.01-sign*.03,z=6.0}}
end
local function bind(s)
    local mesh=s.mesh
    local names,read=skeleton(s,mesh)
    if not names then return nil end
    local legNames,legRead=names,read
    if s.legs then
        legNames,legRead=skeleton(s,s.legs)
        if not legNames then return nil end
    end
    local head,leftFoot,rightFoot=read("head"),legRead("foot_l"),legRead("foot_r")
    local b = {head=head.p, footL=leftFoot.p, footR=rightFoot.p}
    local pelvis = read("pelvis").p
    if s.legs then
        -- Murphy wears separate ALS clothes. Validate the joint at the
        -- belt and keep the real 13.5 cm boot ankles for the gait solver.
        -- BND2 expects an 8 cm marker over the sole, as on the metal feet.
        local hip,root,crown=legRead("pelvis").p,legRead("root").p,legRead("head").p
        s.stage="murphy_uniform"
        if distance(pelvis,hip)>1 or distance(head.p,crown)>1 then return nil end
        local height=math.min(leftFoot.p.z,rightFoot.p.z)-root.z
        if height<4 or height>20 then return nil end
        s.base=root.z
        local function marker(p) return {x=p.x,y=p.y,z=p.z-height+8} end
        b.footL,b.footR=marker(leftFoot.p),marker(rightFoot.p)
    end
    for _,side in ipairs(sides) do
        local suffix = side=="left" and "_l" or "_r"
        local arm = {}
        local upper,lower,cuff
        arm.upper,upper = read("upperarm"..suffix, side, "upper")
        arm.lower,lower = read("lowerarm"..suffix, side, "lower")
        arm.hand = read("hand"..suffix, side, "hand")
        local twist = "lowerarm_twist_01"..suffix
        if names[twist] then arm.cuff,cuff = read(twist, side, "cuff") end
        segment(upper,arm.upper,arm,"upper","lower")
        segment(lower,arm.lower,arm,"lower","hand")
        segment(cuff,arm.cuff,arm,"lower","hand")
        local finger, pinky, index = "middle_01"..suffix, "pinky_01"..suffix, "index_01"..suffix
        if names[finger] then arm.finger = read(finger).p end
        if names[index] and names[pinky] then arm.edge = diff(read(index).p, read(pinky).p) end
        local length = distance(arm.upper.p,arm.lower.p) + distance(arm.lower.p,arm.hand.p)
        s.stage = "arm_dimensions_" .. side
        if length <= 30 or length >= 120 then return nil end
        b[side] = arm
    end
    s.stage = "body_dimensions"
    local width = distance(b.left.upper.p,b.right.upper.p)
    if width <= 18 or width >= 95 or b.head.z <= pelvis.z or
        pelvis.z <= math.max(b.footL.z,b.footR.z) then return nil end
    local r=diff(b.right.upper.p,b.left.upper.p)
    s.sx,s.sy=-r.y/width,r.x/width
    local ok,why=pcall(prepareLegs,s,legNames,legRead,leftFoot,rightFoot,{x=r.x/width,y=r.y/width,z=r.z/width})
    if not ok then print("[RCVR2] GAIT unavailable "..tostring(why).."\n") end
    if s.legs and not s.gait then s.stage="murphy_gait";return nil end
    s.spine,s.lean={},0
    for i,k in ipairs({"spine_01","spine_02","spine_03"}) do
        if names[k] then
            local j=read(k)
            j.weight=({.20,.60,1})[i]
            j.transform.Translation.Z=j.p.z
            j.transform.Rotation={X=j.q.x,Y=j.q.y,Z=j.q.z,W=j.q.w}
            s.spine[#s.spine+1]=j
        end
    end
    -- Grasp.prepare reads the immutable reference pose only once. The existing
    -- 0.0.49 joint solver then changes just the chains whose input changed.
    if names.middle_02_l or names.middle_02_r then
        pcall(function()
            local grasp = require("grasp")
            local function hand(arm)
                return {hand=arm.hand, edge=arm.edge, finger=arm.finger and {p=arm.finger}}
            end
            local digits = {mesh=mesh,keys=names,l=hand(b.left),r=hand(b.right)}
            grasp.prepare(digits,read)
            s.digits,s.grasp = digits,grasp
            if s.legs then
                humanHand(grasp,digits.l,"l")
                humanHand(grasp,digits.r,"r")
            end
        end)
    end
    s.stage = "head_scale"
    mesh:SetBoneScaleByName(FName(names.head), {X=.001,Y=.001,Z=.001}, space)
    return b
end

-- UE 5.2 exposes ClearHiddenComponents, without a corresponding single-entry
-- removal. Only use the two dedicated captures if their lists start empty.
local function hiddenCount(c)
    local list = c.HiddenComponents
    if list.GetArrayNum then return list:GetArrayNum() end
    return #list
end
-- The stereo family uses the ordinary main view. Only change the render
-- routing of the local first-person components. Do not alter bVisible,
-- bHiddenInGame, animation, attachments, collisions, or the inventory.
local function same(a,b)
    return valid(a) and valid(b) and (a==b or a:GetAddress()==b:GetAddress())
end
local function stockWeapon(s,transition)
    local item=s.pawn.Weapon
    if not valid(item) then
        local slot=s.pawn.WeaponComponent
        if valid(slot) and slot.GetCurrentWeapon then item=slot:GetCurrentWeapon(false) end
    elseif transition and item.GetClass and item:GetClass():GetFName():ToString()=="WP_NoWeapon_C" then
        -- During a breach the pawn can keep the placeholder for half a
        -- second while the slot already draws the real gun (UB L11).
        -- Only accept the current slot still attached to this local pawn.
        local slot=s.pawn.WeaponComponent
        local actual=valid(slot) and slot.GetCurrentWeapon and slot:GetCurrentWeapon(false)
        if actual and valid(actual) and actual.bActorIsBeingDestroyed~=true
            and actual.GetAttachParentActor and same(actual:GetAttachParentActor(),s.pawn) then
            item=actual
        end
    end
    if valid(item) and item.bActorIsBeingDestroyed~=true then return item end
end
local function undoRoute(tx)
    local m=tx.mesh
    if not tx.changed or not valid(m) or m:GetAddress()~=tx.id then return true end
    -- If the game has already changed it, there is nothing left to undo.
    if m.bVisibleInSceneCaptureOnly==true then m:SetVisibleInSceneCaptureOnly(false) end
    return m.bVisibleInSceneCaptureOnly==false
end
local function unroute(s,key)
    local tx=s[key]
    if not tx then return true end
    for _=1,2 do
        local ok,done=pcall(undoRoute,tx)
        if ok and done then s[key]=nil;return true end
    end
    return false
end
local function route(s,key,mesh)
    local tx=s[key]
    if tx and same(tx.mesh,mesh) and mesh.bVisibleInSceneCaptureOnly==true then
        -- During a slot change the outgoing component can live for several
        -- frames after the actor has become a pickup.
        return key=="stockBody" or (same(tx.owner,stockWeapon(s,s.transition)) and same(tx.owner.WeaponMesh,mesh))
    end
    if not unroute(s,key) then return false end
    if not mesh then return true end
    if not valid(mesh) or mesh.bIsBeingDestroyed==true or not valid(s.pc)
        or not s.pc:IsLocalPlayerController() or not same(s.pc.Pawn,s.pawn) then return false end
    local owner=mesh:GetOwner()
    if key=="stockBody" then
        if not same(owner,s.pawn) or not same(s.pawn.Mesh,mesh) then return false end
    elseif not same(owner,stockWeapon(s,s.transition)) or not same(owner.WeaponMesh,mesh) then return false end
    local before=mesh.bVisibleInSceneCaptureOnly
    if type(before)~="boolean" then return false end
    s[key]={mesh=mesh,owner=owner,id=mesh:GetAddress(),changed=not before}
    if not before then mesh:SetVisibleInSceneCaptureOnly(true) end
    return mesh.bVisibleInSceneCaptureOnly==true
end
local function restore(s)
    if s.family then
        local weapon=unroute(s,"stockGun")
        return unroute(s,"stockBody") and weapon
    end
    for i=1,2 do
        local c = s.masked[i]
        if c then
            pcall(function()
                if valid(c) and hiddenCount(c)==(s.counts[i] or 1) then c:ClearHiddenComponents() end
            end)
            s.masked[i] = nil
            s.counts[i] = nil
        end
    end
    s.extra=nil
end
local function hideSource(s)
    if s.family then return route(s,"stockBody",s.source) end
    if not valid(s.source) or not s.eyes then return end
    if not (engine("SceneCaptureComponent:HideComponent") and
        engine("SceneCaptureComponent:ClearHiddenComponents")) then return end
    for i=1,2 do
        local c = s.eyes[i]
        if not valid(c) or hiddenCount(c)~=0 then return end
    end
    for i=1,2 do
        local c = s.eyes[i]
        s.masked[i] = c
        c:HideComponent(s.source)
        s.counts[i]=1
        assert(hiddenCount(c)==1)
    end
end
-- The two captures are private. Their existing pawn mask and the dynamic
-- weapon mask are updated together, only when ownership actually changes.
function M.mask(handle,source)
    local s=owned[handle]
    if s and s.family then
        local ok,done=pcall(route,s,"stockGun",source)
        if not ok or not done then unroute(s,"stockGun");return false end
        return true
    end
    if not s or not s.shown then return false end
    if s.extra==source or (s.extra and source and valid(s.extra) and valid(source)
        and s.extra:GetAddress()==source:GetAddress()) then return true end
    if s.extra then
        restore(s)
        if not pcall(hideSource,s) then restore(s);return false end
    end
    if not source or source==s.source then return true end
    if not valid(source) then return false end
    for i=1,2 do
        local c=s.eyes[i]
        if not valid(c) or hiddenCount(c)~=(s.counts[i] or 0) then return false end
    end
    local ok=pcall(function()
        for i=1,2 do
            local c=s.eyes[i]
            s.masked[i]=c
            c:HideComponent(source)
            s.counts[i]=(s.counts[i] or 0)+1
            assert(hiddenCount(c)==s.counts[i])
        end
        s.extra=source
    end)
    if not ok then
        restore(s)
        if not pcall(hideSource,s) then restore(s) end
    end
    return ok
end

-- Only the controller's current first-person mesh qualifies. An old slot
-- can remain alive as a pickup, or get attached to a different character.
local function localGun(s,transition)
    if not valid(s.pc) or not valid(s.pawn) or not s.pc:IsLocalPlayerController()
        or not same(s.pc.Pawn,s.pawn) or s.pawn.bActorIsBeingDestroyed==true then return end
    local item=stockWeapon(s,transition)
    if not item then return end
    local mesh=item.WeaponMesh
    if not valid(mesh) or mesh.bIsBeingDestroyed==true or not same(mesh:GetOwner(),item) then return end
    if item.GetOwner then
        local owner=item:GetOwner()
        if valid(owner) and not same(owner,s.pawn) and not same(owner,s.pc) then return end
    end
    if item.GetAttachParentActor then
        local parent=item:GetAttachParentActor()
        if valid(parent) and not same(parent,s.pawn) then return end
    end
    return mesh
end

-- The native hand is hidden whenever the private VR body is on screen.
-- Keep the same mask even while a slot or the VR gun is settling.
function M.maskStock(handle)
    local s=owned[handle]
    if not s or not s.shown then return false end
    local ok,mesh=pcall(localGun,s)
    if not ok then M.mask(handle,nil);return false end
    return M.mask(handle,mesh)
end

-- A script can hand the weapon renderer back before the IK bind arrives.
-- This lease is independent of the VR body, never of the local pawn.
-- Main view: temporarily route the stock gun to captures only.
-- Classic action: use only our two private, initially empty hide lists.
local scene
local function dropModel(t)
    if t.model then t.renderer.endMontage(t) end
end
function M.endSceneGun()
    if not scene then return true end
    dropModel(scene)
    if restore(scene)==false then return false end
    scene=nil
    return true
end

local function scenePair(t,s,m,side)
    if side~="r" and side~="l" then return false end
    local body=s.pawn.Mesh
    if not valid(body) or not same(body:GetOwner(),s.pawn) or body.bIsBeingDestroyed==true
        or s.pawn.bHidden==true or body.bVisible~=true or body.bHiddenInGame==true
        or body.bRenderInMainPass==false or t.family and body.bVisibleInSceneCaptureOnly==true
        or not t.family and body.bHiddenInSceneCapture==true then return false end
    if not t.keys then
        t.keys={r=FName("hand_r"),l=FName("hand_l"),trigger=FName("weapon_trigger"),alt=FName("trigger")}
    end
    local k=t.keys
    local key=m:DoesSocketExist(k.trigger) and k.trigger or m:DoesSocketExist(k.alt) and k.alt
    local pivot=position(key and m:GetSocketLocation(key) or m:K2_GetComponentLocation())
    if not vector(pivot) then return false end
    local function close(hand,limit)
        if not body:DoesSocketExist(hand) then return false end
        local wrist=position(body:GetSocketLocation(hand))
        return vector(wrist) and distance(wrist,pivot)<=limit
    end
    -- The authored Auto-9 montage always uses the right hand, including
    -- after a left-handed VR grip. Never move or reparent the animation.
    return close(k[side],key and 19 or 14) or side=="l" and key and close(k.r,16),body
end
local function sceneStep(s,rig,side,stage,grip)
    if stage~="scene" and stage~="warmup" then return false end
    local mesh=localGun(s,true)
    -- In the main view the first-person arms resume before the first
    -- tracked pose, even with no current weapon. Keep them out of both
    -- eyes until bodyStep hands the same mask to the VR avatar.
    local arms
    if stage=="warmup" and rig and rig.family and valid(s.pawn) and s.pawn.bActorIsBeingDestroyed~=true
        and valid(s.pc) and s.pc:IsLocalPlayerController() and same(s.pc.Pawn,s.pawn) then
        arms=s.pawn.Mesh
    end
    if not mesh and not valid(arms) then return M.endSceneGun() end
    if scene and (not same(scene.pawn,s.pawn) or not same(scene.pc,s.pc) or scene.rig~=rig
        or scene.source~=mesh and not same(scene.source,mesh)) and not M.endSceneGun() then return false end
    if not scene then
        scene={pc=s.pc,pawn=s.pawn,source=mesh,rig=rig,transition=true,family=not rig or rig.family,
            eyes=rig and rig.components,counts={},masked={}}
    end
    local t=scene
    local shown,arm=false,nil
    if stage=="scene" and side then
        local ok,paired,body=pcall(scenePair,t,s,mesh,side)
        shown=ok and paired
        if ok and grip and grip.side==side and grip.fit and not shown then arm=body end
    end
    if not arm then dropModel(t) end
    if t.family then
        if arms or t.stockBody then
            local ok,masked=pcall(route,t,"stockBody",arms)
            if not ok or not masked then unroute(t,"stockBody") end
        end
        if shown then return unroute(t,"stockGun") end
        if not route(t,"stockGun",mesh) then return false end
    else
        if shown then restore(t);return true end
        if not t.masked[1] then hideSource(t) end
        if not (t.masked[1] and t.masked[2]) then return false end
    end
    if arm and not t.failed then
        t.renderer=t.renderer or require("weapon")
        local ok,mounted=pcall(t.renderer.montage,t,s,arm,t.keys[side],grip)
        if not ok or not mounted then dropModel(t) end
        if not ok then
            t.failed=true
            print("[RCVR2] SCENE wrist unavailable "..tostring(mounted).."\n")
        end
    end
    return true
end
function M.sceneGun(s,rig,side,stage,grip)
    local ok,done=pcall(sceneStep,s,rig,side,stage,grip)
    if not ok or not done then M.endSceneGun();return false end
    return true
end
local function hide(s)
    restore(s)
    if s.fill then pcall(function() if valid(s.fill) then s.fill:SetVisibility(false,false) end end) end
    if s.legs then pcall(function() if valid(s.legs) then s.legs:SetVisibility(false,false) end end) end
    pcall(function()
        if valid(s.mesh) then s.mesh:SetVisibility(false,false) end
    end)
    s.shown = false
end
local function release(s)
    hide(s)
    local ok = pcall(function()
        if valid(s.actor) then s.actor:K2_DestroyActor() end
    end)
    if not ok then return false,"avatar_destroy" end
    if s.family and not restore(s) then return false,"avatar_restore" end
    return true
end

-- One short range, shadowless fill attached to the VR actor. Channel 2
-- is additive for the hands. Never brighten the entire capture to expose
-- dark armour. An unsupported channel must leave the new light disabled.
local handRadius=115
local function addFill(s,b)
    local cls=engine("PointLightComponent")
    if not cls then return "no class" end
    local h=b.head
    local side=diff(b.right.upper.p,b.left.upper.p)
    local n=math.sqrt(side.x^2+side.y^2)
    if n<1 then return "axis" end
    local t=identity()
    t.Translation={X=h.x+(26*side.y-23*side.x)/n,Y=h.y+(-26*side.x-23*side.y)/n,Z=h.z-12}
    local c=s.actor:AddComponentByClass(cls,false,t,false)
    if not valid(c) or c==s.mesh then return "component" end
    s.fill=c
    c:SetVisibility(false,false)
    c:SetMobility(2)
    c:SetCastShadows(false)
    c:SetAttenuationRadius(handRadius)
    c:SetIntensity(12)
    if engine("PointLightComponent:SetSourceRadius") then c:SetSourceRadius(9) end
    if engine("LightComponent:SetLightingChannels") then
        c:SetLightingChannels(false,false,true)
    else
        local channels=c.LightingChannels
        channels.bChannel0=false
        channels.bChannel1=false
        channels.bChannel2=true
    end
    local check=c.LightingChannels
    if check.bChannel0~=false or check.bChannel2~=true then return "light channels" end
    s.mesh:SetLightingChannels(true,false,true)
    if s.legs then s.legs:SetLightingChannels(true,false,true) end
    local mesh=s.mesh.LightingChannels
    if mesh.bChannel0~=true or mesh.bChannel2~=true then return "mesh channels" end
    c:SetVisibility(true,false)
    local height=h.z-math.min(b.footL.z,b.footR.z)+8
    s.legRadius=math.max(160,math.min(200,height*1.16))
    s.lowLight=false
    return "on"
end

-- A shoulder-height light with its normal 115 cm range ends above the
-- shins. Extend the existing isolated light for downward inspection. Two
-- thresholds prevent repeated render-state changes from headset jitter.
local function setRange(c,radius)
    if valid(c) then c:SetAttenuationRadius(radius) end
end
local function lowerLight(s,lean)
    if not s.legRadius then return end
    local low=lean>=(s.lowLight and 2 or 5)
    if s.lowLight==low then return end
    s.lowLight=low
    if not pcall(setRange,s.fill,low and s.legRadius or handRadius) then
        s.legRadius=nil
    end
end

-- The stock SK_M_Avatar_Murphy first-person mesh has no legs. Use the
-- resident third-person uniform with the matching hands and lower body.
-- "Muprhy" and "Police_normal_lower_body" are the shipped package names.
local function clothing(folder,name)
    return resolve("/Game/Meshes/Characters/Clothes/"..folder.."/"..name.."."..name)
end
local function uniform()
    local top=clothing("UpperBody/Police_Normal_Upper_Body","SK_Police_Normal_Upper_Muprhy")
    local bottom=top and clothing("LowerBody/Police_normal_lower_body","SK_Police_Normal_lower")
    if bottom then return top,bottom,"normal" end
    -- Both helmeted and unhelmeted Murphy dialogue presets reference
    -- this complete pair. Never mix the two uniforms or use robot parts.
    top=clothing("UpperBody/Police_Assault_Upper_Body","SK_Police_Assault_Upper_Body")
    bottom=top and clothing("LowerBody/Police_Assault_Lower_Body","SK_Police_Assault_Lower_Body")
    if bottom then return top,bottom,"assault" end
end

local function visual(s,key,cls,asset,updated)
    -- Automatic attachment makes the first component the root. The
    -- second follows it with an identity transform and its own leg IK.
    s.stage = "avatar_component"
    local mesh=s.actor:AddComponentByClass(cls,false,identity(),false)
    if not valid(mesh) or mesh==s.source or mesh==s.mesh then return nil end
    s[key]=mesh
    mesh:SetVisibility(false,false)
    mesh:SetMobility(2)
    mesh:SetCollisionEnabled(0)
    mesh:SetGenerateOverlapEvents(false)
    mesh:SetSimulatePhysics(false)
    mesh:SetCastShadow(false)
    s.stage = "avatar_capture_only"
    local captureOnly=not s.family
    if engine("PrimitiveComponent:SetVisibleInSceneCaptureOnly") then
        mesh:SetVisibleInSceneCaptureOnly(captureOnly)
    elseif mesh.bVisibleInSceneCaptureOnly ~= nil then
        mesh.bVisibleInSceneCaptureOnly = captureOnly
        if mesh.bVisibleInSceneCaptureOnly ~= captureOnly then return nil end
    else
        return nil
    end
    s.stage = "avatar_asset"
    if updated then mesh:SetSkinnedAssetAndUpdate(asset,true)
    else mesh:SetSkeletalMesh(asset,true) end
    return true
end

local function build(s, sample, rig)
    if not (valid(sample.world) and valid(sample.pawn) and valid(rig.world)) then return nil end
    if rig.world~=sample.world and rig.world:GetFullName()~=sample.world:GetFullName() then return nil end
    s.pawn,s.pc=sample.pawn,sample.pc
    if rig.family then
        s.stage="avatar_family_owner"
        if not same(sample.pc,rig.pc) or not same(sample.pawn,rig.pawn)
            or not sample.pc:IsLocalPlayerController() or not same(sample.pc.Pawn,sample.pawn) then return nil end
        s.family,s.familyRig=true,rig
    end
    local asset,lower,outfit
    if sample.murphy then
        s.stage="murphy_not_resident"
        asset,lower,outfit=uniform()
    else
        s.stage = "body_not_resident"
        for _,name in ipairs({"SK_Robocop_Body", "SK_RoboCop"}) do
            asset = resolve("/Game/Meshes/Characters/Robocop/"..name.."."..name)
            if asset then break end
        end
    end
    if not asset then return nil end
    s.stage = "avatar_reflection"
    local actorClass, meshClass = engine("Actor"), engine("PoseableMeshComponent")
    if not (actorClass and meshClass and engine("Actor:AddComponentByClass")
        and engine("Actor:K2_DestroyActor") and engine("Actor:K2_SetActorLocationAndRotation")
        and engine("PoseableMeshComponent:GetBoneTransformByName")
        and engine("PoseableMeshComponent:SetBoneTransformByName")
        and engine("PoseableMeshComponent:SetBoneScaleByName")) then return nil end
    local updated = engine("SkinnedMeshComponent:SetSkinnedAssetAndUpdate")
    if not updated and not engine("SkinnedMeshComponent:SetSkeletalMesh") then
        s.stage = "avatar_mesh_api"
        return nil
    end
    s.stage = "avatar_spawn"
    local actor = sample.world:SpawnActor(actorClass, {X=sample.x,Y=sample.y,Z=sample.z}, {Pitch=0,pitch=0,Yaw=0,Roll=0})
    if not valid(actor) or actor == sample.pawn then return nil end
    s.actor, s.world = actor, sample.world
    actor:SetActorEnableCollision(false)
    s.stage = "avatar_component"
    local hasSource, source = pcall(function() return sample.pawn.Mesh end)
    if hasSource then s.source = source end
    if not visual(s,"mesh",meshClass,asset,updated) then return nil end
    if lower and not visual(s,"legs",meshClass,lower,updated) then return nil end
    local b = bind(s)
    if not b then return nil end
    if outfit then
        print(("[RCVR2] MURPHY uniform=%s ankle=%.1f fingers=%d\n"):format(outfit,
            s.gait.l.foot.p.z-s.base,s.digits and (#s.digits.l.digits+#s.digits.r.digits) or 0))
    end
    local ok,mode=pcall(addFill,s,b)
    if not ok and s.fill then pcall(function() s.fill:SetVisibility(false,false) end) end
    pcall(function() print("[RCVR2] FILL "..tostring(mode).."\n") end)
    s.eyes = rig.components
    local handle = {bind=b, actor=actor, mesh=s.mesh,legs=s.legs,murphy=outfit~=nil,family=s.family,
        digits=s.digits,fill=ok and mode=="on",gait=s.gait}
    owned[handle] = s
    return handle
end

function M.create(sample, rig, half)
    local s = {writes={}, masked={}, counts={},stage="avatar_world",half=half}
    local ok, handle = pcall(build, s, sample, rig)
    if ok and handle then return handle end
    release(s)
    return nil, s.stage
end

-- The game camera bobs or lags behind the capsule on stairs. Stabilize the
-- visual floor only, compensating the tracked wrists in component space so
-- the barrel and hands remain in the same world pose. Ignore large camera
-- offsets during a shot change or teleport.
local function plant(s,pose,z)
    if not s.half then return end
    local goal=z-s.half-s.base
    local dz=pose.origin.z-goal
    if math.abs(dz)<.05 or math.abs(dz)>15 then return end
    pose.origin.z=goal
    for _,side in ipairs(sides) do
        local arm=pose[side]
        arm.hand.p.z=arm.hand.p.z+dz
        arm.lower.p.z=arm.lower.p.z+.5*dz
        if arm.cuff then arm.cuff.p.z=arm.cuff.p.z+.9*dz end
    end
end

-- Called once per fresh IK sample, BEFORE the equipment update, so the open
-- tray, pickup volume and right thigh share this exact frame's transform.
local function advance(s,pawn,pose,packet)
    if not (valid(pawn) and valid(s.legs or s.mesh)) then return end
    -- The camera lease exposes shot only between base() and render() on
    -- this game tick. Never carry the capsule over to another pose.
    local shot=packet.family and s.familyRig and s.familyRig.shot
    local x,y,z
    if shot and shot.pawn==pawn and shot.capsuleX~=nil then
        x,y,z=shot.capsuleX,shot.capsuleY,shot.capsuleZ
    else
        local root=pawn:K2_GetActorLocation()
        x,y,z=root.X,root.Y,root.Z
    end
    if not (finite(x) and finite(y) and finite(z)) then
        s.walkNs=nil
        s.resetFn(s.gait)
        return
    end
    plant(s,pose,z)
    local ns=packet.ns
    if s.walkNs then
        local d=s.delta
        d.x,d.y,d.z=x-s.px,y-s.py,z-s.pz
        local dt=(ns-s.walkNs)*1e-9
        s.walkFn(s.gait,dt,d,pose.yaw)
        if not s.loggedStep and s.gait.moving and s.gait.lift>3 then
            s.loggedStep=true
            print(string.format("[RCVR2] GAIT moving speed=%.1f lift=%.1f\n",
                math.sqrt(d.x*d.x+d.y*d.y)/dt,s.gait.lift))
        end
    end
    s.px,s.py,s.pz,s.walkNs=x,y,z,ns
end

function M.walk(handle,pawn,pose,packet)
    local s=owned[handle]
    if not s or not s.gait or s.walkFailed then return end
    local ok,why=pcall(advance,s,pawn,pose,packet)
    if not ok then
        s.walkFailed=true
        pcall(s.resetFn,s.gait)
        print("[RCVR2] GAIT stopped "..tostring(why).."\n")
    end
end

local function check(p)
    if type(p)~="table" or not vector(p.origin) or not finite(p.yaw) then return false end
    for _,side in ipairs(sides) do
        local arm = p[side]
        if type(arm)~="table" then return false end
        for _,id in ipairs(joints) do
            if not (id=="cuff" and arm[id]==nil) and not good(arm[id]) then return false end
        end
    end
    return true
end

-- The solver still owns the controller and the muzzle. Lean only the
-- visible firing wrist around its own pivot. The support hand, slide and
-- hand-off targets already supply their own orientation.
local function gunHand(arm,hand,held,dt)
    local v=arm.sig
    if not v then return end
    local f=held and math.min(1,v.amount+dt*12) or math.max(0,v.amount-dt*12)
    v.amount=f
    if f<=0 then return end
    local d,q,out=v.delta,hand.q,v.hand.q
    local x,y,z,w=d.x*f,d.y*f,d.z*f,1+(d.w-1)*f
    local n=1/math.sqrt(x*x+y*y+z*z+w*w)
    out.x=(q.w*x+q.x*w+q.y*z-q.z*y)*n
    out.y=(q.w*y+q.y*w+q.z*x-q.x*z)*n
    out.z=(q.w*z+q.z*w+q.x*y-q.y*x)*n
    out.w=(q.w*w-q.x*x-q.y*y-q.z*z)*n
    v.hand.p=hand.p
    return v
end
local function update(s, pose, packet,weapon)
    s.stage = "avatar_stale"
    if not valid(s.world) or not valid(s.actor) or not valid(s.mesh)
        or (s.legs and not valid(s.legs)) then return false end
    if s.family and (not valid(s.pc) or not same(s.pc.Pawn,s.pawn)
        or not same(s.pawn.Mesh,s.source)) then return false end
    s.stage = "avatar_pose"
    if not check(pose) then return false end
    local o = pose.origin
    s.stage = "avatar_move"
    -- A stationary HMD still produces floating point noise. Unreal can
    -- return false for an unchanged transform. Cache only applied poses
    -- so a long sequence of small steps accumulates correctly.
    if not s.x or math.abs(s.x-o.x)+math.abs(s.y-o.y)+math.abs(s.z-o.z)>.003
        or math.abs((pose.yaw-s.yaw+180)%360-180)>.004 then
        if s.actor:K2_SetActorLocationAndRotation({X=o.x,Y=o.y,Z=o.z},
            {Pitch=0,pitch=0,Yaw=pose.yaw,Roll=0},false,{},true) ~= true then
            local at=s.actor:K2_GetActorLocation()
            local rot=s.actor:K2_GetActorRotation()
            if math.abs(at.X-o.x)+math.abs(at.Y-o.y)+math.abs(at.Z-o.z)>.02
                or math.abs(((rot.Yaw or rot.yaw)-pose.yaw+180)%360-180)>.02 then return false end
        end
        s.x,s.y,s.z,s.yaw=o.x,o.y,o.z,pose.yaw
    end
    s.stage = "avatar_bones"
    if s.legs and s.digits and packet then
        local dt=s.lastNs and math.max(0,math.min(.1,(packet.ns-s.lastNs)*1e-9)) or 1/72
        local lead=weapon and weapon.held and not weapon.carry and not weapon.spinning and weapon.side
        s.lead=lead
        s.left=gunHand(s.digits.l,pose.left.hand,lead=="l",dt)
        s.right=gunHand(s.digits.r,pose.right.hand,lead=="r",dt)
    else
        s.left,s.right,s.lead=nil,nil,nil
    end
    -- Host solves shoulders with the same displacement. Write parents
    -- first so a new lean never displaces a tracked hand or the thigh.
    local lean=packet and packet.lean or 0
    local refresh=not s.family or not s.shown or lean~=s.lean
    if lean~=s.lean then
        lowerLight(s,lean)
        for _,j in ipairs(s.spine) do
            local p=j.transform.Translation
            p.X,p.Y=j.p.x+s.sx*lean*j.weight,j.p.y+s.sy*lean*j.weight
            s.mesh:SetBoneTransformByName(j.key,j.transform,space)
        end
        s.lean=lean
    end
    -- This private poseable mesh stores local bones, while the host gives
    -- us component-space targets. A write to a parent invalidates every
    -- descendant even if its own target is identical. Bind order is
    -- upper, lower, hand, optional cuff for each arm. Never use a motion
    -- threshold here, or the support hand can drift off a moving gun.
    local dirty
    for _,w in ipairs(s.writes) do
        if w.id=="upper" then dirty=refresh end
        local arm=w.id=="hand" and s[w.side] or pose[w.side]
        local j = arm[w.id]
        if j then
            local p, q = w.out.Translation, w.out.Rotation
            local x,y,z=p.X,p.Y,p.Z
            local scale=w.axis and w.out.Scale3D[w.axis]
            p.X, p.Y, p.Z = j.p.x, j.p.y, j.p.z
            -- Absolute component-space writes restore the original hand
            -- scale before finger evaluation, even on a stretched arm.
            if w.from then extend(w,arm,p) end
            if dirty or not w.written or x~=p.X or y~=p.Y or z~=p.Z
                or q.X~=j.q.x or q.Y~=j.q.y or q.Z~=j.q.z or q.W~=j.q.w
                or (w.axis and scale~=w.out.Scale3D[w.axis]) then
                q.X, q.Y, q.Z, q.W = j.q.x, j.q.y, j.q.z, j.q.w
                s.mesh:SetBoneTransformByName(w.key, w.out, space)
                w.written,dirty=true,true
            end
        else
            w.written=nil
        end
    end
    if not s.shown then
        s.stage = "avatar_visibility"
        s.mesh:SetHiddenInGame(false,false)
        s.mesh:SetVisibility(true,false)
        if s.legs then
            s.legs:SetHiddenInGame(false,false)
            s.legs:SetVisibility(true,false)
        end
        s.shown = true
        if s.family then
            s.stage="avatar_family_mask"
            if not hideSource(s) then return false end
        elseif not pcall(hideSource,s) then restore(s) end
    end
    if s.family and packet and not (packet.armInput or packet.preview or weapon) then
        -- During a brief loss of controller input the stock barrel must
        -- not reappear at the centre of either eye.
        local item=stockWeapon(s)
        local m=item and item.WeaponMesh
        if not route(s,"stockGun",valid(m) and m or nil) then unroute(s,"stockGun") end
    end
    return true
end

local function fingers(s,pose,packet,w)
    local dt=s.lastNs and math.max(0,math.min(.1,(packet.ns-s.lastNs)*1e-9)) or 1/72
    s.lastNs=packet.ns
    local d,g=s.digits,s.grasp
    d.l.last,d.r.last=s.left or pose.left,s.right or pose.right
    local l=d.l.wallNs==packet.ns and d.l.wallPlan or
        g.plan(d.l,packet.leftGrip,{index=packet.leftTrigger},dt,false,false)
    local r=d.r.wallNs==packet.ns and d.r.wallPlan or
        g.plan(d.r,packet.rightGrip,{index=packet.rightTrigger},dt,false,false)
    if w then
        if w.leftPlan then l=w.leftPlan(l) or l end
        if w.rightPlan then r=w.rightPlan(r) or r end
        -- Robocop rests on the blade. Murphy indexes on the frame until
        -- the trigger moves. Only change the visual curl, never the input.
        local plan=s.lead=="l" and l or s.lead=="r" and r
        if type(plan)=="table" and (not plan.gesture or plan.gesture=="murphyBrace") then
            local raw=w[s.lead] and w[s.lead].index or
                (s.lead=="l" and packet.leftTrigger or packet.rightTrigger) or 0
            local pull=math.max(0,math.min(1,(raw-.08)/.50))
            plan.index=.42+.58*pull*pull*(3-2*pull)
        end
    end
    g.flex(d,"l",l,dt)
    g.flex(d,"r",r,dt)
    d.l.last,d.r.last=pose.left,pose.right
end

local function wallCheck(s,bind,pose,ns,samples)
    local t=math.rad(pose.yaw)
    local function localPoint(p)
        local x,y=p.x-pose.origin.x,p.y-pose.origin.y
        return {x=x*math.cos(t)+y*math.sin(t),y=y*math.cos(t)-x*math.sin(t),z=p.z-pose.origin.z}
    end
    for side,sample in pairs(samples) do
        if sample.ns==ns then
            local b,cur=bind[side],pose[side]
            local raw,target=localPoint(sample.raw),localPoint(sample.target)
            local bone=position(s.mesh:GetBoneTransformByName(b.hand.key,space).Translation)
            local reach=distance(cur.upper.p,cur.hand.p)
            local limit=distance(b.upper.p,b.lower.p)+distance(b.lower.p,b.hand.p)
            print(("[RCVR2] WALL %s %s offset=%.2f reach=%.2f rest=%.2f ikErr=%.2f boneErr=%.2f\n")
                :format(side,sample.part or "palm",distance(raw,target),reach,limit,
                    distance(target,cur.hand.p),distance(cur.hand.p,bone)))
        end
    end
end

function M.apply(handle, pose, packet,w)
    local s = owned[handle]
    if not s then return false,"avatar_inactive" end
    local ok, done = pcall(update,s,pose,packet,w)
    if not ok or not done then
        hide(s)
        return false,s.stage
    end
    if packet and s.digits and not pcall(fingers,s,pose,packet,w) then
        if not w or not pcall(fingers,s,pose,packet) then
            s.digits,s.grasp,handle.digits=nil,nil,nil
        end
    end
    if handle.wallSample then
        pcall(wallCheck,s,handle.bind,pose,packet and packet.ns,handle.wallSample)
        handle.wallSample=nil
    end
    -- Read back once per grip transition. No per-frame bone reads.
    local grip=w and w.held and (w.supported and "two" or w.side)
    if grip and s.lastGrip~=grip then
        pcall(function()
            local key=s.bind or handle.bind
            for i,side in ipairs(sides) do
                local b=key[side]
                local bone=position(s.mesh:GetBoneTransformByName(b.hand.key,space).Translation)
                local point=pose[side].hand.p
                local reach=distance(pose[side].upper.p,point)
                local limit=distance(b.upper.p,b.lower.p)+distance(b.lower.p,b.hand.p)
                local palm=w[side=="left" and "l" or "r"]
                local c=palm and palm.pickup
                if c then
                    local t=math.rad(pose.yaw)
                    local x,y=c.x-pose.origin.x,c.y-pose.origin.y
                    print(string.format("[RCVR2] WRIST %s %s ctrl=(%.1f,%.1f,%.1f) target=(%.1f,%.1f,%.1f) bone=(%.1f,%.1f,%.1f) reach=%.1f rest=%.1f err=%.2f\n",
                        grip,side,x*math.cos(t)+y*math.sin(t),y*math.cos(t)-x*math.sin(t),c.z-pose.origin.z,
                        point.x,point.y,point.z,bone.x,bone.y,bone.z,reach,limit,distance(point,bone)))
                end
            end
        end)
    end
    s.lastGrip=grip
    return true,nil,s.digits and (#s.digits.l.digits+#s.digits.r.digits) or 0
end

function M.destroy(handle)
    local s = owned[handle]
    if not s then return true end
    owned[handle] = nil
    handle.mesh,handle.legs,handle.actor=nil,nil,nil
    return release(s)
end

return M
