-- Quest gestures for the mod's temporary game props. No engine access or
-- inventory writes. Only the host can act on the single-frame request.
local Reload={}
Reload.__index=Reload
local min,max=math.min,math.max
local function vec(x,y,z) return {x=x,y=y,z=z} end
local function plus(p,d,k) return vec(p.x+d.x*k,p.y+d.y*k,p.z+d.z*k) end
local function dot(a,b) return a.x*b.x+a.y*b.y+a.z*b.z end
local function finite(n) return type(n)=="number" and n>-math.huge and n<math.huge end
local function point(p) return p and finite(p.x) and finite(p.y) and finite(p.z) end
local function pose(p)
    if not (p and point(p.p) and point(p.q) and finite(p.q.w)) then return false end
    local n=dot(p.q,p.q)+p.q.w*p.q.w
    return n>.98 and n<1.02
end
local function near(a,b,r)
    return (a.x-b.x)^2+(a.y-b.y)^2+(a.z-b.z)^2<=r*r
end
local I={x=0,y=0,z=0,w=1}
local origin={p=vec(0,0,0),q=I}
local forward={p=origin.p,q={x=0,y=0,z=math.sqrt(.5),w=math.sqrt(.5)}}
local function offset(self,base,x,y,z)
    return self.G.place(base,{p=vec(x,y,z),q=I})
end
-- Component-space markers measured on the Courthouse rig (rcvr_ui_check).
-- Its +Y is the prop's +X. The two socket markers encode a 15 degree tilt.
local captured=vec(-.058072,.244268,-1.192104)
local upper=vec(-.06113,9.29636,6.41731)
local effect=vec(-.02288,.75877,5.40069)
local tilt={x=0,y=math.sin(math.rad(7.5)),z=0,w=math.cos(math.rad(7.5))}
local function model(self,f)
    if pose(f.world) then return self.G.place(f.world,forward) end
end
local function socket(self,base,m)
    if not point(m) or not near(m,captured,5) then m=captured end
    return self.G.place(base,{p=vec(m.y,-m.x,m.z),q=tilt})
end
local function seat(self,f)
    if f.world and f.magFrame then return self.G.place(f.world,f.magFrame) end
    local base=model(self,f)
    if base then return socket(self,base,f.magLocal) end
    return offset(self,f.pose,4,0,-8)
end
local function carry(self,f,hand,free)
    if not pose(f.world) then return self.M.blend(hand,hand,0) end
    -- Align the visual with the same curled finger pocket on both hands.
    -- Use the measured palm fit, not the controller's tracking origin.
    local pad=self.G.reloadPocket(free,"spare","WP_BerettaAuto9_C")
    return self.G.place(hand,{p=pad.p,q=tilt})
end
local function smooth(t)
    t=max(0,min(1,t))
    return t*t*(3-2*t)
