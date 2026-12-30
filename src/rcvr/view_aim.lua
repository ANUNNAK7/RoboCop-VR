-- The game samples its local player's view on the game thread. The VR
-- compositor instead receives the unmodified base heading, as in GRVR.
-- Never use a UObject in an XInput or stereo callback.
local A={}
A.__index=A
local function wrap(a)return (a+180)%360-180 end
local function finite(n)return type(n)=="number" and n==n and math.abs(n)<1e8 end
local function usable(v)return v and finite(v.x) and finite(v.y) and finite(v.z) end
local function angles(r)return r and finite(r.Yaw) and finite(r.Pitch) and finite(r.Roll) end
local function diff(a,b)
    return math.sqrt((a.x-b.x)^2+(a.y-b.y)^2+(a.z-b.z)^2)
end
local function free(p,pawn,pc)
    return p.live(pawn) and p.live(pc) and p.field(pawn,"Controller")==pc
        and p.field(pc,"bShowMouseCursor")~=true and p.field(pc,"bCinematicMode")~=true
        and p.field(pawn,"bInCinematicMode")~=true and p.field(pawn,"bInputEnabled")~=false
        and p.field(pawn,"bIsLocalViewTarget")~=false
        and not (pc.GetViewTarget and pc:GetViewTarget()~=pawn)
end
function A.new(p,controls)
    return setmetatable({p=p,c=controls,total=0},A)
end
function A:reset()
    self:finish()
    self.k,self.tail,self.item,self.side,self.draw,self.report=nil,nil,nil,nil,nil,nil
end
-- Called after the rendered model and the cursor have been resolved. Both
-- a triangle hit and the end of an unobstructed ray are valid targets.
function A:prepare(k,enabled)
    local c=self.c
    local out=k.output
    if not (enabled and k.rig and k.visor and k.visor.visible and usable(k.visor.endpoint)
            and k.item and out and out.side and not k.suppress and not k.practice
            and not k.noInput and c.enabled and c.quest and c.managed and c.side==out.side) then
        self:reset();return
    end
    if k.item~=self.item or out.side~=self.side then
        self:reset()
        self.item,self.side=k.item,out.side
    end
    self.k=k
end
local function requested(self,k,dt)
    local c=self.c
    if not (dt>=.001 and dt<=.055 and c.age<.12 and c.neutral and c.enabled
        and c.side==self.side and c.managed and k.rig and k.rig.shown and k.item==self.item) then
        self.tail=nil
        return false
    end
    local hold,value
    if self.side=="r" then hold,value=c.r,c.rt else hold,value=c.l,c.lt end
    if not hold then self.tail=nil;return false end
    if (value or 0)>.09 then self.tail=.16
    elseif self.tail then self.tail=self.tail-dt end
    return (self.tail or 0)>0
end
local function apply(self,k)
    local p,rig=self.p,k.rig
    local pawn=rig.pawn
    local pc=p.field(pawn,"Controller")
    if not (free(p,pawn,pc) and p.live(self.item) and p.field(pawn,"Weapon")==self.item) then return end
    local pcm=p.live(p.field(pc,"PlayerCameraManager"))
    if not (pcm and pcm.GetCameraLocation and pc.GetControlRotation and pc.SetControlRotation) then
        error("native camera API unavailable")
    end
    local eye=p.xyz(pcm:GetCameraLocation())
    local target=k.visor.endpoint
    if not (usable(eye) and usable(target) and usable(rig.eye) and diff(eye,rig.eye)<170) then
        return
    end
    local dx,dy,dz=target.x-eye.x,target.y-eye.y,target.z-eye.z
    local planar=math.sqrt(dx*dx+dy*dy)
    if planar*planar+dz*dz<4 then return end
    local r=pc:GetControlRotation()
    if not angles(r) then return end
    local yaw=planar<.005 and r.Yaw or math.deg(math.atan(dy,dx))
    local pitch=math.max(-89.5,math.min(89.5,math.deg(math.atan(dz,planar))))
    local t={pc=pc,pawn=pawn,base=r.Yaw,oldPitch=r.Pitch,roll=r.Roll,
        yaw=yaw,pitch=pitch,target=target,eye=eye,side=self.side}
    self.active=t
    -- The stock FPP camera follows pawn yaw, while pitch comes from the
    -- controller. Keep its original yaw policy, including in cinematics.
    -- Sample the pawn before changing control (some builds follow immediately).
    if p.field(pawn,"bUseControllerRotationYaw")==true and pawn.K2_GetActorRotation and pawn.K2_SetActorRotation then
        local a=pawn:K2_GetActorRotation()
        if angles(a) then t.actorBase=a.Yaw;t.actor=a end
    end
    -- Publish only numeric data before handing the view to the game.
    self.draw={base=t.base,yaw=yaw}
    t.changed=true
    r.Pitch,r.Yaw=pitch,yaw
    pc:SetControlRotation(r)
    if t.actor and math.abs(wrap(yaw-t.actorBase))>.001 then
        t.actor.Yaw=yaw
        t.aligned=pawn:K2_SetActorRotation(t.actor,true)~=false
    end
    self.total=self.total+1
