-- Route two physical gestures to the game's single equipped slot. Keep
-- operating on the real inventory actor only after its class has changed.
local Hip,Shoulder,G,Motion=require("holster"),require("shoulder"),require("grasp"),require("motion")
-- Match the equipment packet lifetime. The 0.0.49 solvers accept shorter
-- integration steps, even when the real controller sample is still valid.
local H={maxInterval=.12,maxStep=.055}
local state
-- Preserve only a dock receipt through a short recreate. Never retain UE objects,
-- tracked hands, pending draws or a velocity across a lost camera sample.
local parked
local function live(v) return v and v:IsValid() end
local function same(a,b) return a==b or live(a) and live(b) and a:GetAddress()==b:GetAddress() end
function H.current(pawn)
    local item=pawn.Weapon
    if live(item) then return item end
    local slot=pawn.WeaponComponent
    if live(slot) and slot.GetCurrentWeapon then
        -- bNoWeaponInsteadOfNull is required by UE4SS. An empty slot must
        -- return nil rather than the game's WP_NoWeapon placeholder.
        item=slot:GetCurrentWeapon(false)
        if live(item) then return item end
    end
end
local function log(line) print("[RCVR2] HOLSTER "..line.."\n") end
local function v(x,y,z) return {x=x,y=y,z=z} end
local function add(a,b,k) return v(a.x+k*b.x,a.y+k*b.y,a.z+k*b.z) end
local function gap(a,b) return math.sqrt((a.x-b.x)^2+(a.y-b.y)^2+(a.z-b.z)^2) end
local function transform(p,q,scale)
    return {Translation={X=p.x,Y=p.y,Z=p.z},Rotation={X=q.x,Y=q.y,Z=q.z,W=q.w},
        Scale3D=scale or {X=1,Y=1,Z=1}}
end
local pistol="WP_BerettaAuto9_C"
local function smooth(t)
    t=math.max(0,math.min(1,t))
    return t*t*(3-2*t)
