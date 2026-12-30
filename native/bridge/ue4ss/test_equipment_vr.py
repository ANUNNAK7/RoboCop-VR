"""Game-thread dispatch and body-space alignment with real 0.0.49 IK."""
from pathlib import Path
from lupa.lua54 import LuaRuntime

base = Path(__file__).resolve().parent
lua = LuaRuntime(unpack_returned_tuples=True)
scripts = base / "RCVRStereo" / "Scripts"
for name in ("pose", "arms", "grasp"):
    lua.globals().package.loaded[name] = lua.execute((base.parents[2] / "src/rcvr" / (name + ".lua")).read_bytes())
lua.execute("""
local G=require("grasp")
function j(x,y,z) return {p={x=x,y=y,z=z},q={x=0,y=0,z=0,w=1}} end
function arm(sign)
    return {upper=j(0,20*sign,145),lower=j(19,26*sign,121),hand=j(42,19*sign,120),
        finger=j(50,19*sign,120).p,edge={x=0,y=0,z=1},cuff=j(27,24*sign,121)}
end
base={left=arm(-1),right=arm(1)}
body={bind=base}
pose={origin={x=500,y=-400,z=18},yaw=90,left=arm(-1),right=arm(1)}
local phi=math.rad(pose.yaw)/2
local root={p=pose.origin,q={x=0,y=0,z=math.sin(phi),w=math.cos(phi)}}
mesh={IsValid=function()return true end}
masks,uses,fires,releases,draws=0,0,0,0,0
package.loaded.avatar={mask=function(b,m) assert(b==body);masks=m and 1 or 0;return true end}
local candidate={IsValid=mesh.IsValid}
local c={CurrentInteractionCandidate=candidate,IsValid=mesh.IsValid,AreInteractionsBlocked=function()return false end,
    OnInteractionPressed=function()uses=uses+1 end,OnInteractionReleased=function()releases=releases+1 end}
s={pawn={PawnInteractionComponent=c,CanInteract=function()return true end}}
package.loaded.scanner={step=function(ctx) return ctx.p.x end}
package.loaded.hands_vr={}
package.loaded.audio_vr={}
local pressed=false
package.loaded.action={step=function(ctx)
    local down=ctx.p.armInput and ctx.p.a
    if down and not pressed then c:OnInteractionPressed() end
    if not down and pressed then c:OnInteractionReleased() end
    pressed=down
    return {label="test"}
end,reset=function() if pressed then c:OnInteractionReleased() end pressed=false end}
package.loaded.weapon={step=function(ctx)
    seenYaw=ctx.bodyYaw
    assert(ctx.hide(mesh))
    return {side="r",held=true,supported=true,dir={x=0,y=1,z=0},leftTarget=G.place(root,j(far or 53,-7,123))}
end}
package.loaded.fire={step=function(ctx,w)
    if ctx.p.armInput and ctx.p.rightTrigger>.5 then fires=fires+1 end
    return {ammo=31}
end}
package.loaded.hud={step=function(ctx,w,stats)
    assert(ctx.action.label=="test" and stats.ammo==31 and ctx.layer and w.held)
    draws=draws+1
end}
""")
lua.globals().m = lua.execute((scripts / "equipment_vr.lua").read_bytes())
lua.execute("""
local ns=1000000000
local saved,original,env,session=nil,io.open,os.getenv,7
package.loaded.rcvr_paths={}
os.getenv=function(k) assert(k=="LOCALAPPDATA");return "MOCK" end
io.open=function(path,mode)
    assert(path=="MOCK/RCVR/native-reload.txt")
    return {read=function(_,n)assert(n<=16 and mode=="rb");return saved end,
        write=function(_,v)assert(mode=="wb");saved=v;return true end,close=function()return true end}
end
local function frame(t,prev,a,y,dt,changeReload)
    ns=ns+(dt or 13000000)
    local p={rightGrip=0,leftGrip=0,rightTrigger=t,leftTrigger=0,ns=ns,
        token=session,armInput=not prev,preview=prev,a=a,y=y,changeReload=changeReload}
    local w=m.step(s,p,{}, {},body,pose)
    m.display({})
    return p,w
end
frame(1,true)
assert(fires==0 and draws==1 and masks==1)
local v=pose.left.hand.p
assert(math.abs(v.x-53)<.01 and math.abs(v.y+7)<.01 and math.abs(v.z-123)<.01)
assert(pose.left.cuff and pose.left.lower.p.y<-7)
far=76
frame(0,true)
assert(math.abs(pose.left.hand.p.x-far)<.01 and pose.left.shoulder_cm==6)
far=88
frame(0,true)
assert(pose.left.ik.clamped and pose.left.hand.p.x>80 and pose.left.link_ratio<=1.48)
far=nil
frame(1,false)
assert(fires==0 and masks==0)
frame(0,false)
frame(1,false)
assert(fires==1)
frame(0,false,true)
frame(0,false,true)
frame(0,false,false)
assert(uses==1 and releases==1)
for k=1,90 do local p=frame(0,false,false,true);assert(not p.simpleReload) end
assert(not frame(0,false,false,true,nil,true).simpleReload)
frame(1,false,false,false,200000000)
assert(fires==1 and masks==0)
frame(0,false)
frame(0,false,true)
m.reset()
assert(releases==2 and masks==0 and seenYaw==90)
assert(saved==nil,"gameplay must never write the preference")
saved="simple" -- an explicit selection on the pause panel
session=8
assert(frame(0,false).simpleReload)
assert(frame(0,false,false,true,nil,true).simpleReload and saved=="simple")
saved="broken";session=9
assert(not frame(0,false).simpleReload and saved=="broken")
io.open,os.getenv,package.loaded.rcvr_paths=original,env,nil
m.reset()
-- A right wrist that briefly drops out must not unbind the holster, hide
-- the live mesh or interpret a held squeeze as a new pickup on recovery.
local suspends,resets,stops=0,0,0
package.loaded.weapon.suspend=function() suspends=suspends+1 end
package.loaded.weapon.reset=function() resets=resets+1 end
package.loaded.fire.reset=function() stops=stops+1 end
frame(0,false)
local function dropout(dt,live,side)
    ns=ns+dt
    local p={rightGrip=1,leftGrip=0,rightTrigger=0,leftTrigger=0,ns=ns,
        token=session,armInput=live,preview=false,leftLost=side}
    return m.step(s,p,{}, {},body,pose)
end
assert(dropout(33000000,true,true) and suspends==0)
assert(not dropout(33000000,false) and suspends==1 and stops==1 and resets==0 and masks==1)
assert(not dropout(48000000,false) and stops==1)
assert(dropout(52000000,true) and resets==0 and masks==1)
assert(not dropout(35000000,false))
assert(not dropout(120000000,false) and masks==0 and resets==1)
assert(not dropout(34000000,true))
frame(0,false)
assert(dropout(33000000,true))
m.suspend(ns+10000000,"ik")
assert(dropout(39000000,true) and resets==1)
local preserved=0
package.loaded.fire.suspend=function(time)
    assert(ns==time)
    preserved=preserved+1
    return true
end
local before=stops
assert(not dropout(56000000,false))
assert(not dropout(20000000,false))
assert(dropout(74000000,true) and stops==before and preserved==1)
assert(not dropout(50000000,false))
assert(not dropout(100000001,false) and stops==before+1 and preserved==2)
package.loaded.fire.suspend=nil
m.reset()
body={bind={left=arm(-1),right=arm(1)}}
body.bind.left.upper.p={x=20,y=0,z=145}
body.bind.right.upper.p={x=-20,y=0,z=145}
frame(0,true)
assert(math.abs(seenYaw-180)<.001 and body.bind.left.solver.right.x==-1)
m.reset()

-- Simulate the incoming free-arm pass for a rotated skeletal component.
-- A contact changes swivel and bend, never the tracked socket transform.
local G,arms,mathPose=require("grasp"),require("arms"),require("pose")
local function dist(a,b)
    return math.sqrt((a.x-b.x)^2+(a.y-b.y)^2+(a.z-b.z)^2)
end
local weapon
package.loaded.weapon.step=function(ctx) return weapon end
local function trial(theta,side)
    m.reset()
    local h=math.rad(theta)/2
    local offset={p=j(0,0,0).p,q={x=0,y=0,z=math.sin(h),w=math.cos(h)}}
    local axis=G.place(offset,j(0,1,0)).p
    local front=G.place(offset,j(1,0,0)).p
    local function rig(sign)
        local a=arm(sign)
        for _,id in ipairs{"upper","lower","hand","cuff"} do a[id]=G.place(offset,a[id]) end
        a.finger=G.place(offset,{p=a.finger,q=offset.q}).p
        return a
    end
    body={bind={left=rig(-1),right=rig(1)},checked=true,digits={l={},r={}}}
    pose.yaw=-theta
    local sign=side=="l" and -1 or 1
    local support=side=="l" and "left" or "right"
    local main=side=="l" and "right" or "left"
    local function raw(name,x,y,z)
        local a=body.bind[name]
        local ref={upper=a.upper,lower=a.lower,hand=a.hand,cuff=a.cuff,finger={p=a.finger},edge=a.edge,right=axis}
        local wrist=G.place(offset,j(x,y,z))
        local t=arms.solve(mathPose,ref,wrist.p,name:sub(1,1),nil,front,a.edge,true,nil,.013,nil)
        pose[name]={upper=t.upper,lower=t.lower,hand=t.hand,cuff=arms.cuff(ref,t)}
        return pose[name]
    end
    local function take(face,dy,dz,carry)
        weapon={held=true,side=carry and side or main:sub(1,1),supported=face~=nil and not carry,carry=carry}
        if face then
            local x,y,z=pose.origin.x,pose.origin.y,pose.origin.z
            weapon[support.."Target"]=j(x+53,y+7*sign,z+123)
            if not carry then weapon[main.."Target"]=j(x+34,y-7*sign,z+124) end
            weapon.contact={side=side,face=face}
        end
        local before=raw(support,53,(7+(dy or 0))*sign,123+(dz or 0))
        local other=raw(main,34,-7*sign,124)
        frame(0,true)
        local a,b=pose[support],pose[main]
        local elbow=G.relative(offset,a.lower).p
        local wrist=G.relative(offset,a.hand)
        assert(dist(wrist.p,j(53,sign*7,123).p)<1e-4 and math.abs(wrist.q.w)>.9999)
        assert(dist(b.hand.p,other.hand.p)<1e-4 and body.digits[side].last==a)
        if face then
            assert(a.cuff and b.cuff and a.link_ratio<=1.48 and (carry or b.link_ratio<=1.48))
            assert(math.abs(dist(a.lower.p,a.hand.p)-dist(body.bind[support].lower.p,body.bind[support].hand.p)*a.link_ratio)<.001)
        end
        return elbow,G.relative(offset,b.lower).p,a,b,before,other
    end
    local p,q
    local function settle(face,dy,dz,carry)
        local a,b,rawA,rawB
        for i=1,20 do
            local x,y
            x,y,a,b,rawA,rawB=take(face,dy,dz,carry)
            if p then assert(dist(x,p)<2.6 and dist(y,q)<1.5) end
            p,q=x,y
        end
        if face then
            assert(sign*p.y>22 and a.brace==1)
            if carry then assert(b==rawB) else assert(-sign*q.y>25 and b.brace==1) end
        else
            assert(a==rawA and b==rawB)
        end
        return p.z
    end
    local under=settle("under")
    assert(settle("upper")>under+1)
    local lifted=settle("side",10,8)
    assert(settle("side",-10,-8)<lifted-1)
    settle("vertical")
    settle("cup")
    assert(math.abs(settle("under",0,0,true)-under)<1e-4)
    settle(nil)
    return under
end
local expected=trial(0,"l")
for _,theta in ipairs{0,-90,141} do
    for _,id in ipairs{"l","r"} do assert(math.abs(trial(theta,id)-expected)<1e-4) end
end
m.reset()
""")
print("PASS mirrored two-hand IK, carry, contact/release, reach cap, cuff, trigger interlock, reload switch, A, HUD and tracking loss")

