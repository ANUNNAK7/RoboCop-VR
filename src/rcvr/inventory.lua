-- Map a controller gesture to a single native inventory command. The game
-- remains authoritative about item availability, animation and resources.
local Inventory={}
-- Disable automatic reload only on the current manual-gesture item.
function Inventory.manual(alt,p,item,enable)
    if not (alt and (alt.shotgun or alt.detachable or alt.manual) and item and p.live(item))
        or p.flag(item,"bActorIsBeingDestroyed")==true then return end
    if enable and p.flag(item,"bCanAutoReload")==true then
        local id=p.name(item)
        if id and pcall(function()item.bCanAutoReload=false end) then alt.restore=id end
    elseif not enable and alt.restore and p.name(item)==alt.restore and p.flag(item,"bCanAutoReload")==false then
        pcall(function()item.bCanAutoReload=true end)
        alt.restore=nil
    end
end
-- These are the game's existing insert notifies, on ShotgunWeapon and
-- Rifle respectively. The native item owns both the clip and the reserve.
-- A void return alone is never a receipt. Do not retry a delivered notify
-- with a second full reload when a shell is refused or reserve is empty.
function Inventory.insert(p,pawn,item,shell,before,capacity)
    if not (p.live(pawn) and p.live(item) and p.field(pawn,"Weapon")==item)
        or p.flag(item,"bActorIsBeingDestroyed")==true then return nil,"item changed" end
    if p.flag(item,"bIsReloading")==true then return nil,"native busy" end
    if type(before)~="number" or before<0 or before%1~=0
        or p.field(item,"CurrentAmmoInClip")~=before then return nil,"clip changed" end
    if not capacity and p.field(item,"GetAmmoPerClip") then
        capacity=p.try(function()return item:GetAmmoPerClip()end)
    end
    if type(capacity)=="number" and capacity>0 and before>=capacity then return before,"already full" end
    local method=shell and "OnShellInsert" or "OnMagazineInsert"
    if not p.field(item,method) then return nil,"unavailable" end
    local ok=pcall(function()
        if shell then item:OnShellInsert() else item:OnMagazineInsert() end
    end)
    if not p.live(item) or not p.live(pawn) or p.field(pawn,"Weapon")~=item
        or p.flag(item,"bActorIsBeingDestroyed")==true then return nil,"item changed" end
    local after=p.field(item,"CurrentAmmoInClip")
    if type(after)=="number" and after>before then
        return after,shell and "native shell" or "native magazine"
    end
    return nil,ok and "unchanged" or "rejected"
end
local function near(a,b,r)
    return a and b and (a.x-b.x)^2+(a.y-b.y)^2+(a.z-b.z)^2<=r*r
end
local I={x=0,y=0,z=0,w=1}
local function anchor(x,y,z)return {p={x=x,y=y,z=z},q=I}end
-- All measured points are in the right-hand fit. Convert them back to
-- mesh space once for placement on the actual (possibly trimmed) model.
local function landmark(alt,G,id,pose,world,t)
    if world and alt.fit then return G.place(world,G.relative(alt.fit,t)) end
    if id=="l" then
        local a=alt.fit and alt.fit.p
        local b=alt.leftFit and alt.leftFit.p
        local p=t.p
        if a and b then p.x,p.y,p.z=p.x+b.x-a.x,p.y+b.y-a.y,p.z+b.z-a.z
        else p.y=-p.y end
    end
    return G.place(pose,t)
end
local function socket(alt,G,pose,id,world)
    local v=alt.magPoint
    -- In a side-fed receiver the token's nose (+Z), its insertion path
    -- and the initial ejection velocity all use the same rotated frame.
    if v and alt.feedRoll then
        local p=anchor(v.x,v.y,v.z)
        p.q=alt.feedRoll
        return landmark(alt,G,id,pose,world,p)
    end
    local narrow=alt.pistol or alt.profile and alt.profile.group=="compact"
    local z=narrow and -7 or -4
    local p=anchor(v and v.x or alt.port,v and v.y or alt.volume.centre,
        v and math.max(-11,math.min(z,v.z-2)) or z)
    return landmark(alt,G,id,pose,world,p)
