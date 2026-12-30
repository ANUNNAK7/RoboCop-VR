-- Game-thread coordinator. Only a fresh, tracked OpenXR sample can drive
-- game actions. The desktop path and the older camera test remain read-only.
local G,arms,poseMath=require("grasp"),require("arms"),require("pose")
local avatar=require("avatar")
local M={}
local previous,blocked={},{}
local ctx,w,stats,masked,armed,lastNs,simple,token
local modules={}
local suspended,waitTrigger,lastWarning,gaps,gapGrip,preGrip
-- Send semantic edges, never an arbitrary vibration duration or strength.
-- The host selects a bounded pulse. Larger codes win within one hand/tick.
local cues={wall=1,grab=2,tray=3,magOut=4,shellIn=5,magIn=6,pumpHome=7,
    rack=8,pumpBack=8,support=9,spikeExtend=10,spikeRetract=11,spike=12,impact=13,shot=14,heavy=15}
local peer,feel
local function pulse(side,key)
    local code=cues[key]
    if code and ctx then
        if side=="r" then ctx.pulseR=math.max(ctx.pulseR or 0,code)
        elseif side=="l" then ctx.pulseL=math.max(ctx.pulseL or 0,code) end
    end
end
local function message(p,l,r)
    if not peer or peer.token~=p.token then
        peer={token=p.token,path=[[\\.\pipe\RCVR-Haptic-]]..p.token,miss=0}
    end
    if peer.ns and p.ns<=peer.ns then return end
    peer.ns=p.ns
    local bytes=string.pack("<c4I4i8I4I2I2","RCH1",p.token,p.ns,p.id,l,r)
    -- r+b opens *only* an existing pipe. One client per message, no waits
    -- or retries when the sole pipe instance is still serving a prior one.
    local file=io.open(peer.path,"r+b")
    local ok
    if file then
        file:setvbuf("no")
        ok=file:write(bytes)
        file:close()
    end
    peer.miss=ok and 0 or peer.miss+1
    if peer.miss==4 and not peer.warned then
        print("[RCVR2] HAPTICS channel busy or unavailable\n")
        peer.warned=true
    end
end
local function feedback(p)
    if not p.id or not p.armInput or p.preview or p.questWheel or waitTrigger or ctx.dt>.055 then
        feel=nil
        return
    end
    if not feel then feel={} end
    local h=feel
    if ctx.handGrab and ctx.handGrab~=h.grab then pulse(ctx.handGrab,"grab") end
    h.grab=ctx.handGrab
    if ctx.spikeCue then pulse("r",ctx.spikeCue) end
    local hip=ctx.hip and ctx.hip.hip
    local open=hip and hip.open==true
    if hip and h.hip==hip and h.open~=open then pulse("r","tray") end
    h.hip,h.open=hip,open
    local hand=w and w.held and w.side
    if hand then
        local other=hand=="r" and "l" or "r"
        if w~=h.weapon or hand~=h.hand then pulse(hand,"grab") end
        if w.supported and not h.brace and not w.regrip then pulse(other,"grab") end
        local cue=stats and stats.cue
        if cue=="magOut" then pulse(hand,cue)
        elseif cue and cues[cue] then
            pulse(w.reloadHand or other,cue)
            pulse(hand,"grab")
        end
        if stats and (stats.shots or 0)>0 then
            local heavy=w.kind=="shotgun" or w.kind=="heavy" or w.kind=="launcher"
            pulse(hand,heavy and "heavy" or "shot")
            if w.supported then pulse(other,"support") end
        end
        if ctx.weaponContact or (w.blocked and not h.block) then
            pulse(hand,(ctx.weaponSpeed or 0)>=105 and "impact" or "wall")
            if w.supported then pulse(other,"wall") end
        end
    end
    h.weapon,h.hand,h.brace,h.block=w,hand,w and w.supported,w and w.blocked
    for _,id in ipairs({"l","r"}) do
        local palm=ctx.palmContact and ctx.palmContact[id]
        local touching=ctx.wallWrist and ctx.wallWrist[id]~=nil
        if palm and (palm.speed or 0)>=105 then pulse(id,"impact")
        elseif touching and not h[id] then pulse(id,"wall") end
        h[id]=touching
    end
    local l=p.leftLost and 0 or ctx.pulseL or 0
    local r=p.rightLost and 0 or ctx.pulseR or 0
    if l+r>0 then pcall(message,p,l,r) end
