-- World-space contacts for a free hand. The input remains the solved,
-- unconstrained wrist. Correct the displayed IK and react to taps separately.
local G,Motion,Palms,Sweep=require("grasp"),require("motion"),require("palms"),require("sweep")
local M={}
local identity={p={x=0,y=0,z=0},q={x=0,y=0,z=0,w=1}}
local blank={R=0,G=0,B=0,A=0}
-- Mesh variants without a complete digit chain still have a palm.
local fallback={{x=-2,y=0,z=0,r=3,name="palm"},{x=3,y=0,z=2,r=2.7,name="palm"},
    {x=3,y=0,z=-2,r=2.7,name="palm"},{x=7,y=0,z=0,r=2.7,name="palm"}}

-- A small edge can hit a different digit from the one nearest the wall
-- plane. Transform the coarse impact into hand space before selecting it.
local function nearest(scene,from,to)
    local h=scene.hit
    local t=h.Time
    if h.bStartPenetrating or not (t and t>=0 and t<=1) then return end
    local p=h.ImpactPoint
    if not (p and p.X and p.Y and p.Z) then return end
    local localHit=G.relative(Motion.blend(from,to,t),
        {p={x=p.X,y=p.Y,z=p.Z},q=identity.q}).p
    local best,d=nil,math.huge
    for _,v in ipairs(scene.pads) do
        local x,y,z=localHit.x-v.x,localHit.y-v.y,localHit.z-v.z
        local dist=x*x+y*y+z*z-v.r*v.r
        if dist<d then best,d=v,dist end
    end
    return best
end
local function add(out,pad,limit)
    if pad and #out<limit and pad~=out[1] and pad~=out[2] then out[#out+1]=pad end
end
-- The full shape participates in box rejection and support, including
-- finger curl. Spend at most six chord traces on rotation and at most
-- three on each subsequent translation. The smallest digit radius is
-- 1.34 cm, so radius/2 bounds the chord count in Sweep.narrow.
local function selectPads(scene,from,to,n,angle)
    local steps=math.max(1,math.min(6,math.ceil(angle*math.sqrt(scene.pads.radius/2))))
    local limit=math.min(3,math.floor(6/steps))
    local candidates=scene.candidates
    candidates[1],candidates[2],candidates[3]=nil,nil,nil
    local d={x=from.p.x-to.p.x,y=from.p.y-to.p.y,z=from.p.z-to.p.z}
    local size=math.sqrt(d.x*d.x+d.y*d.y+d.z*d.z)
    if size>.001 then d.x,d.y,d.z=d.x/size,d.y/size,d.z/size else d=nil end
    n=n or d or {x=0,y=0,z=1}
    local _,lead=scene:support(to.q,n)
    add(candidates,lead,limit)
    if limit>1 then
        add(candidates,nearest(scene,from,to),limit)
        if angle>.0001 then
            local _,before=scene:support(from.q,n)
            add(candidates,before,limit)
        end
        if d and #candidates<limit then
            local _,moving=scene:support(to.q,d)
            add(candidates,moving,limit)
        end
    end
    return candidates
end

function M.new(s,engine,live)
    if not (s.sys and engine("KismetSystemLibrary:SphereTraceSingle")) then return end
    local scene=setmetatable({
        live=live,owner=s.body.actor,pawn=s.pawn,ignore={s.pawn,s.body.actor},
        sys=s.sys,a={},b={},hit={},color=blank,box=false,queries=0,hits=0,casts=0,
        selectPads=selectPads,candidates={}
    },Sweep)
    if engine("KismetSystemLibrary:BoxTraceSingle") then scene.box={half={},rot={},pitchAlias=true} end
    return {palms=Palms.new(Motion),scene=scene,shell={},skin={},reach={}}
end

