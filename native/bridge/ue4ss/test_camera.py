"""Offline UE4SS camera contract. No game, UE4SS, headset or network required."""
from pathlib import Path
import math
import unittest

from lupa.lua54 import LuaRuntime

SOURCE = (Path(__file__).parent / "RCVRCameraCheck/Scripts/main.lua").read_text(encoding="utf-8")
PREFIX = "RCVR_CAMERA_V1 status="
OK = (PREFIX + "ok units=cm angles=deg x=10.000000 y=-20.125000 z=30.000000 "
      "pitch=-3.000000 yaw=90.000000 roll=1.500000 fov=85.000000 ")
RC = "CH_FPPCharacter_C"
UB = "CH_FPPCharacter_DLC_C"
AUTO9 = "WP_BerettaAuto9_C"

# Only the declared mock globals are visible to the script. Track attempted
# writes and out-of-thread reads even when the script catches Lua exceptions.
HARNESS = r"""
return function(source, case)
    local thread = false
    local output, seen = {}, {}
    local function count(k) seen[k] = (seen[k] or 0) + 1 end
    local function forbidden()
        count("forbidden")
        error("forbidden operation")
    end
    local function read(k)
        if not thread then forbidden() end
        count(k)
    end
    local function proxy(values, getter)
        return setmetatable({}, {
            __index=function(_, key)
                read(key)
                if getter then getter(key) end
                return values[key]
            end,
            __newindex=forbidden
        })
    end
    local function yes() return true end
    local function no() return false end
    local function fault() error("private path, must not be logged") end
    local function class(name)
        return proxy({IsValid=yes, GetFName=function()
            return proxy({ToString=function() return name end})
        end})
    end
    local pawn_name = case=="ub" and "CH_FPPCharacter_DLC_C" or "CH_FPPCharacter_C"
    if case=="menu" then pawn_name="MenuPawn" end
    if case=="unsafe_pawn" then pawn_name="bad\nname" end
    local weapon = proxy({
        IsValid=case=="invalid_weapon" and no or yes,
        GetClass=function()
            local name=case=="ub" and "WP_UZI_C" or "WP_BerettaAuto9_C"
            if case=="unsafe_weapon" then name="WP_Bad_C\nother_line" end
            if case=="not_weapon" then name="Pickup_C" end
            return class(name)
        end
    })
    local pawn = proxy({
        IsValid=case=="invalid_pawn" and no or yes,
        GetClass=function() return class(pawn_name) end, Weapon=weapon
    }, function(k)
        if k=="Weapon" and case=="weapon_error" then fault() end
    end)
    local camera = proxy({
        IsValid=case=="invalid_camera" and no or yes,
        GetCameraLocation=function()
            if case=="location_error" then fault() end
            return proxy({X=case=="infinite" and math.huge or 10,
                          Y=case=="nan" and 0/0 or -20.125,
                          Z=case=="string" and "30" or 30})
        end,
        GetCameraRotation=function()
            if case=="rotation_error" then return nil end
            return proxy({Pitch=-3, Yaw=90, Roll=case=="huge" and 1e15 or 1.5})
        end,
        GetFOVAngle=function()
            if case=="no_fov" then fault() end
            if case=="zero" then return 0 end
            if case=="near_180" then return 179.9999999 end
            if case=="nan_fov" then return 0/0 end
            return 85
        end
    })
    local pc = proxy({
        IsValid=case=="validity_error" and fault or (case=="invalid_pc" and no or yes),
        IsLocalPlayerController=function()
            if case=="local_error" then fault() end
            if case=="non_bool" then return 1 end
            return case~="remote"
        end,
        PlayerCameraManager=camera, Pawn=pawn
    }, function(k)
        if k=="Pawn" and case=="pawn_error" then fault() end
        if k=="PlayerCameraManager" and case=="camera_error" then fault() end
    end)
    local function helpers(name)
        read("require")
        assert(name=="UEHelpers")
        if case=="missing" then fault() end
        return {GetPlayerController=function()
            read("controller")
            if case=="pc_error" then fault() end
            return pc
        end}
    end
    local function dispatch(callback)
        thread=true
        callback()
        thread=false
    end
    local deferred
    local function schedule(callback)
        count("schedule")
        if case=="queue_error" then fault() end
        if case=="now" then return dispatch(callback) end
        deferred=callback
        if case=="queue_then_error" then fault() end
    end
    local function format(...)
        local s=string.format(...)
        if case=="comma" then return (s:gsub("%.",",")) end
        return s
    end
    local env = {pcall=pcall, type=type, require=helpers, string={format=format},
        ExecuteInGameThread=schedule, print=function(line) output[#output+1]=line end}
    if case=="no_api" then env.ExecuteInGameThread=nil end
    setmetatable(env, {__newindex=forbidden, __index=function(_,key)
        if key~="ExecuteInGameThread" then forbidden() end
    end})
    assert(load(source, "camera", "t", env))()
    if deferred then
        dispatch(deferred)
        dispatch(deferred) -- duplicate delivery must not sample a second time
    end
    assert(not seen.forbidden, "attempted a write or out-of-thread read")
    assert((seen.schedule or 0)<=1 and (seen.controller or 0)<=1, "repeated dispatch")
    assert(#output==1 and output[1]:match("^[^\n]+\n$"), "expected a single line")
    return output[1]:sub(1,-2), seen
end
"""


