"""Replay a first-person door action through the real native VR Lua loop."""
import unittest

import test_holster
import test_weapon


BREACH = r"""
local src,side,ak,dlc,gap,guard,delay,cinema,rebind,cue=...
local avatar=require("avatar")
local function yes() return true end
local function no() return false end
local function noop() end
local function class(name)
    return function()return {GetFName=function()return {ToString=function()return name end}end}end
end
local world=CTX.s.world
local action=obj()
action.GetClass=class((cinema or cue) and "CineCameraActor" or "BP_AvatarRealScaleMesh_C")
pc.Pawn=PAWN
function pc:GetViewTarget()return self.bCinematicMode and action or PAWN end
function world:GetFullName()return "L02_PoliceStation_ALL" end
function PAWN:GetFullName()return "local player" end
PAWN.GetClass=class(dlc and "CH_FPPCharacter_DLC_C" or "CH_FPPCharacter_C")
PAWN.bInputEnabled,PAWN.bIsLocalViewTarget=true,true
function PAWN:K2_GetActorLocation()return {X=200,Y=100,Z=100} end
PAWN.CapsuleComponent={GetScaledCapsuleHalfHeight=function()return 80 end}
local animated=obj()
PAWN.Mesh=animated
animated.bVisible,animated.bVisibleInSceneCaptureOnly=true,false
animated.bOwnerNoSee,MESH.bOwnerNoSee=dlc,not dlc
function animated:SetVisibleInSceneCaptureOnly(value)self.bVisibleInSceneCaptureOnly=value end
function animated:GetOwner()return PAWN end
function animated:DoesSocketExist(name)return name=="hand_r" or name=="hand_l" end
local x=230
function animated:GetSocketLocation(name)
    return {X=x,Y=name=="hand_l" and 68 or 108,Z=132}
end
function animated:GetSocketTransform(name,space)
    assert(space==0)
    return {Translation=self:GetSocketLocation(name),Rotation={X=0,Y=0,Z=0,W=1}}
end
local stockSocket=MESH.DoesSocketExist
function MESH:GetOwner()return PAWN.Weapon end
function MESH:DoesSocketExist(name)return name=="weapon_trigger" or stockSocket(self,name) end
local paired="hand_r"
function MESH:GetSocketLocation(name)
    assert(name=="weapon_trigger")
    if paired then return animated:GetSocketLocation(paired) end
    return {X=310,Y=100,Z=125}
end
MESH.bVisibleInSceneCaptureOnly=false
function MESH:SetVisibleInSceneCaptureOnly(on)MESH.bVisibleInSceneCaptureOnly=on end
local frame,seq,weapon,body,failed,missing=nil,0
local pose=H
for _,id in ipairs({"left","right"}) do
    local sign=id=="left" and -1 or 1
    local a,b=CTX.body.bind[id],pose[id]
    a.upper={p=v(0,sign*20,145)}
    a.lower={p=v(12,sign*16,126)}
    b.upper,b.lower=a.upper,a.lower
end
CTX.body.family=true
CTX.body.bind.headingOffset=0
local function eye(y)return {x=200,y=y,z=180,pitch=0,yaw=0,roll=0,fov=95} end
CTX.eyes[2],CTX.eyes[3]=eye(96.8),eye(103.2)
local mod=package.loaded
local warm,marks,announced=false,0,false
local function masked()
    assert(animated.bVisibleInSceneCaptureOnly and animated.bVisible,"unmasked native arm")
    assert(not PAWN.Weapon or MESH.bVisibleInSceneCaptureOnly,"unmasked stock weapon")
    assert(animated.bOwnerNoSee==dlc and MESH.bOwnerNoSee==not dlc,"owner flags changed")
end
mod.rcvr_paths={root="mock"}
mod.rig={camera=function()
    return {pc=pc,pawn=PAWN,world=world,x=200,y=100,z=180,pitch=0,yaw=0,roll=0,fov=80,worldId=15,pawnId=16}
end}
mod.stream={
    reader=function()return function()
        seq=seq+1
        local packet={flags=33,id=seq,ns=seq*10000000,w=768,h=768,fov=95,gestures=0,family=true,
            pose={eye(100),eye(96.8),eye(103.2),{},{}},token=P.token,armInput=P.armInput,
            leftGrip=P.leftGrip,rightGrip=P.rightGrip,leftTrigger=P.leftTrigger,rightTrigger=P.rightTrigger,
            a=P.a,leftLost=P.leftLost}
        return packet
    end,noop end,
    world=function()return CTX.eyes end,
    skeleton=function()return "bind" end,
    body=function()if not missing then return pose end end}
mod.family_camera={
    create=function()return {width=768,height=768,world=world,family=true,cameraReady=true} end,
    base=yes,render=yes,destroy=yes}
mod.display={openFamily=function()return {route="viewport"} end,destroy=yes}
function mod.display.mark()
    if warm then masked();marks=marks+1 end
    return true
end
mod.controls={step=noop,reset=noop}
function mod.controls.filmUI(_,_,flat)
    if not flat and cue and pc.bCinematicMode then return "DIALOG" end
end
mod.cast_vr={step=noop,reset=noop}
for _,k in ipairs({"action","scanner","hands_vr","fire","audio_vr","hud"}) do mod[k]={} end
function avatar.create()
    assert(not body and not pc.bCinematicMode)
    body=CTX.body
    return body
end
function avatar.apply(_,_,_,w) weapon=w;return true,nil,10 end
function avatar.destroy()body,weapon=nil,nil end
avatar.walk=noop
avatar.mask,avatar.maskStock=yes,yes
local orig=StaticFindObject
function StaticFindObject(name)
    local o=orig(name)
    if o then
        o.GetCommandLine=function()return {ToString=function()return "-emulatestereo" end} end
        o.IsGamePaused=no
    end
    return o
end
local sceneStatus
io.open=function(path,mode)
    if mode=="wb" then return {write=function(_,_,_,state)
        if path:find("state.txt",1,true) then sceneStatus=state end
        if warm and path:find("state.txt",1,true) and state=="STEREO" then
            masked()
            announced=true
        end
        return true
    end,close=yes} end
end
function LoopInGameThreadAfterFrames(_,fn)frame=fn end
local records={}
function print(msg)
    records[#records+1]=msg
    if msg:find("offline") or msg:find("NO AVATAR") or msg:find("SUSPEND")
        or msg:find("WEAPON unavailable") or msg:find("STOP script") or msg:find("wrist unavailable") then failed=msg end
end
local function check(ok,why)
    if not ok then error(why.." frame="..seq.."\n"..table.concat(records)) end
end
local function run(n)
    for _=1,n do
        assert(frame()==false)
        check(not failed,failed or "")
    end
end
assert(load(src,"main","t",_G))()
equip(ak)
run(23)
check(body and not weapon,"start")
if side then
    if ak then
        if side=="r" then P.rightGrip=1 else P.leftGrip=1 end
    else
        hip();P.rightTrigger=1;run(28)
        P.rightTrigger=0;run(1);P.rightGrip=1;run(2);away()
    end
    run(60)
    if side=="l" and not ak then
        local home=pose.left.hand.p
        pose.left.hand.p=pose.right.hand.p
        P.leftGrip=1;run(10);P.rightGrip=0;run(16)
        pose.left.hand.p=home
        run(35)
    end
    check(weapon and weapon.held and weapon.side==side and not weapon.docked,"initial grip")
end
-- Simulate loss of controller input before the game's montage starts.
-- The 190 ms case crosses the 150 ms deadline for releasing live equipment.
local fit=side and assert(W.sceneFit(side))
if delay then
    -- On A the native action removes the weapon synchronously. The
    -- camera director takes over on a *later* game tick. Let the real
    -- equipment and weapon modules see the empty slot in the meantime.
    local dispatched
    function slot:GetCurrentWeapon(placeholder)
        assert(placeholder==false)
        return PAWN.Weapon
    end
    function mod.action.step(ctx)
        if not ctx.p.a then return end
        assert(not dispatched and PAWN.Weapon and not pc.bCinematicMode)
        ctx.s.actionGrip=ctx.beforeSceneAction()
        ctx.s.sceneIntent=cue
        PAWN.Weapon=nil
        dispatched=seq
    end
    P.a=true;run(1);P.a=false
    check(dispatched==seq and not weapon and C.spawns==C.removed,"same-frame native unequip")
    run(delay-1)
    check(seq==dispatched+delay-1 and not PAWN.Weapon and not weapon,"unexpected re-equip")
end
if gap>0 then P.armInput=false;run(gap) end
if guard then
    local equipment=mod.equipment_vr
    local sample={ns=seq*10000000,token=P.token}
    local player={worldId=15,pawnId=16}
    if guard=="world" then player.worldId=17
    elseif guard=="pawn" then player.pawnId=17
    elseif guard=="murphy" then player.murphy=true
    elseif guard=="token" then sample.token=78
    elseif guard=="preview" then sample.preview=true
    elseif guard=="expiry" then sample.ns=sample.ns+220000000
    elseif guard=="rewind" then sample.ns=sample.ns-200000000
    elseif guard=="reset" then equipment.reset()
    elseif guard=="consume" then
        local first=assert(equipment.sceneGrip(player,sample))
        assert(first.side==side and first.class==model and first.fit)
        assert(not first.actor and not first.mesh and not first.pawnObject)
    end
    check(not equipment.sceneGrip(player,sample),"stale receipt")
    check(not equipment.sceneGrip({worldId=15,pawnId=16},{token=P.token,ns=seq*10000000}),"receipt reused")
    return
end
pc.bCinematicMode,PAWN.bInputEnabled=true,false
run(1)
if cue then check(sceneStatus=="STEREO ACTION","flat screen on breach") end
if delay then
    check(not body and not weapon and C.spawns==C.removed,"gun without native owner")
    equip(ak)
    run(1)
end
-- Keep a correctly paired stock animation even on the cinema screen.
-- Left-handed players may see an authored right-handed spin or a left
-- hand pose. Neither should spawn an additional private weapon.
check(not body and MESH.bVisibleInSceneCaptureOnly==not side and C.spawns==C.removed,"paired")
if side=="l" then
    paired="hand_l";run(1)
    check(not MESH.bVisibleInSceneCaptureOnly and C.spawns==C.removed,"paired left")
end
paired=false;run(1)
check(MESH.bVisibleInSceneCaptureOnly,"detached stock visible")
if side and not cinema then
    check(C.visual and C.visual.visible and C.spawns-C.removed==1,"missing action gun")
    local function onWrist()
        local wrist=animated:GetSocketLocation("hand_"..side)
        near(C.pos.X,wrist.X+fit.p.x)
        near(C.pos.Y,wrist.Y+fit.p.y)
        near(C.pos.Z,wrist.Z+fit.p.z)
    end
    onWrist()
    x=x+17;run(2)
    onWrist()
else check(C.spawns==C.removed,"unexpected gun") end
run(225)
if cue then check(sceneStatus=="STEREO ACTION","action switched to cinema") end
check(MESH.bVisibleInSceneCaptureOnly and not animated.bVisibleInSceneCaptureOnly,"scene masks")
pc.bCinematicMode,PAWN.bInputEnabled=false,true
warm=true
if rebind then
    run(6)
    mod.family_camera.base=function()return false,"family_camera_diverged" end
    run(5)
    mod.family_camera.base=yes
    check(not body and not weapon and C.spawns==C.removed,"stale model during camera reset")
    marks,announced=0,false
end
if delay then
    -- In the prologue UE can restore the stock arms before the slot.
    -- Check masks on every submitted stereo marker, including frame 1.
    PAWN.Weapon=nil;run(4);equip(ak);run(14)
else run(18) end
check(not body and MESH.bVisibleInSceneCaptureOnly and C.spawns==C.removed,"warmup")
missing=true;run(4)
check(body and MESH.bVisibleInSceneCaptureOnly and C.spawns==C.removed,"IK gap")
check(marks==22 and announced,"unverified first stereo handoff")
warm=false
missing=false
if side=="l" then P.leftTrigger=.85 elseif side=="r" then P.rightTrigger=.85 end
if gap>0 then
    run(7)
    check(not weapon and C.spawns==C.removed,"no input")
end
P.armInput=true
if gap>0 and side then
    busy=true;run(4);busy=false
    check(not weapon and C.spawns==C.removed,"premature release")
    if side=="l" then
        P.leftLost=true;run(3)
        check(not weapon and C.spawns==C.removed,"missing wrist")
        P.leftLost=false
    end
end
run(12)
if side then
    check(weapon and weapon.side==side and weapon.held and not weapon.docked,"return lost")
    check(weapon[side].index==0 and not weapon.spinning,"trigger leakage")
    local x0=weapon.palm.p.x
    local h=side=="r" and H.right or H.left
    for _=1,20 do h.hand.p.x=h.hand.p.x+.8;run(1) end
    check(weapon.palm.p.x>x0+14 and weapon[side].index==0,"hand lag")
    P.leftTrigger,P.rightTrigger=0,0
    run(1)
    if side=="l" then P.leftTrigger=1 else P.rightTrigger=1 end
    run(1)
    check(weapon[side].index==1,"trigger lock")
else
    check(not weapon or weapon.docked and not weapon.held,"empty")
    check(not C.visual or not C.visual.visible,"floating gun")
end
check(calls==0,"slot changed")
check(not animated.bVisibleInSceneCaptureOnly and not MESH.bVisibleInSceneCaptureOnly,"warmup lease")
check(animated.bOwnerNoSee==dlc and MESH.bOwnerNoSee==not dlc,"owner flags")
mod.equipment_vr.reset()
avatar.endSceneGun()
"""