end
-- Positions are in the local animation frame. Keep the spare and its
-- controlling palm rigidly joined even when the controller passes a stop.
local travel,tip=15.5,8.2
local function guide(self,f,hand,free)
    local rest,carried=seat(self,f),carry(self,f,hand,free)
    local raw=self.G.relative(rest,carried)
    local p=raw.p
    local rail=self.rail
    if not rail and (p.z< -travel or p.z>11 or math.abs(p.x)>10 or math.abs(p.y)>9) then
        self.wall=nil
        return carried
    end
    -- Test the leading edge, not the tracking origin. The narrow entry
    -- tolerates a little tilt. Once engaged the wider exit avoids chatter.
    local up=self.G.axes(raw.q).up
    local x,y,z=p.x+tip*up.x,p.y+tip*up.y,p.z+tip*(up.z-1)
    local radius=x*x+y*y
    if rail and (radius>5.6^2 or math.abs(raw.q.w)<.91 or p.z<rail.start-.5 or p.z>9) then
        self.rail,rail=nil,nil
    end
    if not rail then
        if z< -travel or z>10 or math.abs(x)>5.5 or math.abs(y)>4 then
            self.wall=nil
            return carried
        end
        local wall=self.wall
        if not wall then
            local sx,sy=5.5-math.abs(x),4-math.abs(y)
            if z<=-8.5 or z+travel<=min(sx,sy) then wall="bottom"
            elseif z>=10-min(sx,sy) then wall="top"
            elseif sx<sy then wall=x<0 and "back" or "front"
            else wall=y<0 and "left" or "right" end
            self.wall=wall
        end
        if wall=="bottom" and radius<=3.45^2 and math.abs(raw.q.w)>=.955 and z<=-6.5 then
            -- Absorb any overshoot on first contact. Holding still never
            -- moves the spare any farther, even after sliding along a stop.
            rail={start=p.z}
            self.rail,self.wall=rail,nil
        else
            if wall=="bottom" then p.z=p.z-travel-z
            elseif wall=="top" then p.z=p.z+10-z
            elseif wall=="back" or wall=="front" then p.x=p.x-x+(wall=="back" and -5.5 or 5.5)
            else p.y=p.y-y+(wall=="left" and -4 or 4) end
            self.contact="blocked"
        end
    end
    local done=false
    if rail then
        local depth=max(0,p.z-rail.start)*travel/max(7,-rail.start)
        if depth<.001 then depth=0 end
        done=depth>=travel-1
        self.contact,self.progress="guide",done and 1 or depth/travel
        p.z=-travel+depth
        local aligned={p=vec(0,0,done and 0 or p.z),q=I}
        raw=self.M.blend(raw,aligned,smooth(depth/2.5))
    end
    local solved=self.G.place(rest,raw)
    self.hand=self.G.place(solved,self.G.relative(carried,hand))
    return solved,done
end

local function topGrip(self,dt,base,hand,free)
    local drag=self.drag
    drag.age=drag.age+dt
    local k=smooth(drag.age/.085)
    local pad=self.G.topGrip(free,drag.style,drag.face)
    local target=self.G.place(base,{p=vec(drag.x-self.G.slideTravel*self.slide+pad.p.x,pad.p.y,upper.z+pad.p.z),q=pad.q})
    self.hand=self.M.blend(hand,target,k)
    self.grasp,self.weight,self.contact,self.progress="top",k,"pull",self.slide
end
-- Keep the last visibly solved pose relative to the moving rig. Crossfade
-- back to the live controller, with zero blend slope at either end.
local function release(self,base)
    if self.hand then
        self.fade={localPose=self.G.relative(base,self.hand),age=0,grasp=self.grasp,weight=self.weight,
            style=self.drag and self.drag.style,face=self.drag and self.drag.face}
        self.contact="release"
    end
end
local function fade(self,dt,f,hand)
    local v=self.fade
    v.age=v.age+dt
    if v.age>=.1 then self.fade=nil;return end
    local a=self.G.place(model(self,f) or f.pose,v.localPose)
    if not near(a.p,hand.p,36) then self.fade=nil;return end
    local k=smooth(1-v.age/.1)
    self.hand=self.M.blend(hand,a,k)
    self.grasp,self.weight,self.contact=v.grasp,k*v.weight,"release"
end

function Reload.new(Grasp,Motion)
    local self=setmetatable({G=Grasp,M=Motion,history=Motion.new()},Reload)
    self:reset()
    return self