class CameraContract(unittest.TestCase):
    def run_case(self, case):
        lua = LuaRuntime(unpack_returned_tuples=True, register_eval=False, register_builtins=False)
        return lua.execute(HARNESS)(SOURCE, case)

    def test_reference_records(self):
        for case in ["rc", "ub", "now", "comma"]:
            with self.subTest(case=case):
                line, seen = self.run_case(case)
                pawn, weapon = (UB, "WP_UZI_C") if case == "ub" else (RC, AUTO9)
                self.assertEqual(line, OK + f"pawn={pawn} weapon={weapon}")
                for key in ["schedule", "require", "controller", "PlayerCameraManager",
                            "GetCameraLocation", "GetCameraRotation", "GetFOVAngle", "Pawn", "Weapon"]:
                    self.assertEqual(seen[key], 1, key)

    def test_optional_classes(self):
        for case, pawn in [("invalid_pawn", "na"), ("pawn_error", "na"), ("menu", "MenuPawn"),
                           ("unsafe_pawn", "na"), ("invalid_weapon", RC), ("not_weapon", RC),
                           ("weapon_error", RC), ("unsafe_weapon", RC)]:
            with self.subTest(case=case):
                line, seen = self.run_case(case)
                self.assertEqual(line, OK + f"pawn={pawn} weapon=na")
                if pawn != RC:
                    self.assertIsNone(seen["Weapon"])

    def test_no_partial_data_on_failure(self):
        cases = {
            "game_thread_unavailable": ["no_api", "queue_error", "queue_then_error"],
            "sample_failed": ["validity_error"],
            "helpers_unavailable": ["missing"],
            "controller_unavailable": ["invalid_pc", "pc_error"],
            "local_unconfirmed": ["remote", "local_error", "non_bool"],
            "camera_unavailable": ["invalid_camera", "camera_error"],
            "location_invalid": ["location_error", "infinite", "nan", "string"],
            "rotation_invalid": ["rotation_error", "huge"],
            "fov_invalid": ["zero", "near_180", "nan_fov", "no_fov"],
        }
        for status, variants in cases.items():
            for case in variants:
                with self.subTest(case=case):
                    line, seen = self.run_case(case)
                    self.assertEqual(line, PREFIX + status)
                    self.assertIsNone(seen["Pawn"])
                    if status == "game_thread_unavailable":
                        self.assertIsNone(seen["require"])
                    if status in {"local_unconfirmed", "controller_unavailable"}:
                        self.assertIsNone(seen["PlayerCameraManager"])