end
local function clearPick(alt)
    alt.pick,alt.spare,alt.hand,alt.ready,alt.grabbing,alt.weight=nil,nil,nil,nil,nil,nil
    alt.free,alt.grasp,alt.rackStyle,alt.rackFace=nil,nil,nil,nil
    alt.portHint,alt.slideHint,alt.insertion,alt.staged,alt.shift,alt.spring=nil,nil,nil,nil,nil,nil
    alt.retryState,alt.credited=nil,nil
end
-- Ejection is a physics-only token. It never credits a new inventory slot.
function Inventory.eject(alt,G,M,id,pose,dt,press,floor,cast,world)
    local b=alt.drop
    if b then
        b.age=b.age+dt
        if b.age>2 then alt.drop=nil
        elseif not b.rest then
            local nextPose,v=M.advance(b.pose,b.velocity,b.spin,dt)
            local hit=nextPose and cast and cast(b.pose,nextPose)
            if not nextPose then alt.drop=nil
            elseif hit then
                b.pose=M.blend(b.pose,nextPose,hit.t)
                b.rest=true
            elseif nextPose.p.z<=floor+3 then
                b.pose=nextPose;b.pose.p.z=floor+3;b.rest=true
            else b.pose,b.velocity=nextPose,v end
        end
    end
    if not press or not (id and pose and pose.p and pose.q) then return end
    if alt.empty then
        clearPick(alt)
        alt.empty=nil
        return true
    end
    if alt.pick and alt.pick.elapsed then return end
    local start=world and alt.seatFrame and G.place(world,alt.seatFrame) or socket(alt,G,pose,id,world)
    local n=G.axes(start.q).up
    alt.empty,alt.retryState=true,nil
    alt.drop={age=0,pose=start,velocity={x=-n.x*60,y=-n.y*60,z=-30-n.z*60},spin={x=3,y=6,z=-1}}
    return false
end
-- Minimal input-only path for callers without a world-space pose solver.
local function basicStep(alt,dt,side,off,pack,pose,blocked)
    local s=alt.pick
    if not s or s.side~=side then s={side=side};alt.pick=s end
    local press=off and off.index or 0
    if blocked or not side or not pose or not pack or not off or off.reserved or off.grip
        or off.sceneBlocked or not off.p or dt<=0 or dt>.055 or s.prev and not near(s.prev,off.p,50) then
        alt.pick=nil
        return
    end
    s.prev=off.p
    if not s.elapsed then
        if press<.22 then s.armed=true end
        if not s.armed or press<.55 then return end
        s.armed=false
        if not near(off.p,pack,35) then return end
        s.elapsed=0
        s.start=off.p
    end
    s.elapsed=s.elapsed+dt
    if s.elapsed>3 then alt.pick=nil;return end
    if not near(off.p,pack,40) or not near(s.start,off.p,17) then s.away=true end
    local hand=side=="r" and "l" or "r"
    s.ready=s.away and near(off.p,pose.p,s.ready and 25 or 21) or false
    if press<.22 then
        alt.pick,alt.spare=nil,nil
        local insert=s.ready and s.elapsed>=.09 or false
        if insert then alt.empty=nil end
        return nil,nil,insert
    end
    return hand,s.ready
end
-- Shotgun inventory uses a staged VR gesture, separate from generic
-- active items. Never author ammunition, consume inventory or fake a hit.
function Inventory.cancel(alt)
    alt.returnHand=nil
    clearPick(alt)
    alt.carry,alt.shell,alt.pump,alt.other=nil,nil,nil,nil
    alt.localShell,alt.prevPalm=nil,nil
    alt.latch,alt.full,alt.lost=nil,nil,nil
    -- Dropping an item or losing tracking cancels a carried token. Neither
    -- puts an ejected magazine back into the same equipped item.
    alt.drop,alt.nearest=nil,nil
end
-- The host knows whether the equipped item acknowledged a request. Keep
-- a one-use description of the completed gesture, never a native reference.
-- Do not replay a command: the player still has to pull the highlighted part.
function Inventory.retry(alt)
    local r=alt and alt.retryState
    if not r then return false end
    alt.retryState=nil
    if r.class~=alt.class or alt.taken==false or alt.primary and alt.primary~=r.side
        or alt.empty or alt.staged or alt.spare or alt.carry or alt.pick and alt.pick.elapsed then return false end
    if alt.shotgun and r.shells then
        alt.staged,alt.latch=r.shells,true
        alt.other=r.side=="r" and "l" or "r"
        alt.pump,alt.prevPalm,alt.shift=nil,nil,nil
    elseif alt.detachable and not r.shells then
        clearPick(alt)
        alt.pick={side=r.side,elapsed=0,input=true,grip=true}
        alt.staged=1
    else return false end
    return true
