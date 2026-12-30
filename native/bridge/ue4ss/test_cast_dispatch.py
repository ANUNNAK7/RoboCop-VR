"""Exercise the actual game-thread dispatcher through Family cutscene transitions."""
from pathlib import Path

from lupa.lua54 import LuaRuntime


LuaRuntime().execute(r"""
local source=...
local tick,status,problem,lastCut
local now,paused=0,false
local live,steps,resets,creates,renders=nil,0,0,0,0
local function check(ok,why)
    -- main.lua intentionally protects optional callbacks with pcall.
    if not ok then problem=problem or why end
end
local function valid() return true end
local function object(id,name)
    local o={id=id,name=name}
    o.IsValid=valid
    function o:GetAddress() return self.id end
    function o:GetFullName() return self.name end
    function o:GetClass() return self end
    function o:GetFName() return self end
    function o:ToString() return self.name end
    return o
end
local world,pawn,pc=object(1,"MAP_Factory"),object(2,"CH_FPPCharacter_C"),object(3,"PC")
local target=object(4,"CineCameraActor")
function pc:GetViewTarget() return target end
pawn.bIsLocalViewTarget=false
local s={pc=pc,pawn=pawn,world=world,worldId=1,pawnId=2,
    x=30,y=10,z=160,pitch=0,yaw=45,roll=0,fov=75}
local p={token=99,id=0,ns=1000000000,flags=0,w=2112,h=2304,family=true}
function StaticFindObject(path)
    if path:find("GameplayStatics") then
        return {IsValid=valid,IsGamePaused=function() return paused end}
    end
    return {GetCommandLine=function() return object(5,"-emulatestereo") end}
end
function LoopInGameThreadAfterFrames(_,callback) tick=callback end
function os.clock() return now end
function io.open(path,mode)
    assert(path=="mock/QA/state.txt" and mode=="wb")
    return {write=function(_,...) status=table.concat({...}) end,close=valid}
end
function print(msg) check(not msg:find("STOP ",1,true),msg) end
package.loaded.rcvr_paths={root="mock"}
package.loaded.stream={
    reader=function() return function() return p end,valid end,
    world=function() return {s,s,s} end,
}
local layout,marker,marks,drop=false,nil,0,false
package.loaded.controls={reset=valid,step=valid,continueMove=valid,
    filmLayout=function(sample,packet,on)
        if on then check(sample==s and packet==p,"wrong screen owner") end
        layout=on
    end}
package.loaded.display={
    openFamily=function(sample)
        check(not marker and sample==s,"bad action layer")
        marker={}
        return marker
    end,
    mark=function(m,id,raw,age,dark)
        check(m==marker and id==p.id and not raw and age==nil and not dark,"wrong action marker")
        marks=marks+1
        return not drop
    end,
    destroy=function(m) check(m==marker,"foreign marker");marker=nil;return true end,
}
package.loaded.rig={camera=function() return s end,familyShadows=valid}
package.loaded.family_camera={
    create=function(_,w,h)
        check(not live,"cast still attached when gameplay camera was created")
        creates=creates+1
        return {family=true,world=world,pawn=pawn,width=w,height=h,cameraReady=false}
    end,
    base=valid,destroy=valid,
    render=function() renders=renders+1;return true end,
}
package.loaded.cast_vr={
    step=function(handle,sample,ns,cut,director)
        check(handle and handle.family and sample==s and ns==p.ns,"bad Family cast arguments")
        check(director and director.z==s.z and director.yaw==s.yaw,"wrong director view")
        check(not live or live==handle,"cast handle replaced without release")
        live,steps,lastCut=handle,steps+1,cut
    end,
    reset=function(handle)
        if live and live==handle then live,resets=nil,resets+1 end
    end,
}
assert(load(source,"@main.lua"))()
local function frame(stale)
    now=now+.016
    if not stale then p.id,p.ns=p.id+1,p.ns+16000000 end
    tick()
    assert(not problem,problem)
end
local function shot(name)
    target.name=name
    local before,opened,drawn=steps,creates,renders
    for i=1,16 do
        frame()
        if steps>before then break end
    end
    assert(steps>before and live,"no Family cast dispatch for "..name)
    assert(creates==opened and renders==drawn,"gameplay camera used during "..name)
    local action=name:find("Lever")~=nil
    local mode=action and "STEREO ACTION" or name:find("Dialogue") and "MONO DIALOG" or "MONO CUT"
    assert(status==p.token.." "..mode.."\n","unexpected status "..tostring(status))
    assert(layout~=action and (marker~=nil)==action,"layout or marker leaked")
    return live
end

local a=shot("CineCameraActor")
assert(lastCut,"first shot did not refresh the cast")
assert(shot("CineCameraActor")==a and resets==0 and not lastCut,"mask lost between ticks")
target.id=9
assert(shot("CineCameraActor")==a and lastCut,"missed edit to another camera")
pawn.bIsLocalViewTarget=true
for i=1,8 do frame();if renders>0 then break end end
assert(not live and not layout and resets==1 and creates==1 and renders==1,"failed to resume gameplay")

pawn.bIsLocalViewTarget=false
shot("BP_PlayerInDialogue_C")
paused=true
for i=1,8 do frame();if not live then break end end
assert(not live and not layout and resets==2 and status=="99 MONO MENU\n","pause left cast active")
paused=false
pawn.name="CH_FPPCharacter_DLC_Murphy_C"
shot("BP_Lever_Opener_Dlc_C")
frame()
assert(marks==2 and marker,"first-person frames must be tagged on consecutive ticks")
drop=true
frame()
assert(not marker and not layout and status=="99 STEREO ACTION\n","flat on one HUD miss")
drop=false
for i=1,16 do frame();assert(status=="99 STEREO ACTION\n") end
assert(marker,"marker not reacquired")
drop=true
for i=1,31 do frame() end
assert(not marker and layout and status=="99 MONO CUT\n","no sustained loss fallback")
drop=false
for i=1,18 do frame() end
assert(marker and not layout and status=="99 STEREO ACTION\n","no stereo recovery")
for i=1,36 do frame(true) end
assert(not live and not marker and resets==3 and status=="99 MONO\n","stale pose left cast active")
local old=shot("CineCameraActor")
p.token=100
assert(shot("CineCameraActor")~=old and resets==4,"mask leaked across host sessions")
assert(creates==1 and renders==1,"director camera was overridden")
world.name="World /Game/Maps/L02_PoliceStation_ALL.L02_PoliceStation_ALL"
pawn.name="CH_FPPCharacter_C"
local screen=shot("CineCameraActor")
for i=1,330 do frame() end
s.x,s.y,s.z,s.pitch,s.yaw=-2013.08,1008.05,180.44,0,20
pawn.bIsLocalViewTarget=true
for i=1,25 do frame() end
assert(live==screen and creates==1,"opening flashed into gameplay")
pawn.bIsLocalViewTarget=false
assert(shot("CineCameraActor")==screen)
pawn.bIsLocalViewTarget=true
frame()
assert(not live and creates==2,"second transition swallowed")
""", (Path(__file__).parent / "RCVRStereo/Scripts/main.lua").read_text(encoding="utf-8"))
print("PASS Family cast dispatch, dialogue, action, gameplay, pause, stale pose and session switch")