class DirectorStereo(unittest.TestCase):
    """Validate cutscene eyes against independent UE-local axis rotations."""

    @staticmethod
    def rotate(vector, pose):
        x, y, z = vector
        yaw, pitch, roll = map(math.radians, (pose["yaw"], -pose["pitch"], -pose["roll"]))
        y, z = y*math.cos(roll)-z*math.sin(roll), y*math.sin(roll)+z*math.cos(roll)
        z, x = z*math.cos(pitch)-x*math.sin(pitch), z*math.sin(pitch)+x*math.cos(pitch)
        return x*math.cos(yaw)-y*math.sin(yaw), x*math.sin(yaw)+y*math.cos(yaw), z

    def setUp(self):
        self.vm = LuaRuntime(unpack_returned_tuples=True)
        source = (Path(__file__).parent / "RCVRStereo/Scripts/rig.lua").read_text(encoding="utf-8")
        self.director = self.vm.execute(source).director

    def check_pose(self, camera, turn=0, bank=0, tilt=0, cant=0, move=(0, 0, 0)):
        origin = dict(x=28, y=-8, z=17, yaw=173, pitch=0, roll=0)
        head = dict(yaw=origin["yaw"]+turn, roll=bank, pitch=tilt)
        eyes = [origin]
        for side in (-1, 1):
            point = self.rotate((0, side*3.2, 0), head)
            pos = {k:origin[k]+delta+offset for k,delta,offset in zip("xyz", point, move)}
            eyes.append(dict(pos, yaw=head["yaw"]+side*cant, roll=bank, pitch=tilt, fov=96.15))
        pair = self.director(self.vm.table_from(camera), self.vm.table_from({"pose": eyes},recursive=True),
                             self.vm.table_from(origin))
        unyaw = dict(yaw=-origin["yaw"], pitch=0, roll=0)
        for eye, pose in zip(pair, eyes[1:]):
            self.assertEqual(eye.fov, 96.15)
            delta = [pose[k]-origin[k] for k in "xyz"]
            expected = self.rotate(self.rotate(delta, unyaw), camera)
            self.assertLess(math.dist([eye[k]-camera[k] for k in "xyz"], expected), 1e-8)
            for axis in ((1,0,0), (0,1,0), (0,0,1)):
                expected = self.rotate(self.rotate(self.rotate(axis, pose), unyaw), camera)
                self.assertLess(math.dist(self.rotate(axis, eye), expected), 1e-8)
        self.assertAlmostEqual(math.dist(*([e[k] for k in "xyz"] for e in pair)), 6.4)

    def test_authored_cuts_and_vertical_camera(self):
        for pitch in (-90, -74, 0, 72, 90):
            for roll in (-90, 0, 51):
                shot = dict(x=616.178, y=53.578, z=184.580, pitch=pitch, yaw=-7.313, roll=roll, fov=33)
                self.check_pose(shot)

    def test_hmd_rotation_and_translation_remain_relative_to_shot(self):
        for yaw in range(-180, 181, 5):
            shot = dict(x=-21, y=88, z=95, pitch=42, yaw=yaw, roll=-8, fov=82.69)
            self.check_pose(shot, turn=45, bank=-21, tilt=33, cant=3, move=(9,-5,2))

    def test_ingame_cut_reuses_pair_and_releases_avatar(self):
        self.run_cut()

    def test_door_keeps_grip_through_action_and_ik_warmup(self):
        for family in (False, True):
            for side in ("r", "l", False):
                with self.subTest(family=family, side=side):
                    self.run_cut(family, side)

    def run_cut(self, family=False, side=None):
        source = (Path(__file__).parent / "RCVRStereo/Scripts/main.lua").read_text(encoding="utf-8")
        self.vm.execute(r"""
            local main,director,family,side=...
            local door=side~=nil
            local target=door and "BP_AvatarRealScaleMesh_C" or "BP_Lever_Opener_C"
            local tick,rigid,body,muted,failed=nil,false,false,false,false
            local id,cuts,draws,actions=0,0,0,0
            local world={GetFullName=function()return "L02_PoliceStation_ALL" end,
                IsValid=function()return true end}
            local pc={bCinematicMode=false}
            function pc:GetViewTarget()
                if self.bCinematicMode then
                    return {IsValid=function()return true end,GetClass=function()return {
                        GetFName=function()return {ToString=function()return target end}end}end}
                end
            end
            local pawn={
                GetFullName=function()return "pawn" end,
                GetClass=function()return {GetFName=function()
                    return {ToString=function()return "CH_FPPCharacter_C" end}
                end} end,
                K2_GetActorLocation=function()return {X=0,Y=0,Z=80} end,
                CapsuleComponent={GetScaledCapsuleHalfHeight=function()return 80 end}
            }
            local pitch=0
            local modules={rcvr_paths={root="mock"},rig={director=director},stream={},avatar={},controls={},display={}}
            local rig=modules.rig
            function rig.camera()
                return {pc=pc,pawn=pawn,world=world,x=0,y=0,z=160,pitch=pitch,yaw=0,roll=0,fov=80,
                    worldId=15,pawnId=16}
            end
            function rig.create()
                assert(not rigid)
                rigid=true
                return {width=768,height=768,world=world}
            end
            function rig.destroy() assert(rigid and not body);rigid=false end
            function rig.background(_,_,on) return on, on and 'pawn' or 'off' end
            function rig.suppressMain() assert(not muted);muted=true;return true end
            function rig.restoreMain() muted=false;return true end
            function rig.render(_,left,right,cut)
                assert(rigid and left.y<0 and right.y>0)
                if cut then cuts=cuts+1 end
                if pc.bCinematicMode then
                    assert(not body and math.abs(left.pitch-pitch)<1e-6)
                end
                draws=draws+1
                return true
            end
            function modules.stream.reader()
                local function eye(y)return {x=0,y=y,z=0,pitch=0,yaw=0,roll=0,fov=95} end
                return function()
                    id=id+1
                    return {token=1,flags=33,id=id,ns=id*10000000,w=768,h=768,fov=95,gestures=0,
                        armInput=door,family=family,
                        pose={eye(0),eye(-3.2),eye(3.2),{},{}}}
                end,function()end
            end
            function modules.stream.world(_,p) assert(not pc.bCinematicMode);return p.pose end
            function modules.stream.skeleton()return "bind" end
            function modules.stream.body()return {} end
            function modules.avatar.create()
                assert(not body and not pc.bCinematicMode)
                body=true
                return {}
            end
            function modules.avatar.walk()assert(body) end
            function modules.avatar.apply() assert(body);return true,nil,10 end
            function modules.avatar.destroy() body=false end
            function modules.display.create()return {route="viewport"} end
            function modules.display.destroy()end
            function modules.display.mark()return true end
            if family then
                modules.display.openFamily=modules.display.create
                modules.family_camera={
                    create=function()
                        local r=rig.create()
                        r.family,r.cameraReady=true,true
                        return r
                    end,
                    base=function()return true end,
                    render=function(r,_,_,left,right)return rig.render(r,left,right,false)end,
                    destroy=function()rig.destroy();return true end
                }
            end
            local guard,receipt,ready
            local saves,restores,sceneFrames,warmFrames=0,0,0,0
            if door then
                function modules.avatar.sceneGun(_,_,held,stage)
                    assert(held==side)
                    guard=stage
                    if stage=="scene" then sceneFrames=sceneFrames+1
                    elseif stage=="warmup" then warmFrames=warmFrames+1 end
                    return true
                end
                function modules.avatar.endSceneGun()guard=nil;return true end
                local function noop()end
                modules.equipment_vr={
                    finish=noop,heading=noop,display=noop,
                    reset=function()ready=false end,
                    sceneGrip=function(s,p)
                        assert(ready and body,"grip sampled after equipment teardown")
                        saves=saves+1
                        receipt={token=p.token,world=s.worldId,pawn=s.pawnId,side=side,class="WP_BerettaAuto9_C"}
                        return receipt
                    end,
                    step=function(_,p,_,_,_,_,resume)
                        assert(not guard and body and not pc.bCinematicMode)
                        ready=true
                        if resume then
                            assert(resume==receipt and resume.side==side and not resume.done)
                            assert(resume.untilNs==p.ns+2000000000)
                            restores=restores+1
                            resume.done=true
                        end
                    end
                }
            end
            function modules.controls.step() actions=actions+1 end
            function modules.controls.reset()end
            function require(name)return assert(modules[name])end
            function StaticFindObject()return {IsValid=function()return true end,
                GetCommandLine=function()return {ToString=function()return family and "-emulatestereo" or "" end} end,
                IsGamePaused=function()return pc.bIsPaused end} end
            function LoopInGameThreadAfterFrames(n,func)assert(n==1);tick=func end
            function print(line)
                if line:find("STOP") or line:find("EQUIPMENT offline") or line:find("NO AVATAR") then failed=line end
            end
            io={open=function()return {write=function()return true end,close=function()return true end}end}
            assert(load(main,"main.lua","t",_G))()
            local function frames(n)for _=1,n do assert(tick()==false);assert(not failed,failed) end end
            if door then
                frames(24)
                assert(ready and body and saves==0 and restores==0)
                pc.bCinematicMode=true
                frames(250) -- The return deadline must not expire during the montage.
                assert(saves==1 and sceneFrames==250 and not ready and not body and guard=="scene")
                pc.bCinematicMode=false
                frames(18)
                assert(guard=="warmup" and warmFrames==18 and restores==0 and not body)
                frames(1)
                assert(not guard and body and ready and restores==1)
                frames(5)
                assert(saves==1 and restores==1 and not guard)
                return
            end
            frames(23)
            assert(rigid and muted and body)
            frames(1)
            assert(rigid and not muted and body and draws==24 and actions==24)
            pc.bCinematicMode=true
            pitch=15
            frames(12)
            assert(rigid and not muted and not body and draws==36 and actions==24 and cuts==1)
            pitch=-30
            frames(12)
            assert(rigid and not muted and not body and draws==48 and actions==24 and cuts==2)
            pc.bCinematicMode=false
            frames(18)
            assert(rigid and not muted and not body and draws==66 and actions==42 and cuts==3)
            frames(1)
            assert(body and muted and draws==67)
            -- A handful of absent IK packets must not destroy the rig.
            modules.stream.body=function()return nil end
            frames(8)
            assert(body and draws==75)
            -- A longer absence releases once and accepts a new generation.
            frames(12)
            assert(not body and draws==87)
            modules.stream.body=function()return {} end
            frames(1)
            assert(body and draws==88)
            pc.bIsPaused=true
            frames(1)
            assert(not rigid and not muted and not body and draws==88)
        """,source,self.director,family,side)


if __name__ == "__main__":
    unittest.main()