end
local function get(name)
    if blocked[name] then return end
    if not modules[name] then
        local ok,m=pcall(require,name)
        if not ok then
            blocked[name]=true
            print("[RCVR2] LOAD "..name.." "..tostring(m).."\n")
            return
        end
        modules[name]=m
    end
    return modules[name]
end
local function reset(name)
    local m=modules[name]
    if m and m.reset then pcall(m.reset) end
end
local function call(name,fn,...)
    local m=modules[name]
    if not m or blocked[name] or not m[fn] then return end
    local ok,res=pcall(m[fn],...)
    if ok then return res end
    print("[RCVR2] SUSPEND "..name.."."..fn.." "..tostring(res).."\n")
    blocked[name]=true
    reset(name)
end
local function hide(mesh)
    if not ctx or not mesh or not mesh:IsValid() then return false end
    if not avatar.mask(ctx.body,mesh) then return false end
    masked=true
    return true
end
function M.reset()
    token=nil
    feel=nil
    suspended,waitTrigger,gapGrip,preGrip=nil,nil,nil,nil
    reset("hands_vr")
    reset("audio_vr")
    reset("action")
    reset("scanner")
    reset("fire")
    reset("weapon")
    reset("hud")
    if ctx then pcall(avatar.mask,ctx.body,nil) end
    ctx,w,stats,masked,armed,lastNs=nil,nil,nil,nil,false,nil
    previous,blocked={},{}
end
-- Input can disappear just before the director takes over a door action.
-- Still release every live object at 150 ms. Preserve only a hand-local
-- snapshot, and only for the same player entering the action within 400 ms
-- of the last good input. Do not feed this to ordinary gameplay.
local function matchesGap(s,p)
    if not gapGrip then return false end
    local g=gapGrip.grip
    if p.preview or p.token~=g.token or s.worldId~=g.world or s.pawnId~=g.pawn
        or (s.murphy==true)~=gapGrip.murphy or not p.ns or p.ns<gapGrip.at
        or p.ns-gapGrip.at>400000000 then
        gapGrip=nil
        return false
    end
    return true
end
local function resetAfterGap(ns)
    local keep
    if ctx and lastNs and ns>=lastNs and ns-lastNs<=400000000 then
        local grip=M.sceneGrip(ctx.s,ctx.p)
        if grip then keep={grip=grip,at=lastNs,murphy=ctx.s.murphy==true} end
    end
    M.reset()
    gapGrip=keep
end
-- Missing a pose is not a grip-up. Stop native actions right away, but
-- retain the mesh, magazine, holster and primary attachment for a short
-- gap on this pawn. No release velocity crosses the gap.
function M.suspend(ns,why)
    if not ctx then return end
    if not lastNs or ns<lastNs or ns-lastNs>150000000 then resetAfterGap(ns);return end
    if suspended then return end
    feel=nil
    suspended,waitTrigger=true,true
    if not call("fire","suspend",ns) then reset("fire") end
    if not call("action","suspend") then reset("action") end
    reset("hands_vr")
    reset("scanner")
    call("weapon","suspend")
    stats=nil
    gaps=(gaps or 0)+1
    if not lastWarning or ns<lastWarning or ns-lastWarning>4000000000 then
        print("[RCVR2] INPUT suspend="..why.." gaps="..gaps.."\n")
        lastWarning,gaps=ns,0
    end
