-- World-space palm contacts in UE centimetres. Keep controller samples
-- separate from the constrained poses used to render the two hands.
local Palms = {}
Palms.__index = Palms
local min,max,sqrt = math.min,math.max,math.sqrt
local SKIN, WITHDRAW, QUICK = .10, 4, 120

local function finite(n)
    return type(n)=="number" and n > -math.huge and n < math.huge
end
local function dot(a,b) return a.x*b.x+a.y*b.y+a.z*b.z end
local function sub(a,b) return {x=a.x-b.x,y=a.y-b.y,z=a.z-b.z} end
local function shift(p,n,d) return {x=p.x+d*n.x,y=p.y+d*n.y,z=p.z+d*n.z} end
local function unit(n)
    local length=sqrt(dot(n,n))
    assert(finite(length) and length>1e-6,"Invalid palm contact normal")
    return {x=n.x/length,y=n.y/length,z=n.z/length}
end

-- A controller often slows just before the rendered knuckles arrive. Keep
-- only the last few free-flight samples. Each one must still be closing on
-- the *current* plane. Never turn a scrape, retreat or walking into a hit.
local function closingSpeed(h,delta,n,speed)
    if h.lock or speed<38 then return speed end
    if speed*speed*delta.dt^2<.16*dot(delta,delta) then return speed<QUICK and speed or 0 end
    local age=delta.dt
    for i=1,#h.approach do
        if age>.057 then break end
        local sample=h.approach[i]
        local inward=-dot(sample,n)
        if inward<38*sample.dt or inward*inward<.16*dot(sample,sample)
            or dot(sample,delta)<=0 then break end
        local prior=inward/sample.dt
        if prior>1050 then break end
        speed=max(speed,prior*(1-age*4))
        age=age+sample.dt
    end
    return speed
end

function Palms.new(motion)
    return setmetatable({motion=motion},Palms)
end

function Palms:reset(side)
    if side==nil then self.l,self.r=nil,nil
    elseif side=="l" or side=="r" then self[side]=nil end
end

-- Match the flat of an open palm to a nearby surface without snapping
-- a fingertip-first touch, the back of a hand or a fist to the wall.
local function align(q,n,side)
    local s=side=="l" and 1 or -1
    local x=s*2*(q.x*q.y-q.w*q.z)
    local y=s*(1-2*(q.x*q.x+q.z*q.z))
    local z=s*2*(q.y*q.z+q.w*q.x)
    local d=-(x*n.x+y*n.y+z*n.z)
    if d<.78 then return q end
    local scale=1/sqrt(2+2*d)
    local a,b,c,w=(z*n.y-y*n.z)*scale,(x*n.z-z*n.x)*scale,(y*n.x-x*n.y)*scale,(1+d)*scale
    return {x=w*q.x+a*q.w+b*q.z-c*q.y,y=w*q.y+b*q.w+c*q.x-a*q.z,
        z=w*q.z+c*q.w+a*q.y-b*q.x,w=w*q.w-a*q.x-b*q.y-c*q.z}
end

