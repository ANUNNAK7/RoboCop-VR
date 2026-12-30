-- Free manipulation only. Fire owns ammunition, authored reload stages,
-- sound and bone writes. All motion here is in receiver-local centimetres.
local G,Motion,Surface=require("grasp"),require("motion"),require("surface_grip")
local Rack={}
local I={x=0,y=0,z=0,w=1}
local under={l={x=.5,y=.5,z=.5,w=.5},r={x=-.5,y=.5,z=-.5,w=.5}}
local function anchor(x,y,z) return {p={x=x,y=y,z=z},q=I} end
-- Same Auto-9 frame and upper socket as reload.lua. Local +Y is the bore.
local auto=anchor(-.06113,3.8,6.41731)
auto.q={x=0,y=0,z=math.sqrt(.5),w=math.sqrt(.5)}
local function clamp(x,a,b) return math.max(a,math.min(b,x)) end
local function smooth(x) x=clamp(x,0,1);return x*x*(3-2*x) end
local function valid(f)
    if not (f and f.p and f.q) then return false end
    local p,q=f.p,f.q
    if not (p.x and p.y and p.z and q.x and q.y and q.z and q.w) then return false end
    local n=q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w
    return n>.97 and n<1.03 and p.x*p.x+p.y*p.y+p.z*p.z<math.huge
end
-- Bind once per approach. Prefer the actual lever over its inner hinge.
-- The original model's right-palm fit maps all measured points into mesh
-- space, including when the equipped model is now in the left hand.
local function bind(t,w)
    local a=t.alt or w.alt
    if not (a or t.auto) then return end
    local r={side=t.side,free=t.other,span=G.slideTravel,travel=0,weight=0,
        class=t.class,grasp="top",pistol=t.auto or a.pistol}
    if t.auto then
        r.localPose=auto
    else
        local v=a.volume or {}
        local lever=a.leverPoint
        local point=lever or a.slidePoint
        local p
        if a.shotgun then
            local c=a.contact
            p=anchor(a.forward,c and c.y or v.centre or 0,c and c.z or v[3] and v[3].z0-2 or 0)
            r.pump,r.span={back=false},12.5
            r.radius=a.profile and a.profile.radius or 4
            r.grasp=G.foreStyle(r.radius)
        elseif lever then
            p=anchor(lever.x,lever.y,lever.z)
            r.lever,r.face=true,a.leverFace
        else
            local high=v[1] and v[1].z1 or 8
            p=anchor(point and point.x or math.min(a.pistol and 6 or 11,(a.span or 30)*.42),
                point and point.y or v.centre or 0,math.max(high+.4,point and point.z or high))
        end
        if w.murphy and w.nativeClass=="WP_SigSauer_MetaHuman_C" and w.pose then
            -- Weapon_zamek in weapon_root space on the live service SIG.
            -- Place the pads on its flanks, not on the tall armour volume.
            r.localPose=anchor(0,7.348,7.658)
            r.localPose.q=auto.q
            r.officer=true
        elseif a.fit and w.pose then r.localPose=G.relative(a.fit,p)
        else
            if t.side=="l" then p.p.y=-p.p.y end
            r.localPose,r.palm=p,true
        end
    end
    return r
end

-- Give the player the same grab point used for the stroke. Old reload
-- gestures use a hinge or a generic high point on several weapons. A
-- hinge may be inside the receiver and move differently from its lever.
-- Cache only receiver-local data. Nothing here outlives the equipped slot.
function Rack.hint(t,w)
    if not t.railGuide then
        local r=bind(t,w)
        if not r then return end
        t.railGuide={palm=r.palm,pose=r.localPose}
    end
    local guide=t.railGuide
    local frame=guide.palm and w.palm or w.pose
    if valid(frame) then return G.place(frame,guide.pose) end
end

