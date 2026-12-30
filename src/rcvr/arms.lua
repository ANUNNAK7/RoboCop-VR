-- Input and output are absolute component-space transforms. The previous
-- result supplies bend continuity only, never the source rotations or lengths.
local Arms = {}
local sqrt = math.sqrt
local function finite(n)
    return type(n) == "number" and n > -math.huge and n < math.huge
end
local function vec(v)
    return type(v) == "table" and finite(v.x) and finite(v.y) and finite(v.z)
end
local function bone(t)
    return type(t) == "table" and vec(t.p) and vec(t.q) and finite(t.q.w)
end
local function direction(x,y,z)
    local len = sqrt(x*x+y*y+z*z)
    if len > 1e-6 and finite(len) then return {x=x/len,y=y/len,z=z/len}, len end
end
local function segment(a,b)
    return direction(b.x-a.x,b.y-a.y,b.z-a.z)
end

-- Shortest arc in component space, composed as delta * reference.
local function turn(q, a, b)
    local x,y,z = a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x
    local w = math.max(0, 1+a.x*b.x+a.y*b.y+a.z*b.z)
    if w < 1e-12 then
        -- Opposite vectors have infinitely many valid half-turns.
        if math.abs(a.x) < 0.8 then x,y,z = 0,a.z,-a.y
        else x,y,z = -a.z,0,a.x end
        w = 0
    end
    local i = w*q.x + x*q.w + y*q.z - z*q.y
    local j = w*q.y - x*q.z + y*q.w + z*q.x
    local k = w*q.z + x*q.y - y*q.x + z*q.w
    local s = w*q.w - x*q.x - y*q.y - z*q.z
    local n = sqrt(i*i+j*j+k*k+s*s)
    if not finite(n) or n <= 0 then return nil end
    return {x=i/n,y=j/n,z=k/n,w=s/n}
end

local function projected(v,axis)
    local d=v.x*axis.x+v.y*axis.y+v.z*axis.z
    return direction(v.x-d*axis.x,v.y-d*axis.y,v.z-d*axis.z)
end
local function rotate(q,v)
    local x,y,z=2*(q.y*v.z-q.z*v.y),2*(q.z*v.x-q.x*v.z),2*(q.x*v.y-q.y*v.x)
    return {x=v.x+q.w*x+q.y*z-q.z*y,y=v.y+q.w*y+q.z*x-q.x*z,z=v.z+q.w*z+q.x*y-q.y*x}
end
local function multiply(a,b)
    return {x=a.w*b.x+a.x*b.w+a.y*b.z-a.z*b.y,
            y=a.w*b.y-a.x*b.z+a.y*b.w+a.z*b.x,
            z=a.w*b.z+a.x*b.y-a.y*b.x+a.z*b.w,
            w=a.w*b.w-a.x*b.x-a.y*b.y-a.z*b.z}
end
local identity={x=0,y=0,z=0,w=1}
-- The thumb edge points from the pinky to the index on BOTH hands. Align
-- that edge around the middle-finger axis to preserve controller roll.
local function wrist(arm,ref,aim,up,previous)
    local swing=turn(identity,ref,aim)
    if not swing then return end
    local delta,tracked=swing,false
    if arm.edge and vec(up) then
        local u=projected(rotate(swing,arm.edge),aim)
        local v=projected(up,aim)
        if u and v then
            local sin=aim.x*(u.y*v.z-u.z*v.y)+aim.y*(u.z*v.x-u.x*v.z)+aim.z*(u.x*v.y-u.y*v.x)
            local half=.5*math.atan(sin,u.x*v.x+u.y*v.y+u.z*v.z)
            local t=math.sin(half)
            delta=multiply({x=t*aim.x,y=t*aim.y,z=t*aim.z,w=math.cos(half)},swing)
            tracked=true
        end
    end
    local q=multiply(delta,arm.hand.q)
    local norm=sqrt(q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w)
    if not finite(norm) or norm<=0 then return end
    local last=previous and previous.hand and previous.hand.q
    if last and q.x*last.x+q.y*last.y+q.z*last.z+q.w*last.w<0 then norm=-norm end
    return {x=q.x/norm,y=q.y/norm,z=q.z/norm,w=q.w/norm},tracked
end
-- Smooth positive part with exact rigid behaviour outside a narrow transition.
local function positive(d,width)
    if d < -width then return 0 end
    if d > width then return d end
    return (d+width)^2/(4*width)
