-- Avatar contact geometry, in UE world centimetres. Run only on an incoming
-- effect. The capsule event is t=0, not the surface of the displayed body.
local Armor={}
local sqrt,abs,min,max=math.sqrt,math.abs,math.min,math.max
local up={x=0,y=0,z=1}
local function vec(x,y,z) return {x=x,y=y,z=z} end
local function finite(x) return type(x)=="number" and abs(x)<1e10 end
local function valid(v) return v and finite(v.x) and finite(v.y) and finite(v.z) end
local function dot(a,b) return a.x*b.x+a.y*b.y+a.z*b.z end
local function diff(a,b) return vec(a.x-b.x,a.y-b.y,a.z-b.z) end
local function add(a,b,k) return vec(a.x+b.x*k,a.y+b.y*k,a.z+b.z*k) end
local function cross(a,b) return vec(a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x) end
local function unit(v)
    if not valid(v) then return end
    local n=sqrt(dot(v,v))
    if n>1e-6 then return vec(v.x/n,v.y/n,v.z/n),n end
end
local function world(ray,p)
    if not valid(p) then return end
    local o,c,s=ray.origin,ray.c,ray.s
    return vec(o.x+p.x*c-p.y*s,o.y+p.x*s+p.y*c,o.z+p.z)
end
local function view(q,forward,right)
    if valid(q) and finite(q.w) then
        local n=dot(q,q)+q.w*q.w
        if n>.9 and n<1.1 then
            local x,y,z,w,k=q.x,q.y,q.z,q.w,2/n
            local a=vec(1-k*(y*y+z*z),k*(x*y+w*z),k*(x*z-w*y))
            local b=vec(k*(x*y-w*z),1-k*(x*x+z*z),k*(y*z+w*x))
            return a,b,cross(a,b)
        end
    end
    return forward,right,up
end

-- Only the entry root can be a visible contact. Permit extended arms in
-- front of the event, and a short continuation through the capsule shell.
local function entry(ray,a,b,c)
    local det=b*b-a*c
    if a<1e-10 or det<0 then return end
    local t=(-b-sqrt(det))/a
    if t>=-125 and t<ray.t then return t end
end
local function sphere(ray,x,y,z,r,zone)
    local p,d=ray.p,ray.d
    local u,v,w=p.x-x,p.y-y,p.z-z
    local t=entry(ray,1,u*d.x+v*d.y+w*d.z,u*u+v*v+w*w-r*r)
    if t then
        ray.t,ray.zone=t,zone
        ray.normal=vec((u+t*d.x)/r,(v+t*d.y)/r,(w+t*d.z)/r)
    end
end
local function capsule(ray,a,b,r,zone)
    if not (a and b) then return end
    sphere(ray,a.x,a.y,a.z,r,zone)
    local axis,len=unit(diff(b,a))
    if not axis then return end
    sphere(ray,b.x,b.y,b.z,r,zone)
    local m=diff(ray.p,a)
    local u,v=dot(m,axis),dot(ray.d,axis)
    local t=entry(ray,1-v*v,dot(m,ray.d)-u*v,dot(m,m)-u*u-r*r)
    if t and u+t*v>=0 and u+t*v<=len then
        ray.t,ray.zone=t,zone
        ray.normal=add(add(m,ray.d,t),axis,-(u+t*v))
    end
end
local function ellipsoid(ray,center,x,y,z,rx,ry,rz,zone)
    local p,d=diff(ray.p,center),ray.d
    local u,v,w=dot(p,x)/rx,dot(p,y)/ry,dot(p,z)/rz
    local a,b,c=dot(d,x)/rx,dot(d,y)/ry,dot(d,z)/rz
    local t=entry(ray,a*a+b*b+c*c,u*a+v*b+w*c,u*u+v*v+w*w-1)
    if not t then return end
    u,v,w=u+t*a,v+t*b,w+t*c
    -- The gradient, not the vector from the centre, is perpendicular.
    local i,j,k=u/rx,v/ry,w/rz
    ray.t,ray.zone=t,zone
    ray.normal=vec(x.x*i+y.x*j+z.x*k,x.y*i+y.y*j+z.y*k,x.z*i+y.z*j+z.z*k)
    if zone=="helmet" and u>.48 and abs(v)<.74 and w<.24 then ray.zone="face" end