end
function M.finish() call("fire","finish") end
function M.heading(s) call("fire","heading",s) end
-- A door montage may unequip the native weapon before returning control.
-- Carry only the player's last grip intent. Never carry a UObject, old
-- velocity, reload transaction or trigger edge across a sequence.
function M.sceneGrip(s,p)
    if not ctx and matchesGap(s,p) then
        local grip=gapGrip.grip
        gapGrip=nil
        return grip
    end
    if not ctx or p.preview or ctx.p.preview or not ctx.p.armInput or p.token~=token or not s.worldId
        or not s.pawnId or s.worldId~=ctx.s.worldId or s.pawnId~=ctx.s.pawnId then return end
    if preGrip and not w and p.ns and p.ns>=preGrip.at and p.ns-preGrip.at<=400000000
        and preGrip.grip.token==p.token and preGrip.grip.pawn==s.pawnId and preGrip.grip.world==s.worldId
        and preGrip.murphy==(s.murphy==true) then
        local saved=preGrip.grip
        preGrip=nil
        return saved
    end
    local side=w and w.held and not w.docked and w.side
    if side~="l" and side~="r" then side=false end
    local fit=side and call("weapon","sceneFit",side)
    return {side=side,class=w and (w.nativeClass or w.class),token=p.token,world=s.worldId,pawn=s.pawnId,fit=fit}
end

local function holding(p,side)
    if side=="r" then return (p.rightGrip or 0)>=.34 end
    return side=="l" and (p.leftGrip or 0)>=.34
end
local function beforeSceneAction()
    local grip=M.sceneGrip(ctx.s,ctx.p)
    if grip and grip.side and w and holding(ctx.p,grip.side) then
        preGrip={at=ctx.p.ns,grip=grip,murphy=ctx.s.murphy==true}
    end
    return grip
end

-- Re-solve only a hand moved by weapon contact, slide, support or transfer.
-- Transform the requested world wrist back through the avatar's root once.
local function rotate(q,v)
    local x,y,z=2*(q.y*v.z-q.z*v.y),2*(q.z*v.x-q.x*v.z),2*(q.x*v.y-q.y*v.x)
    return {x=v.x+q.w*x+q.y*z-q.z*y,y=v.y+q.w*y+q.z*x-q.x*z,z=v.z+q.w*z+q.x*y-q.y*x}
end
local function diff(a,b) return {x=a.x-b.x,y=a.y-b.y,z=a.z-b.z} end
local function norm(v) return math.sqrt(v.x*v.x+v.y*v.y+v.z*v.z) end
-- UE's skeletal component may be rotated relative to the chest. Match
-- avatar.hpp and cache the shoulder line for this skeleton only.
local function facing(b)
    if not b.rightAxis then
        local r=diff(b.right.upper.p,b.left.upper.p)
        local d=norm(r)
        assert(d>1,"invalid shoulder axis")
        b.rightAxis={x=r.x/d,y=r.y/d,z=r.z/d}
        b.headingOffset=math.deg(math.atan(-r.x,r.y))
    end
    return b.headingOffset
end
local function bind(b)
    return {upper=b.upper,lower=b.lower,hand=b.hand,cuff=b.cuff,edge=b.edge,
        finger=b.finger and {p=b.finger},right=ctx.body.bind.rightAxis,
        span=norm(diff(b.lower.p,b.upper.p))+norm(diff(b.hand.p,b.lower.p))}
end
-- Keep reference finger contacts immutable. Rebuild only the displaced
-- solver joints, and only while the chest is moving.
local links={"upper","lower","hand","cuff","finger"}
local function displace(arm,b,lean)
    if lean==(arm.lean or 0) then return end
    local x,y=-arm.right.y*lean,arm.right.x*lean
    for _,key in ipairs(links) do
        local j=b[key]
        if j then
            local p=j.p or j
            if arm[key]==j or (key=="finger" and arm[key].p==j) then
                arm[key]={p={z=p.z},q=j.q}
            end
            arm[key].p.x,arm[key].p.y=p.x+x,p.y+y
        end
    end
    arm.lean=lean
