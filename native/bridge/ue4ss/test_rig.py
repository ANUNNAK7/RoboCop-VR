"""Offline contract checks for the two UE4SS scene captures. No engine or file exports."""
from pathlib import Path
import unittest

from lupa.lua54 import LuaRuntime

SOURCE = (Path(__file__).parent / "RCVRStereo/Scripts/rig.lua").read_text(encoding="utf-8")
MOCK = r"""
return function(source, case)
    local events, calls, actors, targets, files = {}, {}, {}, {}, {}
    local function count(name)
        calls[name]=(calls[name] or 0)+1
        return calls[name]
    end
    local function object(name)
        return {live=true, IsValid=function(self) return self.live end,
                GetFullName=function() return name end}
    end
    local world, pc = object("world"), object("pc")
    local pawn, camera = object("pawn"), object("camera")
    pc.Pawn, pc.PlayerCameraManager = pawn, camera
    function pc:GetWorld() return world end
    function pc:IsLocalPlayerController() return case~="remote" end
    function camera:GetCameraLocation() return {X=100,Y=25,Z=180} end
    function camera:GetCameraRotation()
        if case=="ub" then return {pitch=20,Yaw=-5,Roll=3} end
        if case=="no_pitch" then return {Yaw=-5,Roll=3} end
        if case=="bad_pitch" then return {pitch=0/0,Yaw=-5,Roll=3} end
        return {Pitch=20,Yaw=-5,Roll=3}
    end
    function camera:GetFOVAngle() return case=="nan" and 0/0 or 95 end
    if case=="bad_pc" then pc.live=false end
    if case=="bad_world" then world.live=false end
    if case=="bad_pawn" then pawn.live=false end
    if case=="bad_camera" then camera.live=false end

    local class, lib = object("SceneCapture2D"), object("KismetRenderingLibrary")
    local instance,visible=object("game_instance"),case~="viewport_off"
    function lib:GetGameInstance(ctx)
        assert(ctx==world)
        return instance
    end
    function lib:GetEnableWorldRendering(ctx)
        assert(ctx==instance)
        return visible
    end
    function lib:SetEnableWorldRendering(ctx,on)
        assert(ctx==instance)
        count(on and "enable" or "disable")
        if case=="viewport_restore" and on and calls.enable==1 then error("travel") end
        if case=="viewport_reject" and not on then return end
        visible=on
        if case=="viewport_throw" and not on then error("setter changed value then failed") end
    end
    local reflected = {
        ["GameplayStatics:GetGameInstance"]=object("instance"),
        ["GameplayStatics:GetEnableWorldRendering"]=object("get_rendering"),
        ["GameplayStatics:SetEnableWorldRendering"]=object("set_rendering"),
        ["SceneCapture2D"]=class, ["Default__KismetRenderingLibrary"]=lib,
        ["Default__GameplayStatics"]=lib, ["TextureRenderTarget2D"]=object("TextureRenderTarget2D"),
        ["KismetRenderingLibrary:ResizeRenderTarget2D"]=object("resize"),
        ["Actor:K2_DestroyActor"]=object("destroy"),
        ["Actor:K2_SetActorLocationAndRotation"]=object("move"),
        ["SceneCaptureComponent2D:CaptureScene"]=object("capture"),
        ["KismetRenderingLibrary:CreateRenderTarget2D"]=object("create"),
        ["KismetRenderingLibrary:ReleaseRenderTarget2D"]=object("release"),
        ["KismetRenderingLibrary:ExportRenderTarget"]=object("export"),
    }
    function world:SpawnActor(kind,p,r)
        local i=count("spawn")
        assert(kind==class and p.X==100 and p.Y==25 and p.Z==180)
        assert(r.Pitch==20 and r.Yaw==-5 and r.Roll==3)
        if i==2 and case=="spawn" then return nil end
        if i==2 and case=="duplicate_actor" then return actors[1] end
        local a, c = object("actor"..i), object("component"..i)
        actors[i]=a
        a.CaptureComponent2D=c
        c.bCaptureEveryFrame, c.bCaptureOnMovement = true, true
        c.PostProcessSettings={}
        c.bCameraCutThisFrame=false
        function a:K2_SetActorLocationAndRotation(position, rotation, sweep, hit, teleport)
            assert(sweep==false and type(hit)=="table" and teleport==true)
            if case=="ub" then assert(rotation.pitch==rotation.Pitch and type(rotation.pitch)=="number") end
            self.p, self.r = position, rotation
            events[#events+1]="move"..i
            return not (i==2 and case=="move")
        end
        function c:CaptureScene()
            assert(self.bCameraCutThisFrame==(#events==4 or #events==5))
            self.bCameraCutThisFrame=false
            assert(self.TextureTarget==targets[i] and self.FOVAngle==90+i)
            assert(not self.bCaptureEveryFrame and not self.bCaptureOnMovement)
            assert(self.bAlwaysPersistRenderingState and self.PostProcessBlendWeight==1)
            assert(self.PostProcessSettings.bOverride_DynamicGlobalIlluminationMethod)
            assert(self.PostProcessSettings.DynamicGlobalIlluminationMethod==1)
            assert(self.CaptureSource==2 and a.p.Y==25+(i==1 and -3.2 or 3.2))
            assert(a.p.X==100 and a.p.Z==180 and a.r.Pitch==20 and a.r.Yaw==-5 and a.r.Roll==3)
            if case=="capture" and i==2 then error("capture failed") end
            events[#events+1]="capture"..i
        end
        function a:K2_DestroyActor()
            assert(self.live and not c.TextureTarget)
            self.live=false
            count("destroy")
            if case=="destroy" and i==2 then error("pending destroy") end
        end
        if i==2 and case=="component" then a.CaptureComponent2D=nil end
        return a
    end
    function lib:SpawnObject(kind,ctx)
        assert(ctx==world and kind==reflected.TextureRenderTarget2D)
        local i=count("create")
        targets[i]=object("rt"..i)
        return targets[i]
    end
    function lib:ResizeRenderTarget2D(t,w,h)
        assert(t.OverrideFormat==26 and t.TargetGamma==1 and not t.SizeX)
        t.SizeX,t.SizeY=w,h
    end
    function lib:CreateRenderTarget2D(ctx,w,h,format,color,mips,uav)
        local i=count("create")
        assert(ctx==world and w==640 and h==352 and format==2)
        assert(color.A==1 and color.R==0 and color.G==0 and color.B==0)
        assert(mips==false and uav==false)
        if i==2 and case=="target" then error("unsupported") end
        if i==2 and case=="duplicate_target" then return targets[1] end
        local t=object("rt"..i)
        t.SizeX, t.SizeY=w,h
        if i==2 and case=="size" then t.SizeY=17 end
        if i==2 and case=="name_error" then t.GetFullName=function() error("name unavailable") end end
        targets[i]=t
        return t
    end
    function lib:ReleaseRenderTarget2D(t)
        assert(t.live)
        t.live=false
        count("release")
    end
    function lib:ExportRenderTarget(ctx,t,dir,name)
        assert(ctx==world and dir=="E:/capture" and t==targets[#files+1])
        files[#files+1]=name
    end
    local env = {pcall=pcall, type=type, ipairs=ipairs, math=math, string=string,
        require=function(name)
            assert(name=="UEHelpers")
            return {GetPlayerController=function() count("controllers") return pc end}
        end,
        StaticFindObject=function(path)
            count("reflection")
            local token=path:match("^/Script/Engine%.(.+)$")
            if case=="missing" and token=="Actor:K2_DestroyActor" then return nil end
            if case=="no_export" and token=="KismetRenderingLibrary:ExportRenderTarget" then return nil end
            if case=="viewport_missing" and token=="GameplayStatics:SetEnableWorldRendering" then return nil end
            return assert(reflected[token],path)
        end}
    setmetatable(env, {__newindex=function() error("global write") end,
                       __index=function(_,k) error("unexpected global "..k) end})
    local mod=assert(load(source,"rig","t",env))()
    assert(next(calls)==nil, "loading the module caused a side effect")
    local shot, why=mod.camera()
    if not shot then return why end
    assert(shot.pc==pc and shot.pawn==pawn and shot.world==world and shot.camera==camera)
    assert(shot.fov==95 and mod.camera() and calls.controllers==1)
    if case=="bad_size" then
        for _,n in ipairs({0,-1,50.5,9000,math.huge}) do
            assert(not mod.create(shot,n,352))
        end
        assert(not calls.spawn)
        return "invalid_dimensions"
    end
    if case=="stale" then shot.world=object("next_map") end
    local viewport=case:match("^viewport_")~=nil
    local rig, failure=mod.create(shot,640,352,viewport and 33 or case=="rgb" and 1 or 21)
    local function released()
        assert((calls.destroy or 0)==#actors and (calls.release or 0)==#targets)
        for _,a in ipairs(actors) do assert(not a.live) end
        for _,t in ipairs(targets) do assert(not t.live) end
    end
    if not rig then released() return failure end
    assert(not mod.suppressMain(rig) and not calls.disable)
    assert(#targets==2 and #actors==2 and targets[1]~=targets[2])
    assert(rig.width==640 and rig.height==352 and rig.world==world)
    assert(rig.targets[1]==targets[1] and rig.targets[2]==targets[2])
    local left ={x=100,y=25-3.2,z=180,pitch=20,yaw=-5,roll=3,fov=91}
    local right={x=100,y=25+3.2,z=180,pitch=20,yaw=-5,roll=3,fov=92}
    if case=="bad_eye" then right.fov=180 end
    if case=="lost" then world.live=false end
    assert(not mod.export(rig,"E:/capture","test"))
    local ok,reason=mod.render(rig,left,right)
    if ok then
        assert(table.concat(events,",")=="move1,move2,capture1,capture2")
        local lookups=calls.reflection
        assert(mod.render(rig,left,right,true))
        assert(table.concat(events,",")=="move1,move2,capture1,capture2,capture1,capture2" and calls.reflection==lookups and calls.create==2 and calls.spawn==2)
        assert(#files==0 and not mod.export(rig,"../relative","test"))
        assert(not mod.export(rig,"E:/../capture","test"))
        assert(not mod.export(rig,"E:/capture","../file"))
        assert(not mod.export(rig,"E:/capture","bad.txt"))
        assert(#files==0)
        local sent,err=mod.export(rig,[[E:\capture]],"test")
        if viewport then
            local suppressed,why=mod.suppressMain(rig)
            if suppressed then
                assert(not visible and calls.disable==1)
                assert(mod.render(rig,left,right) and #events==8 and not visible)
                if case=="viewport_travel" then world.live=false end
                if case=="viewport_external" then visible=true end
                if case=="viewport_restore" then assert(not mod.restoreMain() and not visible) end
            else
                assert(visible==(case~="viewport_off"))
                reason=why
            end
        elseif case=="rgb" then
            assert(not sent and #files==0 and err=="display_only")
        elseif case=="no_export" then
            assert(not sent and #files==0)
            reason=err
        else
            assert(sent and #files==2 and files[1]=="test_L.png" and files[2]=="test_R.png")
        end
        -- A caller editing public fields must not redirect cleanup to an unrelated actor.
        rig.actors[1]=object("unrelated_actor")
        rig.targets[2]=object("unrelated_target")
    else
        assert(not mod.export(rig,"E:/capture","test") and #files==0)
        if case=="move" then assert(#events==2) end
        if case=="bad_eye" or case=="lost" then assert(#events==0) end
    end
    local done,err=mod.destroy(rig)
    assert(mod.restoreMain() and visible==(case~="viewport_off"))
    if viewport then
        if case=="viewport_missing" or case=="viewport_off" then assert(not calls.disable and not calls.enable)
        elseif case=="viewport_external" or case=="viewport_reject" then assert(calls.disable==1 and not calls.enable)
        else assert(calls.disable==1 and calls.enable==(case=="viewport_restore" and 2 or 1)) end
    end
    if not done then reason=err end
    assert(mod.destroy(rig) and not mod.render(rig,left,right))
    assert(not mod.export(rig,"E:/capture","test"))
    released()
    return reason or "ok"
end
"""


