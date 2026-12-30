-- UEVR tracking space -> UE centimetres.
-- Physical forward is -Z in the runtime and +X here. UE +Y points right.
local Tracking = {}
Tracking.__index = Tracking
local function read(vr, i, slot, controller)
    local p, q = slot.p, slot.q
    p.x,p.y,p.z = 0/0,0/0,0/0
    q.x,q.y,q.z,q.w = 0,0,0,0
    if vr.get_pose(i,p,q) == false then return end
    local n = q.x*q.x + q.y*q.y + q.z*q.z + q.w*q.w
    local d = p.x*p.x + p.y*p.y + p.z*p.z
    if not (n > .98 and n < 1.02 and d < 1e6) or controller and d == 0 then return end
    local pos=slot.pos
    pos.x, pos.y, pos.z = -p.z*100,p.x*100,p.y*100
    return pos
end
function Tracking.new(vr)
    local self = setmetatable({vr=vr}, Tracking)
    for _,k in ipairs({"head","l","r"}) do
        self[k] = {p=UEVR_Vector3f.new(),q=UEVR_Quaternionf.new(),pos={}}
    end
    return self
end
local function valid(i)
    return type(i)=="number" and i>=0 and i<4294967295 and i%1==0
end
function Tracking:read()
    local vr = self.vr
    if (vr.is_runtime_ready and not vr.is_runtime_ready()) or
       (vr.is_hmd_active and not vr.is_hmd_active()) then return end
    local hi,li,ri=vr.get_hmd_index(),vr.get_left_controller_index(),vr.get_right_controller_index()
    if not valid(hi) then return end
    local h = read(vr,hi,self.head,false)
    if not h then return end
    local q = self.head.q
    local fx,fy = 1-2*(q.x*q.x+q.y*q.y), -2*(q.x*q.z+q.y*q.w)
    self.down=math.max(0,math.min(1,-2*(q.x*q.w-q.y*q.z)))
    -- Looking straight down has a valid orientation. Its forward projection
    -- is singular, so use the horizontal right axis around the vertical.
    self.vertical=fx*fx+fy*fy<.045
    if self.vertical then
        fx,fy=1-2*(q.y*q.y+q.z*q.z),2*(q.x*q.z-q.y*q.w)
    end
    local yaw = math.deg(math.atan(fy,fx))
    if (vr.is_using_controllers and not vr.is_using_controllers()) or
        not valid(li) or not valid(ri) or hi==li or hi==ri or li==ri then return h,nil,nil,yaw end
    if self.hi~=hi or self.li~=li or self.ri~=ri then
        self.hi,self.li,self.ri=hi,li,ri
        self.generation=(self.generation or 0)+1
    end
    return h,read(vr,li,self.l,true),read(vr,ri,self.r,true),yaw
end
-- Transform the hand relative to the HMD, without applying eye separation twice.
function Tracking.world(hand,hmd,eye,angle)
    if not hand or not hmd or not eye then return end
    local c,s=math.cos(math.rad(angle)),math.sin(math.rad(angle))
    local x,y=hand.x-hmd.x,hand.y-hmd.y
    return {x=eye.x+x*c-y*s,y=eye.y+x*s+y*c,z=eye.z+hand.z-hmd.z}
end
-- Full HMD orientation in game space, including upward gaze and head tilt.
function Tracking:view(angle)
    local q=self.head.q
    local c,s=math.cos(math.rad(angle)*.5),math.sin(math.rad(angle)*.5)
    return {x=c*q.z+s*q.x,y=s*q.z-c*q.x,z=s*q.w-c*q.y,w=c*q.w+s*q.y}
end
function Tracking:axes(side,angle,pitch,roll)
    local q=self[side].q
    local k=2/(q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w)
    -- Rotate OpenXR -Z and +Y, then convert both to the same UE space.
    local x=1-k*(q.x*q.x+q.y*q.y)
    local y=-k*(q.x*q.z+q.y*q.w)
    local z=k*(q.x*q.w-q.y*q.z)
    local u=-k*(q.y*q.z+q.x*q.w)
    local v=k*(q.x*q.y-q.z*q.w)
    local w=1-k*(q.x*q.x+q.z*q.z)
    if pitch and pitch~=0 then
        local a,b=math.cos(math.rad(pitch)),math.sin(math.rad(pitch))
        x,y,z,u,v,w=x*a+u*b,y*a+v*b,z*a+w*b,u*a-x*b,v*a-y*b,w*a-z*b
    end
    if roll and roll~=0 then
        local a,b=math.cos(math.rad(roll)),math.sin(math.rad(roll))*(side=="l" and -1 or 1)
        u,v,w=u*a+(y*w-z*v)*b,v*a+(z*u-x*w)*b,w*a+(x*v-y*u)*b
    end
    local c,s=math.cos(math.rad(angle)),math.sin(math.rad(angle))
    return {x=c*x-s*y,y=s*x+c*y,z=z,up={x=c*u-s*v,y=s*u+c*v,z=w}}
end
-- Fingers level and thumbs up. The horizontal heading stays free.
-- Solve the pitch which brings forward into the horizontal plane, then
-- roll the thumb edge around that new axis towards world up.
local function neutral(axes,side)
    local u=axes.up
    local p=math.atan(-axes.z,u.z)
    local a,b=math.cos(p),math.sin(p)
    local x,y=axes.x*a+u.x*b,axes.y*a+u.y*b
    local z=u.z*a-axes.z*b
    local roll=math.deg(math.atan(axes.x*u.y-axes.y*u.x,z))*(side=="l" and -1 or 1)
    if x<.75 or math.abs(y)>.65 or math.abs(p)>math.rad(80) or math.abs(roll)>70 then return end
    return math.deg(p),roll
end
function Tracking:neutral(h,l,r,yaw)
    if not (h and l and r and yaw) then return end
    local a=Tracking.world(l,h,{x=0,y=0,z=0},-yaw)
    local b=Tracking.world(r,h,{x=0,y=0,z=0},-yaw)
    if math.min(a.x,b.x)<24 or math.max(a.x,b.x)>95 or math.abs(a.x-b.x)>16
        or math.min(a.z,b.z)<-55 or math.max(a.z,b.z)>12 or math.abs(a.z-b.z)>12
        or b.y-a.y<14 or b.y-a.y>85 then return end
    local lp,lr=neutral(self:axes("l",-yaw),"l")
    local rp,rr=neutral(self:axes("r",-yaw),"r")
    if not lp or not rp or math.abs(lp-rp)>20 or math.abs(lr-rr)>30 then return end
    return (lp+rp)/2,(lr+rr)/2
end
return Tracking