end
-- The test-036 Bullpup reported weapon_loader and weapon_flap. Read only
-- the named joints found by Support on equip, never from a per-frame trace.
-- Validate the pivots against the receiver before trusting the location.
local function portMarker(alt,G,mesh,i,top,gate)
    local key=mesh:GetBoneName(i-1)
    local v=mesh:GetSocketTransform(key,2).Translation
    -- Some authored moving bones are weighted from the model origin.
    -- Keep the real key for animation but use a profile position to guide.
    if top and v.X*v.X+v.Y*v.Y+v.Z*v.Z<=.001 then return nil,key end
    local p=G.place(alt.fit,anchor(v.X,v.Y,v.Z)).p
    local edge=top and math.min((alt.span or 30)+2,39) or gate and math.min(alt.span or 31,31) or 22
    local rear=gate and alt.profile and alt.profile.group=="bullpup" and p.x<0
    if p.x>=-26 and p.x<=edge
        and math.abs(p.y-alt.volume.centre)<(top and 9 or 5) and math.abs(p.z)<(rear and 22 or 16)
        and v.X*v.X+v.Y*v.Y+v.Z*v.Z>.001 then return p,key end
end
local sliders={weapon_top=true,weapon_zamek=true,weapon_slide=true,weapon_bolt=true,bolt=true,slide=true,
    weapon_slider=true,slider=true,weapon_reload_rot=true,
    weapon_charging_handle=true,charging_handle=true}
local seated=anchor(4.1,0,3.6)
seated.q={x=0,y=math.sqrt(.5),z=0,w=math.sqrt(.5)}
function Inventory.bindPort(alt,G,mesh)
    alt.portSource,alt.portPoint=alt.feedKey or (alt.magPoint and "magazine" or "profile"),nil
    alt.feedRoll,alt.shellEnd=nil,nil
    -- Some authored slides pivot about the mesh root, well away from
    -- the moving handle. Use the measured contact, in the same muzzle
    -- frame as the support grip, only on the matching model.
    alt.leverPoint,alt.leverFace=nil,nil
    local grip=alt.detachable and alt.profile and alt.profile.lever
    local u=grip and alt.socket and alt.socket.p
    if u and alt.fit and math.abs(math.sqrt(u.x*u.x+u.y*u.y+u.z*u.z)-grip.muzzle)<1.1 then
        local origin=alt.fit.p
        alt.leverPoint={x=origin.x+grip.x,y=origin.y+grip.y,z=origin.z+grip.z}
        if math.abs(grip.y)>1 then alt.leverFace=grip.y<0 and -1 or 1 end
    end
    if alt.magPoint and alt.profile and (alt.profile.group=="compact" or alt.profile.group=="heavy") then
        local lateral=alt.magPoint.y-alt.volume.centre
        -- Sterling Mk 6 has a lateral magazine pivot 9.48 cm from the
        -- centreline. A grip-mounted compact magazine stays vertical.
        if math.abs(lateral)>6 and math.abs(lateral)<18 then
            local r=math.sqrt(.5)
            alt.feedRoll={x=lateral<0 and -r or r,y=0,z=0,w=r}
        end
    elseif alt.magPoint and (alt.class=="WP_HKG11_C" or alt.feedKey) then
        -- Cartridge holders and the G11 feed along the barrel. The
        -- G11's long magazine enters from the front above the receiver.
        local r=math.sqrt(.5)
        alt.feedRoll={x=0,y=alt.class=="WP_HKG11_C" and -r or r,z=0,w=r}
    end
    if not (alt.bones and mesh and mesh.GetSocketTransform and mesh.GetBoneName) then return end
    if not alt.shotgun then
        if not alt.detachable then return end
        for i,name in ipairs(alt.bones) do
            if sliders[name] then
                local ok,p,k=pcall(portMarker,alt,G,mesh,i,true)
                if ok and k then
                    local q=alt.fit.q
                    alt.slideAxis=G.axes({x=-q.x,y=-q.y,z=-q.z,w=q.w})
                    alt.slidePoint,alt.slideSource,alt.slideKey=p,name,k
                    return
                end
            end
        end
        return
    end
    local loader,flap,insert,shell
    for i,name in ipairs(alt.bones) do
        if name=="weapon_bullet" and alt.class=="WP_ShotgunRemington_C" then
            local ok,seat=pcall(portMarker,alt,G,mesh,i,false,true)
            if ok and seat then
                -- The older receiver has a chamber bone but no named
                -- mouth. Keep the shell axis under that chamber.
                insert,shell={x=seat.x-3.5,y=seat.y,z=seat.z-4.1},seat
            end
        end
        if name=="weapon_loader" or name=="weapon_flap" or name=="weapon_ammoinsert" or name=="weapon_ammoshell01" then
            local ok,p=pcall(portMarker,alt,G,mesh,i,false,name~="weapon_loader")
            if ok and p then
                if name=="weapon_ammoinsert" then insert=p
                elseif name=="weapon_ammoshell01" then shell=p
                elseif name=="weapon_loader" then loader=p
                else flap=p end
            end
        end
    end
    -- SK_Mossberg500 has a dedicated opening and a separate first shell.
    -- Preserve the opening exactly. Animate towards the latter only if
    -- it belongs to the same short feed path in the fitted weapon frame.
    if insert then
        alt.portPoint,alt.portSource=insert,alt.class=="WP_ShotgunRemington_C" and "weapon_bullet" or "weapon_ammoinsert"
        if shell and near(shell,insert,11) and shell.x>=insert.x and shell.z>insert.z and math.abs(shell.y-insert.y)<2 then
            alt.shellEnd=anchor(shell.x-insert.x,shell.y-insert.y,shell.z-insert.z)
            alt.shellEnd.q=seated.q
        end
        return
    end
    local p=loader or flap
    if not p then return end
    alt.portSource=loader and "weapon_loader" or "weapon_flap"
    if loader and flap and near(loader,flap,12) then
        p={x=(loader.x+flap.x)*.5,y=(loader.y+flap.y)*.5,z=math.min(loader.z,flap.z)}
        alt.portSource="weapon_loader+weapon_flap"
    end
    if not loader and alt.profile and alt.profile.group=="bullpup" and p.x<0 then
        -- On SK_MossbergBullPulp the hinge sits 2.48 cm off centre.
        -- Its height (14.04) matches the three shell bones (13.96).
        -- Align the end of the seating animation with that feed tube.
        p.y,p.z=alt.volume.centre,p.z-3.6
    else
        -- Conventional lower loading port. Keep a buried pivot visible
        -- beneath the receiver.
        p.z=math.max(-10,math.min(p.z-.6,alt.volume[3].z0-2))
    end
    alt.portPoint=p