class Breach(unittest.TestCase):
    def replay(self, side, ak, dlc, gap, guard=None, delay=None, cinema=False, rebind=False, cue=None):
        test_weapon.Weapon.setUp(self)
        try:
            for name in ("avatar", "equipment_vr"):
                self.run_lua("""
                    local name,src=...
                    package.loaded.weapon=W
                    package.loaded.arms={solve=function()end}
                    package.loaded.pose={}
                    package.loaded[name]=assert(load(src,name))()
                """, name, (test_weapon.SCRIPTS / f"{name}.lua").read_bytes())
            main = (test_weapon.SCRIPTS / "main.lua").read_bytes()
            self.run_lua(test_holster.SCENE + BREACH, main, side, ak, dlc, gap, guard, delay, cinema, rebind, cue)
        finally:
            test_weapon.Weapon.tearDown(self)

    def test_camera_reset_after_dialogue(self):
        for side in ("r", "l", False):
            self.replay(side, False, True, 0, cinema=True, rebind=True)

    def test_generic_sequencer_camera_on_breach(self):
        for dlc in (False, True):
            for ak in (False, True):
                for side in ("r", "l", False):
                    with self.subTest(dlc=dlc, rifle=ak, side=side):
                        self.replay(side, ak, dlc, 0, delay=6, cue="door")

    def test_return(self):
        for dlc in (False, True):
            for ak in (False, True):
                for side in ("r", "l", False):
                    for gap in (0, 5, 19):
                        with self.subTest(dlc=dlc, rifle=ak, side=side, gap=gap):
                            self.replay(side, ak, dlc, gap)

    def test_receipt_identity_and_lifetime(self):
        for guard in ("world", "pawn", "murphy", "token", "preview", "expiry", "rewind", "reset", "consume"):
            with self.subTest(guard=guard):
                self.replay("l", True, False, 19, guard)

    def test_native_unequip_before_camera_cut(self):
        for dlc in (False, True):
            for ak in (False, True):
                for side in ("r", "l", False):
                    for delay in (1, 3):
                        for cinema in (False, True):
                            with self.subTest(dlc=dlc, rifle=ak, side=side, delay=delay, cinema=cinema):
                                self.replay(side, ak, dlc, 0, delay=delay, cinema=cinema)


if __name__ == "__main__":
    unittest.main()