class RigContract(unittest.TestCase):
    def cases(self, expected):
        for name, result in expected.items():
            with self.subTest(case=name):
                lua = LuaRuntime(unpack_returned_tuples=True, register_eval=False, register_builtins=False)
                self.assertEqual(lua.execute(MOCK)(SOURCE, name), result)

    def test_camera_and_ownership(self):
        self.cases({"normal": "ok", "rgb":"ok", "remote": "local_unconfirmed", "bad_pc": "controller_unavailable",
                    "bad_world": "world_unavailable", "bad_pawn": "pawn_unavailable",
                    "bad_camera": "camera_unavailable", "nan": "camera_pose_invalid",
                    "bad_size": "invalid_dimensions", "stale": "stale_camera"})

    def test_ub_camera_roundtrip_and_missing_pitch(self):
        self.cases({"ub": "ok", "no_pitch": "camera_pose_invalid", "bad_pitch": "camera_pose_invalid"})

    def test_partial_init_is_reversible(self):
        self.cases({"missing": "missing_Actor:K2_DestroyActor", "spawn": "spawn_2",
                    "duplicate_actor": "duplicate_actor", "component": "component_2",
                    "target": "target_2", "duplicate_target": "duplicate_target", "size": "target_size_2",
                    "name_error": "target_2"})

    def test_viewport_ownership_and_rollback(self):
        self.cases({"viewport_normal": "ok", "viewport_missing": "unavailable",
                    "viewport_off": "already_off", "viewport_throw": "setter_failed",
                    "viewport_reject": "unconfirmed", "viewport_restore": "ok",
                    "viewport_external": "ok", "viewport_travel": "ok"})

    def test_failure_does_not_export_or_skip_cleanup(self):
        self.cases({"lost": "stale_rig", "bad_eye": "invalid_eye", "move": "move_right",
                    "capture": "capture_right", "no_export": "export_unavailable",
                    "destroy": "destroy_failed"})