end
local function portPose(alt,G,id,pose,world)
    local v=alt.volume
    local m=alt.portPoint
    local t=m and anchor(m.x,m.y,m.z) or anchor(alt.port or 8,v.centre,v[3].z0-2)
    return landmark(alt,G,id,pose,world,t)
end
local function pumpPose(alt,G,id,pose,world)
    local k,v=alt.contact,alt.volume
    return landmark(alt,G,id,pose,world,anchor(alt.forward,k and k.y or v.centre,k and k.z or v[3].z0-2))
end
local function smooth(t)
    t=math.max(0,math.min(1,t))
    return t*t*(3-2*t)
end
local function blend(a,b,t)
    local p,r=a.p,b.p
    local u,v=a.q,b.q
    local s=u.x*v.x+u.y*v.y+u.z*v.z+u.w*v.w<0 and -t or t
    local x,y,z,w=(1-t)*u.x+s*v.x,(1-t)*u.y+s*v.y,(1-t)*u.z+s*v.z,(1-t)*u.w+s*v.w
    local inv=1/math.sqrt(x*x+y*y+z*z+w*w)
    return {p={x=p.x+(r.x-p.x)*t,y=p.y+(r.y-p.y)*t,z=p.z+(r.z-p.z)*t},
        q={x=x*inv,y=y*inv,z=z*inv,w=w*inv}}
end
-- Save the displayed grip relative to the tracking pose. During release,
-- follow the controller and fade the correction, including finger curl.
-- Do not feed this display pose back into next frame's gesture detection.
function Inventory.rememberPalm(alt,G,h)
    local r=alt.palmCache
    if not r then
        r={class=alt.class,profile=alt.profile,dimensions=alt.dimensions}
        alt.palmCache=r
    end
    r.free,r.grasp,r.start,r.age=alt.free,alt.grasp,alt.weight or 1,0
    r.rackStyle,r.rackFace=alt.rackStyle,alt.rackFace
    r.offset=G.relative(h,alt.hand)
    alt.returnHand=r