end
-- Host-only handshake on the equipped FPP Auto-9. The game owns the
-- transaction. Never synthesize ammo, finish a montage or clear a busy flag.
function Reload:commit(result,p,item,ammo)
    if not (result.request and result.manual and self.stage=="pending" and finite(ammo)
        and p.live(item) and (p.name(item) or ""):match("^WP_BerettaAuto9_C ")
        and p.field(item,"CurrentAmmoInClip")==ammo and not p.flag(item,"bIsReloading")) then return end
    local limit=p.try(function()return item:GetAmmoPerClip() end)
    local complete=finite(limit) and limit>0 and ammo>=limit
    -- Partial magazines are valid. Seating may already have consumed the
    -- last available rounds, so racking must not issue another notify.
    local received=self.received
    self.received=nil
    if received and (received.item~=item or received.ammo~=ammo) then return "item changed" end
    if not complete and not received and not p.field(item,"OnMagazineInsert") then return end
    if not complete and not received then
        local ok=pcall(function()item:OnMagazineInsert() end)
        if not p.live(item) then return "item changed" end
        local now=p.field(item,"CurrentAmmoInClip")
        if p.flag(item,"bIsReloading")==true then return "native busy" end
        if not ok or not finite(now) or now<=ammo then
            -- A build may require a running montage for its notify.
            -- Only a rejected, unchanged request may use the native fallback.
            if now==ammo and p.field(item,"Reload") then
                local started,accepted=pcall(function()return item:Reload(5.5) end)
                if started and accepted~=false then return "fast montage" end
            end
            return
        end
        ammo=now
    end
    result.stage,result.locked,result.ammo="ready",false,ammo
    self.stage,self.waitAmmo,self.timer,self.delivery,self.failed="ready",nil,0,nil,nil
    return received and "chambered" or complete and "already full" or "native insert"
end
-- UE's notify and Reload are void. A successful reflected call is not a
-- receipt. Observe the same equipped clip until a real change or timeout.
function Reload:submitted(method)
    if self.stage~="pending" or not self.manual or not finite(self.waitAmmo) then return end
    self.delivery={before=self.waitAmmo,allowFallback=method=="fast montage",left=method=="fast montage" and .23 or .78}
end
function Reload:reset()
    self.stage,self.slide,self.timer="ready",0,0
    self.side,self.index,self.grip,self.eject=nil,false,false,false
    self.drop,self.spent,self.spare,self.drag=nil,nil,nil,nil
    self.rail,self.wall,self.fade=nil,nil,nil
    self.hand,self.grasp,self.contact,self.weight,self.progress=nil,nil,nil,0,0
    self.trail,self.cycle,self.seq=nil,0,0
    self.spring,self.cue,self.manual,self.waitAmmo=nil,nil,nil,nil
    self.delivery,self.failed,self.clasp,self.received=nil,nil,nil,nil
    self.history:reset()
end

-- A small pool of purely visual fragments. Optional cast is a separate
-- single-point scene sweep with the local actor and rig already excluded.
local function fragment(self,origin,v,w,radius)
    return {pose=self.M.blend(origin,origin,0),v=v,w=w,r=radius,age=0}
end
local function fly(self,b,dt,f,older)
    if not b then return end
    b.age=b.age+dt
    if b.age>=(older and 1.25 or 3) then return end
    if b.rest then return b end
    if older then
        -- Decimate the older pieces in a burst, keeping each sweep over
        -- the whole interval so they do not pass through a thin prop.
        b.elapsed=(b.elapsed or 0)+dt
        if b.elapsed<1/36 then return b end
        dt,b.elapsed=b.elapsed,0
    end
    local t,v=self.M.advance(b.pose,b.v,b.w,dt)
    if not t then return end
    local hit=f.cast and f.cast(b.pose,t)
    local n
    if hit and finite(hit.t) and point(hit.normal) then
        n=hit.normal
        t=self.M.blend(b.pose,t,hit.t)
        t.p=plus(t.p,n,(hit.depth or 0)+.08)
    end
    if finite(f.floor) and t.p.z<=f.floor+b.r then
        t.p.z=f.floor+b.r
        n=vec(0,0,1)
    end
    if n then
        local speed=dot(v,n)
        v=plus(v,n,-1.34*min(0,speed))
        v=vec(v.x*.75,v.y*.75,v.z*.75)
        b.w=vec(b.w.x*.6,b.w.y*.6,b.w.z*.6)
        b.rest=n.z>.65 and dot(v,v)<26^2
        t.sleeping=b.rest
    end
    b.pose,b.v=t,v
    return b