end
-- Keep both wrists on their contacts. The shared solver has already
-- advanced the shoulder and fitted both links here. Leave the elbow room
-- to clear the armour by increasing the bend, within its same reach cap.
-- Cache this adapter on the arm, never mutate the shared pose library.
local function weaponIK(arm,sign)
    return {arm_ik=function(origin,wrist,pole,a,b,prior,step)
        local dx,dy,dz=wrist.x-origin.x,wrist.y-origin.y,wrist.z-origin.z
        local r=arm.right
        local cross=math.max(0,math.min(1,-sign*(dx*r.x+dy*r.y)/22))
        local bow=arm.span*(.43+.08*cross)
        local length=math.min(arm.span*1.48,math.sqrt(dx*dx+dy*dy+dz*dz+bow*bow))
        local ratio=1+arm.brace*math.max(0,length/(a+b)-1)
        local flare=sign*arm.brace*(.24+.22*cross)
        pole.x,pole.y=pole.x+r.x*flare,pole.y+r.y*flare
        local ik,reason=poseMath.arm_ik(origin,wrist,pole,a*ratio,b*ratio,prior,step)
        if ik then ik.linkScale=ratio end
        return ik,reason
    end}
end
-- Difference between the tracked and fitted wrists steers swivel, not
-- translation. A palm reaching over the receiver lifts the elbow more
-- than a hand cupping a pistol or supporting a fore-end from underneath.
local lift={upper=21,side=10,vertical=5,cup=0,under=-5}
local function trackedBend(cur)
    local v=diff(cur.lower.p,cur.upper.p)
    local d=diff(cur.hand.p,cur.upper.p)
    local span2=d.x*d.x+d.y*d.y+d.z*d.z
    if span2>1 then
        local t=(d.x*v.x+d.y*v.y+d.z*v.z)/span2
        v.x,v.y,v.z=v.x-t*d.x,v.y-t*d.y,v.z-t*d.z
    end
    return v
end
local function adjust(side,id,target,root)
    local prior=previous[id]
    if not target and not (prior and (prior.brace>0 or prior.settle)) then previous[id]=nil;return end
    local cur=ctx.pose[side]
    local t=target and G.relative(root,target) or cur.hand
    local offset=diff(cur.hand.p,t.p)
    local wall=ctx.wallWrist and ctx.wallWrist[id]==target
    if not (norm(offset)<(wall and 88 or 55)) then previous[id]=nil;return end
    local base=ctx.body.bind[side]
    local arm=base.solver
    local sign=id=="l" and -1 or 1
    if not arm then
        arm=bind(base)
        arm.inverse=G.relative(base.hand,{p=base.hand.p,q={x=0,y=0,z=0,w=1}})
        arm.forward=diff(base.finger or base.hand.p,base.hand.p)
        arm.pose=weaponIK(arm,sign)
        base.solver=arm
    end
    displace(arm,base,ctx.p.lean or 0)
    local support
    local contact=w and w.contact and w.contact.side==id and w.contact
    if target and not wall and target~=ctx.spikeWrist and w and w.held and
            (w.supported or w.reloadHand==id or (w.carry and contact)) then
        local out=sign*(id==w.side and not w.carry and 3 or 8)
        offset.x,offset.y=offset.x+arm.right.x*out,offset.y+arm.right.y*out
        if contact and not w.reloadHand then
            offset.z=offset.z+(lift[contact.face] or 0)
        end
        support=offset
    end
    local delta=G.place(t,arm.inverse).q
    local f=rotate(delta,arm.forward)
    local u=rotate(delta,base.edge or {x=0,y=0,z=1})
    -- Let the native free arm supply the first bend. A released wrist may
    -- still have a brief visual correction, but no longer braces the elbow.
    if not prior and support then prior={brace=0,ik={bend=trackedBend(cur)}} end
    local b=prior and prior.brace or 0
    arm.brace=b*b*(3-2*b)
    local solved=arms.solve(b>0 and arm.pose or poseMath,arm,t.p,id,prior,f,u,true,nil,ctx.dt,support)
    if not solved then previous[id]=nil;return end
    solved.link_ratio=solved.link_ratio*(solved.ik.linkScale or 1)
    solved.hand.q=t.q
    if base.cuff then solved.cuff=arms.cuff(arm,solved) end
    -- On a wide turn the swivel/twist limiter can outlive the brace.
    -- Finish that turn before yielding to the incoming native pose.
    if not target and solved.brace==0 then
        local a,r=cur.lower.q,solved.lower.q
        local time=(prior.settle or 0)+ctx.dt
        if time<.3 and (norm(diff(cur.lower.p,solved.lower.p))>1 or
                math.abs(a.x*r.x+a.y*r.y+a.z*r.z+a.w*r.w)<.998) then
            solved.settle=time
        end
    end
    previous[id]=(target or solved.brace>0 or solved.settle) and solved or nil
    ctx.pose[side]=solved
    if ctx.digits then ctx.digits[id].last=solved end
