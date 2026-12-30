"""Quest locomotion on the game thread using doubles of the reflected UE API."""
from pathlib import Path

from lupa.lua54 import LuaRuntime

SRC = Path(__file__).parent / "RCVRStereo" / "Scripts"


def test():
    lua = LuaRuntime(unpack_returned_tuples=True)
    controls = lua.execute((SRC / "controls.lua").read_text(encoding="utf-8"))
    lua.execute(CASES, controls)
    lua.execute(CONTINUITY, controls)
    lua.execute(VIDEO_HITCH, controls, lua.execute((SRC / "stream.lua").read_bytes()))
    lua.execute(BUTTONS, controls)
    lua.execute(FILM, controls)
    print("PASS Quest abilities: granted classes, rejected, unavailable, interrupted and single-use requests")
    print("PASS Family captions: localized dialogue and options share the right view, "
          "DPI, camera changes, restore, owner and animation guards")
    print("PASS Quest cadence: 120 Hz XR vs 30 Hz UE, grip occlusion, skipped tracking break, "
          "bounded refill, release, pause and slow frames")
    print("PASS Quest commands: Y inventory tap, left palm release, X and Y holds, sprint, night vision, "
          "recenter exclusion, gamepad staleness and stock popup visibility")
    print("PASS Quest controls: head-relative walk, analogue diagonals, horizontal turn, "
          "vertical reservation, pause, focus, stale data, input locks and isolation")