-- The capture-only gun deliberately has no level collider. Use the
-- weapon's fitted volume in the moving palm frame, like 0.0.49. Keep
-- this history separate from wall sweeps, controller input and catches.
local function shell(a)
    if not (a.fit and a.span and a.volume and a.volume.centre) then return end
    -- The Auto-9 is seated by its trigger now. Its muzzle reaches beyond
    -- the old fixed 27 cm slide and the bottom of its magazine was open.
    local z=a.hull and a.hull[1] and a.hull[1].z or 7
    local bottom=a.cup and a.cup.p and a.cup.p.z or -8
    return {centre=a.volume.centre,rear=-18,range=a.span+21,
        {x0=math.min(4.8,a.fit.p.x-4),x1=a.span,y=2.15,z0=z-4,z1=z+2.9},
        {x0=a.fit.p.x-4,x1=a.fit.p.x+4,y=2.1,z0=math.min(-5.7,bottom),z1=z-2}}
end
local function dist2(a,b)
    local x,y,z=a.x-b.x,a.y-b.y,a.z-b.z
    return x*x+y*y+z*z
end
-- A hand closing on the outside of the mesh can tap a held gun or
-- push a loose one. Use the raw wrist velocity, subtract locomotion and
-- ignore the penetration correction so a resting palm cannot add energy.
local function push(w,loose,prior,raw,fixed,travel,dt,distance)
    local p,q,last=raw.p,fixed.p,prior.raw
    if not last or raw.grip or dt<.001 or dt>.055 or distance<.1 then return end
    local x,y,z=p.x-last.x,p.y-last.y,p.z-last.z
    if travel then x,y,z=x-travel.x,y-travel.y,z-travel.z end
    if x*x+y*y+z*z>math.min(24,850*dt)^2 then return end
    local nx,ny,nz=(p.x-q.x)/distance,(p.y-q.y)/distance,(p.z-q.z)/distance
    local speed=(x*nx+y*ny+z*nz)/dt
    if speed<9 then return end
    if not loose then
        -- A single small deflection before the sweep, never a new aim
        -- angle. Avoid vibration, aiming drift and interference with grabs.
        if speed>35 and not prior.tapped and not w.blocked and not w.reloadHand and not w.carry then
            local amount=math.min(.9,(speed-35)*.005)
            w.tap={x=nx*amount,y=ny*amount,z=nz*amount,side=w.side}
            prior.tapped=true
        end
        return
    end
    local sim=w.sim
    if not sim.v or (sim.age or 1)<.115 and (sim.rest or 0)<=0 then return end
    local v=sim.v
    if (sim.rest or 0)>0 then
        -- The portable flight timeout can leave a stale launch velocity.
        v={x=0,y=0,z=0}
        sim.v,sim.w=v,{x=0,y=0,z=0}
    end
    local impulse=math.min(210,speed*.86)-(v.x*nx+v.y*ny+v.z*nz)
    if impulse<=0 then return end
    v.x,v.y,v.z=v.x+nx*impulse,v.y+ny*impulse,v.z+nz*impulse
    sim.age,sim.rest,sim.bounces=0,0,0
