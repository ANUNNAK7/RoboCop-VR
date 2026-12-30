-- Visual body only. All bind poses are in mesh component space (UE cm).
-- Panel travel is an experimental effect scaled to this rig, not a game montage.
local Holster = {}
Holster.__index = Holster
local zero = {x=0,y=0,z=0}
local identity = {x=0,y=0,z=0,w=1}
local function finite(n) return type(n)=="number" and n>-math.huge and n<math.huge end
local function valid(p) return p and finite(p.x) and finite(p.y) and finite(p.z) end
local function add(a,b,k)
    return {x=a.x+b.x*k,y=a.y+b.y*k,z=a.z+b.z*k}
end
local function distance(a,b)
    return math.sqrt((a.x-b.x)^2+(a.y-b.y)^2+(a.z-b.z)^2)
end
local function yaw(angle)
    return {x=0,y=0,z=math.sin(angle/2),w=math.cos(angle/2)}
end
local function product(a,b)
    return {x=a.w*b.x+a.x*b.w+a.y*b.z-a.z*b.y,
            y=a.w*b.y-a.x*b.z+a.y*b.w+a.z*b.x,
            z=a.w*b.z+a.x*b.y-a.y*b.x+a.z*b.w,
            w=a.w*b.w-a.x*b.x-a.y*b.y-a.z*b.z}
end
local function rotate(q,v)
    local x,y,z=2*(q.y*v.z-q.z*v.y),2*(q.z*v.x-q.x*v.z),2*(q.x*v.y-q.y*v.x)
    return {x=v.x+q.w*x+q.y*z-q.z*y,y=v.y+q.w*y+q.z*x-q.x*z,z=v.z+q.w*z+q.x*y-q.y*x}
end
local function read(mesh,key)
    if not key then return end
    local ok,joint=pcall(function()
        local t=mesh:GetBoneTransformByName(key,1)
        local a,b=t.Translation,t.Rotation
        local p={x=a.X,y=a.Y,z=a.Z}
        local q={x=b.X,y=b.Y,z=b.Z,w=b.W}
        if not valid(p) or not valid(q) or not finite(q.w) then return end
        local n=math.sqrt(q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w)
        if n<.99 or n>1.01 then return end
        q.x,q.y,q.z,q.w=q.x/n,q.y/n,q.z/n,q.w/n
        return {key=key,t=t,p=p,q=q}
    end)
    if ok then return joint end
end

function Holster.new(mesh,keys,rig)
    local gait=rig.gait
    -- Equipment can be recreated in mid-stride. Unwind the current thigh
    -- pose once so the cached slot and its panels stay in the bind frame.
    local function bone(name)
        local j=read(mesh,keys[name])
        if j and gait and gait.delta and name~="pelvis" then
            local d=gait.delta
            local inv={x=-d.x,y=-d.y,z=-d.z,w=d.w}
            j.p=rotate(inv,add(j.p,gait.shift,-1))
            j.q=product(inv,j.q)
        end
        return j
    end
    local thigh,knee,pelvis=bone("thigh_r"),bone("calf_r"),bone("pelvis")
    local r=rig.right
    local heading=valid(r) and r.x*r.x+r.y*r.y>.01 and math.atan(-r.x,r.y)
        or math.rad(rig.offset or 0)
    local out={x=-math.sin(heading),y=math.cos(heading),z=0}
    local front={x=out.y,y=-out.x,z=0}
    local height=valid(rig.head) and rig.head.z-(rig.base or 0) or 168
    if height<90 or height>250 then height=168 end
    local center=pelvis and pelvis.p or {x=0,y=0,z=(rig.base or 0)+height*.55}
    local hip=thigh and thigh.p or add(center,out,height*.056)
    local length=knee and distance(hip,knee.p) or 0
    local endPoint=knee and knee.p
    if length<20 or length>75 then
        length=height*.25
        endPoint={x=hip.x,y=hip.y,z=hip.z-length}
    end
    -- If there is no authored slot, follow the hip-to-knee segment, including
    -- a bent sitting pose. Only a rig without leg bones needs the height estimate.
    local fallback=add(add(hip,add(endPoint,hip,-1),.34),out,length*.24)
    local self=setmetatable({mesh=mesh,thigh=thigh,front=front,out=out,gait=gait,
        anchor=thigh and "thigh_r" or pelvis and "pelvis" or "rig",
        p=fallback,q=yaw(heading),stroke=length*.18,joints={},panels=0,
        phase=0,amount=0,open=false},Holster)
    local function nearby(name)
        local j=bone(name)
        if j and distance(hip,j.p)<length*1.25 then return j end
    end
    local slot=nearby("weapon_leg")
    local slide=nearby("thigh_weapon_slide")
    if slot or slide then
        self.anchor=slot and "weapon_leg" or "thigh_weapon_slide"
        self.p,self.q=(slot or slide).p,(slot or slide).q
    end
    -- Solve parents before children, always from their original absolute pose.
    local function panel(j,f,o,hinge)
        if not j then return end
        j.travel=add(add(zero,front,f*self.stroke),out,o*self.stroke)
        j.angle=hinge and hinge*math.atan(self.stroke*.4,math.max(1,distance(j.p,hip))) or 0
        self.panels=self.panels+1
        self.joints[self.panels]=j
    end
    panel(nearby("thigh_open_side_01_move"), .46,.32)
    panel(nearby("thigh_open_side_02_rotate"),.46,.32,1)
    panel(nearby("thigh_open_side_03_move"),-.46,.32)
    panel(nearby("thigh_open_side_04_rotate"),-.46,.32,-1)
    panel(nearby("thigh_open_side_05"),-.46,.32)
    panel(nearby("thigh_open_front"),.60,.05)
    panel(slide,0,1)
    if slide then
        self.p=add(self.p,out,2)
        self.tray={x=front.x*9+out.x*4,y=front.y*9+out.y*4,z=3}
        local j=self.joints[self.panels]
        j.travel=add(add(j.travel,self.tray,1),out,2)
    end
    return self
