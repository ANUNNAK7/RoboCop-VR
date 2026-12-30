-- Native-only contact solver. All authored geometry is in the firing palm's
-- frame, in cm. A latch owns a material point, never a world-space target.
local G,S,Motion=require("grasp"),require("support"),require("motion")
local M={}
local other={l="r",r="l"}
local function v(x,y,z) return {x=x,y=y,z=z} end
local function sub(a,b) return v(a.x-b.x,a.y-b.y,a.z-b.z) end
local function len2(a) return a.x*a.x+a.y*a.y+a.z*a.z end
local function clamp(x,a,b) return math.max(a,math.min(b,x)) end
local function smooth(x) return x*x*(3-2*x) end
local zero,I=v(0,0,0),{x=0,y=0,z=0,w=1}
local function turn(q,p) return G.place({p=zero,q=q},{p=p,q=I}).p end
local function mul(a,b) return G.place({p=zero,q=a},{p=zero,q=b}).q end
local under={l={x=.5,y=.5,z=.5,w=.5},r={x=-.5,y=.5,z=-.5,w=.5}}
local over={l={x=-.5,y=-.5,z=.5,w=.5},r={x=.5,y=-.5,z=-.5,w=.5}}
local angled={x=0,y=math.sin(.125),z=0,w=math.cos(.125)}
-- Choose the lower-strain of two ways to wrap the fore-end. Rotate only
-- about the handle's own axis. The pad is solved AFTER the roll so that
-- changing the wrist angle cannot displace the point on the moving gun.
local function dot(a,b) return a.x*b.x+a.y*b.y+a.z*b.z+a.w*b.w end
local function wrap(q,hand,pad,d)
    local base=turn(q,pad)
    local swing=0
    local distance=d.y*d.y+d.z*d.z
    if distance>.01 then swing=math.atan(base.z*d.y-base.y*d.z,-base.y*d.y-base.z*d.z)*.5 end
    local radial=mul({x=math.sin(swing),y=0,z=0,w=math.cos(swing)},q)
    -- Projection of hand * inverse(radial) onto a barrel-axis twist.
    -- Negating the tracking quaternion must not choose the other grasp.
    local a=dot(hand,radial)
    local b=hand.x*radial.w-hand.w*radial.x-hand.y*radial.z+hand.z*radial.y
    local delta=math.atan(a<0 and -b or b,math.abs(a))
    local bound=.31+.55*clamp(1-distance/15,0,1)
    local t=clamp(delta*.78,-bound,bound)
    local fit=mul({x=math.sin(t),y=0,z=0,w=math.cos(t)},radial)
    return fit,math.abs(dot(hand,fit))-.24*t*t
end
local function handle(q,hand,bound)
    local a=dot(q,hand)
    local b=q.w*hand.z-q.z*hand.w-q.x*hand.y+q.y*hand.x
    local t=clamp(math.atan(a<0 and -b or b,math.abs(a))*.8,-bound,bound)
    return mul(q,{x=0,y=0,z=math.sin(t),w=math.cos(t)})
end
local function mirror(a,id)
    if id=="r" then return zero end
    local p=a.fit.p
    return a.leftFit and sub(a.leftFit.p,p) or v(0,-2*p.y,0)