end
local function weapon(c,ctx,w,key,raw,pads,travel)
    local prior=c.shell[key]
    c.shell[key]=nil
    local loose=w and not w.held and w.sim and w.sim.mode=="free"
    if not w or not (loose or w.held and w.side and w.side~=key) or w.docked or w.shown==false
        or w.supported or w.carry and (type(w.carry)~="table" or w.carry.side~=w.side)
        or w.spinning or w.fromSlot or w.reloadHand==key
        or w.contact and w.contact.side==key or not w.alt or not w.palm
        or ctx.p.questWheel or ctx.noTouch then return end
    local a,frame=w.alt,w.palm
    local volume=a.volume
    if not (volume and volume[1]) and not w.auto9 then return end
    if loose and dist2(raw.p,frame.p)>math.max(145,(a.span or 0)+65)^2 then return end
    if not (prior and prior.weapon==w and prior.alt==a and prior.side==w.side
        and ctx.dt<=.055) then
        prior={weapon=w,alt=a,side=w.side,auto=w.auto9 and shell(a)}
    end
    -- Alternate weapons have measurements in the right grip frame.
    -- Recover that frame from the actual displayed mesh, including the
    -- asymmetric left grip, recoil and any final collision correction.
    if (not w.auto9 or prior.auto) and w.pose and a.fit then
        prior.inverse=prior.inverse or G.relative(a.fit,identity)
        frame=G.place(w.pose,prior.inverse)
    end
    if w.auto9 then volume=prior.auto end
    raw.side=key
    -- When both hands move in opposite directions the two 16 cm solver
    -- steps can run out. Restrict only pressure into the previous face.
    -- Preserve both tangential coordinates. At a muzzle or stock edge,
    -- retry the real wrist if the short probe no longer finds that face.
    local probe=raw
    local axis=prior.axis
    if axis and prior.pose then
        local t=G.relative(frame,raw)
        local x=prior.pose.p[axis]
        local d=(x-t.p[axis])*prior.sign
        if d>12 and d<64 and dist2(t.p,prior.input)<36^2 then
            t.p[axis]=x-12*prior.sign
            probe=G.place(frame,t)
            probe.side=key
        end
    end
    local fixed,history=G.separate(probe,pads,frame,prior.pose,volume)
    if probe~=raw and (not fixed or math.abs(history.p[axis]-prior.pose.p[axis])>7) then
        fixed,history=G.separate(raw,pads,frame,prior.pose,volume)
    end
    prior.axis=nil
    c.shell[key]=prior
    if fixed then
        local p,q=raw.p,fixed.p
        local distance=math.sqrt((p.x-q.x)^2+(p.y-q.y)^2+(p.z-q.z)^2)
        -- A hand and the gun can move in opposite directions between
        -- samples. Resolve a saturated 16 cm step against the SAME
        -- entering face, so fingers do not pop out on the opposite side.
        if distance>=15.999 and probe==raw and prior.pose then
            fixed.side=key
            local second,nextPose=G.separate(fixed,pads,frame,prior.pose,volume)
            if second then fixed,history=second,nextPose;distance=math.sqrt(dist2(raw.p,fixed.p)) end
        end
        if distance>.01 then
            local input=G.relative(frame,raw).p
            local dx,dy,dz=history.p.x-input.x,history.p.y-input.y,history.p.z-input.z
            axis=math.abs(dx)>math.abs(dy) and "x" or "y"
            if math.abs(dz)>math.abs(history.p[axis]-input[axis]) then axis="z" end
            prior.axis,prior.sign,prior.input=axis,history.p[axis]>input[axis] and 1 or -1,input
        end
        if distance>.1 then
            -- A weapon cannot push the palm through a nearby wall.
            -- This extra short sweep runs only while separating.
            local wall=c.scene:cast(raw,fixed)
            if wall then
                local t=math.max(0,wall.t-.10/distance)
                fixed=Motion.blend(raw,fixed,t)
                history=G.relative(frame,fixed)
                history.side,history.pads=key,pads
                prior.axis=nil
            else
                push(w,loose,prior,raw,fixed,travel,ctx.dt,distance)
            end
        end
    else
        prior.tapped=nil
    end
    prior.raw=raw.p
    prior.pose=history
    return fixed
end

-- Body contact and the hold pose share one capsule and one patch of skin.
-- All values are centimetres. The rendered hand is the only output.
local function dot(a,b) return a.x*b.x+a.y*b.y+a.z*b.z end
local function sub(a,b) return {x=a.x-b.x,y=a.y-b.y,z=a.z-b.z} end
local function add(a,b,t) return {x=a.x+b.x*t,y=a.y+b.y*t,z=a.z+b.z*t} end
local function cross(a,b)
    return {x=a.y*b.z-a.z*b.y,y=a.z*b.x-a.x*b.z,z=a.x*b.y-a.y*b.x}
end
local function unit(u)
    local n=dot(u,u)
    if n>.00001 then return add(identity.p,u,1/math.sqrt(n)) end
end
local function rotate(q,v)
    local u=cross(q,v)
    return add(v,add(cross(q,u),u,q.w),2)
end
local function inverse(q)return {x=-q.x,y=-q.y,z=-q.z,w=q.w}end
local function wrist(ctx,bind,key,palm)
    if not bind.wallInverse then bind.wallInverse=G.relative(bind.handSocket,identity) end
    ctx.wallWrist=ctx.wallWrist or {}
    ctx.wallWrist[key]=G.place(palm,bind.wallInverse)
end