end
-- Leave the hand target in tracking space. The shoulder starts to follow
-- just before full extension, then the two links share any remaining gap.
local function fit(origin,target,a,b,reach,brace)
    local axis,d=segment(origin,target)
    local length=a+b
    local calibrated=finite(reach) and reach>=45 and reach<=85
    local deviation=calibrated and (reach-length) or 0
    local assist,ratio=0,1
    if axis then
        local extra=positive(d-length,5)
        local bias=deviation*math.min(1,extra/8)
        assist=math.min(6,math.max(0,extra*.78-bias*.14))
        local lengthNeeded=d-assist+.35
        ratio=math.min(1.48,1+(positive(lengthNeeded-length,2)+math.max(0,bias)*.06)/length)
        if brace>0 then
            -- The ordinary reach fit leaves only a few cm of bend on a
            -- long gun. Retain a little room to swivel the elbow around
            -- the shoulder-wrist axis even when the fore-end is far away.
            -- Keep the same shoulder, extension and absolute reach caps.
            local span=d-assist
            local bowed=sqrt(span*span+(.35*length)^2)/length
            ratio=ratio+brace*math.max(0,math.min(1.48,bowed)-ratio)
        end
        if assist>0 then
            origin={x=origin.x+axis.x*assist,y=origin.y+axis.y*assist,z=origin.z+axis.z*assist}
        end
    end
    a,b=a*ratio,b*ratio
    -- At the shoulder the elbow must fold, even with unequal original links.
    local gap=math.abs(a-b)
    if gap>0 and (d or 0)<2*gap then
        local t=(d or 0)/(2*gap)
        local trim=gap*(1-t*t*(3-2*t))*.5
        if a>b then a,b=a-trim,b+trim else a,b=a+trim,b-trim end
    end
    return origin,a,b,assist,ratio
end

-- A hanging arm bends back beside the torso. In front of the chest bring
-- the elbows under the hands, keeping a little space when they cross.
-- Use the torso frame, never the tracked head's facing direction.
local function elbowPole(origin,target,right,sign,brace,offset,forward,edge)
    local r=direction(right.x,right.y,0)
    if not r then return {x=0,y=sign*.4,z=-1} end
    local dx,dy=target.x-origin.x,target.y-origin.y
    local front=dx*r.y-dy*r.x
    local across=-sign*(dx*r.x+dy*r.y)
    local t=math.max(0,math.min(1,front/44))
    local close=1-t*t*(3-2*t)
    local inward=math.max(0,math.min(1,(across-4)/18))
    local crossing=inward*inward*(3-2*inward)
    -- At a close hand-off the forearm passes in front of the chest.
    local out=sign*(.34+.14*close+(.22+.28*close)*crossing)
    local back=.10+(.78-1.65*crossing)*close
    out=out+sign*brace*(.42+.26*t+.18*crossing)
    local pole={x=out*r.x-back*r.y,y=out*r.y+back*r.x,z=-1}
    if brace>0 then
        -- Both the roll of the gun and movement of the controller relative
        -- to the support pad can steer the elbow. Neither moves the pad.
        if vec(forward) and vec(edge) then
            local f,u=forward,edge
            local normal=direction(u.y*f.z-u.z*f.y,u.z*f.x-u.x*f.z,u.x*f.y-u.y*f.x)
            if normal then
                local a=sign*.25*brace
                pole.x,pole.y,pole.z=pole.x+a*normal.x,pole.y+a*normal.y,pole.z+a*normal.z
            end
        end
        if vec(offset) then
            local d=sqrt(offset.x^2+offset.y^2+offset.z^2)
            local a=.60*brace/(18+d)
            pole.x,pole.y,pole.z=pole.x+a*offset.x,pole.y+a*offset.y,pole.z+a*offset.z
        end
    end
    return pole
end

local function inverse(q)return {x=-q.x,y=-q.y,z=-q.z,w=q.w} end
local function twistBy(axis,angle,q)
    local s=math.sin(angle/2)
    return multiply({x=axis.x*s,y=axis.y*s,z=axis.z*s,w=math.cos(angle/2)},q)
end

-- Share some of the hand's roll with the forearm instead of twisting the
-- entire wrist seam. A twist about the solved link cannot displace the hand.
local function forearmRoll(arm,q,axis,aim,palm_up,previous,dt,brace,hq)
    local delta=multiply(q,inverse(arm.lower.q))
    local reference=brace<1 and projected(rotate(delta,arm.edge),axis)
    local up=reference and projected(palm_up,axis)
    local old=previous and previous.twist
    local target=0
    if reference and up then
        local a,b=reference,up
        local s=axis.x*(a.y*b.z-a.z*b.y)+axis.y*(a.z*b.x-a.x*b.z)+axis.z*(a.x*b.y-a.y*b.x)
        local c=a.x*b.x+a.y*b.y+a.z*b.z
        local alignment=math.min(1,math.max(0,axis.x*aim.x+axis.y*aim.y+axis.z*aim.z)*2)
        -- Regularise a half angle near opposing vectors. A reach back past
        -- the elbow should not reverse the entire forearm.
        target=1.15*math.atan(s,1.08+c)*alignment
    end
    if brace>0 then
        -- Fingers cross the barrel in an underhand grip. Their forward
        -- vector may be perpendicular to the forearm, so its dot product
        -- cannot determine the roll. Extract the axial component of the
        -- full hand change relative to the lower arm's solved swing.
        local wristDelta=multiply(hq,inverse(arm.hand.q))
        local rel=multiply(wristDelta,inverse(delta))
        local s,c=rel.x*axis.x+rel.y*axis.y+rel.z*axis.z,rel.w
        if c<0 then s,c=-s,-c end
        local desired=old or target
        if s*s+c*c>.005 then
            if c<.12 and old and old*s<0 then s=-s end
            desired=math.max(-1.35,math.min(1.35,1.02*math.atan(s,c)))
        end
        target=target+(desired-target)*brace
    end
    if old then
        local step=math.rad(320)*math.max(0,math.min(1/30,dt or 1/60))
        target=old+math.max(-step,math.min(step,target-old))
    end
    return twistBy(axis,target,q),target