end

-- Use the thigh delta only. Reading animated panel positions back as the next
-- frame's reference would add the same displacement on every tick.
local function leg(self)
    if self.gait then return self.gait.shift or zero,self.gait.delta or identity end
    local bind=self.thigh
    local current=bind and read(self.mesh,bind.key)
    if not current then return zero,identity end
    local q=bind.q
    local d=product(current.q,{x=-q.x,y=-q.y,z=-q.z,w=q.w})
    return add(current.p,rotate(d,bind.p),-1),d
end
local function apply(self,f,shift,d)
    for _,j in ipairs(self.joints) do
        local p=add(shift,rotate(d,add(j.p,j.travel,f)),1)
        local q=product(d,product(yaw(f*j.angle),j.q))
        local a,b=j.t.Translation,j.t.Rotation
        a.X,a.Y,a.Z=p.x,p.y,p.z
        b.X,b.Y,b.Z,b.W=q.x,q.y,q.z,q.w
        self.mesh:SetBoneTransformByName(j.key,j.t,1)
    end
    self.shift,self.delta=shift,d
end
local function moved(self,shift,d)
    local s,q=self.shift,self.delta
    if not s or distance(shift,s)>.001 then return true end
    return math.abs(q.x*d.x+q.y*d.y+q.z*d.z+q.w*d.w)<.99999999
end
function Holster:close()
    if self.amount>0 then apply(self,0,leg(self)) end
    self.open,self.phase,self.amount=false,0,0
end

local function offset(n)
    return finite(n) and math.max(-50,math.min(50,n)) or 0
end
function Holster:update(dt,origin,rotation,leftPalm,rightPalm,mode,side,opts,gate)
    local shift,d=leg(self)
    local world=yaw(math.rad(rotation))
    local frame=product(world,d)
    local p=self.p
    if opts then
        p=add(add(p,self.front,offset(opts.forward)),self.out,offset(opts.out))
        p.z=p.z+offset(opts.up)
    end
    local closed=add(add(origin,rotate(world,shift),1),rotate(frame,p),1)
    local travel=rotate(frame,self.out)
    -- A stationary trigger volume avoids feedback as the tray moves out.
    local tray=self.tray and rotate(frame,self.tray) or zero
    local middle=add(add(closed,travel,self.stroke*.5),tray,.5)
    local function near(hand)
        return valid(hand) and distance(hand,middle)<(self.open and 24 or 18)
    end
    if type(gate)=="table" then
        -- Measure the stationary thigh, not the travelling tray. Do not
        -- re-arm on a one-frame excursion past the inner boundary.
        local close=valid(rightPalm) and distance(rightPalm,middle)<(gate.hipNear and 27 or 20)
        self.open=gate:hipZone(close and mode~="free" and not gate.popup)
    else
        self.open=((not mode or mode=="home" or mode=="returning") and (near(leftPalm) or near(rightPalm)))
            or ((mode=="held" or mode=="spin") and
                ((side=="l" and near(leftPalm)) or (side=="r" and near(rightPalm)))) or false
    end
    local elapsed=finite(dt) and math.max(0,math.min(.12,dt)) or 0
    local previous=self.amount
    self.phase=math.max(0,math.min(1,self.phase+elapsed*(self.open and 5 or -4)))
    local f=self.phase*self.phase*(3-2*self.phase)
    if f~=previous or (f>0 and moved(self,shift,d)) then apply(self,f,shift,d) end
    self.amount=f
    return {p=add(add(closed,travel,self.stroke*f),tray,f),q=product(frame,self.q)},f
end

return Holster
