-- One virtual prop. World centimetres, +Z up. No game or input dependencies.
local Prop = {}
Prop.__index = Prop
Prop.turnSpeed=1.12
local turnDuration=.53/Prop.turnSpeed
local sides = {"l","r"}
local abs, min, max, exp = math.abs, math.min, math.max, math.exp
local GRAB, CATCH, WINDOW = 12, 14, .105
local CONTACT_SPEED, SEPARATION = 140, 6 -- cm/s, cm

local function finite(n)
    return type(n)=="number" and n > -math.huge and n < math.huge
end
local function distance2(a,b)
    return (a.x-b.x)^2+(a.y-b.y)^2+(a.z-b.z)^2
end
local function state(self)
    self.sweep=nil -- do not retain the scene callback across frames
    local event,speed=self.event,self.contactSpeed
    local bounce,hitSpeed=self.bounceEvent,self.bounceSpeed
    self.bounceEvent,self.bounceSpeed=nil,0
    self.event,self.contactSpeed=nil,0 -- hit metadata belongs to this tick only
    return {mode=self.mode, side=self.side, pose=self.pose, blocked=self.blocked,
            impact=self.impact, sweeps=self.sweeps, docking=self.docking,
            contact=event,contactSpeed=speed,
            bounce=bounce,bounceSpeed=hitSpeed,
            docked=self.holster and self.mode=="home" and self.pose~=nil}
end
function Prop:reset()
    self.portable,self.landFloor=nil,nil
    self.turns,self.turnDir,self.turnCarry,self.turnEase={},nil,nil,nil
    self.flourish,self.rollTime,self.rollStart=nil,nil,nil
    self.mode,self.side,self.pose = "home",nil,nil
    self.angle,self.rate,self.join = 0,0,nil
    self.v,self.w,self.previous_home = nil,nil,nil
    self.sweep,self.sweeps,self.impact,self.blocked=nil,0,0,false
    self.event,self.contactSpeed,self.guard=nil,0,nil
    self.bounceEvent,self.bounceSpeed=nil,0
    self.holster,self.docking,self.drawn=false,false,false
    self.actual,self.recover=self.motion.new(),0
    self.wall,self.edge,self.plane=nil,nil,nil
    for _,side in ipairs(sides) do
        self[side] = {history=self.motion.new(), fresh=0}
    end
end
function Prop.new(motion)
    local self = setmetatable({motion=motion},Prop)
    self:reset()
    return self
end

local function read(h,pose,raw,dt)
    h.old,h.now = h.now,pose
    h.pressed = h.down == false and raw.grip == true
    h.down,h.spin = raw.grip == true,raw.spin == true
    -- Cut off the sweep at the actual expiry time, even on a long frame.
    h.until_t = h.down and (h.pressed and 1 or min(h.fresh/dt,1)) or 0
    h.fresh = h.down and (h.pressed and WINDOW or max(0,h.fresh-dt)) or 0
    h.history:push(dt,pose)
end

local function take(self,side)
    self.turns,self.turnDir,self.turnCarry,self.turnEase={},nil,nil,nil
    self.flourish,self.rollTime=nil,nil
    if self.mode=="home" then self.drawn=false end
    self.actual:reset()
    self.recover=0
    self.wall,self.guard,self.edge,self.plane=nil,nil,nil,nil
    self.mode,self.side = "held",side
    self.join,self.age = self.pose,0
    self.angle,self.rate = 0,0
    -- Consume both edges so the other hand cannot steal the same catch.
    self.l.fresh,self.r.fresh = 0,0
end

local function dot(a,b) return a.x*b.x+a.y*b.y+a.z*b.z end
local function add(a,b,k) return {x=a.x+b.x*k,y=a.y+b.y*k,z=a.z+b.z*k} end
local function arc(a,b)
    return 2*math.acos(min(1,abs(dot(a,b)+a.w*b.w)))
end
local function cross(a,b)
    return {x=a.y*b.z-a.z*b.y,y=a.z*b.x-a.x*b.z,z=a.x*b.y-a.y*b.x}