end
function A:begin(dt)
    if self.active then self:finish() end
    self.draw,self.report=nil,nil
    local k=self.k
    if self.failed or not (k and requested(self,k,dt)) then return end
    local ok,err=pcall(apply,self,k)
    if not ok then
        self:finish()
        self.draw,self.failed=nil,tostring(err)
    end
end
-- Handle stock stick input arriving inside a tick, without accumulating the
-- previous hand yaw as a head turn. The same snapshot is used for both eyes.
function A:early(r)
    local d=self.draw
    if not (d and r and finite(r.Yaw)) then return end
    if not d.final then
        local delta=wrap(r.Yaw-d.yaw)
        if math.abs(wrap(r.Yaw-d.base))<math.abs(delta) and math.abs(wrap(r.Yaw-d.base))<.2 then
            d.final=r.Yaw
        else d.final=math.abs(delta)<35 and wrap(d.base+delta) or d.base end
    end
    r.Yaw=d.final
end
local function restore(self,t)
    local p=self.p
    if not (t.changed and p.live(t.pc) and p.live(t.pawn) and p.field(t.pawn,"Controller")==t.pc) then return end
    local pc=t.pc
    local r=pc:GetControlRotation()
    if not angles(r) then return end
    local delta=wrap(r.Yaw-t.yaw)
    -- An external camera, respawn or cinematic may now own this controller.
    if not free(p,t.pawn,pc) and (math.abs(delta)>.05 or math.abs(r.Pitch-t.pitch)>.05) then return end
    if math.abs(delta)>=35 or math.abs(wrap(r.Yaw-t.base))<.001 then delta=0 end
    local actual=wrap(t.base+delta)
    t.turn=delta
    if self.draw then self.draw.final=actual end
    local report={yaw_error=wrap(r.Yaw-t.yaw),pitch_error=wrap(r.Pitch-t.pitch),heading=actual,side=t.side,
        target_yaw=t.yaw,target_pitch=t.pitch,base_yaw=t.base,actor_base=t.actorBase,aligned=t.aligned}
    self.report=report
    r.Yaw,r.Pitch,r.Roll=actual,t.oldPitch,t.roll
    pc:SetControlRotation(r)
    -- This is a separate, read-only game view trace, not proof of damage.
    local v=p.field(pc,"WeaponTraceEnd")
    local pt=v and p.xyz(v)
    if usable(pt) and (pt.x~=0 or pt.y~=0 or pt.z~=0) then
        report.view_end=pt
        report.view_gap_cm=diff(pt,t.target)
        local x,y=pt.x-t.eye.x,pt.y-t.eye.y
        if x*x+y*y>1 then
            report.trace_yaw=math.deg(math.atan(y,x))
            report.trace_yaw_error=wrap(report.trace_yaw-t.yaw)
        end
    end
end
local function restoreYaw(self,t)
    local p,pawn=self.p,t.pawn
    if not (t.actorBase and t.changed and p.live(pawn) and p.live(t.pc)
        and p.field(pawn,"Controller")==t.pc) then return end
    local a=pawn:K2_GetActorRotation()
    if not angles(a) then return end
    local goal=wrap(t.actorBase+(t.turn or 0))
    local report=self.report
    if report then report.actor_yaw=a.Yaw;report.actor_error=wrap(a.Yaw-t.yaw) end
    -- Only undo the yaw we lent to this frame. A scripted turn or a
    -- possession change owns its own rotation. Never copy back a position.
    if math.abs(wrap(a.Yaw-goal))>.001 and
       (math.abs(wrap(a.Yaw-t.yaw))<.1 or math.abs(wrap(a.Yaw-t.yaw-(t.turn or 0)))<.1) then
        a.Yaw=goal
        if pawn:K2_SetActorRotation(a,true)==false then error("native heading restore failed") end
    end
end
function A:finish()
    local t=self.active
    if not t then return end
    self.active=nil
    local ok,err=pcall(restore,self,t)
    local restored,msg=pcall(restoreYaw,self,t)
    if not restored then ok,err=false,msg end
    if not ok then self.failed=tostring(err) end
end
return A