-- Construct the five chains around a common cylinder. A forearm needs
-- more curl than a thigh, a broad torso gets a flat grasp. The thumb
-- travels in the opposite direction. No joint stretches or per-tick IK.
local function wrap(arm,r)
    local old=arm.bodyGrip
    if old and old.digits==arm.digits and old.r==r then return old end
    if arm.partialPose or not arm.palmInverse or not arm.gripPoints or #arm.digits~=5 then return end
    local sign=arm.gripPoints.sign
    local c={digits=arm.digits,r=r,x=arm.gripPoints.x-4.1,y=r+2.35,
        key=arm.gesture=="bodyGripA" and "bodyGripB" or "bodyGripA"}
    local basis=arm.palmInverse
    local inv=inverse(basis)
    for _,chain in ipairs(arm.digits) do
        if #chain~=3 then return end
        local thumb=chain.name=="thumb"
        local rho=r+(thumb and 1.86 or 1.60)
        local p=rotate(basis,sub(chain[1].p,arm.hand.p))
        local x,y=p.x-4-c.x,sign*p.y-c.y
        for i,j in ipairs(chain) do
            local link=i==3 and sub(j.p,chain[2].p) or sub(chain[i+1].p,j.p)
            local length=math.sqrt(dot(link,link))
            local d=math.sqrt(x*x+y*y)
            if not (length>.1 and length<9 and d>.1) then return end
            local step=length*(i==3 and .8 or 1)
            local z=math.max(-.18,math.min(.18,-p.z*(thumb and .043 or .016)))
            local reach=step*math.sqrt(1-z*z)
            local t=math.max(-1,math.min(1,(d*d+rho*rho-reach*reach)/(2*d*rho)))
            local angle=math.atan(y,x)+(thumb and -1 or 1)*math.acos(t)
            local tx,ty=rho*math.cos(angle),rho*math.sin(angle)
            local dx,dy=tx-x,ty-y
            local k=reach/math.max(.001,math.sqrt(dx*dx+dy*dy))
            x,y=x+dx*k,y+dy*k
            local dir=rotate(inv,{x=dx*k/step,y=sign*dy*k/step,z=z})
            local q=cross(link,dir)
            q.w=length+dot(link,dir)
            local norm=math.sqrt(dot(q,q)+q.w*q.w)
            if norm<.00001 then return end
            j[c.key]={x=q.x/norm,y=q.y/norm,z=q.z/norm,w=q.w/norm}
        end
    end
    arm.bodyGrip=c
    return c
end

local function clutch(s,ctx,key,side,h,g)
    local arm=ctx.digits and ctx.digits[key]
    local a,at,q=g.contact,g.surface,g.surfaceQ
    if not (arm and a and at and q and a.normal and a.radius) then return end
    local c=wrap(arm,a.radius)
    if not c then return end
    local n=unit(rotate(q,a.normal))
    if not n then return end
    local axes=G.axes(h.q)
    local up=a.axis and rotate(q,a.axis) or axes.up
    local y=add(identity.p,n,-arm.gripPoints.sign)
    local f=unit(cross(y,up)) or unit(cross(y,axes.up)) or unit(cross(y,axes))
    if not f then return end
    -- Choose a branch once. Re-evaluating the sign at a perpendicular
    -- wrist would flip the grasp whenever the elbow crossed that plane.
    if g.wrapAnchor~=a then
        g.wrapAnchor,g.wrapSign,g.wrapPose=a,dot(f,axes)<0 and -1 or 1,nil
    end
    f=add(identity.p,f,g.wrapSign)
    f.up=cross(f,y)
    local goal=G.hand({palm_world=at,axes=f},true)
    local roll=g.wrapPose
    if roll then goal.q=Motion.blend(roll,goal,math.min(1,ctx.dt*30)).q end
    g.wrapPose=goal
    -- Anchor the inner palm to the *surface*, not to the centre of mass.
    -- Limit visual lag while dragging a constrained or obstructed body.
    local offset=rotate(goal.q,{x=c.x,y=arm.gripPoints.sign*(c.y-c.r),z=0})
    local error=sub(at,h.p)
    local d=math.sqrt(dot(error,error))
    goal.p=sub(add(h.p,error,math.min(1,16/math.max(.01,d))),offset)
    local t=math.min(1,(s.time-g.start+ctx.dt)/.094)
    local blend=t*t*(3-2*t)
    local plan=G.plan(arm,.92,{index=.92,thumb=true},ctx.dt,true)
    plan.gesture,plan.assist=c.key,blend
    arm.wallPlan,arm.wallNs=plan,ctx.p.ns
    wrist(ctx,s.body.bind[side],key,Motion.blend(g.visible or h,goal,blend))
    if t==1 then g.visible=nil end