end
-- Copy UE4SS's borrowed result into Lua before the next component call.
local function bind(body)
    local mesh=body.mesh
    local names=body.digits and body.digits.keys or {}
    local keys=setmetatable({}, {__index=function(t,k)
        if names[k] then
            local key=FName(names[k])
            rawset(t,k,key)
            return key
        end
    end})
    local bridge,socket={},{}
    function bridge:GetBoneTransformByName(key,space)
        local src=mesh:GetBoneTransformByName(key,space)
        local p,q,s=src.Translation,src.Rotation,src.Scale3D
        local t=transform(v(p.X,p.Y,p.Z),{x=q.X,y=q.Y,z=q.Z,w=q.W},s and {X=s.X,Y=s.Y,Z=s.Z})
        if key==keys.weapon_leg then socket.key,socket.t=key,t end
        return t
    end
    function bridge:SetBoneTransformByName(key,t,space) mesh:SetBoneTransformByName(key,t,space) end
    local b=body.bind
    local hip=Hip.new(bridge,keys,{right=b.rightAxis,head=b.head,gait=body.gait or {}})
    if hip.tray then
        -- Hip.new solves the six armour sections before the slide. Keep
        -- its stationary trigger volume and tested full-extension location.
        -- The slide and socket get their own timing, after the armour.
        local slide=table.remove(hip.joints)
        hip.slide=slide
        local tip=add(add(hip.p,hip.tray,1),hip.out,hip.stroke)
        if hip.anchor=="weapon_leg" and socket.t then
            socket.p,socket.q=add(tip,slide.travel,-1),hip.q
            hip.socket=socket
        end
        hip.outward=slide.travel.x*hip.out.x+slide.travel.y*hip.out.y
        hip.reach=add(slide.travel,hip.out,-hip.outward)
    end
    log(("bind %s panels=%d travel=%.1f slide=%s socket=%s"):format(
        hip.anchor,#hip.joints,hip.stroke,tostring(hip.slide~=nil),tostring(hip.socket~=nil)))
    return hip
end

-- Only move bones on the capture avatar. Both use the same component-space
-- displacement, so their bind offset stays rigid through the entire stride.
local function setJoint(hip,j,frame,travel)
    local pose=G.place(frame,{p=add(j.p,travel,1),q=j.q})
    local p,q=pose.p,pose.q
    local a,b=j.t.Translation,j.t.Rotation
    a.X,a.Y,a.Z=p.x,p.y,p.z
    b.X,b.Y,b.Z,b.W=q.x,q.y,q.z,q.w
    hip.mesh:SetBoneTransformByName(j.key,j.t,1)
    return pose
end
local function carriage(hip)
    if not hip.slide or not hip.delta then return end
    if hip.last==hip.phase and hip.leg==hip.delta and hip.offset==hip.shift then return end
    -- First clear the seam, then bring the grip forward. On closing the
    -- slide retracts into the thigh before the armour finishes closing.
    local out=smooth((hip.phase-.16)/.76)
    local reach=smooth((hip.phase-.34)/.66)
    local travel=add(add(v(0,0,0),hip.out,hip.outward*out),hip.reach,reach)
    local frame={p=hip.shift,q=hip.delta}
    local dock=setJoint(hip,hip.slide,frame,travel)
    if hip.socket then dock=setJoint(hip,hip.socket,frame,travel) end
    hip.localDock=dock
    hip.last,hip.leg,hip.offset=hip.phase,hip.delta,hip.shift
end
local function bodyRoot(ctx)
    if ctx.tracked then return ctx.tracked.root end
    local y=math.rad(ctx.pose.yaw)*.5
    return {p=ctx.pose.origin,q={x=0,y=0,z=math.sin(y),w=math.cos(y)}}
end
local function updateSlot(s,ctx,hand)
    local hip,pose=s.hip,ctx.pose
    local slot=hip:update(ctx.dt,pose.origin,pose.yaw,nil,hand,"home","r",nil,s)
    if not hip.slide or hip.amount==0 and not hip.localDock then return slot end
    carriage(hip)
    if hip.amount==0 then hip.localDock=nil;return slot end
    if hip.amount==1 then return slot end
    return G.place(bodyRoot(ctx),hip.localDock)
end
local function shut(hip)
    hip:close()
    carriage(hip)
    hip.localDock=nil
end
local function close(s)
    if not s then return end
    if not s.murphy and s.hip.amount>0 and live(s.body.mesh) then pcall(shut,s.hip) end
    s.hipNear,s.opened,s.pressed,s.draw,s.request,s.ready,s.dock=nil,nil,nil,nil,nil,nil,nil
    s.trigger,s.grip,s.mask,s.lock=nil,nil,nil,nil
    Shoulder.reset(s.shoulder)
end
function H.reset()
    local s=state
    state=nil
    close(s)
end
function H.suspend()
    local s=state
    if not s then return end
    -- Sample edges anew after a tracking gap. Keep the actual slot, any
    -- game-confirmed switch in progress, and the thigh animation.
    s.trigger,s.grip,s.edge,s.draw,s.drawSpin=nil,nil,nil,nil,nil
    s.leftGrip,s.leftMask,s.drawSide,s.nearHand=nil,nil,nil,nil
    Shoulder.reset(s.shoulder)
end
local function zone(s,near)
    s.hipNear=near
    if not near then
        if s.opened then log("close") end
        s.opened,s.pressed=nil,nil
    elseif s.edge and not s.opened then
        s.mask=true
        if s.allowHip then s.opened,s.pressed=true,true end
    end
    return s.opened==true
end
local function create(ctx)
    local b=ctx.body
    if ctx.s.murphy then
        -- Both police uniforms already have the same empty leather pocket.
        -- No powered tray, extra components or writes to Murphy's skeleton.
        return {body=b,murphy=true,hip={amount=1,open=false,phase=0},shoulder={},token=ctx.p.token}
    end
    return {body=b,hip=bind(b),hipZone=zone,
        rig={shown=true,r={}},shoulder={},token=ctx.p.token}
end
-- Story restrictions are rechecked synchronously on each action. An
-- in-progress equip can legitimately have no current weapon for a few ticks.
-- L04 keeps the Robocop slot disabled even after the visible service SIG
-- loads. Require both references to the live sidearm and active control.
function H.officer(s,item)
    if not s.murphy or not live(item) or item.bHidden~=false or item.bActorIsBeingDestroyed==true
        or item:GetClass():GetFName():ToString()~="WP_SigSauer_MetaHuman_C" then return false end
    local pawn=s.pawn
    local slot=pawn.WeaponComponent
    return pawn.bInputEnabled==true and pawn.bIsLocalViewTarget~=false and same(pawn.Weapon,item)
        and live(slot) and slot.GetCurrentWeapon and same(slot:GetCurrentWeapon(false),item)
end
local function permitted(ctx,slot,item)
    local pawn,pc=ctx.s.pawn,ctx.s.pc
    return live(slot) and live(item) and item.bIsReloading~=true
        and (not slot:IsNoWeaponModeEnabled() and slot:HasWeaponEquipped() or H.officer(ctx.s,item))
        and not (slot.IsEquipingWeapon and slot:IsEquipingWeapon())
        and not (slot.IsReloading and slot:IsReloading())
        and not (slot.IsShooting and slot:IsShooting())
        and pawn.bInputEnabled~=false and pawn.bIsLocalViewTarget~=false
        and live(pc) and pc.bShowMouseCursor~=true and pc.bIsPaused~=true
        and pc.bCinematicMode~=true and pc.bInCinematicMode~=true
        and pawn.bInCinematicMode~=true and same(pawn.Controller,pc)
        and pc:IsLocalPlayerController() and not pc:IsLookInputIgnored()
        and same(pc:GetViewTarget(),pawn) and same(H.current(pawn),item)
end
-- A sequence can briefly expose the old weapon actor while the component
-- is equipping a new slot. Never request NextWeapon to restore a grip.
function H.canResume(s,ctx,item)
    if not s or s.block or s.request or not same(s.item,item) then return false end
    local wc=ctx.s.pawn.WeaponComponent
    return permitted(ctx,wc,item) and (not wc.GetCurrentWeapon or same(wc:GetCurrentWeapon(false),item))
end
function H.resume(s,w,side)
    s.initial,s.draw,s.drawSpin,s.returning=nil,nil,nil,nil
    if not side then return end
    s.dock=nil
    if s.murphy then parked=nil end
    w.alt.primary,w.alt.taken,w.alt.remaining=side,nil,2
    w.resume,w.sceneSide=true,side
    -- Treat a squeeze carried through the cut as a continuing grip.
    w[side]={grip=true}
    log("resume "..w.nativeClass.." "..side)
end
-- Normal and Assault share the same belt in mesh space (right = -X).
-- Its mouth is at (-19,0,111) cm and tapers to (-22,0,88). The SIG's
-- +Y bore runs 17.6 cm along its slide, 7.8 cm above the grip origin.
-- Angle it out six degrees and leave the grip exposed towards the rear.
local belt=G.hand({palm_world=v(-19.4,-5.7,113),axes={x=1,y=0,z=-.105,up=v(0,1,0)}})
local function beltStep(s,ctx,item,w,hand,rising,wc,released)
    if s.class~="WP_SigSauer_MetaHuman_C" and s.class~="WP_SigSauer_C" then return s end
    if not live(wc) or not item then s.block=true;return s end
    local root=bodyRoot(ctx)
    local sn,cs=root.q.z,root.q.w
    s.slot=G.place(root,belt)
    -- solveAvatar pulls the uniform back 13-26 cm as the player looks
    -- down. Keep the SIG in the real pocket, but accept a squeeze between
    -- the pocket and the player's physical hip. The long axis is ALS +Y,
    -- not headset yaw. Don't expand the zone across the abdomen or chest.
    local at,eye=s.slot.p,ctx.eyes[1]
    local fx,fy=-2*sn*cs,cs*cs-sn*sn
    local span=math.max(0,math.min(25,(eye.x-at.x)*fx+(eye.y-at.y)*fy-5))
    -- One physical pocket. Use the wrist of the actual holder when
    -- returning, and accept a deliberate cross-body draw with the left.
    local p=ctx.p
    local prev=s.leftGrip
    local tracked=not p.leftLost and ctx.eyes[4] and not (w and w.leftBlocked)
    local leftGrip=tracked and p.leftGrip>=(prev and .34 or .56)
    s.leftGrip=leftGrip
    local leftEdge=leftGrip and prev==false
    local left=tracked and w and (w.held and w.side=="l" or not w.held and leftEdge and not s.grip)
    local sideKey=left and "l" or "r"
    local holding=left and leftGrip or not left and s.grip
    if left then
        hand=ctx.eyes[4]
        rising,released=leftEdge,prev==true and not leftGrip
    end
    if s.nearHand~=sideKey then s.hipNear=nil;s.nearHand=sideKey end
    local dx,dy,dz=hand.x-at.x,hand.y-at.y,hand.z-at.z
    local forward=dx*fx+dy*fy
    local side=dx*fy-dy*fx
    local reach=forward-math.max(0,math.min(span,forward))
    local high=dz-math.max(-10,math.min(0,dz))
    local radius=s.hipNear and 21 or 18
    s.hipNear=side<12 and (reach*reach+side*side+high*high<radius*radius)
    local busy=ctx.blockDraw==true or ctx.blockDraw==sideKey or p.questWheel or p.a or p.b or p.x or p.y
    s.returning,s.drawSide=nil,nil
    if not w then
        -- Let weapon.lua bind the real actor even with both grips released.
        -- A story lock or a busy right hand leaves it safely on the belt.
        s.dock=true
        local recent=parked and parked.token==p.token and p.ns>=parked.ns
            and p.ns-parked.ns<2000000000 and parked.actor==item:GetAddress()
            and parked.owner==ctx.s.pawn:GetAddress()
        if not recent then parked=nil end
        s.initial=not recent and not busy and permitted(ctx,wc,item)
        s.sigAddress,s.ownerAddress=item:GetAddress(),ctx.s.pawn:GetAddress()
    elseif w.held and w.side==sideKey and not holding and not w.carry
        and not w.supported and not w.reloadHand then
        -- If the starting two-second grace expires untouched, park it
        -- instead of dropping the only sidearm at the spawn point.
        s.returning=w.alt.taken and s.hipNear or not w.alt.taken
            and (w.alt.remaining or 2)<=math.min(ctx.dt,H.maxStep)+.00001
    elseif rising and s.hipNear and not busy and not w.held and (s.dock or w.sim.mode=="free")
        and permitted(ctx,wc,item) then
        -- Recover a thrown SIG only on an explicit fresh belt squeeze.
        -- There is still just one weapon actor and one magazine.
        s.dock,s.draw,s.drawSide=true,s.now,sideKey
    end
    if released and w and w.held and w.side==sideKey and w.pose then
        local gun=w.pose.p
        log(("Murphy release d=%.1f hand=(%.1f,%.1f,%.1f) gun=(%.1f,%.1f,%.1f) belt=(%.1f,%.1f,%.1f) near=%s return=%s"):format(
            gap(hand,at),hand.x,hand.y,hand.z,gun.x,gun.y,gun.z,at.x,at.y,at.z,tostring(s.hipNear),tostring(s.returning)))
    end
    if s.initial and s.trigger or s.draw and not left and s.trigger then s.mask=true end
    if p.leftLost or p.leftTrigger<.14 then s.leftMask=nil
    elseif left and s.draw and p.leftTrigger>=.53 then s.leftMask=true end
    return s
end
local function switch(s,ctx,item,hip)
    local p,pawn=ctx.p,ctx.s.pawn
    local label=hip and "hip" or "shoulder"
    if not hip then
        local hud=pawn.FPPHudWidget
        local box=live(hud) and hud.SecondaryWeaponBox
        if live(box) and box.IsVisible and not box:IsVisible() then
            s.lock=true
            log("shoulder empty")
            return
        end
    end
    s.request={hip=hip,untilNs=p.ns+1700000000}
    s.lock=true
    log(label.." request from "..s.class)
    if not pawn.NextWeapon or pawn:NextWeapon()==false then
        s.request=nil
        log(label.." rejected")
    end
end
local function step(ctx,item,w)
    local p,eye,hand=ctx.p,ctx.eyes and ctx.eyes[1],ctx.eyes and ctx.eyes[5]
    if not (p.armInput and not p.preview and eye and hand and live(ctx.body.mesh)
        and ctx.dt>=.001 and ctx.dt<=H.maxInterval) then
        if state then H.reset() end
        return
    end
    if state and (state.body~=ctx.body or state.token~=p.token
        or (state.murphy==true)~=(ctx.s.murphy==true)) then H.reset() end
    if not state then state=create(ctx) end
    local s=state
    s.now=p.ns
    local grip=p.rightGrip>=(s.grip and .34 or .56)
    local trigger=p.rightTrigger>=(s.trigger and .14 or .53)
    local rising=grip and s.grip==false
    local released=not grip and s.grip==true
    s.edge=trigger and s.trigger==false
    s.trigger,s.grip=trigger,grip
    if not trigger then s.mask=false end
    if not grip then s.lock=false;s.draw=nil end
    s.recover,s.block,s.pressed=nil,nil,nil
    local wc=ctx.s.pawn.WeaponComponent
    local waiting=s.request
    if not same(item,s.item) then
        s.item=item
        s.class=item and item:GetClass():GetFName():ToString()
        if s.murphy then s.initial,s.draw,s.hipNear=nil,nil,nil end
        -- A closed thigh holster leaves both hands free for punches,
        -- grabbing an NPC and the data spike, even immediately after loading.
        s.dock=(p.armInput and not p.preview and s.class==pistol) or nil
    end
    if s.murphy then return beltStep(s,ctx,item,w,hand,rising,wc,released) end
    local auto=s.class==pistol
    if not live(wc) or (not item and not waiting) or (s.class=="WP_NoWeapon_C" and not waiting)
        or ((waiting or s.hip.open or s.edge or rising) and wc:IsNoWeaponModeEnabled()) then
        close(s)
        s.block=true
        return s
    end
    if waiting then
        if item and s.class~="WP_NoWeapon_C" and auto==waiting.hip and wc:HasWeaponEquipped()
            and not (wc.IsEquipingWeapon and wc:IsEquipingWeapon()) then
            log("confirmed "..s.class)
            s.request,s.lock=nil,nil
            s.dock=auto
        elseif p.ns>=waiting.untilNs then
            log("timeout "..(s.class or "none"))
            s.request=nil
            s.lock=grip
        end
    end
    local claimed=ctx.blockDraw==true or ctx.blockDraw=="r"
    if claimed then s.draw=nil end
    local available=not (claimed or s.request or p.a or p.b or p.y or p.x or p.questWheel or p.leftGrip>.5 or p.leftTrigger>.32)
    local emptyHand=not (w and w.held)
    local ready=available and (rising or s.edge) and permitted(ctx,wc,item)
    s.allowHip=ready and (emptyHand or auto and not w.carry
        and w.side=="r" and not w.supported and not w.reloadHand)
    if s.edge or s.hip.open or s.hip.phase>0 or s.hipNear or rising then
        local slot=updateSlot(s,ctx,hand)
        s.slot=slot
        if s.pressed then
            log(("open %s distance=%.1f"):format(s.class,gap(hand,slot.p)))
            if auto then s.dock=emptyHand else switch(s,ctx,item,true) end
        elseif s.edge and not s.opened then
            log(("trigger distance=%.1f"):format(gap(hand,slot.p)))
        end
        if s.opened and rising and not claimed then
            s.draw=p.ns+850000000
            s.drawSpin=trigger
        end
        if s.hipNear and rising and not s.opened then s.lock=true end
    end
    if s.request then s.block=true end
    local rig=s.rig
    if rising or s.shoulder.used then
        local y=math.rad(ctx.bodyYaw or ctx.pose.yaw)
        local c,t=math.cos(y),math.sin(y)
        rig.eye,rig.r.controller=eye,hand
        rig.pack=v(eye.x-15*c+21*t,eye.y-15*t-21*c,eye.z-10)
        rig.rightPack=v(eye.x-15*c-21*t,eye.y-15*t+21*c,eye.z-10)
        -- A fist level with the face is not a reach behind the shoulder.
        local behind=(hand.x-eye.x)*c+(hand.y-eye.y)*t<=-3
        if Shoulder.step(s.shoulder,math.min(H.maxStep,ctx.dt),rig,grip,behind and not s.hipNear and not s.request
            and ready and emptyHand and not trigger) then
            if auto then
                switch(s,ctx,item,false)
                s.block=true
            else
                s.recover=true
                log("shoulder equipped "..s.class)
            end
        end
    else
        s.shoulder.rig,s.shoulder.down=rig,grip
    end
    if s.lock and emptyHand then s.block=true end
    return s
end
function H.update(ctx,item,w)
    local ok,s=pcall(step,ctx,item,w)
    if ok then return s end
    H.reset()
    log("reset "..tostring(s))
    return {block=true}
end
-- Unseat the slide vertically before turning the muzzle. Both directions
-- traverse the same path, with no slide animation on the human uniform.
local function unseat(slot,hand,t)
    local top={p=v(slot.p.x,slot.p.y,slot.p.z+14),q=slot.q}
    if t<.3 then return Motion.blend(slot,top,smooth(t/.3)) end
    return Motion.blend(top,hand,smooth((t-.3)/.7))
end
function H.park(s,w)
    if not s then return end
    if s.mask then w.r.index=0 end
    if s.leftMask then w.l.index=0 end
    if s.recover and w.sim.mode=="free" then
        w.sim:reset()
        w.alt.primary,w.alt.taken,w.alt.support="r",true,nil
    end
    -- If the player never takes the restored Auto-9, seat it quietly at
    -- the end of the grace interval. Normal grip releases still throw it.
    if w.auto9 and w.sceneSide and not w.alt.taken and not w[w.sceneSide].grip
        and (w.alt.remaining or 2)<=w.dt+.00001 then
        s.dock=true
        w.sim:reset()
        w.sceneSide,w.alt.primary,w.alt.support=nil,nil,nil
    end
    if s.murphy then
        if w.class~="WP_SigSauer_C" then return end
        if s.initial then
            s.initial,s.dock=nil,nil
            w.alt.primary,w.alt.taken,w.alt.remaining="r",nil,2
            log("Murphy SIG equipped")
            return
        end
    elseif not w.auto9 then return end
    if (s.opened or s.returning) and (w.sim.side=="r" or s.murphy and w.sim.side=="l") and not s.grip and not w.l.grip then
        s.dock=true
        -- Ease a released sidearm back into place. Never pull a
        -- stale pose across the room after tracking loss or a teleport.
        if w.pose and gap(w.pose.p,s.slot.p)<60 then
            w.stowFrom,w.stowPhase=w.pose,0
        end
        w.sim:reset()
        w.contact,w.carry=nil,nil
        w.alt.primary,w.alt.support=nil,nil
        log("stowed")
    end
    if not s.dock then return end
    if s.murphy then
        if not parked then parked={actor=s.sigAddress,owner=s.ownerAddress,token=s.token} end
        parked.ns=s.now
    end
    if w.stowFrom then
        w.stowPhase=math.min(1,w.stowPhase+w.dt/.12)
        if w.stowPhase<1 and gap(w.stowFrom.p,s.slot.p)<60 then
            s.slot=s.murphy and unseat(s.slot,w.stowFrom,1-w.stowPhase)
                or Motion.blend(w.stowFrom,s.slot,smooth(w.stowPhase))
        else
            w.stowFrom=nil
        end
    end
    local ready=(s.grip or s.drawSide=="l" and s.leftGrip) and s.draw and s.draw>=s.now and (not s.opened or s.hip.amount>=.35)
    if ready then
        s.dock,s.draw=nil,nil
        if s.murphy then parked=nil end
        w.sim:reset()
        w.alt.primary,w.alt.taken,w.alt.support=s.drawSide or "r",true,nil
        w.fromSlot,w.stowFrom=s.slot,nil
        w.drawSpin=s.drawSpin
        w.drawPhase=0
        log(s.murphy and "draw Murphy SIG" or "draw Auto-9")
        return
    end
    return true
end
function H.blend(w,dt)
    local phase=math.min(1,w.drawPhase+dt/.16)
    w.drawPhase=phase
    w.pose=w.murphy and unseat(w.fromSlot,w.pose,phase)
        or Motion.blend(w.fromSlot,w.pose,smooth(phase))
    if phase>=1 then w.fromSlot=nil end
end
return H