local function acquire(r,w,base,hand,d,trigger)
    local c=w.contact
    if c and c.side~=r.free then c=nil end
    if r.loading then c=nil end
    if c and c.face=="cup" then r.excluded=c;return false end
    local width=r.pump and 12 or r.lever and 5 or r.pistol and 10 or 7
    -- A hand on the barrel or stock cannot pull the receiver. Resolve
    -- this from the fixed contact even if its wrist overlaps the slide.
    if c and c.center and w.palm then
        local at=G.relative(base,G.place(w.palm,{p=c.center,q=I})).p
        if math.abs(at.x)>width+2 then r.excluded=c;return false end
    end
    local along=clamp(d.x,-width,width)
    local limit=r.loading and (r.pump and 22 or 18) or r.pump and 15 or r.lever and 14 or 12
    if (d.x-along)^2+d.y*d.y+d.z*d.z>limit^2 or math.abs(d.x)>width+(r.loading and 14 or 9) then return false end
    if r.pistol and d.z< -5 and not trigger and not r.loading then return false end
    r.start=d
    r.anchor=r.lever and 0 or along
    if r.pump then
        -- Reuse the material point and wrist roll selected by surface_grip.
        if r.loading then
            c=Surface.pump(w,hand,r.free)
            r.brace=c
        end
        local pad=c and c.pad or G.foreCenter(w.digits and w.digits[r.free],r.free,r.radius)
            or {x=6,y=(r.free=="l" and 1 or -1)*(r.radius+.5),z=-1}
        local q=c and c.q or under[r.free]
        r.y,r.z=0,0
        if c and c.center and w.palm then
            local localGrip=G.relative(base,G.place(w.palm,{p=c.center,q=q}))
            r.anchor,q=localGrip.p.x,localGrip.q
            r.y,r.z=localGrip.p.y,localGrip.p.z
        end
        local p=G.place({p={x=0,y=0,z=0},q=q},{p=pad,q=I}).p
        r.pad={p={x=-p.x,y=-p.y,z=-p.z},q=q}
    else
        r.rackStyle,r.rackFace=G.rackStyle(d,r.free,hand.grip and not trigger,r.face)
        -- On a high approach reach over the lever with the fingertips
        -- instead of crossing the entire forearm over the rear sight.
        -- Coming from the bottom leaves room for a hook under the lip.
        if r.lever and d.z>5.5 and d.z>math.abs(d.y)*.65 then
            r.rackStyle="over"
        elseif r.lever and d.z< -5 and math.abs(d.y)<8 then
            r.rackStyle="under"
        elseif r.pistol and trigger and r.rackStyle=="side" then
            r.rackStyle="pinch"
        end
        if r.officer then
            -- The short ALS fingers have their own overhand opposition.
            -- Slide the grip along the rail without snapping past either end.
            r.rackStyle="over"
            r.anchor=clamp(along,-6.1,2.4)
        end
        r.pad=G.topGrip(r.free,r.rackStyle,r.rackFace)
    end
    return true
end
local function show(r,base,hand)
    r.slide=r.travel/r.span
    r.locked=r.travel>.1
    local pose=G.place(base,anchor(r.anchor-r.travel,r.y or 0,r.z or 0))
    r.pose,r.slideHint=pose,pose
    r.hand=Motion.blend(hand,G.place(pose,r.pad),r.weight)
    if r.pump then r.pump.back=r.back==true end
    return r
end
local function home(r)
    if r.back then
        r.cycle=true
        if r.pump then r.cue="pumpHome" end
    end
    r.travel,r.back,r.engaged=0,false,false
end
local function pull(r,dx)
    r.travel=clamp(dx,0,r.span)
    if not r.back and dx>=r.span*(r.pump and .64 or .83) then
        r.back,r.eject=true,true
    end
end
local function cancel(t) t.rack=nil end

-- A constrained wrist can stop at the avatar's reach limit. Once the
-- visible hand has caught the slide, also measure the controller pair
-- in the same rotating frame. Translation of both hands cancels out.
local function controllerTravel(r,w,base,free)
    local lead=w[r.side]
    local main=lead and lead.pickup
    local off=free.pickup
    if not (main and off) or w.blocked or lead.tracked==false then
        r.raw,r.origin=nil,nil
        return
    end
    local p=G.relative({p=main,q=base.q},{p=off,q=base.q}).p
    local last=r.raw
    if not (p.x*p.x+p.y*p.y+p.z*p.z<100^2) or last and
        (p.x-last.x)^2+(p.y-last.y)^2+(p.z-last.z)^2>20^2 then
        r.raw,r.origin=nil,nil
        return
    end
    r.raw=p
    local a=r.origin
    if not a or p.x>a.x then r.origin=p;return 0 end
    local dx=a.x-p.x
    if dx<=24 and (p.y-a.y)^2+(p.z-a.z)^2<=math.min(13^2,4+dx*dx*2) then return dx end
end
local function abort(t,r,reason)
    r.reason=reason
    t.charge=nil
end