end
local function emit(self,f)
    if self.spent then
        local old=self.trail or {}
        self.trail=old
        old[3],old[2],old[1]=old[2],old[1],self.spent
    end
    local base=model(self,f) or f.pose
    local p=offset(self,base,effect.y,1.5-effect.x,effect.z)
    local phase=self.seq%4
    self.seq=self.seq+1
    local v=plus(offset(self,base,-35+16*phase,113+13*phase,109-10*phase).p,base.p,-1)
    self.spent=fragment(self,p,v,vec(-5,12+phase,8),.6)
end
local function abandon(self)
    if self.spare then
        local v,w=self.history:velocity()
        self.drop=fragment(self,self.spare,v,w,2)
    end
    self.spare,self.rail,self.wall=nil,nil,nil
    self.history:reset()
    self.stage="empty"
end
local function output(self,free,pulse,request,f,fallback,confirmed)
    local stage=self.stage
    local trail
    if self.trail then
        trail={}
        for i,b in ipairs(self.trail) do trail[i]=b.pose end
    end
    local missing=stage=="empty" or (self.drag and self.drag.previous=="empty") or false
    local port,slide
    if f and free and pose(f.pose) then
        if stage=="carrying" then port=offset(self,seat(self,f),0,0,-travel+tip)
        elseif stage=="seated" or stage=="pulling" and self.drag.previous=="seated" then
            slide=offset(self,model(self,f) or f.pose,3.8-self.G.slideTravel*self.slide,-upper.x,upper.z+1)
        end
    end
    local grip=self.grasp=="top" and (self.drag or self.clasp or self.fade) or nil
    return {stage=stage,locked=stage~="ready",hideMag=missing or stage=="carrying",
        rackStyle=grip and grip.style,rackFace=grip and grip.face,
        portHint=port,slideHint=slide,failed=self.failed,fallback=fallback,confirmed=confirmed,
        grabbing=stage=="carrying" or stage=="pulling",free=free,pulse=pulse,
        hand=self.hand,grasp=self.grasp,weight=self.weight,contact=self.contact,progress=self.progress,
        request=request==true,manual=self.manual,cue=self.cue,slide=max(self.slide,self.cycle),spare=self.spare,trail=trail,
        drop=self.drop and self.drop.pose,spent=self.spent and self.spent.pose}
end