end
function Arms.solve(pose, arm, target, side, previous, forward, palm_up, follow, reach, dt,offset)
    if type(arm) ~= "table" or not bone(arm.upper) or not bone(arm.lower)
        or not bone(arm.hand) or not vec(arm.right) or not vec(target)
        or (side ~= "l" and side ~= "r") then return nil, "invalid arm" end
    local u,l,h = arm.upper,arm.lower,arm.hand
    local upper, a = segment(u.p,l.p)
    local lower, b = segment(l.p,h.p)
    if not upper or not lower then return nil, "missing arm length" end
    local sign = side == "l" and -1 or 1
    local progress=previous and previous.brace or 0
    if offset then progress=math.min(1,progress+(dt or 1/60)/.085)
    elseif progress>0 then progress=math.max(0,progress-(dt or 1/60)/.12) end
    local brace=progress*progress*(3-2*progress)
    local pole = elbowPole(u.p,target,arm.right,sign,brace,offset,forward,palm_up)
    local origin,shift,ratio=u.p,0,1
    if follow then origin,a,b,shift,ratio=fit(u.p,target,a,b,reach,brace) end
    local step=follow and math.rad(240)*math.min(1/30,math.max(0,dt or 1/60)) or nil
    local ik, reason = pose.arm_ik(origin,target,pole,a,b,previous and previous.ik,step)
    if not ik then return nil, reason end
    -- At an exact fold the reach axis is undefined. Blend through a fixed
    -- side-specific bend near the shoulder to avoid flipping across it.
    if follow then
        local _,d=segment(origin,target)
        if not d or d<5 then
            local f=(d or 0)/5
            local t=f*f*(3-2*f)
            local neutral=direction(pole.x,pole.y,pole.z)
            for _,k in ipairs({"x","y","z"}) do
                local rest=origin[k]+neutral[k]*a
                ik.elbow[k]=rest+(ik.elbow[k]-rest)*t
            end
        end
    end
    local up = segment(origin,ik.elbow)
    local low = segment(ik.elbow,ik.wrist)
    if not up or not low then return nil, "invalid solved segment" end
    local ref = arm.finger and vec(arm.finger.p) and segment(h.p,arm.finger.p) or lower
    local aim = vec(forward) and direction(forward.x,forward.y,forward.z) or low
    local uq, lq = turn(u.q,upper,up), turn(l.q,lower,low)
    local hq, tracked = wrist(arm,ref,aim,palm_up,previous)
    if not uq or not lq or not hq then return nil, "invalid reference rotation" end
    local twist
    if tracked and (follow or brace>0) then
        lq,twist=forearmRoll(arm,lq,low,aim,palm_up,previous,dt,brace,hq)
    end
    return {
        upper={p={x=origin.x,y=origin.y,z=origin.z}, q=uq},
        shoulder_cm=shift, link_ratio=ratio, twist=twist, brace=progress,
        lower={p=ik.elbow,q=lq}, hand={p=ik.wrist,q=hq}, ik=ik, roll_tracked=tracked
    }
end

-- The left flashlight and forearm cover follow lowerarm_twist_01_l.
-- Its parent rotates when the elbow moves, but a stretched link must
-- also take its midpoint along. Rebuild from the immutable bind pose,
-- including the original slight offset from the line of the forearm.
function Arms.cuff(arm,result)
    local lower,h=arm.lower,arm.cuff
    local origin=result.lower
    local axis=segment(origin.p,result.hand.p)
    local rest=segment(lower.p,arm.hand.p)
    if not axis or not rest then return end
    local p=h.p
    local v={x=p.x-lower.p.x,y=p.y-lower.p.y,z=p.z-lower.p.z}
    local weight=result.brace or 0
    weight=weight*weight*(3-2*weight)
    local extra=(v.x*rest.x+v.y*rest.y+v.z*rest.z)*(result.link_ratio-1)*weight
    local delta=multiply(origin.q,inverse(lower.q))
    delta=twistBy(axis,(result.twist or 0)*.22*weight,delta)
    local d=rotate(delta,v)
    return {p={x=origin.p.x+d.x+axis.x*extra,y=origin.p.y+d.y+axis.y*extra,
        z=origin.p.z+d.z+axis.z*extra},q=multiply(delta,h.q)}
end

return Arms