end
-- Shared by both games. Never put preferences in an installation or a save.
-- The VR settings panel is the only writer. A held controller button, an
-- old packet or a wheel cancellation must never change this preference.
local function preference()
    if not package.loaded.rcvr_paths or not os or not os.getenv then return false end
    local root=os.getenv("LOCALAPPDATA")
    if not root or root=="" then return false end
    local path=root.."/RCVR/native-reload.txt"
    local f=io.open(path,"rb")
    if not f then return false end
    local text=f:read(16)
    f:close()
    return text=="simple"
end
local function control(p,s,dt,back)
    if p.token~=token then
        local ok,v=pcall(preference)
        simple=ok and v==true
        token=p.token
    end
    if dt<=0 or dt>.12 or not p.armInput then armed=false end
    if not p.armInput or s.pawn.bInputEnabled==false or s.pawn.bIsLocalViewTarget==false then
        armed=false
    elseif not armed and back and back.side and not p.preview
        and (back.side=="r" and p.rightGrip>=.34 or back.side=="l" and not p.leftLost and p.leftGrip>=.34) then
        -- Holding the same grip through a scripted door isn't a new draw.
        -- Still require real trigger release before any shot is allowed.
        armed,waitTrigger=true,true
    elseif not armed and p.rightTrigger<.15 and p.leftTrigger<.15 and p.rightGrip<.22 and p.leftGrip<.22
            and not (p.a or p.b or p.x or p.y) then armed=true end
    if not armed then
        p.armInput=false
        p.a,p.b,p.x,p.y=false,false,false,false
    end
    p.simpleReload=simple