CASES = """
local controls=...
local logs={}
function print(line) logs[#logs+1]=line end
local reads=0
function StaticFindObject(name)
    reads=reads+1
    assert(name:find("/Script/Engine.",1,true)==1)
    return {IsValid=function()return true end}
end
local pc={yaw=0}
local pawn={bInputEnabled=true,bIsLocalViewTarget=true}
local s={pc=pc,pawn=pawn,yaw=0}
local p={token=1,flags=1,ns=1000000000,pose={{yaw=0},{},{},{},{}}}
local moves,turns=0,0
local function close(a,b)assert(math.abs(a-b)<1e-6,tostring(a)..' ~= '..tostring(b))end
function pc:GetControlRotation()
    if self.dlc then return {pitch=-21,Yaw=self.yaw,Roll=1} end
    return {Pitch=-21,Yaw=self.yaw,Roll=1}
end
function pc:SetControlRotation(rot)
    turns=turns+1
    assert(rot.Pitch==-21 and rot.pitch==-21 and rot.Roll==1)
    self.yaw=rot.Yaw
end
function pc:IsLookInputIgnored()return self.ignore==true end
function pawn:IsMoveInputIgnored()return self.ignore==true end
function pawn:AddMovementInput(v,gain,force)
    assert(force==false and v.Z==0)
    assert(gain>0 and gain<=1)
    close(v.X^2+v.Y^2,1)
    self.x,self.y,self.gain=v.X,v.Y,gain
    moves=moves+1
end
local function step(lx,ly,rx,ry,interval)
    p.lx,p.ly,p.rx,p.ry=lx,ly,rx,ry
    p.ns=p.ns+(interval or 10000000)
    controls.step(s,p)
end
local function neutral()step(0,0,0,0)end
local function idle(...)
    local oldM,oldT=moves,turns
    step(...)
    assert(oldM==moves and oldT==turns)
end
-- Held sticks cannot move the player at spawn, after a scene change or on
-- first regaining tracking. Recenter once in actual gameplay to arm.
idle(0,1,1,0)
idle(0,1,1,0)
neutral()
idle(.1,.1,.2,0)
for base=-180,180,5 do
    for _,angle in ipairs({-111,0,77}) do
        s.yaw,pc.yaw,p.pose[1].yaw=base,base,angle
        local h=math.rad(angle+base)
        step(0,1,0,0)
        close(pawn.x,math.cos(h));close(pawn.y,math.sin(h));close(pawn.gain,1)
        step(1,0,0,0)
        close(pawn.x,-math.sin(h));close(pawn.y,math.cos(h))
        step(0,-.59,0,0)
        close(pawn.x,-math.cos(h));close(pawn.y,-math.sin(h));close(pawn.gain,.5)
        step(-1,1,0,0)
        close(pawn.x,math.cos(h-math.pi/4));close(pawn.y,math.sin(h-math.pi/4));close(pawn.gain,1)
    end
end
assert(moves==73*3*4 and turns==0)
idle(0,0,.4,1)
idle(0,0,-.4,-1)
for _,hz in ipairs({30,72,90,120}) do
    pc.dlc=hz==72 or hz==120
    s.yaw,pc.yaw,p.pose[1].yaw=90,90,0
    for i=1,hz do step(0,0,1,0,1000000000/hz)end
    close(s.yaw,-165);close(pc.yaw,-165)
    for i=1,hz do step(0,0,-1,0,1000000000/hz)end
    close(s.yaw,90);close(pc.yaw,90)
end
step(0,1,1,0,100000000)
close(pc.yaw,94.2);close(s.yaw,94.2);close(pawn.x,math.cos(math.rad(94.2)))
assert(#logs==3 and reads==5 and logs[1]:find("ready 5/5"))
local function trackAgain()
    idle(1,0,-1,0)
    neutral()
    local oldM,oldT=moves,turns
    step(1,0,-1,0)
    assert(moves==oldM+1 and turns==oldT+1)
end
for _,lock in ipairs({{pc,'bShowMouseCursor',true},{pc,'bIsPaused',true},
    {pc,'bCinematicMode',true},{pawn,'bInCinematicMode',true},
    {pawn,'bInputEnabled',false},{pawn,'bIsLocalViewTarget',false},
    {pc,'ignore',true},{pawn,'ignore',true}}) do
    local obj,k=lock[1],lock[2]
    local old=obj[k]
    obj[k]=lock[3]
    idle(0,1,1,0)
    obj[k]=old
    trackAgain()
end
for _,dt in ipairs({0,-10000000,130000000}) do
    idle(1,1,1,0,dt)
    trackAgain()
end
for _,j in ipairs({1,4,5}) do
    local old=p.pose[j]
    p.pose[j]=nil
    idle(0,1,1,0)
    p.pose[j]=old
    trackAgain()
end
p.token=2
trackAgain()
p.flags=3
idle(0,1,1,0)
p.flags=1
trackAgain()
idle(nil,nil,nil,nil)
trackAgain()
controls.reset()
trackAgain()
assert(reads==5)
function pc:IsValid()return true end
function pawn:IsValid()return true end
function pawn:GetPendingMovementInputVector()return {X=self.pending or 0,Y=0,Z=0} end
neutral()
step(0,1,1,0)
local before,heading=moves,turns
pawn.pending=1
controls.continueMove(.004)
assert(moves==before)
pawn.pending=0
controls.continueMove(.008)
controls.continueMove(.026)
assert(moves==before+2 and turns==heading)
controls.continueMove(.027)
controls.continueMove(.01)
assert(moves==before+2)
step(0,1,0,0)
pc.bCinematicMode=true
controls.continueMove(.007)
pc.bCinematicMode=false
controls.continueMove(.01)
assert(moves==before+3)
neutral()
controls.continueMove(.01)
assert(moves==before+3)
local saved=pawn.AddMovementInput
pawn.AddMovementInput=nil
idle(0,1,0,0)
assert(logs[#logs]:find("INPUT suspended"))
pawn.AddMovementInput=saved
neutral()
idle(0,1,1,0)
controls.reset()
trackAgain()
"""