end
function Inventory.releasePalm(alt,G,dt,id,h,goal)
    local r=alt.returnHand
    if not r then return goal end
    if dt<=0 or dt>.055 or r.free~=id or h.sceneBlocked or h.reserved or h.grip or r.age+dt>=.105 then
        alt.returnHand=nil
        return goal
    end
    r.age=r.age+dt
    local w=1-smooth(r.age/.105)
    r.weight=r.start*w
    return blend(goal or h,G.place(h,r.offset),w),r
end
local pinch={l=anchor(7.6,4,3.2),r=anchor(7.6,-4,3.2)}
local pockets={l=anchor(7.7,3.9,1.3),r=anchor(7.7,-3.9,1.3)}
local function pocket(alt,G,side)
    return G.reloadPocket and G.reloadPocket(side,alt.profile and alt.profile.token,alt.class) or pockets[side]
end
pinch.l.q={x=0,y=math.sin(math.pi/8),z=0,w=math.cos(math.pi/8)}
pinch.r.q=pinch.l.q
-- The virtual cylinder's nose is +Z. Approach the highlighted opening
-- from below, then rotate and translate along the displayed model's +X.
local mouth=anchor(-2.7,0,-2.35)
mouth.q={x=0,y=math.sin(math.rad(26)),z=0,w=math.cos(math.rad(26))}
local function unwind(alt,take)
    take.insert,take.entry,take.align=nil,nil,nil
    take.mouth,take.alignTime,take.seat=nil,nil,nil
    take.focus,take.dwell,take.startY=nil,nil,nil
    alt.insertion=nil
end
function Inventory.pause(alt,G,off)
    alt.returnHand=nil
    alt.rackStyle,alt.rackFace=nil,nil
    alt.pump,alt.prevPalm,alt.shift,alt.portHint,alt.slideHint,alt.ready=nil,nil,nil,nil,nil,nil
    alt.hand,alt.grasp,alt.grabbing,alt.weight,alt.free,alt.spring=nil,nil,nil,nil,nil,nil
    if alt.pick then
        unwind(alt,alt.pick)
        alt.pick.prev,alt.pick.drag,alt.pick.input=nil,nil,true
        alt.pick.grip=true
        if alt.spare then
            local pad=pocket(alt,G,alt.pick.side=="r" and "l" or "r")
            alt.spare=off and off.p and off.q and G.place(off,pad) or nil
        end
    end
    if alt.carry then
        unwind(alt,alt.carry)
        alt.localShell=pinch[alt.other]
        alt.shell=off and alt.localShell and G.place(off,alt.localShell) or nil
    end
end
-- Leave a shell visible between the index and thumb after a tap. A fresh
-- trigger edge at the shoulder can only take the next one after insertion.
local function portDistance(p,minX,maxX)
    local x=math.max(minX,math.min(maxX,p.x))
    return math.sqrt((p.x-x)^2+p.y^2+p.z^2)
end
-- Pooled token dimensions in reload_visual.lua. Local +Z is the end that
-- meets the guide. Never use a controller hidden behind a wall to seat it.
local tips={short=4.75,long=6.5,curved=6.5,spare=5.8,box=5.5,round=5.65,tube=8,cell=6.5}
local function slidePose(alt,G,id,pose,world)
    local lever=alt.leverPoint
    if lever then return landmark(alt,G,id,pose,world,anchor(lever.x,lever.y,lever.z)) end
    local v=alt.volume
    local k=alt.slidePoint
    local h=v[1] and v[1].z1 or 8
    local t=anchor(k and k.x or math.min(alt.pistol and 6 or 11,(alt.span or 30)*.42),
        k and k.y or v.centre,math.max(h+.4,k and k.z or h))
    return landmark(alt,G,id,pose,world,t)
end
local function rebound(alt,dt)
    local spring=alt.spring
    if not spring then return end
    spring.age=spring.age+dt
    alt.shift=spring.start*(1-smooth(spring.age/.085))
    if spring.age>=.085 then alt.shift,alt.spring=nil,nil end