class DirectorTransitionTests(unittest.TestCase):
    def test_intermediate_poses_are_never_sent_to_the_eye_pair(self):
        LuaRuntime().execute(r"""
        local rig=assert(load(...))()
        local floorZ=0
        local queries=0
        local lib={IsValid=function()return true end}
        function StaticFindObject() return lib end
        function lib:LineTraceSingle(_,a,b,_,_,_,_,hit)
            queries=queries+1
            hit.ImpactNormal={Z=1}
            return a.Z>=floorZ and b.Z<=floorZ
        end
        local cam={}
        for _,hz in ipairs({45,72,90,120}) do
            local t=0
            local g={}
            local function at(z,x,yaw,kind,id)
                t=t+1e9/hz
                local s={x=x or 0,y=0,z=z,fov=75,yaw=yaw or 0,pitch=0,roll=0,camera=cam}
                local chosen,cut=rig.directorFrame(g,s,t,kind or "CINEMA",id or 1)
                return chosen,cut
            end
            local start=at(175)
            local p,c=at(115,18)
            assert(p==start and not c)
            for i=1,10 do assert(at(115-11*i,18+i)==start) end
            for i=1,hz*3 do assert(at(4,28)==start) end
            -- Late head movement and IPD are applied to the held director.
            local left,right=rig.director(start,{fov=90,pose={
                {},{x=10,y=-3,z=1,pitch=5,yaw=22,roll=0},{x=10,y=3,z=1,pitch=5,yaw=22,roll=0}}},
                {x=0,y=0,z=0,yaw=0})
            assert(left.z==176 and right.z==176 and left.x==10 and right.y-left.y==6)
            assert(math.abs(left.yaw-22)<.001)
            for i=1,5 do p,c=at(152,630,178,"CINEMA",2) end
            assert(p.z==152 and p.x==630 and not g.since)
            -- Yaw wrap and a continuous dolly stay live.
            for i=1,20 do
                p,c=at(152,630+i,((178+i+180)%360)-180,"CINEMA",2)
                assert(not c and p.x==630+i)
            end
            -- A slower flight lasting several seconds must not time out.
            for i=1,3*hz do
                p,c=at(152-49*i/hz,650,-162,"CINEMA",2)
                assert(p.z>140)
            end
            for i=1,hz do assert(at(5,650,-162,"CINEMA",2).z>140) end
            -- An intentional first-person action can look low.
            assert(at(25,650,-162,"ACTION").z==25)
            g={}
            start=at(172)
            cam.bEnableFading=true
            cam.FadeAmount=1
            for i=1,hz do assert(at(165,50)==start) end
            cam.bEnableFading=false
            p,c=at(165,50)
            assert(c and p.z==165)
            -- Pass off to a lower room after a hard edit, not a held floor.
            floorZ=-1500
            assert(at(-1330,590)==p)
            for i=1,6 do p,c=at(-1330,590) end
            assert(p.z==-1330 and not g.since)
            floorZ=0
            g={game={x=2,y=1,z=170,yaw=0,fov=85}}
            assert(at(7).z==170)
            for i=1,5 do p=at(178,80) end
            assert(p.z==178)
            for i=1,11 do
                t=t+1e9/hz
                p=rig.directorFrame(g,{x=2,y=0,z=170,fov=75,yaw=0,pitch=0,roll=0},t,nil)
            end
            assert(p.z==170)
        end
        assert(queries<600)
        """,SOURCE)


if __name__ == "__main__":
    unittest.main()