CONTINUITY = r"""
local c=...
c.reset()
local valid=function()return true end
local pc={IsValid=valid}
local pawn={IsValid=valid}
local s={pc=pc,pawn=pawn,world={IsValid=valid},yaw=0}
local moves,pending,paused=0,0,false
local function isPaused(info)
    assert(info.world==s.world)
    return paused
end
function pawn:IsMoveInputIgnored() return false end
function pawn:GetPendingMovementInputVector()return {X=pending,Y=0,Z=0} end
function pawn:AddMovementInput(v,gain,force)
    assert(v.X==1 and v.Y==0 and v.Z==0 and gain==1 and not force)
    pending=1
    moves=moves+1
end
local now,id,run=1000000000,0xfffffff0,0
local function sample(ly,n,dt,count)
    n=n or 4
    now=now+(dt or n*8333333)
    id=(id+n)&0xffffffff
    run=count or math.min(255,run+n)
    -- Both wrist transforms can be missing. Hand actions stay disabled.
    local p={token=1,flags=1,pose={{yaw=0},{},{}},id=id,ns=now,stickRun=run,
             lx=0,ly=ly,rx=0,ry=0}
    pending=0
    c.step(s,p)
end
sample(1)
assert(moves==0)
sample(0)
for frame=1,180 do
    if frame%29==0 then sample(1,21) else sample(1) end
    assert(moves==frame)
end
-- Input delivered once to each consumer, never piled on the pending UE vector.
c.continueMove(.033,isPaused)
assert(moves==180)
pending=0
c.continueMove(.034,isPaused)
c.continueMove(.035,isPaused)
assert(moves==181)
pending=0
c.continueMove(.043,isPaused)
c.continueMove(.001,isPaused)
assert(moves==181)
sample(1)
sample(0)
c.continueMove(.008,isPaused)
assert(moves==182)
sample(1)
pending,paused=0,true
c.continueMove(.008,isPaused)
paused=false
c.continueMove(.009,isPaused)
sample(1)
assert(moves==183)
sample(0)
sample(1)
-- The host saw a tracking interruption between game ticks.
sample(1,4,nil,2)
sample(1)
assert(moves==184)
sample(0)
sample(1)
sample(1,1,160000000) -- no continuous stream during the gap
sample(1)
assert(moves==185)
sample(0)
sample(1)
sample(1,48) -- 400 ms game stall exceeds the recovery window
sample(1)
assert(moves==186)
sample(0)
sample(1)
sample(1,4,nil,0) -- legacy sender, missing both hands
sample(1)
assert(moves==187)
c.reset()
"""

VIDEO_HITCH = r"""
local c,stream=...
local valid=function()return true end
local pc={IsValid=valid,IsLookInputIgnored=function()return false end}
local hp={IsValid=valid,Health=100}
local moves=0
local pawn={IsValid=valid,HealthComponent=hp}
function pawn:IsMoveInputIgnored()return self.ignore==true end
function pawn:AddMovementInput(v,gain,force)
    assert(v.X==1 and v.Y==0 and gain==1 and not force)
    moves=moves+1
end
function pc:SetControlRotation()error("unexpected rotation")end
local s={pc=pc,pawn=pawn,world={IsValid=valid},yaw=0}
local id,ns,token=12,1000000000,102
local function tick(y,gap,k)
    k=k or {}
    ns=ns+(k.elapsed or 14000000)
    id=(id+(k.skip or 1))&0xffffffff
    local bits=((k.run or 200)<<24)|31|(gap and 0 or 0x180)|(k.mask or 0)
    local wire=string.pack("<c4IIIIII f","RCV2",token,id,100,1,960,960,90)
    for i=1,7 do
        wire=wire..string.pack("<ffffff",0,i==2 and -3 or i==3 and 3 or 0,0,0,0,0)
    end
    wire=wire..string.pack("<ffffi8IIIIIbbbbII",0,0,0,k.trigger or 0,ns,bits,0,0,0,0,0,y,k.rx or 0,0,id,~token&0xffffffff)
    local p=assert(stream.parse(wire..string.rep("\0",256),100))
    if gap then
        assert(not p.armInput and not p.lx and not p.rx and not p.stickRun)
        if k.bad then assert(not p.walkGap) else assert(p.walkGap) end
    end
    c.step(s,p)
    assert(c.command(p)=="")
end
local function start()
    c.reset()
    moves=0
    tick(0);tick(127)
    assert(moves==1)
end
start()
tick(127,true)
c.continueMove(.004)
tick(127,true,{skip=3,elapsed=42000000})
assert(moves==1)
tick(127)
assert(moves==2)
for _,bad in ipairs({{run=1,bad=true},{run=2,skip=2},{elapsed=56000000},
                      {trigger=.2,bad=true},{rx=95,bad=true}}) do
    start()
    tick(127,true,bad)
    tick(127)
    assert(moves==1)
end
for _,why in ipairs({"pause","dead","input","session","world","reverse","turn","release","timeout","break","reset"}) do
    start()
    tick(127,true)
    local resume={}
    if why=="pause" then pc.bIsPaused=true
    elseif why=="dead" then hp.Health=0
    elseif why=="input" then pawn.ignore=true
    elseif why=="session" then token=token+1
    elseif why=="world" then s.world={IsValid=valid}
    elseif why=="turn" then resume.rx=127
    elseif why=="timeout" then resume.skip=12;resume.elapsed=150000000
    elseif why=="break" then resume.run=2
    elseif why=="reset" then c.reset() end
    tick(why=="reverse" and -127 or why=="release" and 0 or 127,false,resume)
    pc.bIsPaused=false;hp.Health=100;pawn.ignore=false
    assert(moves==1,why)
    if why~="release" then tick(127);assert(moves==1,why) end
    tick(0);tick(127);assert(moves==2,why)
end
c.reset()
"""