end
function M.step(s,p,rig,eyes,body,pose,back)
    if back and (back.done or back.token~=p.token or back.world~=s.worldId or back.pawn~=s.pawnId
        or p.preview or not back.untilNs or p.ns>back.untilNs) then back=nil end
    local dt=lastNs and (p.ns-lastNs)*1e-9 or 0
    if ctx and (dt<=0 or body~=ctx.body or p.token~=token or
          (not not ctx.p.preview)~=(not not p.preview) or
          s.pawn.bInputEnabled==false or s.pawn.bIsLocalViewTarget==false) then
        M.reset()
    elseif ctx and p.ns-lastNs>150000000 then
        resetAfterGap(p.ns)
    end
    if gapGrip then matchesGap(s,p) end
    if p.leftLost and w and w.side=="l" then p.armInput=false end
    if ctx and ctx.p.armInput and not p.armInput then
        M.suspend(p.ns,"tracking")
        return
    end
    if ctx and dt>.12 then M.suspend(p.ns,"late") end
    if suspended then
        dt=math.max(.001,math.min(.12,dt))
        suspended=nil
    end
    lastNs=p.ns
    control(p,s,dt,back)
    if waitTrigger then
        -- F.reset also requires an observed physical release. Never feed
        -- a synthetic zero to that guard and then fire on a held trigger.
        if p.rightTrigger<.15 and p.leftTrigger<.15 then waitTrigger=nil end
        p.a,p.b,p.x,p.y,p.l3,p.r3=false,false,false,false,false,false
    end
    if not p.armInput and not p.preview then
        if ctx then M.reset() end
        return
    end
    gapGrip=nil
    ctx={s=s,p=p,rig=rig,eyes=eyes,body=body,digits=body.digits,pose=pose,hide=hide,resumeGrip=back,bodyYaw=pose.yaw+facing(body.bind),
        dt=dt>0 and dt<=.12 and dt or 1/72,pulse=pulse}
    -- One read-only world transform per input wrist and packet, after
    -- gait compensation but before the gun and contact IK modify pose.
    -- Neither a controller loss nor a change of pawn carries this forward.
    if p.family then
        local a=math.rad(pose.yaw)*.5
        local root={p=pose.origin,q={x=0,y=0,z=math.sin(a),w=math.cos(a)}}
        ctx.tracked={root=root,l=G.place(root,pose.left.hand),r=G.place(root,pose.right.hand)}
    end
    local first=not body.checked
    if first then print("[RCVR2] START action\n") end
    if ctx.digits then ctx.digits.l.last,ctx.digits.r.last=pose.left,pose.right end
    masked=false
    ctx.actionChecked=true
    if preGrip and (p.ns-preGrip.at>400000000 or not holding(p,preGrip.grip.side)) then preGrip=nil end
    ctx.beforeSceneAction=beforeSceneAction
    ctx.noTouch=waitTrigger
    if w then
        ctx.leftBusy=w.held and (w.side=="l" or w.supported or w.spinning) or w.reloadHand=="l"
        ctx.rightBusy=w.held and (w.side=="r" or w.supported or w.spinning) or w.reloadHand=="r"
    end
    get("action")
    -- Fire counts actual rounds consumed in the previous update.
    ctx.action=call("action","step",ctx,stats and stats.shots or 0)
    if not s.murphy then
        if first then print("[RCVR2] START scanner\n") end
        get("scanner")
        ctx.scan=call("scanner","step",ctx)
    end
    if first then print("[RCVR2] START weapon\n") end
    if not s.murphy and not p.preview and not p.leftLost and get("hands_vr") then
        ctx.blockDraw=call("hands_vr","blockDraw",ctx,w)
    end
    get("weapon")
    w=call("weapon","step",ctx)
    if w and preGrip and (w.docked or not w.held or w.side~=preGrip.grip.side
        or (w.nativeClass or w.class)~=preGrip.grip.class) then preGrip=nil end
    if p.leftLost then
        if not body.missedLeft then reset("hands_vr");body.missedLeft=true end
    elseif not p.preview then
        body.missedLeft=nil
        get("hands_vr")
        call("hands_vr","step",ctx,w)
        if ctx.spikeTip then call("action","spike",ctx) end
    end
    if first then print("[RCVR2] START fire\n");body.checked=true end
    if not masked then
        if avatar.maskStock then avatar.maskStock(body) else avatar.mask(body,nil) end
    end
    get("fire")
    stats=call("fire","step",ctx,w)
    if not p.preview then
        feedback(p)
        get("audio_vr")
        call("audio_vr","step",ctx,w,stats)
    end
    local action=ctx.scan~=nil or ctx.spikeActive or ctx.handGrab~=nil
    local shot=stats and stats.shots and stats.shots>0
    p.keepMotion=action or p.rightTrigger>.25 or p.leftTrigger>.25 or shot
    if p.rawEyes then
        p.rawAction,p.rawShot,p.rawImpact=action,shot,ctx.wallHit
    end
    local walls=ctx.wallWrist
    local out=w and not w.reloadHand and not ctx.handGrab and w.outgoing
    if walls or ctx.spikeWrist or out or (w and (w.leftTarget or w.rightTarget)) or previous.l or previous.r then
        local root=ctx.tracked and ctx.tracked.root
        if not root then
            local a=math.rad(pose.yaw)*.5
            root={p=pose.origin,q={x=0,y=0,z=math.sin(a),w=math.cos(a)}}
        end
        adjust("left","l",w and w.leftTarget or walls and walls.l or out and out.side=="l" and out.target,root)
        adjust("right","r",ctx.spikeWrist or (w and w.rightTarget) or walls and walls.r or out and out.side=="r" and out.target,root)
    else previous.l,previous.r=nil,nil end
    return w
end
function M.display(layer)
    if not ctx or suspended then return end
    ctx.layer=layer
    get("hud")
    call("hud","step",ctx,w,stats)
end
return M