end

-- One local projection per pad. The same geometry as the moving wrist is
-- tested against the rounded surface, not a wall extending to infinity.
local function separate(raw,pads,hit)
    local inv=inverse(raw.q)
    local p=rotate(inv,sub(hit.point,raw.p))
    local n=rotate(inv,hit.normal)
    local axis=hit.axis and unit(rotate(inv,hit.axis))
    local amount=0
    local r=hit.radius
    for _,pad in ipairs(pads) do
        local x,y,z=pad.x-p.x,pad.y-p.y,pad.z-p.z
        local distance=x*n.x+y*n.y+z*n.z
        local t=axis and x*axis.x+y*axis.y+z*axis.z or 0
        local radius=r+pad.r+.09
        local depth=radius*radius-math.max(0,x*x+y*y+z*z-distance*distance-t*t)
        if depth>0 then amount=math.max(amount,math.sqrt(depth)-r-distance) end
    end
    if amount>.01 and amount<44 then return {p=add(raw.p,hit.normal,amount),q=raw.q} end
end

local function person(c,s,ctx,key,bind,raw,pads,prior,skin)
    if not skin or not ctx.digits or ctx.noTouch or ctx.p.questWheel or s.lag then return end
    local last=c.reach[key]
    c.reach[key]=raw
    -- Resting hands do not run actor discovery. A moving or recently
    -- touching hand can keep following a moving capsule while still.
    local delta=last and sub(raw.p,last.p)
    if not prior and not s.hold and not raw.grip then
        if not last then return end
        if dot(delta,delta)<.16^2 then return end
        -- Reject a fast wrist roll as an initial reach. Existing
        -- contacts and a deliberate squeeze remain active through it.
        if math.abs(dot(raw.q,last.q)+raw.q.w*last.q.w)<.996 then return end
    end
    local focus=G.place(raw,{p={x=6,y=key=="l" and 1.75 or -1.75,z=0},q=identity.q}).p
    local swift=delta and dot(delta,delta)>5^2 and dot(delta,delta)<38^2
    local hit=skin(s,focus,prior,swift and delta)
    if not hit then return end
    local fixed=separate(raw,pads,hit)
    if not fixed then return end
    hit.visible=fixed
    c.skin[key]=hit
    wrist(ctx,bind,key,fixed)
end
local function optional(c,fn,...)
    if c.skinError then return end
    local ok,err=pcall(fn,...)
    if not ok then
        c.skinError=true
        print("[RCVR2] CONTACT body fallback "..tostring(err).."\n")
    end
end