end
local function query(self,a,b)
    if not self.sweep then return end
    self.sweeps=self.sweeps+1
    local hit=self.sweep(a,b,self.wall or self.plane)
    if not hit then return end
    local n=hit.normal
    local size=n and math.sqrt(dot(n,n))
    assert(finite(hit.t) and finite(size) and size>1e-6,"Invalid prop sweep")
    return {t=max(0,min(1,hit.t)),normal={x=n.x/size,y=n.y/size,z=n.z/size},
            depth=finite(hit.depth) and max(0,hit.depth) or 0,offset=hit.offset,raw=hit}
end

local function clear(self,from,p)
    if not self.sweep or distance2(from.p,p)<1e-6 then return true end
    return not query(self,from,{p=p,q=from.q})
end
local function contact(self,from,to,hit)
    self.blocked=true
    local out=self.motion.blend(from,to,hit.t)
    out.p=add(out.p,hit.normal,hit.depth+.08)
    return out
end
-- Remember a point on the prop, not just its centre. A turn in place can
-- pull this point clear of the surface as well as a straight withdrawal.
local function rotate(q,v,inverse)
    local a=cross(q,v)
    return add(add(v,a,inverse and -2*q.w or 2*q.w),cross(q,a),2)
end
local function touch(self,stop,hit,sample,delta)
    local n,r=hit.normal,hit.offset
    local latched=self.guard
    self.guard={normal=n,point=r and add(stop.p,r,1) or stop.p,
                offset=r and rotate(stop.q,r,true)}
    if latched or not sample or hit.depth>0 or hit.raw.overlap then return end
    -- Latest accepted Motion sample: world displacement and rotation vector
    -- over one tick. Reject tracking resets, easing and synthetic spin.
    local v=sample
    if delta~=nil then
        if type(delta)~="table" or not (finite(delta.x) and finite(delta.y) and finite(delta.z)) then return end
        v=add(sample,delta,-1)
        if dot(v,v)>min(50,2000*sample.dt)^2 then return end
    end
    local closing=-dot(v,n)
    if r then
        local lever=cross(r,n)
        closing=closing-(sample.ax*lever.x+sample.ay*lever.y+sample.az*lever.z)
    end
    local speed=closing/sample.dt
    if finite(speed) and speed>=CONTACT_SPEED then
        self.event,self.contactSpeed=hit.raw,speed
    end
end
-- Limit the angle of each chord so a long end cannot cut across a corner.
-- Once a contact is reached, preserve that rotation and sweep the slide too.
local function constrained(self,goal,dt,sample,delta)
    local start=self.pose
    local wall=self.wall
    self.wall=nil
    local angle=arc(start.q,goal.q)
    -- A door or a moving platform may overlap a stationary held prop.
    -- The zero-length sweep below checks this without inventing motion.
    if self.recover>0 then
        local p,delayed=self.motion.recover(start.p,goal.p,self.plane,self.edge,500*dt)
        if self.plane then
            -- Bound a discontinuous reversal without damping the tangent.
            local pull=dot(p,self.plane)-dot(start.p,self.plane)
            if pull>720*dt then p,delayed=add(p,self.plane,720*dt-pull),true end
            if self.edge then
                -- Either wall can win the first timestamp on successive
                -- frames. Limit the second reversal too, preserving the
                -- tangent and the first bound at obtuse intersections.
                local overflow=dot(p,self.edge)-dot(start.p,self.edge)-720*dt
                if overflow>0 then
                    local axis=add(self.edge,self.plane,-min(0,dot(self.edge,self.plane)))
                    local d=dot(axis,self.edge)
                    if d>.001 then p,delayed=add(p,axis,-overflow/d),true end
                end
            end
        end
        local t=min(1,18*dt/max(angle,.001))
        goal={p=p,q=t<1 and self.motion.blend(start,goal,t).q or goal.q}
        angle=angle*t
        if not delayed and t==1 then self.recover=max(0,self.recover-dt) end
    else
        self.plane,self.edge=nil,nil
    end
    local count=max(1,math.ceil(angle/(math.pi/4)))
    local current=start
    for i=1,count do
        local target=i==count and goal or self.motion.blend(start,goal,i/count)
        local hit=query(self,current,target)
        if hit then
            local n=hit.normal
            local speed=max(0,dot(n,current.p)-dot(n,target.p))
            if hit.offset then
                speed=speed+angle/count*math.sqrt(dot(hit.offset,hit.offset))
            end
            -- A hand held beyond a wall exerts pressure, not repeated impacts.
            if not self.guard and not hit.raw.overlap and not (wall and dot(wall,n)>.9) then
                self.impact=max(self.impact,speed*count/dt)
            end
            self.wall,self.plane,self.edge=n,n,nil
            self.recover=.08
            local stop=contact(self,current,target,hit)
            touch(self,stop,hit,sample,delta)
            local slide={p=self.motion.slide(goal.p,stop.p,n),q=stop.q}
            if distance2(stop.p,slide.p)<.001 then return stop end
            local second=query(self,stop,slide)
            if second then
                local s=contact(self,stop,slide,second)
                local m=second.normal
                if dot(m,n)<.97 then self.edge=m end
                -- A third bounded sweep along the crease preserves free motion.
                local edge={p=self.motion.slide(slide.p,s.p,m,n),q=s.q}
                if distance2(s.p,edge.p)<.001 then return s end
                local third=query(self,s,edge)
                return third and contact(self,s,edge,third) or edge
            end
            return slide
        end
        current=target
    end
    return current