end
local function rack(alt,G,dt,s,h,pose,world,edge,grip,invalid)
    local base=slidePose(alt,G,s.side,pose,world)
    local d=G.relative(base,h).p
    local drag=s.drag
    local ping
    if not drag and not invalid and (edge or grip) and portDistance(d,-6,6)<20 then
        local style,face=G.rackStyle(d,alt.free,grip,alt.leverFace)
        drag={start=d,grip=grip,age=0,style=style,face=face}
        s.drag,alt.spring,alt.shift,ping=drag,nil,nil,true
    end
    if drag then
        local start=drag.start
        local dx=start.x-d.x
        local down=drag.grip and s.grip or not drag.grip and s.input
        local safe=not invalid and ((d.z-start.z)^2+(d.y-start.y)^2<=17^2 and dx>=-9 and dx<=31
            or drag.back and (not down or near(d,start,43)))
        drag.age=drag.age+dt
        if safe then
            alt.shift=math.min(G.slideTravel,math.max(0,dx))
            if not drag.back and dx>=G.slideTravel*.83 then drag.back,ping=true,true end
        end
        if not safe or not down or drag.age>4 then
            local shift=alt.shift or 0
            s.drag=nil
            if safe and drag.back and not down then
                clearPick(alt)
                alt.retryState={class=alt.class,side=s.side}
                alt.shift,alt.spring=shift,{age=0,start=shift}
                return nil,false,true,true
            end
            alt.spring={age=0,start=shift}
        end
    end
    alt.slideHint=G.place(base,anchor(-(alt.shift or 0),0,0))
    if s.drag then
        alt.rackStyle,alt.rackFace=s.drag.style,s.drag.face
        local pad=G.topGrip and G.topGrip(alt.free,alt.rackStyle,alt.rackFace) or anchor(0,alt.free=="l" and -1.5 or 1.5,4.6)
        alt.grabbing,alt.grasp,alt.weight=true,"top",smooth(s.drag.age/.085)
        alt.hand=blend(h,G.place(alt.slideHint,pad),alt.weight)
        return alt.free,true,false,ping
    end
    return nil,false,false,ping
end
-- The input corridor stays generous even with a small visual marker.
-- Near-centre approaches catch immediately. Peripheral ones must settle
-- under the port in model space before the animation starts.
local function catch(s,dt,palm,d)
    if s.entry then
        if d<21 and math.abs(palm.y-s.startY)<10 and palm.z<13 then return true end
        s.focus,s.dwell=nil,nil
        return false
    end
    if d<13 and math.abs(palm.y)<12 and palm.z<11 then return true end
    if d>=19 or math.abs(palm.y)>15 or palm.z>5 then
        s.focus,s.dwell=nil,nil
        return false
    end
    if not near(palm,s.focus,4) then s.focus,s.dwell=palm,0 end
    s.dwell=s.dwell+dt
    return s.dwell>=.18