local function constrain(c,s,ctx,key,side,h,w,skin)
    local p=ctx.p
    local prior=c.skin[key]
    c.skin[key]=nil
    if h.busy or (s.hold and s.hold.side==key) or (key=="r" and
        (s.extend or s.phase>0 or ctx.spikeWrist)) or (key=="l" and p.leftLost) then
        c.palms:reset(key)
        c.shell[key],c.reach[key]=nil,nil
        if s.hold and s.hold.side==key and not h.busy and not (key=="r" and ctx.spikeWrist) then
            optional(c,clutch,s,ctx,key,side,h,s.hold)
        end
        return
    end
    local arm=ctx.digits and ctx.digits[key]
    local plan,pads
    if arm then
        local prev=c.palms[key]
        local gun=c.shell[key]
        local pressing=gun and gun.axis and gun.weapon==w and w and not h.grip
        plan=G.plan(arm,p[side.."Grip"],{index=h.trigger},ctx.dt,false,
            pressing or prev and prev.limit~=nil)
        pads=G.shape(arm,key,plan)
        -- Use exactly the same curls in avatar.apply. No extra bone reads
        -- and no second advance of the finger springs on the render path.
        arm.wallPlan,arm.wallNs=plan,p.ns
    end
    local bind=s.body.bind[side]
    local socket=bind.handSocket
    if not bind.wallInverse then bind.wallInverse=G.relative(socket,identity) end
    -- Some weapons change their pickup frame. Only the immutable mesh
    -- socket maps both the free fingers and the wrist consistently.
    local raw=h.contactPalm or G.place(h.wrist,socket)
    raw.grip=h.grip
    c.scene:shape(pads or fallback)
    -- Grasp.shape reuses its array only while the finger shape is unchanged.
    -- Permit the leading-pad check only on the first cast of a resting palm.
    local priorPalm=c.palms[key]
    c.scene.restPose=priorPalm and priorPalm.limit and not priorPalm.edge
        and priorPalm.contactPads==c.scene.pads and dist2(raw.p,priorPalm.raw.p)<1e-12
        and math.abs(dot(raw.q,priorPalm.raw.q)+raw.q.w*priorPalm.raw.q.w)>1-1e-12
        and priorPalm.pose or nil
    local open=not h.grip and type(plan)=="table" and (plan.middle or 0)<.24 and (plan.index or 0)<.24
    local touch=c.palms:step(key,ctx.dt,raw,c.scene,s.travel,open)
    c.scene.restPose=nil
    if c.palms[key] then c.palms[key].contactPads=c.scene.pads end
    if touch.blocked then
        c.shell[key]=nil
    elseif w or c.shell[key] then
        local fixed=weapon(c,ctx,w,key,raw,pads or fallback,s.travel)
        if fixed then
            -- Only the displayed IK is constrained. Fire.step can still
            -- claim this hand for a slide, magazine or pump in this tick.
            ctx.wallWrist=ctx.wallWrist or {}
            ctx.wallWrist[key]=G.place(fixed,bind.wallInverse)
            return
        end
    end
    if h.fist and touch.swing and not touch.impact and s.time>=(s.punch[key] or 0) then
        -- Some props only block a complex ray, not the avatar's broad
        -- collision shape. Pass an actual free swing, never pressure
        -- against a wall or movement of the player capsule.
        h.swing=touch.swing
        h.swingTo=raw.p
    end
    if not touch.blocked then
        if ctx.digits then optional(c,person,c,s,ctx,key,bind,raw,pads or fallback,prior,skin) end
        if c.skin[key] then h.swing,h.swingTo=nil,nil end
        return
    end
    c.reach[key]=nil
    if open and touch.surface and touch.surfaceSpeed>10 then
        ctx.pushContact=ctx.pushContact or {}
        ctx.pushContact[key]=touch
    end
    local wrist=G.place(touch.pose,bind.wallInverse)
    ctx.wallWrist=ctx.wallWrist or {}
    ctx.wallWrist[key]=wrist
    if touch.impact then
        ctx.wallHit=true
        if h.fist and h.grip and touch.speed>=120 then
            ctx.palmContact=ctx.palmContact or {}
            ctx.palmContact[key]={hit=touch.impact,speed=touch.speed}
        end
    end
    -- Read back one real bone per side and rig, after the IK has run.
    if touch.normal and not bind.wallChecked then
        bind.wallChecked=true
        s.body.wallSample=s.body.wallSample or {}
        s.body.wallSample[side]={ns=p.ns,raw=h.wrist.p,target=wrist.p,part=touch.part}
    end
    return touch.normal~=nil
end

-- Counters survive tracking resets but retain no actor pointers or poses.
local frames,queries,peak,left,right,impacts=0,0,0,0,0,0
function M.step(c,s,ctx,w,l,r,skin)
    local scene=c.scene
    scene:exclude(w and w.actor)
    local before=scene.queries
    if constrain(c,s,ctx,"l","left",l,w,skin) then left=left+1 end
    if constrain(c,s,ctx,"r","right",r,w,skin) then right=right+1 end
    if ctx.wallHit then impacts=impacts+1 end
    local used=scene.queries-before
    frames,queries,peak=frames+1,queries+used,math.max(peak,used)
    if frames>=240 then
        print(("[RCVR2] CONTACT frames=%d queries=%d peak=%d left=%d right=%d impacts=%d\n")
            :format(frames,queries,peak,left,right,impacts))
        frames,queries,peak,left,right,impacts=0,0,0,0,0,0
    end
end
return M