end
-- Project onto the fitted receiver, fore-end and stock. The offset of a
-- vertical handle is local to its mounting point, not the whole barrel.
local function probe(w,frame,id,hand,primary,pump)
    local a=w.alt
    if not pump and w.probeMagazine and not w.noMagazine then
        local mag=w.probeMagazine(w,frame,id,hand,primary)
        if mag then return mag end
    end
    -- Murphy has a short slide, not a fore-end. Preserve the free hand
    -- at the rear for slide travel or a deliberate trigger-hand pass.
    if w.magazine and w.magazine.brace and not w.carry and w.sim.mode~="free" then return end
    local delta=mirror(a,primary)
    local localHand=G.relative(frame,hand)
    local u=sub(localHand.p,delta)
    local x,y,z=u.x,u.y,u.z
    local cup=a.cup and z< -3 and x>=-6 and x<14 and len2(sub(u,a.cup.p))<=15^2
    local rear=a.volume and a.volume[4]
    local first=a.hull[1]
    local r=a.profile.radius
    local tip=a.span
    local start=rear and rear.x0+3 or 1
    if not pump and not cup and (x<start-10 or x>tip+7 or math.abs(y-first.y)>r+14) then return end
    local at=clamp(x,start,tip-3)
    local h=a.contact
    local offset=a.shotgun and (a.shift or 0) or 0
    -- Rack already checked the approach to the moving handle. Do not
    -- grip the fixed barrel or receiver on a slightly off-centre reach.
    if pump then at=a.forward+clamp(x-a.forward,-4.5,4.5);offset=0 end
    local dx=math.abs(at-a.forward+offset)
    local mount=h and not a.pistol and dx<12
    -- Bullpup: a high approach during a reload still grips the angled
    -- handle, never the fixed shroud above it.
    local vertical=mount and (a.axis=="vertical" or a.axis=="angled") and dx<8 and (pump or z<h.z+5)
    local center
    if cup then
        center,r=a.cup.p,2.7
    elseif vertical then
        center=v(a.forward-offset,h.y,h.z)
    else
        local t=clamp(at/tip,0,1)
        local endPoint=a.hull[#a.hull-(rear and 5 or 1)]
        local cy=first.y+t*(endPoint.y-first.y)
        local cz=first.z+t*(endPoint.z-first.z)
        if at<0 and rear then cz=cz-2*clamp(-at/6,0,1)
        elseif mount and not (a.axis=="vertical" or a.axis=="angled") then
            local weight=smooth(clamp((12-dx)/6,0,1))
            cy,cz=cy+(h.y-cy)*weight,cz+(h.z-cz)*weight
        end
        -- The projecting barrel is narrower than its handguard.
        if not a.pistol and at>a.forward+12 and a.profile.group~="tube" then
            r=math.max(3,r-1.25*clamp((at-a.forward-12)/9,0,1))
        end
        center=v(at,cy,cz)
    end
    local d=sub(u,center)
    if not pump and len2(d)>(r+12)^2 then return end
    local pad=cup and a.pads[id] or G.foreCenter(w.digits and w.digits[id],id,r)
        or v(3.9,(id=="l" and 1 or -1)*(r+.5),0)
    local face,q
    if cup then face,q="cup",handle(a.cup[id],localHand.q,.14)
    elseif vertical then face,q="vertical",handle(a.axis=="angled" and angled or I,localHand.q,.43)
    else
        local top=d.z>1.3 or (math.abs(d.z)<=1.3 and a.axis=="upper")
        face=math.abs(d.y)>math.abs(d.z)*1.3 and "side" or top and "upper" or "under"
        local first,score=wrap(top and over[id] or under[id],localHand.q,pad,d)
        local reverse,otherScore=wrap(top and under[id] or over[id],localHand.q,pad,d)
        -- Prefer the side of approach on a tie. Latch once, do not flip
        -- between thumb directions as the gun moves or the pump cycles.
        q=otherScore>score+.065 and reverse or first
    end
    local p=v(center.x+delta.x,center.y+delta.y,center.z+delta.z)
    return {side=id,face=face,pad=pad,radius=r,center=p,q=q,
        start=localHand.p,shift=mount and a.shotgun and offset or nil,age=0}
end
-- Use the very same palm pad, fore-end radius and wrist roll as a brace.
-- Capture once, then let the hand follow the bone along its rail.
function M.pump(w,hand,id)
    local a=w.alt
    if a and a.shotgun and a.contact and a.fit and a.hull and a.hull[1] and w.palm then
        return probe(w,w.palm,id,hand,w.side,true)
    end
end
-- Return the measured contact, allowing only the pump's axial travel.
local function offset(c,a)
    local p=c.center
    if c.shift then return v(p.x+c.shift-(a.shift or 0),p.y,p.z) end
    return p
end
function M.target(w,frame,dt,second)
    local a,c=w.alt,second or w.contact
    local raw=w[c.side]
    c.age=math.min(.085,c.age+dt*(c.brace and .63 or 1))
    local blend=c.age/.085
    if not second then a.blend=blend end
    local goal=G.place(frame,{p=offset(c,a),q=c.q})
    if c.brace and blend<1 then
        -- Travel around the firing knuckles, never through the slide.
        -- Keep the real wrist live and blend rotations on the short arc.
        local endPalm={p=sub(goal.p,turn(goal.q,c.pad)),q=goal.q}
        local t=smooth(blend)
        local pose=Motion.blend(raw,endPalm,t)
        local side=c.side=="l" and -1 or 1
        local arc=4*t*(1-t)*(c.start.z>2 and 5 or 2.5)
        pose.p=sub(pose.p,turn(frame.q,v(0,-side*arc,0)))
        c.solved=pose
        return pose
    end
    if blend<1 then
        goal=Motion.blend(G.place(raw,{p=c.pad,q=I}),goal,smooth(blend))
    end
    local result={p=sub(goal.p,turn(goal.q,c.pad)),q=goal.q}
    c.solved=result
    return result
end
-- Once a support grip opens, its physical contact is gone immediately.
-- Fade only the final wrist correction in controller space. The raw hand
-- stays live for wall contact, catching, punches and the next magazine.
local rest={p=zero,q=I}
function M.release(w,prior,raw,dt)
    local old=w.outgoing
    w.outgoing=nil
    if not (w.held and w.side) or w.supported or w.carry or w.contact or w.fromSlot
        or w.reloadHand or w.blocked or w.alt.receiving or w.spinning or dt>.06 then return end
    local id=prior and prior.side or old and old.side
    local hand=id and w[id]
    if not hand or w.side==id or hand.grip or hand.busy or hand.sceneBlocked
        or hand.reserved or hand.gesture or hand.tracked==false or (hand.index or 0)>.19 then return end
    if prior and raw and prior.solved then
        local delta=G.relative(raw,prior.solved)
        if len2(delta.p)>50^2 then return end
        local arm=w.digits and w.digits[id]
        old={side=id,delta=delta,age=0,gesture=arm and arm.gesture,assist=arm and arm.assist or 0}
    end
    if not old or old.side~=id then return end
    old.age=old.age+dt
    if old.age>=.075 then return end
    old.weight=1-smooth(old.age/.075)
    old.target=w.target(id,G.place(hand,Motion.blend(rest,old.delta,old.weight)))
    w.outgoing=old
end
-- Map the vector at the moment of capture to its current direction.
-- No muzzle kick on acquisition. Rear and short grips are braces only.
local function steer(c,a,frame,raw,dt)
    if (not c.between and (c.start.x<13 or c.face=="cup")) or a.staged then return frame end
    local u=turn(frame.q,c.start)
    local b=sub(raw.p,frame.p)
    local dot=u.x*b.x+u.y*b.y+u.z*b.z
    local separation=len2(b)
    local k=math.sqrt(len2(u)*separation)
    if k<1 or separation<=4^2 or dot<=-.35*k then return frame end
    local scale=1/math.sqrt(2*k*(k+dot))
    local swing={x=(u.y*b.z-u.z*b.y)*scale,y=(u.z*b.x-u.x*b.z)*scale,
                 z=(u.x*b.y-u.y*b.x)*scale,w=(k+dot)*scale}
    local target={p=frame.p,q=mul(swing,frame.q)}
    local weight=smooth(clamp((c.age+dt)/.085,0,1))
    -- Crossing the wrists or folding the forearm back under the trigger
    -- does not release a latched support. Fade its steering authority at
    -- both singularities, instead of snapping the barrel back by ~110°.
    if separation<10^2 then weight=weight*smooth((math.sqrt(separation)-4)/6) end
    if dot<.3*k then weight=weight*smooth((dot/k+.35)/.65) end
    if weight==1 then return target end
    return Motion.blend(frame,target,weight)
end
local function free(h) return h.grip and not (h.busy or h.gesture or h.sceneBlocked) end
local function carry(w,c,frame)
    local a=w.alt
    w.carry={side=c.side,link=G.relative(w[c.side],frame)}
    w.contact,w.relax=c,nil
    a.assist,a.support,a.receiving=nil,nil,nil
    a.taken,a.remaining=true,0
end
-- A loose weapon can be caught by its body. The stock Prop solver handles
-- fast trigger-grip catches. Do not let a held button collect scenery.
function M.catch(w)
    local sim=w.sim
    for _,id in ipairs({"l","r"}) do
        local h,his=w[id],sim[id]
        -- Give the swept 14 cm firing-grip catch priority on handguns.
        -- A hand near the trigger should not be latched to the slide.
        local reach=w.alt.pistol and 14 or 11
        if free(h) and (his.down==false or his.fresh>0) and len2(sub(h.p,sim.pose.p))>reach^2 then
            local c=probe(w,sim.pose,id,h,w.alt.primary)
            if c and (not w.alt.pistol or (c.start.x>=14 and len2(sub(c.start,c.center))<9^2)) then
                local point=G.place(sim.pose,{p=c.center,q=I}).p
                if not w.clear or w.clear(point,h.p) then
                    carry(w,c,sim.pose)
                    sim.mode,sim.side="held",id
                    sim.l.fresh,sim.r.fresh=0,0
                    sim.actual:reset()
                    sim.wall,sim.guard,sim.edge,sim.plane,sim.recover=nil,nil,nil,nil,0
                    return true
                end
            end
        end
    end
end
local function change(w,frame,id,released)
    local a=w.alt
    local prior=S.world(a,G,frame,a.primary)
    local from=S.receive(a,G,prior,id)
    local c=w.contact
    if a.primary~=id and c then
        -- Re-express a catch in the mirrored firing palm. The weapon's
        -- point under the fingers must not change when the pivot changes.
        local old=G.place(frame,{p=c.center,q=c.q})
        local fit=G.relative(from,old)
        c.center,c.q=fit.p,fit.q
    end
    if c then c.start=G.relative(from,w[c.side]).p end
    a.primary=id
    a.support={pass={age=0,from=from}}
    if released and released.brace and released.solved then
        -- The SIG is already in both hands. Retain the supporting palm's
        -- offset in the receiving frame until the firing fingers close.
        local pass=a.support.pass
        pass.wrapFrom=G.relative(from,released.solved)
        pass.wrapWeight=smooth(released.age/.085)
    end
    w.carry=nil
end
-- Track a squeeze that began before reaching the weapon. A rejected
-- through-wall request stays disarmed until the controller releases.
local function visibleGrip(w,id,where,hand)
    if w.refused==id then return false end
    if w.clear and not w.clear(where,hand.p) then w.refused=id;return false end
    return true
end
local function dualCarry(w,k,frame,h,otherId,dt)
    local current=w.contact
    local second=k.second
    if not free(h) or w.reloadHand or w.resume or (second and second.magazine and w.noMagazine) then
        if second then k.link=G.relative(w[k.side],w.palm);k.second=nil;frame=w.palm end
        return frame
    end
    if not second and w.refused~=otherId then
        local hit=probe(w,frame,otherId,h,w.alt.primary)
        if hit and len2(sub(hit.center,current.center))>=7^2 then
            local at=G.place(frame,{p=hit.center,q=I}).p
            if visibleGrip(w,otherId,at,h) then
                hit.between=true
                hit.start=sub(hit.start,current.center)
                k.second,second=hit,hit
            end
        end
    end
    if not second then return frame end
    -- Rotate about the retained palm, with no translation at the moment
    -- either hand joins. Use the actual solved frame for the next pass.
    local pin=G.place(frame,{p=current.center,q=I})
    local aim=steer(second,w.alt,pin,h,dt)
    if aim~=pin then frame={p=sub(pin.p,turn(aim.q,current.center)),q=aim.q} end
    if not w[k.side].grip then
        carry(w,second,frame)
        return frame
    end
    return frame,otherId
end
function M.step(w,dt)
    local a=w.alt
    if w.refused and not w[w.refused].grip then w.refused=nil end
    local id=a.primary or (w.l.grip and not w.r.grip and "l" or "r")
    if w.carry then
        local k=w.carry
        local held=w[k.side]
        local frame=G.place(held,k.link)
        local nextId=other[k.side]
        local h=w[nextId]
        if not k.second and free(h) and not w.resume and not w.reloadHand
            and len2(sub(h.p,frame.p))<12^2 and visibleGrip(w,nextId,frame.p,h) then
            change(w,frame,nextId)
            id=nextId
        else
            local fitted,assist=dualCarry(w,k,frame,h,nextId,dt)
            return fitted,w.carry.side,assist,not w[w.carry.side].grip
        end
    end
    local second=other[id]
    local main,off=w[id],w[second]
    local c=w.contact
    if w.reloadHand==second and off.grip then w.reloadHold=second end
    if w.reloadHold and (not w[w.reloadHold].grip or w.regrip==w.reloadHold or w.reloadHold==id) then w.reloadHold=nil end
    local possible=free(off) and not (w.reloadHand or w.fromSlot or w.rotation or w.reloadHold==second)
    -- Wrist separation alone must never release the second hand. IK
    -- follows the contact even while blocked against the environment.
    if c and (not possible or c.side~=second or not w.palm) then
        if c.turn and main.grip and not w.reloadHand then
            w.relax={side=id,q=c.turn,age=0}
        end
        c,w.contact=nil,nil
    end
    local gap=len2(sub(main.p,off.p))
    if not c and possible and not w.resume and not a.receiving and w.refused~=second
        and (main.grip or w.sim[id].down and w.palm) and (gap>10^2 or a.cup or w.probeMagazine) then
        local frame=(w.blocked or not main.grip) and w.palm or main
        local hit=probe(w,frame,second,off,id)
        if hit and (gap>10^2 or hit.face=="cup" or hit.magazine) then
            local point=G.place(frame,{p=hit.center,q=I}).p
            if visibleGrip(w,second,point,off) then c=hit;w.contact=c end
        end
    end
    if c and not main.grip then
        -- A hand moved from a brace onto the vacant trigger may receive it
        -- without a second squeeze. A hand still on the barrel stays there.
        local at=G.relative(w.palm,off).p
        -- Murphy wraps the firing fingers rather than holding a separate
        -- fore-end. Releasing the lead grip rolls the SIG into that palm
        -- without having to drag a controller through the other one.
        -- Bound this to the latched reach and require a clear path from
        -- the receiver even if the supporting hand has since moved.
        local wrap=c.brace and len2(at)<24^2 and not a.staged and not w.resume
        if (wrap or len2(at)<9^2 and math.abs(at.z)<4) and visibleGrip(w,second,w.palm.p,off) then
            w.contact=nil
            change(w,w.palm,second,c)
            return M.step(w,dt)
        end
        carry(w,c,w.palm)
        return w.palm,second,nil,false
    end
    -- Keep stock hand-off timing. Mask the support squeeze so the shared
    -- fixed-socket solver cannot steer twice.
    local left,right=w.l,w.r
    local intendedPass=possible and not w.resume and not c and gap<=10^2 and not a.receiving
    if intendedPass then
        local p=G.relative(main,off).p
        intendedPass=p.z<4.5 and p.z> -6
    end
    if intendedPass and (not main.grip or not w.sim[second].down) then
        intendedPass=visibleGrip(w,second,main.p,off)
    end
    if intendedPass and not main.grip and w.palm then
        change(w,w.palm,second)
        return M.step(w,dt)
    end
    if off.grip and not intendedPass then
        local idle={p=off.p,q=off.q,grip=false}
        if id=="r" then left=idle else right=idle end
    end
    -- Use one adaptive filter after steering rather than also damping
    -- the primary wrist independently before the secondary is applied.
    if a.support then a.support.rotation=nil end
    local _,side,_,frame=S.step(a,G,dt,left,right)
    a.support.l,a.support.r=w.l.grip,w.r.grip
    if c and side==id then
        w.relax=nil
        local base=frame
        if not a.receiving then frame=steer(c,a,frame,off,dt) end
        c.turn=frame~=base and G.relative(base,frame).q or nil
        a.assist=second
    else
        w.contact,a.assist=nil,nil
        -- Fade only the steering correction, so the first hand remains
        -- live when the other lets go after a wide turn.
        local r=w.relax
        if r then
            r.age=r.age+dt
            if r.age>=.075 or side~=r.side or not main.grip or a.receiving or w.reloadHand then
                w.relax=nil
            else
                local delta=Motion.blend({p=zero,q=r.q},{p=zero,q=I},smooth(r.age/.075))
                frame=G.place(frame,delta)
            end
        end
    end
    return frame,side,a.assist,S.drop(a,dt,w[side])
end
-- Remove sub-centimetre chatter in the player's moving coordinate frame.
-- Large deltas pass through in one frame. Filter before recoil and wall
-- contacts so neither can feed back into the next sample. Both hands,
-- the sight and native fire use this frame; raw grip samples stay intact.
function M.stabilize(w,frame,id,assist,dt)
    local localFrame=G.relative(w.root,frame)
    local aim=w.aim
    if not aim or aim.id~=id or aim.assist~=assist then
        w.aim={id=id,assist=assist,last=localFrame}
        return frame
    end
    local last=aim.last
    aim.last=localFrame
    local a,b=last.q,localFrame.q
    local pos=len2(sub(last.p,localFrame.p))
    local angle=1-math.abs(a.x*b.x+a.y*b.y+a.z*b.z+a.w*b.w)
    -- 1 - abs(dot) is approximately angle^2 / 8, sign invariant.
    local motion=math.max(pos/.75^2,angle/.0001523) -- 7.5 mm or 2 degrees
    if motion>=1 or (pos<1e-8 and angle<1e-12) then return frame end
    local k=smooth(clamp((motion-.08)/.92,0,1))
    aim.last=Motion.blend(last,localFrame,1-(1-k)*math.exp(-dt*36))
    w.steady=true
    return G.place(w.root,aim.last)
end
return M