BUTTONS = r"""
local c=...
function print(_)end
local s={pc={},pawn={},yaw=0}
local pawn,pc=s.pawn,s.pc
function pc:IsLookInputIgnored() return false end
function pc:GetControlRotation()return {Pitch=0,Yaw=s.yaw,Roll=0} end
function pc:SetControlRotation() turns=turns+1 end
function pawn:IsMoveInputIgnored() return false end
function pawn:AddMovementInput(v,gain)steps=steps+1 end
function pawn:IsValid()return true end
function pawn:OnVRSprint(on) runs[#runs+1]=on end
local id,now=0,1000000000
runs,steps,turns={},0,0
local function step(keys,dt)
    now=now+(dt or 10000000);id=id+1
    local p={ns=now,id=id,token=7,flags=1,armInput=true,pose={{yaw=0},{},{},{x=43,y=-20,z=0},{}},
             lx=0,ly=0,rx=0,ry=0,leftTrigger=0,rightTrigger=0,rightGrip=0}
    for k,v in pairs(keys or {}) do p[k]=v end
    c.step(s,p)
    return p,c.command(p)
end
local function idle()
    c.reset()
    local _,cmd=step()
    assert(cmd=="")
end
local function issued(q)
    local p,cmd=step(q)
    assert(cmd~="" and cmd:find(" "..p.id,1,true))
    return cmd:match("^ ([A-Z]+) ")
end
idle()
assert(not step({y=true}).questWheel)
assert(issued()=="INVENTORY")
idle()
step({y=true})
step({y=true},120000000)
local atThreshold,msg=step({},120000000)
assert(not atThreshold.questWheel and msg=="")
local function open()
    idle()
    local q={y=true,rx=.8,ly=.75,rightGrip=1}
    local count=steps
    for i=1,4 do
        local p,command=step(q,60000000)
        assert(not p.questWheel and p.rx==0 and command=="")
    end
    local p=step(q,60000000)
    assert(steps==count+5 and p.questWheel and p.questWheel.selected==0)
    return p
end
for n,name in ipairs({"DASH","SHIELD","WAVE","TIME"}) do
    local p=open()
    -- Stand-in for a selected paired HUD label (end-to-end in test_hud).
    local w=p.questWheel
    w.selected,w.drawn,w.grip=n,p.ns,p.pose[4]
    assert(issued({rx=.8})==name)
    local p2,repeatCmd=step({rx=.8})
    assert(not p2.questWheel and repeatCmd==" "..name.." "..(p2.id-1))
    for _=1,30 do step() end
    local _,expired=step()
    assert(expired=="" and turns==0)
end
-- Model the reflected API separately from the desktop command fallback.
do
    local original=StaticFindObject
    local paths={"GA_Dash","GA_Shield","GA_ShockWave","GA_Slomo"}
    local labels={"РЫВОК","ЩИТ","ВОЛНА","ВРЕМЯ"}
    local asc,cls={IsValid=function()return true end},{IsValid=function()return true end}
    pawn.AbilitySystemComponent=asc
    local lookups,calls,index,outcome=0,0,1,true
    function StaticFindObject(path)
        lookups=lookups+1
        local expected=paths[index]
        assert(path=="/Game/Blueprints/Abilities/Abilities/"..expected.."."..expected.."_C")
        if outcome=="missing" then return nil end
        return cls
    end
    function asc:TryActivateAbilityByClass(kind,allow)
        assert(self==asc and kind==cls and allow==true)
        calls=calls+1
        if outcome=="throw" then error("API exception") end
        return outcome
    end
    local function choose(n)
        index=n
        local p=open()
        local w=p.questWheel
        w.selected,w.drawn,w.grip=n,p.ns,p.pose[4]
    end
    for i=1,4 do
        choose(i)
        assert(lookups==i-1 and calls==i-1)
        local p,fallback=step({rightTrigger=.21})
        assert(p.questNotice==labels[i] and fallback=="" and not p.questWheel)
        for j=1,24 do
            local nextP,msg=step({},50000000)
            assert(msg=="" and (j<13 or not nextP.questNotice))
        end
        assert(lookups==i and calls==i)
    end
    for _,mode in ipairs({false,"throw"}) do
        outcome=mode
        choose(2)
        local p,msg=step()
        assert(msg=="" and p.questNotice:find(mode and "НЕТ ОТВЕТА" or "НЕДОСТУПНО"))
        for j=1,6 do local _,m=step();assert(m=="") end
    end
    assert(calls==6 and lookups==6)
    outcome="missing"
    choose(3)
    assert(issued()=="WAVE" and calls==6 and lookups==7)
    outcome=true
    s.pawnId,s.worldId=12,23
    for _,mode in ipairs({"pawn","world","murphy","tracking","pause","preview","center","trigger"}) do
        choose(4)
        if mode=="pawn" then s.pawnId=s.pawnId+1 end
        if mode=="world" then s.worldId=s.worldId+1 end
        s.murphy=mode=="murphy"
        pc.bIsPaused=mode=="pause"
        if mode=="center" then step({y=true}).questWheel.selected=0 end
        local p,msg=step({leftLost=mode=="tracking",preview=mode=="preview",rightTrigger=mode=="trigger" and .48 or 0})
        assert(not p.questNotice and msg=="" and not p.questWheel and calls==6 and lookups==7,mode)
        s.murphy,pc.bIsPaused=nil,nil
    end
    s.pawnId,s.worldId,pawn.AbilitySystemComponent,StaticFindObject=nil,nil,nil,original
end
for _,bad in ipairs({"reset","lost","stale","missing","drop","jump","chord","token","locked"}) do
    local p=open()
    local w=p.questWheel
    w.selected,w.drawn,w.grip=2,p.ns,p.pose[4]
    local args={}
    if bad=="reset" then c.reset()
    elseif bad=="lost" then args.leftLost=true
    elseif bad=="stale" then w.drawn=now-110000000
    elseif bad=="missing" then w.drawn=nil
    elseif bad=="drop" then args.armInput=false
    elseif bad=="jump" then w.grip={x=75,y=-20,z=0}
    elseif bad=="chord" then args.a=true
    elseif bad=="token" then args.token=8
    elseif bad=="locked" then pawn.bInputEnabled=false end
    local p2,msg=step(args)
    assert(not p2.questWheel and msg=="",bad)
    pawn.bInputEnabled=true
end
idle()
-- A right-stick flick, prolonged hold or missing overlay cannot fire
-- a command or change reload preferences.
for i=1,105 do
    local q=step({y=true,rx=.7,ry=-.88,rightGrip=1},50000000)
    assert(not q.changeReload and not q.turn and q.rx==0 and q.ry==0)
    if i>=6 then assert(q.questWheel and q.questWheel.selected==0) end
end
local release,msg=step()
assert(not release.questWheel and not release.changeReload and msg=="" and turns==0)
idle()
s.murphy=true
step({y=true})
assert(issued()=="INVENTORY")
idle()
for i=1,10 do assert(not step({y=true},50000000).questWheel) end
local _,noPower=step()
assert(noPower=="")
s.murphy=nil
idle()
step({x=true})
for i=1,7 do step({x=true},50000000) end
local _,q=step({x=true},50000000)
assert(q==" HEAL "..id)
for i=1,10 do local _,repeatCmd=step({x=true},50000000);assert(repeatCmd=="" or repeatCmd==q) end
idle()
step({x=true})
step({x=true,a=true})
for i=1,10 do local _,cmd=step({x=true},50000000);assert(cmd=="") end
idle()
step({l3=true,ly=1})
step({ly=1})
assert(runs[1]==true)
step({ly=1})
assert(#runs==1)
step({ly=1,l3=true})
step({ly=1})
assert(runs[2]==false)
step({l3=true})
step()
step({ly=1})
assert(runs[3]==true)
step({ly=1},150000000)
assert(runs[4]==false)
idle()
step({l3=true})
step({l3=true,r3=true})
step({r3=true})
local _,both=step({ly=1})
assert(#runs==4 and both=="")
step({r3=true})
assert(issued()=="NIGHT")
idle()
step({r3=true})
step({r3=true,armInput=false})
local _,after=step()
assert(after=="")
idle()
step({l3=true,ly=1})
step({leftLost=true,ly=1})
step({ly=1})
assert(#runs==4)
step({y=true})
step({y=true,rx=.9})
local p,command=step({leftLost=true})
assert(not p.questWheel and command=="")
step()
idle()
for i=1,75 do step({preview=true,x=true,ly=0}) end
local _,preview=step()
assert(preview=="")
step({l3=true,ly=1})
step({ly=1})
assert(runs[5]==true)
c.reset()
assert(runs[6]==false)
-- Popup recognition survives controls.reset, which is called every time
-- the MONO branch is taken. Inactive, detached or foreign widgets lose.
local function active(owner)
    local o={top=true,visible=true,opacity=1}
    function o:IsValid() return not self.stale end
    function o:IsVisible() return self.visible end
    function o:GetRenderOpacity() return self.opacity end
    function o:IsInViewport() return self.top end
    function o:GetOwningPlayer() return owner end
    function o:GetParent() return self.parent end
    function o:GetOuter() return self.outer end
    return o
end
function pc:IsValid() return true end
function pc:GetAddress() return 7 end
local foreign=active()
function foreign:GetAddress()return 92 end
local calls,widgets=0,{}
function FindAllOf(class)
    calls=calls+1
    assert(class=="WB_Tutorial_C" or class=="WB_Confirm_Popup_C")
    return widgets[class]
end
local function modal(a,dt)
    now=now+(dt or 120000000)
    return c.modal(s,{flags=1,ns=now,token=3,a=a})
end
assert(not modal())
for i=1,30 do assert(not modal(false,10000000)) end
assert(calls==0)
pawn.HintShown=true
assert(modal())
c.reset()
assert(modal())
pawn.HintShown=false
assert(not modal())
local w=active(pc)
w.top=false
pawn.FPPHudWidget=active(pc)
pawn.FPPHudWidget.LootWindow=w
assert(not modal())
w.parent=active()
w.parent.outer=active()
w.parent.outer.outer=active(pc)
assert(modal())
w.parent.visible=false
assert(not modal())
widgets.WB_Tutorial_C={active(foreign)}
assert(not modal(true))
assert(not modal(false))
local t=active(pc)
widgets.WB_Confirm_Popup_C={t}
assert(modal(true))
c.reset()
assert(modal(false))
t.opacity=0
assert(not modal(true))
t.stale=true
assert(not modal(false))
"""