-- Once the game has already accepted the insert, no further inventory
-- changes belong to this stroke. Read the actual controller relative to
-- the moving receiver. Its travel drives the full visible mechanical
-- span, including on a short rail or when the real elbows reach a limit.
-- Returns a single cycle edge, never a live-round extraction edge.
function Rack.charge(t,ctx,w,free,loading)
    local r=t.charge
    if not (loading or r and r.sealed) then t.charge=nil;return end
    if not valid(free) or free.tracked==false or free.reserved or free.sceneBlocked or free.busy
       or w.carry or w.spinning or w.held==false or (w.side and w.side~=t.side)
       or not ctx.dt or ctx.dt<=0 or ctx.dt>.12 then t.charge=nil;return end
    local trigger=(free.index or 0)>=(r and r.trigger and .24 or .52)
    local down=free.grip or trigger
    if not r and not down then return end
    if not r then
        r=bind(t,w)
        if not r then return end
        r.loading=true
    end
    local frame=r.palm and w.palm or w.pose
    if not valid(frame) then t.charge=nil;return end
    local base=G.place(frame,r.localPose)
    local d=G.relative(base,free).p
    if not r.start then
        if not acquire(r,w,base,free,d,trigger) then return end
        t.charge,r.age,r.trigger=r,0,trigger
    end
    -- Keep contact when the supporting fingers take over from the
    -- trigger, or vice versa. Fire masks the insertion trigger separately.
    r.trigger=trigger
    local held=down
    local jump=r.last and (d.x-r.last.x)^2+(d.y-r.last.y)^2+(d.z-r.last.z)^2>26^2
    r.last,r.cue,r.cycle,r.returnCue=d,nil,false,nil
    if jump then return abort(t,r,"jump") end
    r.age=r.age+ctx.dt
    if not r.release and not r.sealed then r.weight=smooth(r.age/.064) end
    local dx=r.start.x-d.x
    local drift=(d.y-r.start.y)^2+(d.z-r.start.z)^2
    if r.sealed then
        if loading then t.charge=nil;return end
        if r.release or not held or drift>15^2 or math.abs(dx)>13 then
            if not r.release then r.from,r.strength,r.release=r.travel,r.weight,0 end
            r.release=r.release+ctx.dt
            local k=1-smooth(r.release/(r.pump and .095 or .064))
            r.travel,r.weight=r.from*k,r.strength*k
            if k<=0 then t.charge=nil;return end
        end
        return show(r,base,free)
    end
    -- Permit the ordinary overrun after a full pull, especially at
    -- 40-60 Hz, but reject tracking gaps and sideways swipes.
    local outside=dx< -12 or dx>36 or drift>(r.back and 24 or 18)^2
    if outside then
        if not r.back then return abort(t,r,"outside") end
        -- The hand continued out of the grip *after* reaching the rear
        -- stop. Let go of the mechanism instead of undoing a valid pull.
        held=false
    end
    if dx<0 and not r.back then r.start=d;dx=0 end
    local raw=controllerTravel(r,w,base,free)
    if r.assisted and not raw and not r.raw then return abort(t,r,"controller-gap") end
    if raw and raw>dx and drift<13^2 then
        dx=raw
        r.assisted=true
    end
    local reach=r.pump and 4 or r.pistol and 2.7 or 3
    local homeward=r.pump and 2.4 or 1.65
    r.peak=math.max(r.peak or 0,dx)
    -- A pull can continue past the physical stop by many centimetres.
    -- Follow the reversal at that stop, not the original world position.
    local returning=r.peak-dx
    local amount=r.back and 1-clamp(returning/homeward,0,1) or clamp(dx/reach,0,1)
    r.travel=r.span*amount
    -- An unusually fast rail can reach the rear stop before the 64 ms
    -- closure ramp. Keep the palm seated through the reversal on pistols,
    -- levers and pump handles alike.
    r.weight=math.max(r.weight,smooth(r.peak/reach))
    if not r.sounded and dx>=.55 then
        r.sounded,r.cue=true,r.pump and "pumpBack" or "rack"
    end
    if dx>=reach then r.back=true end
    -- Sample button-up before letting go: the stop can be crossed on
    -- this very packet. A held return and a release both chamber once.
    if r.back and (not held or returning>=homeward) then
        r.cycle,r.sealed,r.back=true,true,false
        if r.pump then
            if r.cue then r.returnCue="pumpHome" else r.cue="pumpHome" end
        end
        if held then
            r.travel=0
            if r.pump then t.charge=nil end
        else
            r.from,r.strength,r.release=r.travel,r.weight,0
        end
    elseif not held then
        return abort(t,r,"short")
    end
    return show(r,base,free)
