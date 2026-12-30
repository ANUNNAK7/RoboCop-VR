"""Use the live Lua classifier with mock RC/UB camera manager samples."""
from pathlib import Path

from lupa.lua54 import LuaRuntime


CASES = r"""
local src=...
-- A private chunk exposes the local function only in this test. Never
-- register an engine callback, open the stream or load real game modules.
local modules={rcvr_paths={root=""},stream={reader=function() end},controls={}}
local env=setmetatable({EngineTickAvailable=false,print=function() end,
    require=function(id) return modules[id] or {} end},{__index=_G})
local classify,route=assert(load(src.."\nreturn viewMode,routeAction","@main.lua","t",env))()
local function obj(id,name)
    local o={id=id,name=name}
    function o:IsValid() return not self.dead end
    function o:GetAddress() return self.id end
    function o:GetClass() return self end
    function o:GetFName() return self end
    function o:ToString() return self.name end
    return o
end
for _,game in ipairs({"rc","ub"}) do
    local pawn=obj(8,game=="rc" and "CH_FPPCharacter_C" or "CH_FPPCharacter_DLC_C")
    local cam=obj(12,"MyCameraComponent")
    local target,owner=pawn,pawn
    local lookups,reads=0,0
    local pc={GetViewTarget=function() lookups=lookups+1;return target end}
    local s={pc=pc,pawn=pawn,pawnId=8,x=10,y=30,z=165,yaw=179,pitch=-12,fov=80}
    local function mode()
        return classify(s,game=="rc" and "L01_Prologue" or "DLC_L02_Lobby")
    end
    local function expect(expected,id)
        local m,external,cursor,addr,dialogue=mode()
        assert(m==expected,game.." expected "..tostring(expected)..", got "..tostring(m))
        if id then assert(addr==id) end
        if m=="ACTION" then assert(not external and not cursor and not dialogue) end
        return dialogue
    end
    local at={X=10,Y=30,Z=165}
    local rot={Yaw=-179}
    rot[game=="rc" and "Pitch" or "pitch"]=-12
    function cam:GetOwner() return owner end
    function cam:K2_GetComponentLocation() reads=reads+1;return at end
    function cam:K2_GetComponentRotation() return rot end
    cam.bIsActive=true
    pawn[game=="rc" and "Camera" or "MyCameraComponent"]=cam
    pawn.bIsLocalViewTarget=true
    pawn.bInputEnabled=true
    expect(nil)
    assert(lookups==0 and reads==0,"normal gameplay must stay cheap")
    pc.bCinematicMode=true
    expect("ACTION",8)
    -- Different UE4SS wrappers for the same object.
    target,owner=obj(8,pawn.name),obj(8,pawn.name)
    expect("ACTION",8)
    owner=obj(28,pawn.name)
    expect("CINEMA")
    owner=pawn
    at.Z=178
    expect("CINEMA")
    at.Z=165
    rot.Yaw=155
    expect("CINEMA")
    rot.Yaw=-179
    cam.bIsActive=false
    expect("CINEMA")
    cam.bIsActive=true
    cam.bIsBeingDestroyed=true
    expect("CINEMA")
    cam.bIsBeingDestroyed=false
    s.fov=35
    expect("CINEMA")
    s.fov=80
    local saved=cam.K2_GetComponentLocation
    cam.K2_GetComponentLocation=function() error("transition") end
    expect("CINEMA")
    cam.K2_GetComponentLocation=saved
    pc.bCinematicMode=false
    pawn.bInputEnabled=false
    expect(nil)
    pawn.PawnInteractionComponent=obj(13,"PawnInteractionComponent")
    pawn.PawnInteractionComponent.bIsInteracting=true
    expect("ACTION",8)
    -- The interacting flag must never move a reverse shot into the player.
    target=obj(30,"BP_PlayerInDialogue_NoHelmet_C")
    assert(expect("CINEMA",30))
    target=obj(31,"CineCameraActor")
    expect("CINEMA",31)
    s.worldId=7
    local p={token=1,ns=1056000000}
    local function cue()return {token=1,at=1000000000,world=7,pawn=8,x=10,y=30,z=165} end
    local result,h=route(cue(),s,p,"CINEMA","CUT",false)
    assert(result=="ACTION" and h.started)
    p.ns=p.ns+2660000000
    assert(route(h,s,p,"CINEMA")=="ACTION")
    local resumed,pending=route(h,s,p,nil)
    assert(not resumed and not pending)
    assert(route(cue(),s,p,"CINEMA")=="CINEMA")
    p.ns=1056000000
    for _,m in ipairs({"MENU","MOVIE","POPUP"}) do assert(route(cue(),s,p,m)==m) end
    assert(route(cue(),s,p,"CINEMA","DIALOG")=="CINEMA")
    assert(route(cue(),s,p,"CINEMA",nil,true)=="CINEMA")
    -- Direct. A generic shot with subtitles starts 53 ms after pressing A.
    -- An invalid cinematic transform must not move either eye below the map.
    local breach=cue()
    breach.kind,breach.pitch,breach.yaw,breach.fov="door",-12,179,80
    p.ns=1053000000
    modules.controls.dialogueChoice=function() return true end
    assert(route(breach,s,p,"CINEMA","DIALOG",false)=="CINEMA")
    modules.controls.dialogueChoice=function() return false end
    assert(route(breach,s,p,"CINEMA","DIALOG",true)=="CINEMA")
    s.x,s.z,s.fov=83,171,67
    assert(route(breach,s,p,"CINEMA","DIALOG",false)=="ACTION")
    assert(s.x==10 and s.z==165 and s.fov==80 and s.yaw==-179)
    cam.bIsActive=false
    s.z,s.fov=-500,32
    p.ns=p.ns+2640000000
    assert(route(breach,s,p,"CINEMA","CUT",false)=="ACTION")
    assert(s.z==165 and s.fov==80)
    cam.bIsActive=true
    s.yaw=179
    p.ns=1056000000
    for _,k in ipairs({"world","pawn","token"}) do
        h=cue();h[k]=10
        assert(route(h,s,p,"CINEMA")=="CINEMA")
    end
    for _,k in ipairs({"x","y","z"}) do
        h=cue();h[k]=500
        assert(route(h,s,p,"CINEMA")=="CINEMA")
    end
    target=obj(32,"BP_UnknownView_C")
    expect("CINEMA")
    target=nil
    expect("CINEMA")
    pawn.bIsLocalViewTarget=false
    target=pawn
    expect("CINEMA")
    target=obj(34,"BP_AvatarRealScaleMesh_C")
    expect("ACTION",34)
    target=obj(35,"BP_Lever_Opener_C")
    expect("ACTION",35)
    target.bActorIsBeingDestroyed=true
    expect("CINEMA")
    if game=="ub" then
        target=obj(36,"BP_Lever_OpenerDown_C")
        expect("ACTION",36)
        target=obj(37,"BP_Lever_Opener_Dlc_C")
        expect("ACTION",37)
        pawn.bIsLocalViewTarget=true
        s.murphy=true
        target=pawn
        expect("CINEMA") -- temporary POV during the L04 camera handoff
        target=obj(38,"BP_AvatarRealScaleMesh_Murphy_C")
        expect("ACTION",38)
    end
    pc.bIsPlayingMovie=true
    expect("MOVIE")
    pc.bIsPaused=true
    expect("MENU")
end
"""


def test():
    source = Path(__file__).parent / "RCVRStereo" / "Scripts" / "main.lua"
    LuaRuntime().execute(CASES, source.read_text(encoding="utf-8"))
    print("PASS RC/UB pawn eye match, camera blends, dialogue, levers and Murphy handoff")


if __name__ == "__main__":
    test()