end
function Inventory.step(alt,dt,side,off,pack,pose,blocked,G,M,world)
    if not G then return basicStep(alt,dt,side,off,pack,pose,blocked) end
    alt.rackStyle,alt.rackFace=nil,nil
    alt.spare,alt.hand,alt.ready,alt.grabbing,alt.weight,alt.grasp,alt.free=nil,nil,nil,nil,nil,nil,nil
    alt.portHint,alt.slideHint,alt.insertion=nil,nil,nil
    if blocked or not (side and pose and pose.q and pack and off and off.p and off.q)
        or off.reserved or not (dt>0 and dt<=.055) then
        clearPick(alt)
        return
    end
    local s=alt.pick
    if not s or s.side~=side then
        if s then clearPick(alt) end
        s={side=side,input=true,grip=true}
        alt.pick=s
    end
    rebound(alt,dt)
    local index=(off.index or 0)>=(s.input and .25 or .55)
    local edge,grip=index and not s.input,off.grip and not s.grip
    s.input,s.grip=index,off.grip==true
    local invalid=off.sceneBlocked or s.prev and not near(s.prev,off.p,52)
    s.prev=off.p
    local other=side=="r" and "l" or "r"
    if alt.staged then
        alt.free=other
        return rack(alt,G,dt,s,off,pose,world,edge,grip,invalid)
    end
    local shoulder=near(off.p,pack,41) or near(off.intent,pack,41)
    if not s.elapsed then
        if not index then s.armed=true end
        if not (s.armed and index and shoulder) or off.grip or off.sceneBlocked then
            if alt.empty then alt.portHint=socket(alt,G,pose,side,world) end
            return
        end
        s.start,s.elapsed,s.armed=off.p,0,nil
        alt.nearest,alt.retryState=nil,nil
    end
    -- Release away from the guide keeps the token: users often tap the
    -- trigger once. Reselect at the shoulder after an expired gesture.
    s.elapsed=s.elapsed+dt
    if s.elapsed>9 then clearPick(alt);return end
    if not shoulder or not near(s.start,off.p,16) then s.away=true end
    local port=socket(alt,G,pose,side,world)
    local raw=G.place(off,pocket(alt,G,other))
    local part=G.relative(port,raw)
    local height=alt.dimensions and alt.dimensions.tip or tips[alt.profile.token] or 5.5
    local tip=G.place(part,anchor(0,0,height)).p
    local palm=G.relative(port,off).p
    local d=math.min(portDistance(tip,-4,4),portDistance(part.p,-4,4),portDistance(palm,-4,4))
    alt.portHint,alt.free,alt.weight,alt.grasp=port,other,smooth(s.elapsed/.08),"carry"
    if s.away and not invalid then
        alt.nearest=math.min(alt.nearest or d,d)
        alt.ready=d<26
    end
    if alt.ready then
        s.align=math.min(1,(s.align or 0)+dt/.065)
        -- A long stick or side magazine may already be partly through
        -- the opening. Do not yank it back by its entire length to start
        -- the insertion. Keep the same entry in receiver space once caught.
        local z=-height-.6
        if alt.dimensions then z=math.max(z,math.min(-4.3,part.p.z-1.6)) end
        local mouth=s.mouth or anchor(0,0,z)
        local guided=s.entry or blend(part,mouth,.27*smooth((22-d)/10)*smooth(s.align))
        if s.elapsed>=.09 and catch(s,dt,palm,d) then
            if not s.entry then
                s.entry,s.startY,s.mouth=guided,palm.y,mouth
                local p=guided.p
                local span=math.sqrt(p.x*p.x+p.y*p.y+(p.z-z)^2)
                s.alignTime=alt.dimensions and math.max(.06,math.min(.11,span/170)) or .055
                s.seat=world and alt.seatFrame and G.relative(port,G.place(world,alt.seatFrame)) or anchor(0,0,0)
            end
            s.insert=(s.insert or 0)+dt
            -- Longer magazines spend more time on the rail. The final
            -- pose is the same one used for ejection and the visible well.
            local feed=math.min(.152,.075+math.max(0,height-6.5)*.007)
            alt.insertion=math.min(1,s.insert/(s.alignTime+feed))
            if s.insert<s.alignTime then guided=blend(s.entry,mouth,smooth(s.insert/s.alignTime))
            else guided=blend(mouth,s.seat,smooth((s.insert-s.alignTime)/feed)) end
            if alt.insertion>=1 then
                local cycle=alt.detachable and (alt.empty or alt.slideKey or alt.magKey)
                alt.empty,alt.spare,alt.portHint,alt.insertion,alt.ready,alt.grasp,alt.weight=nil,nil,nil,nil,nil,nil,nil
                if cycle then
                    alt.staged=1
                    alt.slideHint=slidePose(alt,G,side,pose,world)
                    return nil,false,false,true
                end
                clearPick(alt)
                return nil,false,true,true
            end
        else s.entry,s.insert,s.mouth,s.seat=nil,nil,nil,nil end
        alt.spare=G.place(port,guided)
        alt.hand=G.place(alt.spare,G.relative(raw,off))
    else
        unwind(alt,s)
        alt.spare=raw
    end
    return other,alt.ready,false