end

-- nil while probing. Once latched, the returned table is reused. Consume
-- cue/eject/cycle in this tick. Holding a closed slide is not a fire lock.
function Rack.step(t,ctx,w,free,enabled)
    local r=t.rack
    local dt=ctx.dt
    if not enabled or not (dt and dt>0 and dt<=.16) or not valid(free)
        or free.sceneBlocked or free.reserved or free.busy or free.tracked==false
        or w.carry or w.spinning or w.held==false or w.side and w.side~=t.side
        or r and (r.side~=t.side or r.free~=t.other or r.class~=t.class) then return cancel(t) end
    local trigger=(free.index or 0)>=(r and r.trigger and .22 or .52)
    local down=trigger or free.grip
    -- At low frame rates an entire pull can fall between squeeze and
    -- release. A valid previous probe is required even on this fast path.
    if not down and not (r and (r.active or r.start)) then return cancel(t) end
    r=r or bind(t,w)
    if not r then return end
    -- A surface grip is fixed for its lifetime. Skip all transforms for
    -- an unchanging support point already known to be outside the zone.
    if not r.active then
        if r.excluded and r.excluded==w.contact then return end
        if r.contact~=w.contact then
            r.contact,r.excluded,r.last,r.start=w.contact,nil,nil,nil
        end
    end
    local frame=r.palm and w.palm or w.pose
    if not valid(frame) then return cancel(t) end
    local base=G.place(frame,r.localPose)
    local d=G.relative(base,free).p
    if r.last and (d.x-r.last.x)^2+(d.y-r.last.y)^2+(d.z-r.last.z)^2>18^2 then
        return cancel(t)
    end
    t.rack,r.last,r.trigger=r,d,trigger
    r.cue,r.eject,r.cycle=nil,false,false
    if not down and not r.active then
        -- A passive brace, crossing hand or short pull cannot extract.
        if not r.start or r.excluded or r.contact then return cancel(t) end
        local dx=r.start.x-d.x
        local drift=(d.y-r.start.y)^2+(d.z-r.start.z)^2
        if dx<r.span*(r.pump and .64 or .83) or dx>r.span+8
            or drift>math.min(8^2,.64*dx*dx) then return cancel(t) end
        pull(r,dx)
        r.active,r.engaged,r.weight=true,true,1
        r.cue=r.pump and "pumpBack" or "rack"
        r.release,r.from,r.strength=0,r.travel,1
        return show(r,base,free)
    end
    if not down or r.release then
        if not r.release then
            -- The final tracked sample can reach the stop and release
            -- the controller button at once, especially at low FPS.
            local dx=r.start.x-d.x
            if r.engaged and dx>r.travel and dx<=r.span+8
                and (d.y-r.start.y)^2+(d.z-r.start.z)^2<9^2 then pull(r,dx) end
            r.release,r.from,r.strength=0,r.travel,r.weight
        end
        r.release=r.release+dt
        local k=1-smooth(r.release/(r.pump and .125 or .085))
        r.travel,r.weight=r.from*k,r.strength*k
        if k<=0 then home(r);t.rack=nil end
        return show(r,base,free)
    end
    local threshold=trigger and 1.25 or r.pump and 1.75 or 1.5
    if not r.active then
        if not r.start or d.x>r.start.x or
            (d.y-r.start.y)^2+(d.z-r.start.z)^2>math.max(1,(r.start.x-d.x)^2) then
            if not acquire(r,w,base,free,d,trigger) then r.start=nil end
            return
        end
        if r.start.x-d.x<threshold then return end
        r.active,r.age=true,0
    end
    local dx=r.start.x-d.x
    if dx< -7 or dx>r.span+18 or (d.y-r.start.y)^2+(d.z-r.start.z)^2>13^2 then
        return cancel(t)
    end
    r.age=r.age+dt
    r.weight=smooth(r.age/.075)
    if not r.engaged and dx>=threshold then
        r.engaged,r.cue=true,r.pump and "pumpBack" or "rack"
    end
    if r.engaged then
        pull(r,dx)
        if r.back then r.age,r.weight=.075,1 end
        if dx<=.1*r.span then home(r) end
    elseif dx<0 then r.start=d end
    return show(r,base,free)
end
return Rack
