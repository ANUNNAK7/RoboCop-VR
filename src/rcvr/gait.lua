-- Procedural steps on the visual rig only. The pawn's planar displacement
-- drives the cycle. No controller, head or camera motion advances the feet.
local Gait={}
local abs,max,min,sqrt=math.abs,math.max,math.min,math.sqrt
local function vec(x,y,z) return {x=x,y=y,z=z} end
local function diff(a,b) return vec(a.x-b.x,a.y-b.y,a.z-b.z) end
local function dot(a,b) return a.x*b.x+a.y*b.y+a.z*b.z end
local function unit(v)
    local n=sqrt(dot(v,v))
    if n>.00001 then return vec(v.x/n,v.y/n,v.z/n),n end
end
local function multiply(a,b)
    return {x=a.w*b.x+a.x*b.w+a.y*b.z-a.z*b.y,
            y=a.w*b.y-a.x*b.z+a.y*b.w+a.z*b.x,
            z=a.w*b.z+a.x*b.y-a.y*b.x+a.z*b.w,
            w=a.w*b.w-a.x*b.x-a.y*b.y-a.z*b.z}
end
-- Neither link can reverse on the bounded walking arc.
local function arc(from,to)
    local x,y,z=from.y*to.z-from.z*to.y,from.z*to.x-from.x*to.z,from.x*to.y-from.y*to.x
    local w=1+dot(from,to)
    local n=sqrt(x*x+y*y+z*z+w*w)
    return {x=x/n,y=y/n,z=z/n,w=w/n}
end
local function aroundHip(d,h)
    local x,y,z=2*(d.y*h.z-d.z*h.y),2*(d.z*h.x-d.x*h.z),2*(d.x*h.y-d.y*h.x)
    return vec(-d.w*x-d.y*z+d.z*y,-d.w*y-d.z*x+d.x*z,-d.w*z-d.x*y+d.y*x)
end
local function leg(rig,side,foot,front)
    if not (rig.keys["thigh_"..side] and rig.keys["calf_"..side]) then return end
    local thigh,calf=rig.read("thigh_"..side),rig.read("calf_"..side)
    local upper,lower=diff(calf.p,thigh.p),diff(foot.p,calf.p)
    local a,la=unit(upper)
    local b,lb=unit(lower)
    if not (a and b and la>20 and la<75 and lb>20 and lb<75 and upper.z<-10 and lower.z<-10) then return end
    local axis=unit(diff(foot.p,thigh.p))
    local projection=dot(upper,axis)
    local pole,bend=unit(vec(upper.x-axis.x*projection,upper.y-axis.y*projection,upper.z-axis.z*projection))
    if not pole or dot(pole,front)<.3 then pole=front end
    return {thigh=thigh,calf=calf,foot=foot,a=a,b=b,la=la,lb=lb,total=la+lb,
        pole=pole,soft=4*min((bend or 0)*.8,3)^2}
end
function Gait.new(rig,pose,write,footL,footR)
    local right=unit(vec(rig.right.x,rig.right.y,0))
    if not right then return end
    local front=vec(right.y,-right.x,0)
    local left=leg(rig,"l",footL,front)
    local rightLeg=leg(rig,"r",footR,front)
    if not (left and rightLeg) then return end
    local width=dot(diff(footR.p,footL.p),right)
    if width<=10 then return end
    return {l=left,r=rightLeg,front=front,right=right,mesh=rig.mesh,write=write,ik=pose.arm_ik,
        span=min(left.total,rightLeg.total)*.54,width=width,
        phase=.25,forward=0,side=0,rise=0,lift=0,stance=.5}
end
function Gait.reset(g)
    g.phase,g.forward,g.side,g.rise,g.lift,g.stance=.25,0,0,0,0,.5
    g.yaw,g.delta,g.shift=nil,nil,nil
    if g.moving then
        g.moving=false
        for _,leg in ipairs({g.l,g.r}) do
            g.write(g.mesh,leg.thigh,leg.thigh)
            g.write(g.mesh,leg.calf,leg.calf)
            g.write(g.mesh,leg.foot,leg.foot)
        end
    end