end

local function releaseGuard(self)
    local g=self.guard
    if g and not self.blocked then
        local p=self.pose.p
        if g.offset then p=add(p,rotate(self.pose.q,g.offset),1) end
        if dot(p,g.normal)-dot(g.point,g.normal)>=SEPARATION or distance2(p,g.point)>18^2 then self.guard=nil end
    end
end
-- A controller-local +Y rotation expressed in the world frame.
local function axis(q)
    return 2*(q.x*q.y-q.w*q.z),1-2*(q.x*q.x+q.z*q.z),2*(q.y*q.z+q.w*q.x)
end
local function held(self,h,dt,delta)
    local q = h.now.q
    local x,y,z = axis(q)
    if self.flourish and not self.join then
        local turns=self.turns
        self.rollStart=not self.turnDir
        if self.rollStart then
            self.turnDir=table.remove(turns,1) or -1
            self.turnSerial=(self.turnSerial or 0)+1
        end
        self.rollTime=(self.rollTime or 0)+dt
        local t=min(1,self.rollTime/turnDuration)
        -- Match the velocities across consecutive full turns. Finish a
        -- reversal with zero angular speed at the same finger pivot.
        if not self.turnEase and turns[1]==self.turnDir and t<.96 then self.turnEase=t end
        local f=t*t*(3-2*t)+(self.turnCarry and t*(1-t)^2 or 0)
        if self.turnEase then
            local u=(t-self.turnEase)/(1-self.turnEase)
            f=f-(1-self.turnEase)*u*u*(1-u)
        end
        self.angle=self.turnDir*2*math.pi*f
        self.mode,self.rate="spin",0
        if t>=1 then
            self.angle,self.turnDir,self.turnCarry,self.turnEase=0,nil,self.turnEase~=nil,nil
            if #turns>0 then
                self.rollTime=self.rollTime-turnDuration
                if self.turnCarry then
                    local rem=self.rollTime/turnDuration
                    self.angle=turns[1]*2*math.pi*(rem+rem*rem*(1-rem))
                end
            else self.flourish,self.rollTime,self.mode,self.turnCarry=nil,nil,"held",nil end
        end
    elseif h.spin and not self.flourish then
        local _,w = h.history:velocity()
        local projected = w.x*x+w.y*y+w.z*z
        local speed = min(30,abs(projected))
        if speed > .35 and speed > abs(self.rate) then
            self.rate = projected < 0 and -speed or speed
        end
        self.angle = self.angle+self.rate*dt
        self.rate = self.rate*exp(-.85*dt)
        self.mode = "spin"
    elseif self.mode == "spin" then
        local shortest = (self.angle+math.pi)%(2*math.pi)-math.pi
        self.angle,self.rate = shortest*exp(-18*dt),0
        if abs(self.angle)<.01 then self.angle,self.mode = 0,"held" end
    end
    local s,c = math.sin(self.angle/2), math.cos(self.angle/2)
    local goal = {p=h.now.p,q={x=q.x*c-q.z*s,y=q.y*c+q.w*s,
                                z=q.z*c+q.x*s,w=q.w*c-q.y*s}}
    if self.rollTime then
        -- Keep a single pivot in the local index-finger frame. The hand
        -- stays tracked. The visible object still sweeps along its arc.
        local pivot=self.pivot or {x=8.3,y=-3.9,z=2.4}
        goal.p=add(add(h.now.p,rotate(q,pivot),1),rotate(goal.q,pivot),-1)
    end
    local sample=not self.join and self.mode=="held" and h.history[#h.history]
    if self.join then
        self.age = self.age+dt
        local t = min(1,self.age/.085)
        goal = self.motion.blend(self.join,goal,t*t*(3-2*t))
        if t==1 then self.join=nil end
    end
    self.pose = self.sweep and constrained(self,goal,dt,sample,delta) or goal
    releaseGuard(self)
    self.actual:push(dt,self.pose)
end

local function drop(self,h)
    self.turns,self.turnDir,self.turnCarry,self.turnEase={},nil,nil,nil
    self.flourish,self.rollTime=nil,nil
    if self.recover>0 then
        self.v,self.w=self.actual:velocity()
        -- Throw from the blocked prop, not from a hand on the far side.
        -- The velocity window can still contain the approach to the wall.
        if self.wall then
            self.v=add(self.v,self.wall,-min(0,dot(self.v,self.wall)))
        end
    else
        self.v,self.w = h.history:velocity()
        local x,y,z = axis(h.now.q)
        local w = self.w
        w.x,w.y,w.z = w.x+x*self.rate,w.y+y*self.rate,w.z+z*self.rate
    end
    self.mode,self.side,self.join = "free",nil,nil
    self.age,self.rest,self.bounces = 0,0,0
end

local function returning(self,manual)
    self.turns,self.turnDir,self.turnCarry,self.turnEase={},nil,nil,nil
    self.flourish,self.rollTime,self.rollStart=nil,nil,nil
    self.mode,self.side,self.age,self.docking="returning",nil,0,manual
    self.join,self.recover=nil,0
end

-- The prop and hand must meet at the same instant, including within a
-- substep. Intersect their relative path with a sphere centred on zero.
local function approach(h,a,b,t0,t1)
    if not h.old or h.until_t <= t0 then return end
    local p,q = h.old.p,h.now.p
    local u,v,w = q.x-p.x,q.y-p.y,q.z-p.z
    local x,y,z = p.x-a.x+t0*u,p.y-a.y+t0*v,p.z-a.z+t0*w
    local span = t1-t0
    local dx,dy,dz = span*u+a.x-b.x,span*v+a.y-b.y,span*w+a.z-b.z
    local d = dx*dx+dy*dy+dz*dz
    local t = d>1e-10 and -(x*dx+y*dy+z*dz)/d or 0
    t = max(0,min(t,1,(h.until_t-t0)/span))
    local gap = (x+t*dx)^2+(y+t*dy)^2+(z+t*dz)^2
    if gap<=CATCH^2 then return gap,t end
end

-- Apply one normal impulse at the reported contact point. The angular
-- response uses a scalar inertia per unit mass for a compact rigid prop.
local function bounce(self,hit,v,w)
    local n,r=hit.normal,hit.offset
    local lever=r and cross(r,n)
    if lever and n.z>.98 and dot(lever,lever)<=16 and dot(w,w)<.04 then lever=nil end
    local speed=dot(v,n)+(lever and dot(w,lever) or 0)
    self.impact=max(self.impact,-speed)
    if hit.depth==0 and -speed>=CONTACT_SPEED and -speed>(self.bounceSpeed or 0) then
        self.bounceEvent,self.bounceSpeed=hit.raw,-speed
    end
    if speed<0 then
        local inertia=r and max(100,dot(r,r)) or 100
        local ratio=lever and dot(lever,lever)/inertia or 0
        local restitution=speed < -45 and .32 or 0
        local impulse=-(1+restitution)*speed/(1+ratio)
        v=add(v,n,impulse)
        if lever then w=add(w,lever,impulse/inertia) end
        local normal=dot(v,n)
        v=add({x=.72*v.x,y=.72*v.y,z=.72*v.z},n,.28*normal)
        w={x=w.x*.7,y=w.y*.7,z=w.z*.7}
    end
    return v,w
end

local function flight(self,dt,floor,home)
    local steps = self.sweep and math.ceil(max(dt*30,math.sqrt(dot(self.w,self.w))*dt/1.05))
                             or math.ceil(dt*120)
    local tick = dt/steps
    for i=1,steps do
        local old = self.pose
        local pose,v,w,hit = old,self.v,self.w
        local supported=self.rest>0
        if not supported then
            pose,v,w = self.motion.advance(old,self.v,self.w,tick)
            hit=query(self,old,pose)
        end
        if hit and old.p.z+(pose.p.z-old.p.z)*hit.t>=floor then
            pose=contact(self,old,pose,hit)
            v,w=bounce(self,hit,v,w)
            supported=hit.normal.z>.6
        elseif pose.p.z <= floor and v.z < 0 then
            self.blocked,self.impact=true,max(self.impact,-v.z)
            pose.p.z = floor
            local bounce = self.bounces<2 and v.z < -55
            v.z = bounce and min(160,-v.z*.32) or 0
            local friction = bounce and .65 or exp(-12*tick)
            v.x,v.y = v.x*friction,v.y*friction
            w.x,w.y,w.z = w.x*friction,w.y*friction,w.z*friction
            if bounce then self.bounces=self.bounces+1 end
            supported=not bounce
        end
        local best,side,fraction
        for _,id in ipairs(sides) do
            local gap,t = approach(self[id],old.p,pose.p,(i-1)/steps,i/steps)
            if gap and (not best or gap<best) then
                local candidate=self.motion.blend(old,pose,t)
                if clear(self,candidate,self[id].now.p) then best,side,fraction=gap,id,t end
            end
        end
        if side then
            self.pose = self.motion.blend(old,pose,fraction)
            take(self,side)
            return
        end
        self.pose,self.v,self.w = pose,v,w
        self.age = self.age+tick
        local still = supported and dot(v,v)<25 and dot(w,w)<1
        self.rest = still and self.rest+tick or 0
        if self.portable then
            -- A loose inventory model stays in the scene until caught
            -- or unequipped. A settled model makes no collision queries.
            if self.age>6 then self.rest=1 end
        elseif self.rest>=.32 or self.age>=3.5 or distance2(pose.p,home.p)>450^2 then
            returning(self,false)
            return
        end
    end
end

-- The native inventory owns the actor. Simulate only its rendered pose.
-- Reuse the same free flight, sweep and swept palm catches as the tray.
function Prop:portableStep(dt,a,b,pose,side,release,cast,floor,delta,blocked)
    if not (dt>0 and dt<=.055) then return end
    self.blocked,self.impact,self.sweeps,self.sweep=false,0,0,cast
    for _,id in ipairs(sides) do
        local h,raw=self[id],id=="l" and a or b
        if h.now and distance2(h.now.p,raw.p)>65^2 then
            h.history:reset()
            h.now,h.fresh,h.down=nil,0,nil
        end
        read(h,raw,raw,dt)
    end
    if self.mode~="free" then
        local hand=self[side]
        local stale=blocked or self.side~=side or not self.pose or not hand.old or distance2(self.pose.p,pose.p)>95^2
        if stale then
            self.actual:reset()
            self.wall,self.guard,self.edge,self.plane,self.recover=nil,nil,nil,nil,0
            self.pose=pose
        end
        self.mode,self.side="held",side
        if release then
            drop(self,hand)
            self.landFloor=floor+5
        else
            local sample=not stale and hand.history[#hand.history] or nil
            self.pose=cast and constrained(self,pose,dt,sample,delta) or pose
            releaseGuard(self)
            self.actual:push(dt,self.pose)
        end
    end
    if self.mode=="free" and self.rest>0 then
        -- Standing IK can clamp the displayed wrist above the floor.
        -- An intentional nearby controller press can recover a settled
        -- item if the path from the model to the visible palm is clear.
        for _,id in ipairs(sides) do
            local h=self[id]
            local tip=h.now.pickup
            if h.pressed and tip and distance2(tip,self.pose.p)<=32^2
                and distance2(h.now.p,self.pose.p)<=82^2 and clear(self,self.pose,h.now.p) then
                take(self,id)
                break
            end
        end
    end
    if self.mode=="free" then
        self.portable=true
        flight(self,dt,self.landFloor,self.pose)
        self.portable=nil
    end
    return state(self)
end

function Prop:step(dt,frame)
    if type(frame)~="table" then frame={} end
    self.blocked,self.impact,self.sweeps=false,0,0
    self.event,self.contactSpeed=nil,0
    local blend = self.motion.blend
    local home = blend(frame.home,frame.home,0)
    local left,right = blend(frame.l,frame.l,0),blend(frame.r,frame.r,0)
    if not (home and left and right and finite(frame.floor)
            and finite(dt) and dt>0 and dt<=.12)
            or (self.l.now and distance2(left.p,self.l.now.p)>=100^2)
            or (self.r.now and distance2(right.p,self.r.now.p)>=100^2)
            or (self.previous_home and distance2(home.p,self.previous_home)>=100^2) then
        self:reset()
        self.holster=frame.holster==true
        self.pose=home
        return state(self)
    end
    self.sweep=frame.sweep
    self.holster=frame.holster==true
    self.previous_home=home.p
    read(self.l,left,frame.l,dt)
    read(self.r,right,frame.r,dt)
    self.rollStart=nil
    if self.mode=="home" and frame.slotAllowed==false then
        self.pose=home
    elseif self.mode=="home" then
        self.pose=home
        local best,side
        for _,id in ipairs(sides) do
            local h=self[id]
            local gap=distance2(h.now.p,home.p)
            local buffered=self.holster and frame.bufferDraw and h.fresh>0
            if (h.pressed or buffered) and gap<=(buffered and 16 or GRAB)^2 and (not best or gap<best)
                and clear(self,home,h.now.p) then best,side=gap,id end
        end
        if side then
            take(self,side)
            self.flourish=side=="r" and frame.flourish or nil
        end
    elseif self.mode=="returning" then
        self.age=self.age+dt
        local done=self.age>=(self.docking and .24 or .8)
        local goal=done and home or blend(self.pose,home,1-exp(-(self.docking and 24 or 9)*dt))
        -- Recovery is a convenience, never visibly drag through scenery.
        -- If the return arc is obstructed, stow directly in the closed slot.
        if query(self,self.pose,goal) then done=true end
        self.pose=goal
        if done then
            self.mode,self.pose,self.docking="home",home,false
        end
    elseif self.side then
        local h = self[self.side]
        local other = self.side=="l" and "r" or "l"
        local receiver=self[other]
        local pass=frame.pass and receiver.down and not h.down
        if not frame.passBlocked and frame.brace~=other and (receiver.pressed or pass)
                and distance2(receiver.now.p,self.pose.p)<=(pass and 18 or GRAB)^2
                and clear(self,self.pose,receiver.now.p) then
            take(self,other)
            if frame.receive and distance2(frame.receive.p,receiver.now.p)<31^2 then
                -- Begin in the opposite palm's frame. The receiver mesh
                -- stays continuous when its lateral grip offset changes.
                self.join,self.pose=frame.receive,frame.receive
            end
        elseif not h.down then
            if self.holster and frame.slotAllowed~=false and self.drawn and distance2(home.p,h.now.p)<=GRAB^2
                and distance2(home.p,self.pose.p)<=20^2 and clear(self,self.pose,home.p) then
                returning(self,true)
            else
                drop(self,h)
            end
        end
    end
    if self.mode=="free" then flight(self,dt,frame.floor,home) end
    if self.side then
        if self.side=="r" and (frame.turn==1 or frame.turn==-1) and not self.join and #self.turns<6 then
            self.turns[#self.turns+1]=frame.turn
            self.flourish=true
        end
        if not self.rollTime then self.pivot=frame.pivot end
        held(self,self[self.side],dt,frame.motionDelta)
        if self.holster and distance2(home.p,self.rollTime and self[self.side].now.p or self.pose.p)>20^2 then self.drawn=true end
    end
    return state(self)
end

return Prop