lua.execute(r"""
local original=io.open
local sent,closed,opened=0,0,0
local p={token=3651239061,ns=1000000000,id=8190,leftGrip=0,rightGrip=0,rightTrigger=0,leftTrigger=0}
local drop=false
local packet
io.open=function(path,mode)
    assert(mode=="r+b" and path==[[\\.\pipe\RCVR-Haptic-3651239061]])
    opened=opened+1
    if drop then return nil end
    return {
        setvbuf=function(self,mode) assert(mode=="no") end,
        write=function(self,bytes)
            assert(#bytes==24)
            local magic,token,ns,id,l,r=string.unpack("<c4I4i8I4I2I2",bytes)
            assert(magic=="RCH1" and token==p.token and id==p.id and ns==p.ns)
            packet={l,r};sent=sent+1
            return self
        end,
        close=function() closed=closed+1 end}
end
local gun={held=true,side="r",kind="pistol"}
local result,hip={}, {open=false}
local event={}
package.loaded.weapon.step=function(ctx) ctx.hip={hip=hip};return gun end
package.loaded.hands_vr.step=function(ctx)
    if event.side then ctx.pulse(event.side,event.kind) end
    ctx.spikeCue,ctx.handGrab,ctx.palmContact=event.spike,event.grab,event.palm
    ctx.weaponContact,ctx.weaponSpeed=event.wall,event.speed
end
package.loaded.fire.step=function()return result end
local function tick(l,r,dt)
    packet=nil
    p.id,p.ns=p.id+1,p.ns+(dt or 13000000)
    p.armInput=not p.preview
    m.step(s,p,{}, {},body,pose)
    if l then assert(packet and packet[1]==l and packet[2]==r,tostring(p.id))
    else assert(not packet,tostring(p.id)) end
end
tick(0,2);tick();tick()
p.rightTrigger=1;tick() -- the actual clip debit is the event
result.shots=1;tick(0,14)
gun.supported=true;tick(9,14)
gun.kind,gun.side="shotgun","l";tick(15,9)
result.shots=0;gun.supported=false;p.rightTrigger=0
for _,row in ipairs({{"pumpBack",8},{"pumpHome",7},{"rack",8},{"shellIn",5},{"magIn",6}}) do
    result.cue=row[1];tick(2,row[2])
end
result.cue="magOut";tick(4,0)
result.cue=nil;gun.held=false
event={grab="l",spike="spikeExtend"};tick(2,10)
event.spike=nil;tick()
event={spike="spikeRetract"};tick(0,11)
event={side="r",kind="spike",palm={l={speed=150}}};tick(13,12)
event={side="r",kind="wall"};tick(0,1)
event={side="l",kind="impact"};tick(13,0)
event={};hip.open=true;tick(0,3);tick()
hip.open=false;tick(0,3)
gun.held=true;event={wall=true,speed=170};tick(13,0)
event={};gun.blocked=true;tick(1,0);tick()
p.leftLost=true;result.shots=1;tick()
p.leftLost=nil;p.preview=true;tick()
p.preview=false;tick(15,0);tick(15,0)
p.questWheel=true;tick()
p.questWheel=false;tick(nil,nil,70000000)
drop=true;tick() -- busy peer drops the pulse rather than retrying
drop=false;result.shots=0;tick()
assert(sent==closed and opened==sent+1)
io.open=original
m.reset()
""")
print("PASS haptic message format, grips, paired shots, reload, spike, impacts, holster and suppression")