function Reload:step(dt,f)
    self.cue,self.manual=nil,nil
    if not f or not f.active or not finite(dt) or dt<=0 or dt>.12 then
        self:reset()
        return output(self)
    end
    self.drop=fly(self,self.drop,dt,f)
    self.spent=fly(self,self.spent,dt,f)
    if self.trail then
        for i=1,3 do self.trail[i]=fly(self,self.trail[i],dt,f,true) end
        if not self.trail[1] then self.trail=nil end
    end
    local side=f.side
    local free=side=="r" and "l" or side=="l" and "r" or nil
    local hand=free and f[free]
    local input=pose(hand) and pose(f.pose)
    local same=side==self.side and side~=nil
    local index=input and (hand.index or 0)>=(same and self.index and .32 or .62)
    local grip=input and hand.grip==true
    local press=same and index and not self.index
    local squeeze=same and grip and not self.grip
    local button=f.eject==true and not self.eject
    self.side,self.index,self.grip,self.eject=input and side or nil,index,grip,f.eject==true
    self.hand,self.grasp,self.contact,self.weight,self.progress=nil,nil,nil,0,0
    if self.spring then
        local s=self.spring
        s.age=s.age+dt
        local t=math.min(1,s.age/.085)
        self.slide=s.length*(1-smooth(t))
        if t>=1 then self.spring=nil end
    elseif not self.drag then self.slide=0 end
    self.cycle=max(0,self.cycle-dt*13)
    -- Preserve the item's state on a drop or transfer, but never let a
    -- gesture jump between controllers. A fresh press is needed afterwards.
    if not same or not input then
        self.fade,self.clasp=nil,nil
        if self.stage=="carrying" then abandon(self) end
        if self.stage=="pulling" then self.stage,self.drag=self.drag.previous,nil end
    end
    local pulse,request,fallback,confirmed
    if self.fade then fade(self,dt,f,hand) end
    if self.clasp then
        local h=self.clasp
        local base=model(self,f) or f.pose
        if not hand.reserved and not hand.sceneBlocked and (h.grip and grip or not h.grip and index)
            and near(base.p,hand.p,30) then
            self.hand=self.G.place(base,h.localPose)
            self.grasp,self.weight,self.contact="top",h.weight,"hold"
        else
            self.fade,self.clasp=h,nil
            fade(self,dt,f,hand)
        end
    end
    if side and pose(f.pose) and finite(f.shots) and f.shots>=1 and not f.busy then
        for i=1,min(4,math.floor(f.shots)) do emit(self,f) end
        self.cycle,pulse=1,side
    end
    local delivery=self.delivery
    if delivery and finite(f.ammo) and f.ammo>delivery.before then
        self.delivery,self.waitAmmo,self.failed=nil,nil,nil
        confirmed=true
        if not f.busy then self.stage,pulse="ready",side end
    end
    if f.busy then
        self.received=nil
        if self.delivery then self.delivery.allowFallback=false;self.delivery.left=.18 end
        if self.stage~="busy" then
            self.spare,self.drag,self.rail,self.wall=nil,nil,nil,nil
            self.history:reset()
            self.stage="busy"
        end
    elseif self.delivery then
        local d=self.delivery
        d.left=d.left-dt
        self.stage="pending"
        if d.left<=0 then
            if d.allowFallback and same and input and f.ammo==d.before and not f.suppress then
                d.allowFallback,d.left,fallback=false,.78,true
            else
                self.delivery,self.waitAmmo=nil,nil
                self.failed=f.ammo==d.before and not f.simple or nil
                self.stage,pulse=self.failed and "seated" or "ready",side
            end
        end
    elseif confirmed then
        self.stage="ready"
    elseif self.stage=="busy" then
        self.stage,pulse="ready",side
    elseif self.stage=="pending" then
        -- Some scenes ignore the context action or never report busy.
        -- A timeout only unlocks input. It never credits an item or retries.
        self.timer=self.timer-dt
        if self.timer<=0 or finite(self.waitAmmo) and finite(f.ammo) and f.ammo>self.waitAmmo then self.stage="ready" end
    elseif f.simple then
        -- In button mode the engine owns the whole reload. Recoil, cases
        -- and the visual cycle still use the real ammunition delta above.
        if side and pose(f.pose) and button then request=true end
    elseif side and pose(f.pose) and button then
        if self.stage=="ready" or self.failed or (self.drag and self.drag.previous=="ready") then
            self.failed,self.clasp=nil,nil
            local p=seat(self,f)
            self.drop=fragment(self,p,plus(vec(0,0,-25),self.G.axes(p.q).up,-65),vec(5,-3,2),2)
            self.stage,self.drag,pulse="empty",nil,side
            self.received=nil
            self.cue="magOut"
        end
    elseif input and self.stage=="empty" and press and not hand.reserved and not hand.sceneBlocked
            and point(f.shoulder) and (near(hand.p,f.shoulder,39) or point(f.intent) and near(f.intent,f.shoulder,39)) then
        self.stage,pulse="carrying",free
        self.fade,self.hand,self.contact=nil,nil,nil
        self.grasp,self.weight="carry",1
        self.spare=carry(self,f,hand,free)
        self.history:push(dt,self.spare)
    elseif input and self.stage=="carrying" then
        self.grasp,self.weight="carry",1
        local engaged=self.rail or self.wall
        local entered
        self.spare,entered=guide(self,f,hand,free)
        self.history:push(dt,self.spare)
        if not engaged and self.contact then pulse=free end
        if not index and not entered then
            release(self,model(self,f) or f.pose)
            if not self.fade then self.grasp,self.weight=nil,0 end
            abandon(self)
        elseif entered then
            self.stage,pulse="seated",free
            self.cue="magIn"
            release(self,model(self,f) or f.pose)
            self.spare,self.rail,self.wall=nil,nil,nil
            self.history:reset()
        end
    elseif input and not self.clasp and (self.stage=="seated" or self.stage=="ready" or self.stage=="empty") then
        if (press or squeeze) and not hand.reserved and not hand.sceneBlocked then
            local base=model(self,f) or f.pose
            local d=self.G.relative(base,hand).p
            -- The off-hand trigger may acquire from the side of the case.
            -- Grip below the upper edge is still support or hand-off, except
            -- during a manual reload, when either input can reach the slide.
            local x=min(upper.y+5,max(-6,d.x))
            local low=press and (not f[side] or (f[side].index or 0)<.24) or self.stage=="seated"
            local z=max(low and -4 or upper.z,min(upper.z+5,d.z))
            local radius=self.stage=="seated" and 14 or low and 10 or 7.5
            if (low or d.z>=upper.z-1) and (d.x-x)^2+(d.y+upper.x)^2+(d.z-z)^2<=radius^2 then
                self.fade,self.failed=nil,nil
                local style,face=self.G.rackStyle({y=d.y+upper.x,z=d.z-upper.z},free,squeeze)
                self.drag={p=d,x=min(upper.y+2,max(-4,d.x)),grip=squeeze,previous=self.stage,age=0,
                    style=style,face=face}
                self.stage,pulse="pulling",free
                self.slide,self.spring=0,nil
                topGrip(self,dt,base,hand,free)
            end
        end
    elseif input and self.stage=="pulling" then
        local base=model(self,f) or f.pose
        local d=self.G.relative(base,hand).p
        local a=self.drag.p
        local dx=a.x-d.x
        local down=self.drag.grip and grip or not self.drag.grip and index
        local drift=(a.z-d.z)^2+(a.y-d.y)^2
        local safe=not hand.reserved and not hand.sceneBlocked and drift<=15^2 and dx>=-8 and dx<=32
        -- After a verified stop, a normal overrun before button-up must
        -- not erase the stroke. Still reject tracking jumps and walls.
        if self.drag.cycled and not hand.sceneBlocked and not hand.reserved and drift<=23^2 and dx>=-10 and dx<=43 then safe=true end
        if not safe or not down and not self.drag.cycled and dx<self.G.slideTravel then
            self.hand,self.grasp,self.weight=self.drag.hand,"top",self.drag.weight
            release(self,base)
            self.stage,self.drag=self.drag.previous,nil
            self.spring={length=self.slide,age=0}
        else
            self.slide=min(1,max(0,dx/self.G.slideTravel))
            -- Above tracking noise, before an audible centimetre of lag.
            if dx>=.55 and not self.drag.sounded then
                self.cue,self.drag.sounded="rack",true
            end
            topGrip(self,dt,base,hand,free)
            if self.slide>=1 and not self.drag.cycled then
                self.drag.cycled=true
                pulse=free
                if f.ammo~=0 then emit(self,f) end
            end
            -- Crossing the rear stop is not a release. Keep both the
            -- fingers and the slide coupled, including on the way forward.
            -- The same hold may cross the stop repeatedly, with one debit.
            local returned=self.drag.cycled and self.drag.previous=="seated" and dx<=self.G.slideTravel*.14
            if self.drag.cycled and (not down or returned) then
                local previous=self.drag.previous
                release(self,base)
                if down and self.fade then
                    self.clasp,self.fade=self.fade,nil
                    self.clasp.grip=self.drag.grip
                end
                self.spring={length=self.slide,age=0}
                self.stage,self.drag,pulse=previous,nil,free
                request=previous=="seated"
                self.manual=request
            end
        end
    end
    if self.drag then self.drag.hand,self.drag.weight=self.hand,self.weight end
    if request then
        self.spare,self.drag,self.rail,self.wall=nil,nil,nil,nil
        self.history:reset()
        self.stage,self.timer,pulse,self.waitAmmo="pending",self.manual and .13 or .32,side,f.ammo
    end
    return output(self,free,pulse,request,f,fallback,confirmed)
end
return Reload