FILM = """
local controls=...
local function close(a,b) assert(math.abs(a-b)<.0001,tostring(a).." ~= "..tostring(b)) end
local pc={IsValid=function()return true end,GetAddress=function()return 7 end}
local player={pc=pc,pawn={GetClass=function()return {GetFName=function()
    return {ToString=function()return "CH_FPPCharacter_C" end}
end} end}}
local p={token=1,family=true,ns=1}
local screen={X=1920,Y=1080}
local slate,layout={IsValid=pc.IsValid},{IsValid=pc.IsValid}
function StaticFindObject(name)
    if name=="/Script/UMG.Default__SlateBlueprintLibrary" then return slate end
    assert(name=="/Script/UMG.Default__WidgetLayoutLibrary")
    return layout
end
function layout:GetViewportWidgetGeometry(owner) assert(owner==pc);return screen end
function slate:GetLocalSize(g)return {X=g.X,Y=g.Y} end
function slate:LocalToAbsolute(g,v) return {X=v.X*2.2+40,Y=v.Y*2.2+75} end
function slate:AbsoluteToLocal(w,v)
    local t=w.RenderTransform
    local x,y=w.X*w.RenderTransformPivot.X,w.Y*w.RenderTransformPivot.Y
    return {X=((v.X-40)/2.2-w.left-x-t.Translation.X)/t.Scale.X+x,
            Y=((v.Y-75)/2.2-w.top-y-t.Translation.Y)/t.Scale.Y+y}
end
local function widget(owner)
    local w={X=880,Y=120,left=520,top=850,owner=owner,visible=true,calls=0,
          RenderTransform={Scale={X=.95,Y=1.2},Translation={X=4,Y=-7}},
          RenderTransformPivot={X=.4,Y=.6}}
    function w:IsValid()return not self.stale end
    function w:IsVisible()return self.visible end
    function w:GetAddress()return 78 end
    function w:GetRenderOpacity()return 1 end
    function w:IsInViewport()return true end
    function w:GetOwningPlayer()return self.owner end
    function w:GetCachedGeometry()return self end
    function w:SetRenderScale(v)self.RenderTransform.Scale=v;self.calls=self.calls+1 end
    function w:SetRenderTranslation(v)if self.fail then error("test") end;self.RenderTransform.Translation=v end
    function w:position(a,b)
        local t=self.RenderTransform
        local x,y=self.X*self.RenderTransformPivot.X,self.Y*self.RenderTransformPivot.Y
        return (a-x)*t.Scale.X+x+t.Translation.X+self.left,(b-y)*t.Scale.Y+y+t.Translation.Y+self.top
    end
    return w
end
local dialog,foreign,skip=widget(pc),widget({IsValid=pc.IsValid,GetAddress=function()return 9 end}),widget(pc)
local queries=0
function FindAllOf(key)
    queries=queries+1
    assert(key~="WB_DialogueOption_C" and key~="WB_MoviePlayer_C")
    if key=="WB_DialogueWindow_C" then return {foreign,dialog} end
    if key=="WB_SkipBox_C" then return {skip} end
    return {}
end
local function tick()
    p.ns=p.ns+200000000
    controls.filmLayout(player,p,true)
end
local x,y=dialog:position(390,40)
tick()
local a,b=dialog:position(390,40)
close(a,(x+screen.X)/2);close(b,y*.75+.25*.86*screen.Y)
assert(skip.calls==1 and foreign.calls==0)
local n=queries
for i=1,20 do controls.filmLayout(player,p,true) end
assert(n==queries)
tick();assert(dialog.calls==1)
screen.X=2140;tick()
close(dialog:position(390,40),(x+screen.X)/2)
skip.visible=false;tick();close(skip.RenderTransform.Scale.X,.95)
controls.filmLayout(nil,nil,false)
local a,b=dialog:position(390,40);close(a,x);close(b,y)
player.murphy=true
tick();local a,b=dialog:position(390,40)
close(a,(x+screen.X)/2);close(b,y*.5+.5*.86*screen.Y)
dialog.RenderTransform.Translation={X=27,Y=33}
tick()
controls.reset()
close(dialog.RenderTransform.Translation.X,27);close(dialog.RenderTransform.Scale.X,.95)
dialog.fail=true;tick();close(dialog.RenderTransform.Scale.X,.95)
dialog.fail=false;tick();close(dialog.RenderTransform.Scale.X,.475)
p.family=false;tick();close(dialog.RenderTransform.Scale.X,.95)
p.family=true;p.preview=true;tick();close(dialog.RenderTransform.Scale.X,.95)
p.preview=false;tick()
dialog.stale=true;local count=dialog.calls
controls.reset();assert(dialog.calls==count)

-- A controller-owned dialogue can be embedded in the FPP HUD without
-- registering as a top-level viewport widget. Its choices are children.
for _,source in ipairs({"pc","nested"}) do
    local w=widget(pc)
    function w:GetClass() return {GetFName=function()
        return {ToString=function()return "WB_DialogueWindow_C" end}
    end} end
    function w:IsInViewport() return false end
    function w:GetParent() return nil end
    local hud={IsValid=pc.IsValid}
    if source=="pc" then hud.DialogueWindow=w;pc.HUDObject=hud
    else hud.WB_DialogueWindow=w;player.pawn.FPPHudWidget={IsValid=pc.IsValid,["WB HUD"]=hud} end
    -- Simulate a build in which FGeometry returns a zero-initialized value.
    function layout:GetViewportWidgetGeometry() return {X=0,Y=0} end
    function layout:GetViewportScale(owner)assert(owner==pc);return 2.2 end
    function layout:GetViewportSize(owner)assert(owner==pc);return {X=4224,Y=2376} end
    w.RenderTransformPivot.X=.5
    local x=w:position(390,40)
    tick();tick()
    close(w:position(390,40),(x+1920)*.5)
    assert(w.calls==1)
    controls.filmLayout(nil,nil,false)
    close(w:position(390,40),x)
    pc.HUDObject,player.pawn.FPPHudWidget=nil,nil
end
"""

if __name__ == "__main__":
    test()