end
local function step(g,leg,phase)
    -- Constant backward velocity in stance. Swing begins and ends with the
    -- same derivative, so the sole rolls on and off the floor smoothly.
    local offset,lift=1-2*phase/g.stance,0
    if phase>g.stance then
        local u=(phase-g.stance)/(1-g.stance)
        local s=u*u*(3-2*u)
        local tangent=2*(1-g.stance)/g.stance
        offset=-1+2*s-tangent*(u-s)/(1+18*u*(1-u))
        lift=g.rise*math.sin(math.pi*u)^2
    end
    -- Widen a sidestep just enough for the inner soles to pass.
    local spread=max(0,abs(g.side)*1.15-g.width*.30)
    local f,s=g.forward*offset,g.side*offset+(leg==g.r and spread or -spread)
    local v,r=g.front,g.right
    local angle=-.13*f/(g.span*.5)
    local pitch=math.sin(.5*angle)
    local toe={x=r.x*pitch,y=r.y*pitch,z=0,w=math.cos(.5*angle)}
    local p=leg.foot.p
    local ankle=vec(p.x+v.x*f+r.x*s,p.y+v.y*f+r.y*s,
        p.z+lift+abs(math.sin(angle))*(angle>0 and 18 or 7))
    local hip=leg.thigh.p
    local reach=diff(ankle,hip)
    -- The avatar stands almost at full extension. Share the small extra
    -- reach across both links instead of moving the camera or lifting the
    -- planted foot. Retain a bend so the knee never snaps straight.
    local ratio=max(1,sqrt(dot(reach,reach)+leg.soft)/leg.total)
    local knee=g.ik(hip,ankle,leg.pole,leg.la*ratio,leg.lb*ratio).elbow
    local thigh=arc(leg.a,unit(diff(knee,hip)))
    local calf=arc(leg.b,unit(diff(ankle,knee)))
    g.write(g.mesh,leg.thigh,{p=hip,q=multiply(thigh,leg.thigh.q)})
    g.write(g.mesh,leg.calf,{p=knee,q=multiply(calf,leg.calf.q)})
    g.write(g.mesh,leg.foot,{p=ankle,q=multiply(toe,leg.foot.q)})
    if leg==g.r then g.delta,g.shift=thigh,aroundHip(thigh,hip) end
    return lift
end
function Gait.step(g,dt,delta,rotation)
    if not (delta and dt>=.001 and dt<=.075 and abs(delta.z)<20
            and abs(rotation)<1e6 and (not g.yaw or abs((rotation-g.yaw+180)%360-180)<30)) then
        Gait.reset(g);return
    end
    local d=sqrt(delta.x*delta.x+delta.y*delta.y)
    local speed=d/dt
    if not (speed<=850 and d<42) then Gait.reset(g);return end
    local forward,side,rise,stance=0,0,0,g.stance
    if speed>8 then
        local a=math.rad(rotation)
        local c,s=math.cos(a),math.sin(a)
        local x,y=(delta.x*c+delta.y*s)/d,(delta.y*c-delta.x*s)/d
        local lateral=x*g.right.x+y*g.right.y
        local stride=min(g.span,21+.2*speed,min(g.width,32)/max(.01,abs(lateral)))
        local strength=min(1,(speed-8)/42)
        local radius=stride*.5*strength
        forward=radius*(x*g.front.x+y*g.front.y)
        side=radius*lateral
        rise=min(11,4+speed*.027)*strength
        -- Above the walking cadence limit, shorten ground contact rather
        -- than sliding the planted sole along with the pawn.
        stance=max(.25,min(.5,1.675*stride/speed))
        g.phase=(g.phase+.5*min(3.35*dt,d/stride))%1
        g.moving=true
    elseif not g.moving then return end
    g.yaw=rotation
    local w=1-math.exp(-dt*(rise>0 and 15 or 24))
    g.forward=g.forward+(forward-g.forward)*w
    g.side=g.side+(side-g.side)*w
    g.rise=g.rise+(rise-g.rise)*w
    g.stance=g.stance+(stance-g.stance)*w
    if rise==0 and g.rise<.09 then Gait.reset(g);return end
    g.lift=max(step(g,g.l,g.phase),step(g,g.r,(g.phase+.5)%1))
end
return Gait