end

local function arm(ray,side,limb)
    local pose=limb and limb.last
    if not pose then return end
    local upper=pose.upper and world(ray,pose.upper.p)
    local elbow=pose.lower and world(ray,pose.lower.p)
    local wrist=pose.hand and world(ray,pose.hand.p)
    capsule(ray,upper,elbow,7.3,side.."_upper")
    if not wrist then return end
    if elbow then
        local axis,len=unit(diff(elbow,wrist))
        if axis then capsule(ray,elbow,add(wrist,axis,min(len*.3,5)),5.4,side.."_forearm") end
    end
    local zone=side.."_hand"
    local f=unit(limb.axes)
    local r=f and valid(limb.axes.up) and unit(cross(limb.axes.up,f))
    local center=f and add(wrist,f,4) or wrist
    if not (r and limb.nodes and #limb.nodes>0) then
        capsule(ray,wrist,f and add(center,f,3) or center,4.7,zone)
        return
    end
    -- Reuse the resolved palm and digit pads from Grasp.shape. No bone
    -- reads or additional per-frame finger posing for incoming effects.
    local z=cross(f,r)
    for _,node in ipairs(limb.nodes) do
        local a,b,c=node.x,node.y,node.z
        sphere(ray,center.x+f.x*a+r.x*b+z.x*c,center.y+f.y*a+r.y*b+z.y*c,
            center.z+f.z*a+r.z*b+z.z*c,node.r,zone)
    end
end

-- Body.write_joint updates the cached transform in place. The bind pose
-- in joint.p stays fixed while the leg is stepping.
local function joint(ray,bone)
    if not bone then return end
    local p=bone.transform and bone.transform.Translation
    if p then return world(ray,vec(p.X,p.Y,p.Z)) end
    return world(ray,bone.p)
end
local function leg(ray,rig,side,sign)
    local g=rig.gait and rig.gait[side]
    local function rest(x,y,z)
        local p=add(add(ray.origin,ray.forward,x),ray.right,sign*y)
        p.z=ray.floor+z
        return p
    end
    local hip=g and joint(ray,g.thigh) or rest(-3,9,104.5)
    local knee=g and joint(ray,g.calf) or rest(-2.4,13.7,57.4)
    local ankle=g and joint(ray,g.foot) or rest(-10.1,16.8,8.1)
    local zone=side.."_leg"
    capsule(ray,hip,knee,8.7,zone)
    capsule(ray,knee,ankle,7.1,zone)
    capsule(ray,ankle,add(ankle,ray.forward,15),7.3,zone)
    return hip
end
local function torso(ray,rig)
    local x,y=ray.forward,ray.right
    local l,r=leg(ray,rig,"l",-1),leg(ray,rig,"r",1)
    local hip=add(l,diff(r,l),.5)
    local shoulder=add(hip,x,-5.2)
    shoulder.z=ray.floor+154.9
    if rig.l and rig.r and rig.l.upper and rig.r.upper then
        -- Use bind shoulders here. Reaching with one arm must not drag
        -- the centre of the breastplate to the side.
        l,r=world(ray,rig.l.upper.p),world(ray,rig.r.upper.p)
        if l and r then shoulder=add(l,diff(r,l),.5) end
    end
    if finite(rig.lean) then shoulder=add(shoulder,x,-rig.lean) end
    local spine=diff(shoulder,hip)
    ellipsoid(ray,add(hip,up,3),x,y,up,14,18,16,"pelvis")
    ellipsoid(ray,add(hip,spine,.4),x,y,up,13,16,15,"chest")
    ellipsoid(ray,add(hip,spine,.75),x,y,up,15.5,22.5,23,"chest")
end

function Armor.project(rig,location,direction)
    if not (rig and valid(rig.origin) and finite(rig.rotation) and valid(location)) then return end
    local d=unit(direction)
    if not d then return end
    local angle=math.rad(rig.rotation)
    local heading=angle+math.rad(rig.offset or 0)
    local right=rig.right
    if valid(right) and right.x^2+right.y^2>.1 then heading=angle+math.atan(-right.x,right.y) end
    local x,y=vec(math.cos(heading),math.sin(heading),0),vec(-math.sin(heading),math.cos(heading),0)
    local ray={p=location,d=d,t=56,origin=rig.origin,c=math.cos(angle),s=math.sin(angle),
        forward=x,right=y,floor=rig.floor or rig.origin.z+(rig.base or 0)}
    if not finite(ray.floor) then return end
    local f,r,z=view(rig.viewQ,x,y)
    local eye=valid(rig.eye) and rig.eye
    if eye then
        local center=add(add(eye,f,-5.5),z,-1.5)
        ellipsoid(ray,center,f,r,z,13,11.3,14.4,"helmet")
    end
    torso(ray,rig)
    arm(ray,"l",rig.l)
    arm(ray,"r",rig.r)
    if not ray.zone then return end
    local result={p=add(location,d,ray.t),normal=unit(ray.normal),zone=ray.zone}
    if eye then
        local offset=diff(result.p,eye)
        local depth=dot(offset,f)
        result.depth=depth
        -- Keep the physical contact intact. Only move a visible visor
        -- effect along its eye ray, never pull a rear contact into view.
        if (ray.zone=="face" or ray.zone=="helmet") and depth>0 and depth<26
            and dot(offset,offset)<6*depth*depth then
            result.display=add(eye,offset,26/depth)
        end
    end
    return result
end
-- Menu-only dry run. Read bind joints on the hidden copy. No event is
-- emitted, no real pose or camera is changed and no effect is displayed.
function Armor.check(source)
    local rot=-source.offset
    local a=math.rad(rot)
    local c,s=math.cos(a),math.sin(a)
    local function toWorld(p)
        return vec(c*p.x-s*p.y,s*p.x+c*p.y,p.z-source.base)
    end
    local eye=toWorld(source.head)
    eye.x,eye.z=eye.x+13,177
    local rig={rotation=rot,origin=vec(0,0,-source.base),floor=0,eye=eye,
        offset=source.offset,right=source.right,gait=source.gait}
    for _,id in ipairs({"l","r"}) do
        local b=source[id]
        rig[id]={upper=b.upper,last={upper=b.upper,lower=b.lower,hand=b.hand}}
    end
    local result={passed=0,total=0,zones={}}
    local function sample(name,target,expected)
        local hit=Armor.project(rig,add(target,vec(1,0,0),32),vec(-1,0,0))
        local zone=hit and hit.zone or "miss"
        result.zones[name]=zone
        result.total=result.total+1
        if zone==expected then result.passed=result.passed+1 end
    end
    sample("face",eye,"face")
    sample("helmet",add(eye,up,7),"helmet")
    sample("chest",vec(0,0,142),"chest")
    for _,id in ipairs({"l","r"}) do
        sample(id.."_hand",toWorld(source[id].hand.p),id.."_hand")
        local leg=source.gait and source.gait[id]
        if leg and leg.calf then sample(id.."_leg",toWorld(leg.calf.p),id.."_leg") end
    end
    -- Place one synthetic wrist in front of the virtual eyes.
    local along=eye.x+37
    rig.l.last={hand={p=vec(c*along+s*eye.y,-s*along+c*eye.y,eye.z+source.base)}}
    sample("shield",eye,"l_hand")
    return result
end
return Armor