-- Supply a raw tracker pose every frame. avatarDelta is optional root
-- displacement since the previous frame, in the same world coordinates.
function Palms:step(side,dt,pose,sweep,avatarDelta,open)
    assert(side=="l" or side=="r","Unknown palm side")
    local raw=self.motion.blend(pose,pose,0)
    local result={pose=raw,blocked=false,speed=0,surfaceSpeed=0,initial=false}
    if not raw or not sweep then
        self:reset(side)
        return result
    end
    local h=self[side]
    local delta=h and sub(raw.p,h.raw.p)
    if not finite(dt) or dt<.001 or dt>.12 or (delta and dot(delta,delta)>=100^2) then
        h=nil
    end
    if avatarDelta and h then
        if finite(avatarDelta.x) and finite(avatarDelta.y) and finite(avatarDelta.z)
                and dot(avatarDelta,avatarDelta)<100^2 then
            delta=sub(delta,avatarDelta)
        else
            h=nil
        end
    end
    if not h then
        -- No swept path from an old scene or vanished tracker. A zero-length
        -- cast still lets the engine report penetration at the new location.
        h={pose=raw,approach={}}
        self[side]=h
        delta=nil
    end

    if delta then
        delta.dt=dt
        -- Preserve the root-relative movement BEFORE applying the wall
        -- constraint. The closed-hand pass can then test a short path to
        -- the leading knuckles even if a curled pad stopped slightly short.
        local distance2=dot(delta,delta)
        if pose.grip and not h.lock and dt<=.055 and distance2>=(70*dt)^2
            and distance2<=(1050*dt)^2 then
            result.swing=delta
            result.from=h.pose.p
        end
    end
    local from,goal=h.pose,raw
    local delayed=false
    if h.limit then
        -- On rounding a corner restore only the withheld normal displacement
        -- at a bounded speed. Preserve immediate retreat and tangential motion.
        local push=dot(sub(from.p,raw.p),h.limit)
        local limited,slow=self.motion.recover(from.p,raw.p,h.limit,h.edge,500*dt)
        if slow then goal={p=limited,q=raw.q};delayed=true end
        if push>0 and sweep.pads and open then
            local q=align(raw.q,h.limit,side)
            if q~=raw.q then
                -- Slowly align an open palm while it is actually supported.
                -- No direct orientation snap across neighbouring faces.
                goal={p=goal.p,q=self.motion.blend(from,{p=goal.p,q=q},1-math.exp(-dt*32)).q}
            end
        end
    end
    local first,strongest,edge
    for pass=1,3 do
        -- Reuse the orientation of a supporting plane, never its hit or
        -- a cached empty path. A moving object may have entered the slide.
        local hit=sweep:cast(from,goal,first or h.limit)
        if not hit then from=goal break end
        assert(finite(hit.t),"Invalid palm contact time")
        local n=unit(hit.normal)
        local depth=finite(hit.depth) and max(0,hit.depth) or 0
        local stop=self.motion.blend(from,goal,hit.t)
        stop.p=shift(stop.p,n,depth+SKIN)
        if not first then
            result.part,result.normal,result.surface=hit.part,n,hit
            result.initial=not h.lock
            if delta then
                result.closing=-dot(delta,n)/dt
                if pose.grip and result.initial then
                    result.approach=closingSpeed(h,delta,n,result.closing)
                end
                if depth==0 and not hit.overlap then result.surfaceSpeed=max(0,result.closing) end
            end
        end
        if sweep.pads and not first then
            local target=open and align(raw.q,n,side) or raw.q
            local q=self.motion.blend(stop,{p=stop.p,q=target},math.min(1,dt*22)).q
            local shiftOut=sweep:support(q,n)-sweep:support(stop.q,n)
            -- A projecting edge can touch a single finger. Never move a
            -- wrist through it merely because a different pad retracted.
            stop.p=shift(stop.p,n,max(-.35,shiftOut))
            stop.q=q
        end
        if delta and depth==0 and not hit.overlap then
            local speed=closingSpeed(h,delta,n,-dot(delta,n)/dt)
            if speed>result.speed then result.speed,strongest=speed,hit end
        end
        local next_p=self.motion.slide(goal.p,stop.p,n,first)
        if first and dot(first,n)<.97 then edge=n end
        local tangent=sub(next_p,stop.p)
        first=first or n
        from=stop
        if dot(tangent,tangent)<1e-6 and depth==0 then break end
        goal={p=next_p,q=stop.q}
    end

    if first then
        if not h.lock and result.speed>=QUICK then result.impact=strongest end
        -- Even a gentle first touch latches. Later pressure or jitter while
        -- touching the same surface cannot create an initial-contact event.
        h.lock,h.limit,h.touch,h.edge=first,first,from.p,edge
    elseif not delayed then
        h.limit,h.edge=nil,nil
        if h.lock then
            local away=sub(from.p,h.touch)
            if dot(away,h.lock)>=WITHDRAW or dot(away,away)>12^2 then
                h.lock,h.touch=nil,nil
            end
        end
    end
    if h.lock or delayed then
        if #h.approach>0 then h.approach={} end
    elseif delta then
        h.approach[6]=nil
        table.insert(h.approach,1,delta)
    end
    h.raw,h.pose=raw,from
    result.pose,result.blocked=from,first~=nil or delayed
    return result
end

return Palms