end
function Inventory.shellStep(alt,G,dt,id,h,pack,pose,cancel,limit,world)
    alt.grasp,alt.free,alt.weight,alt.hand=nil,nil,nil,nil
    local other=id=="r" and "l" or "r"
    local prev=alt.other
    alt.shell,alt.ready,alt.shift,alt.full=nil,nil,nil,nil
    alt.insertion,alt.portHint,alt.slideHint=nil,nil,nil
    local input=h and h.index or 0
    if cancel or not id or not pack or not pose or not h or h.reserved or not h.p or dt<=0 or dt>.055 then
        Inventory.cancel(alt)
        return
    end
    if prev~=other then
        Inventory.cancel(alt)
        alt.other=other
        if prev and input>=.22 then alt.latch=true end
    end
    local jump=alt.prevPalm and not near(alt.prevPalm,h.p,52)
    alt.prevPalm=h.p
    local pulse
    local shoulder=near(h.intent,pack,39) or near(h.p,pack,39)
    if input<.22 then alt.latch=nil end
    if not alt.carry and not alt.latch and input>=.55 and shoulder and not h.grip then
        if (alt.staged or 0)<limit then
            alt.carry,alt.pump,alt.latch,pulse={age=0,start=h.p},nil,true,true
            alt.nearest,alt.retryState=nil,nil
        else
            alt.full=not alt.staged
        end
    end
    local take=alt.carry
    -- Let the player locate the port on an empty weapon before reaching
    -- for a shell. The arm is still free to interact or support the gun.
    if not take and not alt.staged and alt.capacity and limit>0 and limit==alt.capacity then
        alt.portHint=portPose(alt,G,id,pose,world)
    end
    if take then
        take.age=take.age+dt
        local raw=G.place(h,pinch[other])
        local part=raw
        if not shoulder or not near(take.start,h.p,16) then take.away=true end
        if take.age>5 or (alt.staged or 0)>=limit then alt.carry=nil;return end
        local port=portPose(alt,G,id,pose,world)
        local token=G.relative(port,part)
        local tip=G.place(token,anchor(0,0,alt.dimensions and alt.dimensions.tip or 3.89)).p
        -- Keep the tested palm corridor when a mesh supplies no usable
        -- opening. With a joint, measure around the visible guide itself.
        local x=alt.port or 8
        local lo,hi=alt.portPoint and -5 or -3-x,alt.portPoint and 5 or 17-x
        local d=math.min(portDistance(G.relative(port,h).p,lo,hi),portDistance(token.p,lo,hi),portDistance(tip,lo,hi))
        if take.away and not jump and not h.sceneBlocked then
            alt.nearest=math.min(alt.nearest or d,d)
            alt.ready=d<20
        end
        if h.grip and not alt.ready then alt.carry=nil;return end
        -- A player examining an unfamiliar receiver needs the guide the
        -- entire time a shell is in hand, even while looking for the port.
        alt.portHint=port
        if alt.ready then
            take.align=math.min(1,(take.align or 0)+dt/.055)
            local guided=blend(token,mouth,.48*smooth((20-d)/7)*smooth(take.align))
            if d<(take.entry and 17 or 14) and take.age>=.09 then
                take.entry=take.entry or guided
                take.insert=(take.insert or 0)+dt
                alt.insertion=math.min(1,take.insert/.11)
                if take.insert<.046 then guided=blend(take.entry,mouth,smooth(take.insert/.046))
                else guided=blend(mouth,alt.shellEnd or seated,smooth((take.insert-.046)/.064)) end
                if alt.insertion>=1 then
                    alt.carry,alt.ready,alt.portHint,alt.insertion=nil,nil,nil,nil
                    alt.staged=(alt.staged or 0)+1
                    alt.slideHint=pumpPose(alt,G,id,pose,world)
                    return nil,false,true
                end
            else take.entry,take.insert=nil,nil end
            part=G.place(port,guided)
        else unwind(alt,take) end
        alt.shell=part
        alt.grasp,alt.free,alt.weight="shell",other,smooth(take.age/.065)
        if alt.ready then alt.hand=G.place(part,G.relative(raw,h)) end
        return other,false,pulse
    end
    if not alt.staged then return end
    local at=pumpPose(alt,G,id,pose,world)
    alt.slideHint=at
    if jump or h.sceneBlocked or not h.grip then alt.pump=nil;return end
    local localHand=G.relative(at,h).p
    if not alt.pump then
        if near(h.p,at.p,23) then alt.pump={start=localHand.x} end
        return nil,false,alt.pump~=nil
    end
    local drag=alt.pump
    if not near(h.p,at.p,35) then alt.pump=nil;return end
    local delta=drag.start-localHand.x
    local shift=math.min(12.5,math.max(0,delta))
    alt.shift=shift
    alt.slideHint=G.place(at,anchor(-shift,0,0))
    if not drag.back and delta>=7 then drag.back=true;pulse=true end
    if drag.back and delta<=2 then
        local count=alt.staged
        Inventory.cancel(alt)
        alt.other=other
        alt.retryState={class=alt.class,side=id,shells=count}
        return nil,true,true
    end
    return nil,false,pulse
end
return Inventory
