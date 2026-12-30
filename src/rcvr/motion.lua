-- UE world poses. Positions in cm, seconds, angular velocities in world rad/s.
local M, History = {}, {}
History.__index = History
local sqrt, sin, cos, abs = math.sqrt, math.sin, math.cos, math.abs
local WINDOW = 0.075
local function finite(n)
    return type(n) == "number" and n > -math.huge and n < math.huge
end
local function valid(v)
    return type(v) == "table" and finite(v.x) and finite(v.y) and finite(v.z)
end
local function vec(x,y,z) return {x=x, y=y, z=z} end
-- Closest unobstructed displacement for one or two contact planes. A
-- convex edge may release the first face, an inside corner may keep both.
-- Never normalize a tiny cross product at a bevel or a parallel seam.
local function dot(a,b) return a.x*b.x+a.y*b.y+a.z*b.z end
local function offset(p,n,s) return vec(p.x+n.x*s,p.y+n.y*s,p.z+n.z*s) end
function M.slide(goal,at,n,prior)
    local delta=vec(goal.x-at.x,goal.y-at.y,goal.z-at.z)
    local into=math.min(0,dot(delta,n))
    local along=offset(delta,n,-into)
    if prior and dot(along,prior)<-1e-6 then
        local other=offset(delta,prior,-math.min(0,dot(delta,prior)))
        if dot(other,n)>=-1e-6 then along=other
        else
            local projected=offset(prior,n,-dot(prior,n))
            local d=dot(projected,projected)
            if d>1e-7 then along=offset(along,projected,-dot(along,projected)/d) end
        end
    end
    return offset(at,along,1)
end
-- Recover only withheld pressure. A large offset behind a wall must
-- never slow down a movement parallel to it, or a voluntary withdrawal.
function M.recover(start,goal,n,other,limit)
    if not n then return goal,false end
    local target=goal
    local withheld=dot(start,n)-dot(goal,n)
    if withheld>limit then target=offset(goal,n,withheld-limit) end
    if other then
        local excess=dot(start,other)-dot(target,other)-limit
        if excess>0 then
            local axis=offset(other,n,-math.min(0,dot(n,other)))
            local d=dot(axis,other)
            if d>.001 then target=offset(target,axis,excess/d) end
        end
    end
    return target,target~=goal
end
local function unit(x,y,z,w)
    local n = sqrt(x*x+y*y+z*z+w*w)
    if n > 1e-8 and finite(n) then return {x=x/n, y=y/n, z=z/n, w=w/n} end
end
local function orientation(pose)
    if type(pose) == "table" and valid(pose.p) then
        local q = pose.q
        if valid(q) and finite(q.w) then return unit(q.x,q.y,q.z,q.w) end
    end
end
local function mul(x,y,z,w,i,j,k,s)
    return x*s + w*i + y*k - z*j,
           y*s + w*j + z*i - x*k,
           z*s + w*k + x*j - y*i,
           w*s - x*i - y*j - z*k
end

function M.new()
    return setmetatable({elapsed=0},History)
end

function History:reset()
    for i=#self,1,-1 do self[i]=nil end
    self.elapsed,self.p,self.q=0,nil,nil
end

-- Push nil on tracking loss. Rebase on implausible tracking jumps rather
-- than integrating the gap. Copy inputs because tracking tables are reused.
function History:push(dt,pose)
    local q = orientation(pose)
    if not q then self:reset() return false end
    local p = pose.p
    local last, old = self.p, self.q
    local step
    if last and finite(dt) and dt >= 0.001 and dt <= 0.08 then
        local dx,dy,dz = p.x-last.x,p.y-last.y,p.z-last.z
        -- World delta = current * inverse(previous), choosing the short arc.
        local x,y,z,w = mul(q.x,q.y,q.z,q.w,-old.x,-old.y,-old.z,old.w)
        local s = sqrt(x*x+y*y+z*z)
        local angle = 2*math.atan(s,abs(w))
        if dx*dx+dy*dy+dz*dz <= math.min(50,2000*dt)^2 and angle <= math.min(2,55*dt) then
            local scale = s > 1e-10 and angle/s or 2
            if w < 0 then scale = -scale end
            step = {dt=dt,x=dx,y=dy,z=dz,ax=x*scale,ay=y*scale,az=z*scale}
        end
    end
    if step then
        self[#self+1] = step
        self.elapsed = self.elapsed + dt
        while self.elapsed - self[1].dt >= WINDOW do
            self.elapsed = self.elapsed - table.remove(self,1).dt
        end
    else
        self:reset()
    end
    self.p,self.q = vec(p.x,p.y,p.z),q
    return step ~= nil
end

local function rate(x,y,z,seconds,limit)
    local scale = 1/math.max(seconds, sqrt(x*x+y*y+z*z)/limit)
    return vec(x*scale,y*scale,z*scale)
end

function History:velocity()
    if #self == 0 then return vec(0,0,0),vec(0,0,0) end
    -- Integrate the same duration at every frame rate, including only the
    -- overlapping fraction of the oldest linear and angular displacement.
    local seconds = math.min(self.elapsed,WINDOW)
    local x,y,z,ax,ay,az = 0,0,0,0,0,0
    for i,s in ipairs(self) do
        local k = i == 1 and 1 - (self.elapsed-seconds)/s.dt or 1
        x,y,z = x+s.x*k,y+s.y*k,z+s.z*k
        ax,ay,az = ax+s.ax*k,ay+s.ay*k,az+s.az*k
    end
    return rate(x,y,z,seconds,1400),rate(ax,ay,az,seconds,40)
end

function M.advance(pose,v,w,dt,gravity)
    if gravity == nil then gravity = -980 end
    local q = orientation(pose)
    if not (q and valid(v) and valid(w) and finite(dt) and dt >= 0 and finite(gravity)) then
        return nil, "invalid motion"
    end
    local p = pose.p
    local dz = gravity*dt
    local position = vec(p.x+dt*v.x,p.y+dt*v.y,p.z+dt*(v.z+0.5*dz))
    local speed = sqrt(w.x*w.x+w.y*w.y+w.z*w.z)
    if speed > 0 then
        local half = speed*dt*0.5
        local k = sin(half)/speed
        q = unit(mul(w.x*k,w.y*k,w.z*k,cos(half),q.x,q.y,q.z,q.w))
    end
    return {p=position,q=q},vec(v.x,v.y,v.z+dz),vec(w.x,w.y,w.z)
end

function M.blend(a,b,t)
    local qa,qb = orientation(a),orientation(b)
    if not (qa and qb and finite(t)) then return nil, "invalid blend" end
    t = math.max(0,math.min(1,t))
    local u = 1-t
    local p = vec(a.p.x*u+b.p.x*t,a.p.y*u+b.p.y*t,a.p.z*u+b.p.z*t)
    local dot = qa.x*qb.x+qa.y*qb.y+qa.z*qb.z+qa.w*qb.w
    local sign = dot < 0 and -1 or 1
    if abs(dot) < 0.999999 then
        local theta = math.acos(abs(dot))
        local den = sin(theta)
        u,t = sin(u*theta)/den,sin(t*theta)/den
    end
    local k = t*sign
    return {p=p,q=unit(qa.x*u+qb.x*k,qa.y*u+qb.y*k,qa.z*u+qb.z*k,qa.w*u+qb.w*k)}
end

return M
