"""Exercise the Lua camera lease and the real stream.world mapping without Unreal."""
from pathlib import Path
import unittest

from lupa.lua54 import LuaRuntime


ROOT = Path(__file__).parent / "RCVRStereo" / "Scripts"
FIXTURE = r"""
local seq=0
local function obj()
    seq=seq+1
    return {id=seq,IsValid=function(o) return not o.dead end,GetAddress=function(o) return o.id end}
end
local function vec(x,y,z) return {X=x,Y=y,Z=z} end
local function tr(x,y,z)
    return {Translation=vec(x,y,z),Rotation={X=0,Y=0,Z=0,W=1},Scale3D=vec(1,1,1)}
end
local pawn,pc,c,parent,manager,world=obj(),obj(),obj(),obj(),obj(),obj()
local controllerYaw,actorYaw,x,y,z=0,0,20,50,80
local target=pawn
local lower=class~="CH_FPPCharacter_C"
local function rot(yaw)
    if lower then return {pitch=0,yaw=yaw,roll=0} end
    return {Pitch=0,Yaw=yaw,Roll=0}
end
local function close(a,b) assert(math.abs(a-b)<.00001,tostring(a).." ~= "..tostring(b)) end
local function sample(dx,dy,dz,yaw,pitch,roll)
    return {pc=pc,pawn=pawn,camera=manager,world=world,pawnId=pawn.id,worldId=world.id,
            x=dx or 22,y=dy or 50,z=dz or 160,yaw=yaw or 0,pitch=pitch or 0,roll=roll or 0,fov=80}
end
pc.Pawn,pc.PlayerCameraManager,pc.localUser=pawn,manager,true
pawn.Controller,pawn.RootComponent=pc,parent
if lower then pawn.MyCameraComponent=c else pawn.Camera=c end
function pc:IsLocalPlayerController() return self.localUser end
function pc:GetWorld() return world end
function pc:GetViewTarget() return target end
function pc:GetControlRotation() return rot(controllerYaw) end
function pawn:GetClass() return self end
function pawn:GetFName() return self end
function pawn:ToString() return class end
function pawn:K2_GetActorLocation() return vec(x,y,z) end
function pawn:K2_GetActorRotation() return rot(actorYaw) end
c.parent,c.owner,c.bIsActive,c.bUsePawnControlRotation=parent,pawn,true,true
c.bAbsoluteLocation,c.bAbsoluteRotation,c.bAbsoluteScale=false,false,true
c.relative,c.cur,c.writes,c.restores=tr(2,0,80),tr(22,50,160),0,0
function c:GetFullName() return "MyCameraComponent World.Owner" end
function c:GetOwner() return self.owner end
function c:GetAttachParent() return self.parent end
function c:GetAttachSocketName() return self end
function c:ToString() return "Head" end
function c:GetRelativeTransform() return self.relative end
function c:K2_GetComponentToWorld() return self.cur end
function c:SetAbsolute(loc,ang,scale)
    assert(scale==true and loc==false,"must keep position relative throughout")
    self.bAbsoluteLocation,self.bAbsoluteRotation=loc,ang
end
function c:K2_SetWorldTransform(t,sweep,hit,teleport)
    assert(not sweep and hit and teleport and not self.bAbsoluteLocation and self.bAbsoluteRotation)
    assert(not self.bUsePawnControlRotation)
    self.writes=self.writes+1
    self.relative.Translation.X=-800 -- Unreal can reuse its reflected struct.
    if self.die then error("failed writing position") end
    if not self.ignored then self.cur=t end
end
function c:K2_SetRelativeTransform(t,sweep,hit,teleport)
    assert(not sweep and hit and teleport)
    if self.defer then error("defer rollback") end
    self.restores=self.restores+1
    self.relative=t
end
local function run(t,s,turn,cinematicFX,familyScale)
    local ok,err,ready=fc.base(t,s)
    assert(ok,err)
    -- controls.step performs the same heading correction on the current packet.
    if turn then s.yaw=s.yaw+turn;controllerYaw=controllerYaw+turn end
    local eyes=stream.world(s,{flags=0,pose={
        {x=10,y=0,z=1,pitch=0,yaw=30,roll=0,fov=93},
        {x=11,y=-3.2,z=2,pitch=0,yaw=28,roll=0,fov=93},
        {x=11,y=3.2,z=2,pitch=0,yaw=32,roll=0,fov=93}}})
    ok,err=fc.render(t,s,eyes[1],eyes[2],eyes[3],cinematicFX,familyScale)
    return ok,err,ready
end
"""

SCALE=r"""
local lib,instance=obj(),obj()
local percent="r.ScreenPercentage"
local cv={[percent]=93.5,["r.NGX.DLSS.Enable"]=0,["r.AntiAliasingMethod"]=2,["r.TemporalAA.Upsampling"]=1}
local sent={}
function StaticFindObject(name)
    if name=="/Script/Engine.Default__KismetSystemLibrary" then return lib end
    if name=="/Script/Engine.Default__GameplayStatics" then return {GetGameInstance=function()return instance end} end
end
function lib:GetConsoleVariableFloatValue(k) assert(k==percent);return cv[k] end
function lib:GetConsoleVariableIntValue(k) return cv[k] end
function lib:ExecuteConsoleCommand(w,cmd,controller)
    assert(w==world and controller==pc or w==instance and not controller)
    local v=assert(tonumber(cmd:match("^r%.ScreenPercentage ([%d%.]+)$")))
    sent[#sent+1]=v
    if not self.ignored then cv[percent]=v end
    if self.fails then self.fails=false;error("setter threw after writing") end
end
local t=assert(fc.create(sample()))
local function frame(scale)
    assert(run(t,t.last and sample(33,50,162,30) or sample(),nil,true,scale))
end
"""


LATENCY = SCALE+r"""
local key,lag="t.Streamline.Reflex.Enable","r.OneFrameThreadLag"
local refl="r.Lumen.Reflections.AsyncCompute"
cv[key],cv[lag]=0,1
cv["t.Streamline.Reflex.Auto"],cv["t.Streamline.Reflex.Mode"]=1,1
function lib:ExecuteConsoleCommand(w,cmd,controller)
    assert(w==world and controller==pc or w==instance and not controller)
    local k,v=cmd:match("^([%a%.]+) ([01])$")
    assert(k==key or k==lag or k==refl)
    sent[#sent+1]=cmd
    if not self.ignored and k~=self.skip then cv[k]=tonumber(v) end
    if k==self.throw then self.throw=nil;error("partial write") end
    if self.fails then self.fails=false;error("after write") end
end
"""

ARENA=LATENCY+r"""
local arena="World /Game/Maps/DLC/DLC_L11_Final_ALL.DLC_L11_Final_ALL"
function world:GetFullName() return arena end
cv[refl],cv["r.RayTracing"],cv["r.Lumen.HardwareRayTracing"]=0,0,0
cv["r.RDG.AsyncCompute"],cv["r.Lumen.AsyncCompute"],cv["r.Lumen.Reflections.Allow"]=1,1,1
"""

GRAPHICS=SCALE+r"""
local pool,taa="r.Streaming.PoolSize","r.TemporalAACatmullRom"
local stream,cap,fixed="r.TextureStreaming","r.Streaming.LimitPoolSizeToVRAM","r.Streaming.UseFixedPoolSize"
local fsr2,fsr3="r.FidelityFX.FSR2.Enabled","r.FidelityFX.FSR3.Enabled"
cv[pool],cv[stream],cv[cap],cv[fixed]=1500,1,1,0
cv[taa],cv[percent],cv[fsr2],cv[fsr3]=0,100,0,0
local reads,messages=0,{}
function print(m) messages[#messages+1]=m end
function lib:GetConsoleVariableIntValue(k)
    reads=reads+1
    if self.readback==k then self.readback=nil;error("readback unavailable") end
    return cv[k]
end
function lib:ExecuteConsoleCommand(w,cmd,controller)
    assert(w==world and controller==pc or w==instance and not controller)
    local k,v=cmd:match("^([%a%.]+) (%d+)$")
    assert(k==pool or k==taa or k==percent)
    sent[#sent+1]=cmd
    if k~=self.skip then cv[k]=tonumber(v) end
    if k==self.throw then self.throw=nil;error("after write") end
    if k==self.blind then self.blind=nil;self.readback=k end
end
"""

SLOW_IMPACT=r"""
local now=10
os.clock=function() return now end
local t=assert(fc.create(sample()));assert(run(t,sample()))
local function confirm()
    assert(run(t,sample(33,50,162,30)));assert(t.cameraReady)
end
-- ub3E frame 427, translated to the fixture's target (33,50,162).
-- UE logged the positions, not the component rotation. Keep the fixture's
-- correctly tracked orientation unless explicitly exercising its failure.
local function impact()
    c.cur.Translation=vec(30.51,47.97,162.84)
    return sample(30.466,47.549,162.418,30.360,.145,1.921)
end
"""

CAPSULE_IMPACT=SLOW_IMPACT+r"""
local function lift(mx,my,mz)
    x,y,z=x+mx,y+my,z+mz
    now=now+.04
    c.cur.Translation=vec(x+13,y,z+82)
    return sample(x+13,y,z+82,30)
end
"""

PACING=SCALE+r"""
local cap,sync="t.MaxFPS","r.VSync"
local map="World /Game/Maps/L01_PrologueTVstation_ALL.L01_PrologueTVstation_ALL"
local statics,reads,now,paused=obj(),0,10,false
os.clock=function()return now end
cv[cap],cv[sync]=0,0
pawn.bIsLocalViewTarget,pawn.bInputEnabled=true,true
function world:GetFullName() return map end
function statics:IsGamePaused(w) assert(w==world);return paused end
function statics:GetGameInstance(w) assert(w==world);return instance end
function StaticFindObject(name)
    if name=="/Script/Engine.Default__KismetSystemLibrary" then return lib end
    if name=="/Script/Engine.Default__GameplayStatics" then return statics end
end
function lib:GetConsoleVariableIntValue(k)
    reads=reads+1;assert(k==sync);return cv[k]
end
function lib:GetConsoleVariableFloatValue(k)
    reads=reads+1;assert(k==cap)
    if self.blind then self.blind=false;error("readback unavailable") end
    return cv[k]
end
function lib:ExecuteConsoleCommand(w,cmd,controller)
    assert(w==world and controller==pc or w==instance and not controller)
    assert(cmd==cap.." 72" or cmd==cap.." 0")
    sent[#sent+1]=cmd
    if not self.ignored then cv[cap]=tonumber(cmd:match(" (%d+)$")) end
    if self.fail then self.fail=false;error("after write") end
    if self.hide then self.hide=false;self.blind=true end
end
local function confirm(cam)
    assert(run(cam,cam.last and sample(33,50,162,30) or sample(),nil,true,100))
end
local function start(cam)
    fc.startPacing(cam,true)
    confirm(cam);confirm(cam)
    assert(cam.cameraReady)
end
"""

class FamilyCamera(unittest.TestCase):
    def run_lua(self, scenario, pawn="CH_FPPCharacter_C"):
        lua = LuaRuntime(unpack_returned_tuples=True)
        lua.globals()["class"] = pawn
        for key, name in (("fc", "family_camera"), ("stream", "stream")):
            lua.globals()[key] = lua.execute((ROOT / (name + ".lua")).read_text(encoding="utf-8"))
        lua.execute(FIXTURE + scenario)

    def test_pacing_off_by_default_one_shot_after_confirmed_pose_only(self):
        self.run_lua(PACING+r"""
            fc.startPacing(t,1);fc.startPacing({},true)
            confirm(t);confirm(t)
            assert(t.cameraReady and reads==0 and #sent==0)
            assert(fc.destroy(t))
            local cam=assert(fc.create(sample()))
            fc.startPacing(cam,true)
            confirm(cam)
            assert(not cam.cameraReady and reads==0 and #sent==0)
            confirm(cam)
            assert(cam.cameraReady and cam.pacingLease and cv[cap]==72)
            assert(#sent==1 and sent[1]=="t.MaxFPS 72")
            local n=reads
            for i=1,72 do fc.startPacing(cam,true);confirm(cam) end
            assert(reads==n and #sent==1)
            assert(fc.destroy(cam) and not fc.pacingPending and cv[cap]==0)
            assert(#sent==2 and sent[2]=="t.MaxFPS 0")
        """)

    def test_pacing_never_borrows_a_menu_movie_or_dlc_cap(self):
        for cls in ("CH_FPPCharacter_DLC_C","CH_FPPCharacter_DLC_Murphy_C"):
            self.run_lua(PACING+r"""
                start(t)
                assert(reads==0 and #sent==0 and fc.destroy(t))
            """,cls)
        for condition in ('map="World /Game/Maps/MAP_StartingMap.MAP_StartingMap"',
                          'map="World /Game/Maps/DLC/DLC_L11_Final_ALL.DLC_L11_Final_ALL"',
                          'map="World /Game/Maps/L00_Menu.L00_Menu"',
                          'pawn.bInputEnabled=false','pawn.bIsLocalViewTarget=nil',
                          'pc.bIsPlayingMovie=true','pc.bPlayingFullscreenVideo=true',
                          'paused=true','paused=nil','statics.dead=true'):
            with self.subTest(condition=condition):
                self.run_lua(PACING+condition+r"""
                    start(t)
                    assert(reads==0 and #sent==0 and fc.destroy(t))
                """)

    def test_pacing_original_float_cap_and_vsync_are_authoritative(self):
        for value in ("0.01","-1","71.999","72","72.25","90","nil","0/0","math.huge"):
            with self.subTest(value=value):
                self.run_lua(PACING+f"cv[cap]={value}\n"+r"""
                    start(t)
                    assert(#sent==0 and not t.pacingLease and fc.destroy(t))
                """)
        for sync in ("1","nil"):
            self.run_lua(PACING+f"cv[sync]={sync}\n"+r"""
                start(t)
                assert(#sent==0 and fc.destroy(t))
            """)

    def test_pacing_disable_cancels_start_or_releases_before_cut(self):
        self.run_lua(PACING+r"""
            fc.startPacing(t,true);confirm(t)
            fc.startPacing(t,false);confirm(t)
            assert(reads==0 and #sent==0)
            fc.startPacing(t,true);confirm(t)
            assert(cv[cap]==72)
            fc.startPacing(t,false)
            assert(cv[cap]==0 and not t.pacingRequested and not t.pacingLease)
            for i=1,10 do confirm(t) end
            assert(#sent==2)
            fc.startPacing(t,true);confirm(t)
            assert(cv[cap]==72)
            pc.bCinematicMode=true
            assert(not fc.base(t,sample()))
            assert(fc.destroy(t) and cv[cap]==0 and #sent==4)
        """)

    def test_pacing_rollback_after_rejection_failed_readback_or_partial_write(self):
        for mode in ("ignored","hide","fail"):
            with self.subTest(mode=mode):
                self.run_lua(PACING+f"lib.{mode}=true\n"+r"""
                    start(t)
                    assert(not t.pacingLease and not fc.pacingPending and cv[cap]==0)
                    local n=reads
                    for i=1,10 do confirm(t) end
                    assert(reads==n and fc.destroy(t))
                """)

    def test_pacing_travel_and_external_float_override(self):
        self.run_lua(PACING+r"""
            start(t);world.dead=true;pc.dead=true
            assert(cv[cap]==72 and fc.destroy(t) and cv[cap]==0)
            assert(#sent==2 and not fc.pacingPending)
        """)
        self.run_lua(PACING+r"""
            start(t);cv[cap]=72.25
            assert(fc.destroy(t) and cv[cap]==72.25)
            assert(#sent==1 and not fc.pacingPending)
        """)

    def test_pacing_pending_only_resumes_on_confirmed_active_request(self):
        for mode in ("retry","external","off","destroy","menu"):
            with self.subTest(mode=mode):
                self.run_lua(PACING+f'local mode="{mode}"\n'+r"""
                    start(t)
                    lib.ignored=true
                    assert(fc.destroy(t) and fc.pacingPending and cv[cap]==72)
                    local old=fc.pacingPending
                    old.world,old.pc,old.instance=nil,nil,nil
                    local other=assert(fc.create(sample()))
                    start(other)
                    assert(not other.pacingLease and #sent==2)
                    local n=reads
                    for i=1,72 do fc.retryPacing() end
                    assert(reads==n and #sent==2)
                    if mode=="external" then cv[cap]=72.5 end
                    if mode=="off" then fc.startPacing(other,false) end
                    if mode=="destroy" then
                        old.instance=instance
                        assert(fc.destroy(other))
                    end
                    if mode=="menu" then paused=true end
                    now=11;lib.ignored=false
                    fc.retryPacing()
                    assert(not fc.pacingPending and cv[cap]==(mode=="external" and 72.5 or 0))
                    if mode~="destroy" then confirm(other) end
                    if mode=="retry" then assert(cv[cap]==72 and other.pacingLease)
                    else assert(not other.pacingLease) end
                    assert(fc.destroy(other) and cv[cap]==(mode=="external" and 72.5 or 0))
                """)

    def test_graphics_opt_in_once_per_setting_and_restore_after_travel(self):
        self.run_lua(GRAPHICS+r"""
            fc.startGraphics(t)
            fc.startGraphics(t,1,1)
            fc.startGraphics({},true,true)
            assert(reads==0 and #sent==0 and #messages==0)
            fc.startGraphics(t,true,true)
            assert(t.textureLease and t.taaLease and #sent==2 and #messages==2)
            assert(sent[1]==pool.." 2560" and sent[2]==taa.." 1")
            local checked=reads
            for i=1,72 do fc.startGraphics(t,true,true) end
            assert(reads==checked and #sent==2 and #messages==2)
            pc.dead=true;world.dead=true
            assert(fc.destroy(t) and not fc.graphicsPending)
            assert(cv[pool]==1500 and cv[taa]==0 and #sent==4 and #messages==4)
        ""","CH_FPPCharacter_DLC_Murphy_C")

    def test_graphics_pool_never_overrides_user_streaming_policy(self):
        for change in ("cv[pool]=nil","cv[pool]=-1","cv[pool]=0","cv[pool]=2560",
                       "cv[pool]=4096","cv[pool]=1024.5","cv[stream]=0","cv[cap]=0",
                       "cv[cap]=nil","cv[fixed]=1","cv[fixed]=nil"):
            with self.subTest(change=change):
                self.run_lua(GRAPHICS+change+r"""
                    local before=cv[pool]
                    fc.startGraphics(t,true,true)
                    assert(not t.textureLease and #sent==1 and cv[taa]==1)
                    assert(fc.destroy(t) and cv[pool]==before and cv[taa]==0 and #sent==2)
                """)

    def test_graphics_native_taa_only_and_independent_pool(self):
        for change in ('cv["r.NGX.DLSS.Enable"]=1;cv[percent]=66.7',
                       'cv["r.NGX.DLSS.Enable"]=1','cv["r.NGX.DLSS.Enable"]=nil',
                       'cv["r.AntiAliasingMethod"]=4','cv[fsr2]=1','cv[fsr3]=1',
                       'cv[fsr3]=nil','cv[percent]=98.99','cv[percent]=nil',
                       'cv[taa]=nil','cv[taa]=1','cv[taa]=2'):
            with self.subTest(change=change):
                self.run_lua(GRAPHICS+change+r"""
                    local before=cv[taa]
                    cv[pool]=2048
                    fc.startGraphics(t,true,true)
                    assert(not t.taaLease and #sent==1 and cv[pool]==2560)
                    assert(fc.destroy(t) and cv[taa]==before and cv[pool]==2048 and #sent==2)
                ""","CH_FPPCharacter_DLC_C")

    def test_graphics_manual_switch_and_scale_drop(self):
        self.run_lua(GRAPHICS+r"""
            cv[percent]=99
            fc.startGraphics(t,true,false)
            assert(cv[pool]==2560 and cv[taa]==0)
            fc.startGraphics(t,false,true)
            assert(cv[pool]==1500 and cv[taa]==1)
            frame(80)
            assert(cv[percent]==80 and cv[taa]==0)
            fc.startGraphics(t,false,true)
            assert(not t.taaLease and fc.destroy(t))
            assert(cv[percent]==99 and cv[taa]==0 and #sent==6)
        """)

    def test_graphics_rejected_or_partially_applied_setter(self):
        for slot in ("pool","taa"):
            for mode in ("skip","throw","blind"):
                with self.subTest(slot=slot,mode=mode):
                    self.run_lua(GRAPHICS+f"local failed={slot};lib.{mode}=failed\n"+r"""
                        fc.startGraphics(t,true,true)
                        assert(not fc.graphicsPending)
                        if failed==pool then
                            assert(cv[pool]==1500 and cv[taa]==1 and not t.textureLease and t.taaLease)
                        else
                            assert(cv[pool]==2560 and cv[taa]==0 and t.textureLease and not t.taaLease)
                        end
                        assert(fc.destroy(t) and cv[pool]==1500 and cv[taa]==0)
                    """)

    def test_graphics_no_resumption_after_deferred_camera_destroy(self):
        self.run_lua(GRAPHICS+r"""
            local now=10
            os.clock=function()return now end
            fc.startGraphics(t,true,true)
            lib.skip=taa
            assert(fc.destroy(t) and fc.graphicsPending and cv[taa]==1 and cv[pool]==1500)
            local other=assert(fc.create(sample()))
            fc.startGraphics(other,true,true)
            assert(other.textureLease and not other.taaLease)
            now=11;lib.skip=nil
            assert(fc.destroy(other))
            fc.retryGraphics()
            assert(not fc.graphicsPending and cv[taa]==0 and cv[pool]==1500)
        """)

    def test_graphics_external_change_is_not_reapplied_or_rolled_back(self):
        self.run_lua(GRAPHICS+r"""
            fc.startGraphics(t,true,true)
            cv[pool]=2200;cv[taa]=0
            fc.startGraphics(t,true,true)
            assert(fc.destroy(t) and not fc.graphicsPending and #sent==2)
            assert(cv[pool]==2200 and cv[taa]==0)
        """)

    def test_graphics_independent_rollback_during_reconnect(self):
        for external in ("true","false"):
            self.run_lua(GRAPHICS+f"local external={external}\n"+r"""
                local now=10
                os.clock=function()return now end
                fc.startGraphics(t,true,true)
                lib.skip=pool
                assert(fc.destroy(t) and fc.graphicsPending and cv[taa]==0)
                local pending=fc.graphicsPending.textureLease
                pending.instance,pending.world,pending.pc=nil,nil,nil
                local other=assert(fc.create(sample()))
                fc.startGraphics(other,true,true)
                assert(other.taaLease and not other.textureLease)
                local writes,logs=#sent,#messages
                for i=1,72 do fc.retryGraphics() end
                assert(#sent==writes and #messages==logs)
                if external then cv[pool]=2222 end
                lib.skip=nil;now=11
                fc.retryGraphics()
                assert(not fc.graphicsPending and cv[taa]==1)
                if external then assert(cv[pool]==2222 and not other.textureLease)
                else assert(cv[pool]==2560 and other.textureLease.before==1500) end
                assert(fc.destroy(other) and cv[taa]==0 and cv[pool]==(external and 2222 or 1500))
            """)

    def test_latency_lease_once_per_camera_and_restore_after_travel(self):
        self.run_lua(LATENCY+r"""
            for i=1,72 do fc.startLatency(t,2) end
            assert(#sent==1 and cv[key]==1 and cv[lag]==1)
            pc.dead=true
            assert(fc.destroy(t))
            assert(#sent==2 and cv[key]==0 and not fc.latencyPending)
        """, "CH_FPPCharacter_DLC_Murphy_C")

    def test_arena_one_shot_with_verified_or_preexisting_reflex(self):
        for before in (0, 1):
            self.run_lua(ARENA+f"cv[key]={before}"+r"""
                local before=cv[key]
                fc.startLatency(t,2)
                assert(cv[refl]==1 and cv[key]==1 and t.arenaLease)
                assert(#sent==2-before and sent[#sent]==refl.." 1")
                local read=lib.GetConsoleVariableIntValue
                local n=0
                function lib:GetConsoleVariableIntValue(k) n=n+1;return cv[k] end
                for i=1,72 do fc.startLatency(t,2);frame(100) end
                assert(n==0)
                lib.GetConsoleVariableIntValue=read
                world.dead=true;pc.dead=true
                assert(fc.destroy(t) and not fc.latencyPending)
                assert(cv[refl]==0 and cv[key]==before and #sent==4-before*2)
            ""","CH_FPPCharacter_DLC_C")

    def test_arena_excludes_unverified_paths(self):
        for change in ('arena=arena.."2"', 'cv["r.RayTracing"]=1',
                       'cv["r.Lumen.HardwareRayTracing"]=1','cv["r.RDG.AsyncCompute"]=0',
                       'cv["r.Lumen.AsyncCompute"]=0','cv["r.Lumen.Reflections.Allow"]=0',
                       'cv["r.RayTracing"]=nil','cv[refl]=nil','cv[refl]=1',
                       'cv[key]=nil','lib.skip=key','cv["t.Streamline.Reflex.Auto"]=0',
                       'cv["t.Streamline.Reflex.Mode"]=2','mode=1','mode=0'):
            with self.subTest(change=change):
                self.run_lua(ARENA+"local mode=2\n"+change+r"""
                    local before=cv[refl]
                    fc.startLatency(t,mode)
                    assert(not t.arenaLease and fc.destroy(t))
                    assert(cv[refl]==before)
                    for _,cmd in ipairs(sent) do assert(not cmd:find(refl,1,true)) end
                ""","CH_FPPCharacter_DLC_C")
        for cls in ("CH_FPPCharacter_C","CH_FPPCharacter_DLC_Murphy_C"):
            self.run_lua(ARENA+r"""
                fc.startLatency(t,2)
                assert(not t.arenaLease and cv[refl]==0 and fc.destroy(t))
            """,cls)

    def test_arena_external_change_and_partial_failure_are_independent(self):
        for change in ("lib.throw=refl","lib.skip=refl"):
            self.run_lua(ARENA+change+r"""
                fc.startLatency(t,2)
                assert(cv[key]==1 and cv[refl]==0 and not t.arenaLease)
                assert(fc.destroy(t) and cv[key]==0 and not fc.latencyPending)
            ""","CH_FPPCharacter_DLC_C")
        self.run_lua(ARENA+r"""
            fc.startLatency(t,2);cv[refl]=2
            assert(fc.destroy(t) and #sent==3 and cv[refl]==2 and cv[key]==0)
        ""","CH_FPPCharacter_DLC_C")

    def test_arena_rollback_retries_after_travel_without_reapplying_on_different_map(self):
        self.run_lua(ARENA+r"""
            local now=10
            os.clock=function() return now end
            fc.startLatency(t,2)
            lib.skip=refl
            assert(fc.destroy(t) and fc.latencyPending and cv[refl]==1 and cv[key]==0)
            local pending=fc.latencyPending
            pending.pc,pending.world,pending.instance=nil,nil,nil
            arena="World /Game/Maps/DLC/DLC_L10_ALL.DLC_L10_ALL"
            lib.skip=nil
            local other=assert(fc.create(sample()))
            fc.startLatency(other,2)
            fc.retryLatency();assert(other.latencyDeferred and cv[refl]==1)
            now=11;fc.retryLatency()
            assert(not fc.latencyPending and cv[refl]==0 and cv[key]==1)
            assert(fc.destroy(other) and cv[key]==0)
        ""","CH_FPPCharacter_DLC_C")

    def test_arena_deferred_camera_cannot_resume_on_destroy(self):
        self.run_lua(ARENA+r"""
            local now=10
            os.clock=function() return now end
            fc.startLatency(t,2);lib.ignored=true
            assert(fc.destroy(t) and fc.latencyPending)
            local other=assert(fc.create(sample()))
            fc.startLatency(other,2)
            assert(other.latencyDeferred)
            now=11;lib.ignored=false
            assert(fc.destroy(other))
            fc.retryLatency()
            assert(not fc.latencyPending and cv[refl]==0 and cv[key]==0)
        ""","CH_FPPCharacter_DLC_C")

    def test_latency_respects_existing_or_unknown_settings(self):
        for scenario in ('cv[key]=1', 'cv["t.Streamline.Reflex.Auto"]=0',
                         'cv["t.Streamline.Reflex.Mode"]=2', 'cv["t.Streamline.Reflex.Mode"]=nil'):
            self.run_lua(LATENCY+scenario+r"""
                fc.startLatency(t,0)
                fc.startLatency(t,4)
                fc.startLatency(t,2)
                assert(fc.destroy(t) and #sent==0)
            """)

    def test_hybrid_once_and_restore_triple_after_travel(self):
        self.run_lua(ARENA+r"""
            for i=1,72 do fc.startLatency(t,3) end
            assert(#sent==3 and cv[lag]==0 and cv[key]==1 and cv[refl]==1)
            pc.dead=true
            assert(fc.destroy(t) and not fc.latencyPending)
            assert(#sent==6 and cv[lag]==1 and cv[key]==0 and cv[refl]==0)
        ""","CH_FPPCharacter_DLC_C")

    def test_hybrid_rolls_back_both_on_partial_failure(self):
        for scenario in ('lib.skip=lag','lib.throw=lag','cv[lag]=nil','cv["t.Streamline.Reflex.Auto"]=0'):
            self.run_lua(ARENA+scenario+r"""
                local original=cv[lag]
                fc.startLatency(t,3)
                assert(cv[lag]==original and cv[key]==0 and cv[refl]==0)
                assert(fc.destroy(t) and not fc.latencyPending)
            ""","CH_FPPCharacter_DLC_C")

    def test_hybrid_restore_pending_respects_external(self):
        self.run_lua(ARENA+r"""
            local now=10
            os.clock=function() return now end
            cv[key]=1
            fc.startLatency(t,3)
            assert(#sent==2 and cv[lag]==0 and cv[refl]==1)
            lib.skip=lag
            cv[refl]=2
            assert(fc.destroy(t) and fc.latencyPending)
            lib.skip=nil
            now=11;fc.retryLatency()
            assert(not fc.latencyPending and cv[key]==1 and cv[refl]==2 and cv[lag]==1)
        ""","CH_FPPCharacter_DLC_C")

    def test_latency_external_change_and_failed_setter(self):
        self.run_lua(LATENCY+r"""
            fc.startLatency(t,1)
            assert(#sent==1 and cv[lag]==0 and cv[key]==0)
            cv[lag]=1
            assert(fc.destroy(t) and #sent==1 and not fc.latencyPending)
        """)
        self.run_lua(LATENCY+r"""
            lib.fails=true
            fc.startLatency(t,2)
            assert(cv[key]==0 and #sent==2 and not fc.latencyPending)
            assert(fc.destroy(t))
        """)

    def test_latency_resumes_after_deferred_rollback(self):
        self.run_lua(LATENCY+r"""
            fc.startLatency(t,2)
            lib.ignored=true
            assert(fc.destroy(t) and fc.latencyPending)
            local tx=fc.latencyPending
            tx.pc,tx.world,tx.instance,tx.nextAt=nil,nil,nil,nil
            lib.ignored=false
            local nextCam=assert(fc.create(sample()))
            fc.startLatency(nextCam,1)
            assert(nextCam.latencyDeferred==1 and not nextCam.latencyLease)
            fc.retryLatency()
            assert(not fc.latencyPending and nextCam.latencyLease)
            assert(cv[key]==0 and cv[lag]==0)
            assert(fc.destroy(nextCam) and cv[lag]==1)
        """)

    def test_capsule_is_sampled_once_before_struct_reuse(self):
        for cls in ("CH_FPPCharacter_C", "CH_FPPCharacter_DLC_Murphy_C"):
            self.run_lua(r"""
                local reads=0
                local scratch=vec(0,0,0)
                function pawn:K2_GetActorLocation()
                    reads=reads+1
                    scratch.X,scratch.Y,scratch.Z=x,y,z
                    return scratch
                end
                function pawn:K2_GetActorRotation()
                    scratch.X,scratch.Y,scratch.Z=900,900,900
                    return rot(actorYaw)
                end
                local t=assert(fc.create(sample(),1400,1400))
                for i=1,3 do
                    local s=sample(x+2,y,z+80)
                    assert(run(t,s))
                    assert(s.capsuleX==x and s.capsuleY==y and s.capsuleZ==z)
                    assert(not t.shot and reads==i+1)
                    x,y,z=x+.2,y+.3,z+.1
                end
                assert(fc.destroy(t))
            """, cls)

    def test_scale_lease_live_switch_and_external_change(self):
        self.run_lua(SCALE+r"""
            frame(100);frame(nil);frame(79);assert(#sent==0)
            frame(80);frame(80);assert(#sent==1 and cv[percent]==80)
            frame(100);assert(#sent==2 and cv[percent]==93.5)
            cv[percent]=100;frame(80);assert(#sent==3 and cv[percent]==80)
            cv[percent]=88;frame(80);assert(fc.destroy(t))
            assert(#sent==3 and cv[percent]==88 and not fc.scalePending)
        """)

    def test_scale_skip_unavailable_or_incompatible_pipeline(self):
        self.run_lua(SCALE+r"""
            for _,pair in ipairs({{percent,80},{percent,101},{percent,60},{"r.NGX.DLSS.Enable",1},
                    {"r.AntiAliasingMethod",4},{"r.TemporalAA.Upsampling",0}}) do
                local k,v=pair[1],pair[2]
                local old=cv[k];cv[k]=v;frame(80);frame(100);cv[k]=old
            end
            StaticFindObject=nil;frame(80);assert(fc.destroy(t))
            assert(#sent==0 and not fc.scalePending)
        """)

    def test_scale_restore_on_travel_and_partial_write(self):
        self.run_lua(SCALE+r"""
            lib.fails=true;frame(80);assert(#sent==2 and cv[percent]==93.5)
            frame(100);lib.ignored=true;frame(80)
            assert(#sent==3 and cv[percent]==93.5 and not t.scaleLease)
            frame(100);lib.ignored=false;frame(80);assert(cv[percent]==80)
            world.dead=true;pc.dead=true;c.dead=true
            assert(fc.destroy(t))
            assert(#sent==5 and cv[percent]==93.5 and not fc.scalePending)
        """)

    def test_motion_without_feedback(self):
        for pawn in ("CH_FPPCharacter_C", "CH_FPPCharacter_DLC_C", "CH_FPPCharacter_DLC_Murphy_C"):
            with self.subTest(pawn=pawn):
                self.run_lua(r"""
                    local s=sample()
                    local t=assert(fc.create(s,2112,2304))
                    assert(t.width==2112 and t.height==2304 and t.family and not t.cameraReady)
                    assert(not fc.create(s))
                    local ok,err,ready=run(t,s)
                    assert(ok and not ready and not t.cameraReady,err)
                    close(c.cur.Translation.X,33);close(c.cur.Translation.Y,50)
                    close(c.cur.Translation.Z,162);close(c.cur.Rotation.Z,math.sin(math.rad(15)))
                    for n=1,130 do
                        x=x+1
                        local p=sample(x+12,y,z+82,30)
                        ok,err,ready=run(t,p)
                        assert(ok and ready and t.cameraReady,err)
                        close(p.x,x+2);close(p.y,y);close(p.z,z+80);close(p.yaw,0)
                        close(t.cameraGap,0);close(c.cur.Translation.X,x+13)
                    end
                    assert(run(t,sample(x+13,y,z+82,30),90))
                    close(c.cur.Translation.Y,y+11);close(c.cur.Rotation.Z,math.sin(math.rad(60)))
                    actorYaw=90
                    local p=sample(x+2,y+11,z+82,-240)
                    assert(run(t,p));assert(t.cameraReady);close(p.yaw,90);close(p.x,x);close(p.y,y+2)
                    assert(fc.destroy(t));assert(fc.destroy(t))
                    assert(c.restores==1 and not c.bAbsoluteLocation and not c.bAbsoluteRotation)
                    assert(c.bUsePawnControlRotation and c.relative.Translation.X==2)
                    close(controllerYaw,90);assert(target==pawn)
                    -- A reconnect can see an obsolete player camera cache.
                    p=sample(x,y+13,z+82,120)
                    t=assert(fc.create(p));assert(run(t,p))
                    close(p.y,y+2);close(p.yaw,90);close(c.cur.Translation.Y,y+13)
                    assert(fc.destroy(t))
                """, pawn)

    def test_foreign_controller_cinematic_and_reentry(self):
        self.run_lua(r"""
            local s=sample()
            pc.localUser=false;assert(not fc.create(s));pc.localUser=true
            pawn.Controller=obj();assert(not fc.create(s));pawn.Controller=pc
            pc.Pawn=obj();assert(not fc.create(s));pc.Pawn=pawn
            pc.PlayerCameraManager=obj();assert(not fc.create(s));pc.PlayerCameraManager=manager
            c.owner=obj();assert(not fc.create(s));c.owner=pawn
            target=obj();assert(not fc.create(s));target=pawn
            pc.bCinematicMode=true;assert(not fc.create(s));pc.bCinematicMode=false
            assert(c.writes==0)
            local t=assert(fc.create(s));assert(run(t,s));target=obj()
            assert(not fc.base(t,sample()));assert(fc.destroy(t))
            assert(c.restores==1 and c.bUsePawnControlRotation and target~=pawn)
            target=pawn
            t=assert(fc.create(sample()));assert(run(t,sample()))
            local p=sample(33,50,162,30)
            assert(fc.base(t,p));pc.Pawn=obj()
            assert(not fc.render(t,p,p,p,p));assert(c.writes==2)
            assert(fc.destroy(t));assert(c.restores==2)
        """)

    def test_reflection_and_trivial_flag(self):
        self.run_lua(r"""
            c.bIsBeingDestroyed=true
            local t,why=fc.create(sample())
            assert(not t and why=="family_camera_destroying")
            c.bIsBeingDestroyed={} -- truthy TrivialObject in some UE4SS builds
            local rollback=c.K2_SetRelativeTransform
            c.K2_SetRelativeTransform=nil
            t,why=fc.create(sample())
            assert(not t and why=="family_method K2_SetRelativeTransform")
            c.K2_SetRelativeTransform=rollback
            t=assert(fc.create(sample()));assert(run(t,sample()))
            assert(fc.destroy(t));assert(c.restores==1)
        ""","CH_FPPCharacter_DLC_Murphy_C")

    def test_clarity_overrides_borrow_only_the_local_view(self):
        for pawn in ("CH_FPPCharacter_C", "CH_FPPCharacter_DLC_C", "CH_FPPCharacter_DLC_Murphy_C"):
            self.run_lua(r"""
                local p={MotionBlurAmount=.4, bOverride_MotionBlurAmount=false,
                         SceneFringeIntensity=3,bOverride_SceneFringeIntensity=true,
                         FilmGrainIntensity=.1,bOverride_FilmGrainIntensity=false,
                         BloomIntensity=.7}
                c.PostProcessSettings=p
                c.PostProcessBlendWeight=.5
                local t=assert(fc.create(sample()));assert(run(t,sample()))
                assert(p.MotionBlurAmount==.4 and not p.bOverride_FilmGrainIntensity)
                assert(fc.destroy(t))
                c.PostProcessBlendWeight=1
                t=assert(fc.create(sample()));assert(run(t,sample()))
                assert(p.MotionBlurAmount==0 and p.bOverride_MotionBlurAmount)
                assert(p.SceneFringeIntensity==0 and p.bOverride_SceneFringeIntensity)
                assert(p.FilmGrainIntensity==0 and p.bOverride_FilmGrainIntensity)
                p.SceneFringeIntensity=2
                assert(run(t,sample(33,50,162,30)))
                assert(fc.destroy(t))
                assert(p.MotionBlurAmount==.4 and not p.bOverride_MotionBlurAmount)
                assert(p.FilmGrainIntensity==.1 and not p.bOverride_FilmGrainIntensity)
                assert(p.SceneFringeIntensity==2 and p.bOverride_SceneFringeIntensity)
                assert(p.BloomIntensity==.7 and c.PostProcessBlendWeight==1)
            """,pawn)

    def test_original_effects_and_live_toggle(self):
        self.run_lua(r"""
            local messages={}
            print=function(line)
                local mode=line:match("FAMILY clarity=(%w+)")
                if mode then messages[#messages+1]=mode end
            end
            local p={MotionBlurAmount=.4,bOverride_MotionBlurAmount=false,
                     SceneFringeIntensity=3,bOverride_SceneFringeIntensity=true,
                     FilmGrainIntensity=.1,bOverride_FilmGrainIntensity=false}
            local writes=0
            c.PostProcessBlendWeight=1
            c.PostProcessSettings=setmetatable({},{__index=p,__newindex=function(_,k,v)
                writes=writes+1
                p[k]=v
            end})
            local t=assert(fc.create(sample()))
            assert(run(t,sample(),nil,true))
            local function toggle(flag)
                assert(run(t,sample(33,50,162,30),nil,flag))
                assert(t.cameraReady and c.restores==0)
            end
            toggle(true)
            assert(writes==0 and messages[1]=="original")
            toggle(false)
            assert(writes>0 and p.FilmGrainIntensity==0 and p.MotionBlurAmount==0)
            toggle(true)
            assert(p.FilmGrainIntensity==.1 and p.MotionBlurAmount==.4 and p.SceneFringeIntensity==3)
            p.MotionBlurAmount=.8
            toggle(true)
            toggle(false)
            assert(table.concat(messages,",")=="original,on,original,on")
            assert(fc.destroy(t))
            assert(p.MotionBlurAmount==.8 and not p.bOverride_MotionBlurAmount)
        """)

    def test_clarity_missing_field_or_partial_setter(self):
        self.run_lua(r"""
            local p={MotionBlurAmount=.4,bOverride_MotionBlurAmount=false,
                     SceneFringeIntensity=3,bOverride_SceneFringeIntensity=false,
                     FilmGrainIntensity=.1}
            local writes=0
            c.PostProcessBlendWeight=1
            c.PostProcessSettings=setmetatable({},{__index=p,__newindex=function(_,k,v)
                writes=writes+1
                p[k]=v
                if k=="bOverride_SceneFringeIntensity" and v then error("partial") end
            end})
            local t=assert(fc.create(sample()));assert(run(t,sample()))
            assert(fc.destroy(t));assert(writes==0)
            p.bOverride_FilmGrainIntensity=false
            t=assert(fc.create(sample()));assert(run(t,sample()))
            assert(writes>0 and p.MotionBlurAmount==.4 and not p.bOverride_MotionBlurAmount)
            assert(p.SceneFringeIntensity==3 and not p.bOverride_SceneFringeIntensity)
            assert(fc.destroy(t))
        """)

    def test_invalid_frame_and_manager_divergence(self):
        self.run_lua(r"""
            local s=sample()
            local t=assert(fc.create(s))
            assert(not fc.render(t,s,s,s,s));assert(fc.base(t,s))
            local eye=sample();eye.x=0/0
            assert(not fc.render(t,s,s,s,eye));assert(c.writes==0)
            assert(run(t,sample()))
            for i=1,5 do
                assert(run(t,sample()));assert(not t.cameraReady and t.cameraMisses==i)
                close(t.cameraAngle,30)
            end
            local ok,why=fc.base(t,sample())
            assert(not ok and why=="family_camera_diverged")
            assert(fc.destroy(t));assert(c.bUsePawnControlRotation)
        """)

    def test_hit_shake_keeps_verified_component_and_does_not_move_origin(self):
        self.run_lua(r"""
            local t=assert(fc.create(sample()));assert(run(t,sample()))
            assert(run(t,sample(33,50,162,32)));assert(not t.cameraReady)
            assert(run(t,sample(33,50,162,30)));assert(t.cameraReady)
            for i=1,16 do
                assert(run(t,sample(33.7,50,162,28+4*(i%2))))
                assert(t.cameraReady and t.cameraMisses==0 and t.shakeTicks==i)
                close(t.last.yaw,30);close(t.last.x,33)
            end
            assert(run(t,sample(33,50,162,30)));assert(t.cameraReady and t.shakeTicks==0)
            assert(fc.destroy(t))
        """)

    def test_arena_capsule_and_verified_component_follow_both_measured_launches(self):
        # ubSharp01_sharpselect frames 2988 and 1674. Offsets are relative to
        # the previous requested pose. Log positions are rounded to 0.01 cm.
        for mx,my,dx,dy,dz,cx,cy,cz,dp,dyaw,dr,raw,local in (
            (7.61,12.90,7.366,13.683,27.627,6.25,12.89,28.58,
             3.906,.825,2.628,31.697,.969),
            (9.52,9.69,10.309,8.814,26.948,9.45,9.73,28.06,
             -2.636,2.108,2.816,30.168,1.681),
        ):
            with self.subTest(raw=raw):
                self.run_lua(CAPSULE_IMPACT+r"""
                    confirm();confirm()
                    local reads,read=0,c.K2_GetComponentToWorld
                    function c:K2_GetComponentToWorld() reads=reads+1;return read(self) end
                """+f"""
                    lift({mx},{my},28.15)
                    c.cur.Translation=vec(33+({cx}),50+({cy}),162+({cz}))
                    local p=sample(33+({dx}),50+({dy}),162+({dz}),30+({dyaw}),{dp},{dr})
                    assert(run(t,p) and t.cameraReady and t.cameraMisses==0)
                    assert(math.abs(t.cameraRawGap-{raw})<.02 and math.abs(t.cameraGap-{local})<.02)
                """+r"""
                    assert(t.liftTicks==1 and reads==1 and t.shakeTicks==1)
                    close(t.last.yaw,30);close(t.last.roll,0)
                    close(t.last.x,x+13);close(t.last.y,y);close(t.last.z,z+82)
                    assert(run(t,lift(0,0,0)) and t.cameraReady and not t.liftTicks)
                    assert(fc.destroy(t))
                ""","CH_FPPCharacter_DLC_C")

    def test_capsule_impact_cannot_acquire_tracking_or_follow_teleport(self):
        self.run_lua(CAPSULE_IMPACT+r"""
            assert(run(t,lift(0,0,28)) and not t.cameraReady)
            assert(fc.destroy(t))
        """)
        for change in ("p.x=p.x+2.01", "p.roll=22", "p.yaw=36", "now=now+.1",
                       "c.cur.Rotation={W=1,X=0,Y=0,Z=0}",
                       "c.cur.Translation.X=p.x+3.6",
                       "c.cur.Translation.X=p.x+3.6;p.x=p.x+1"):
            with self.subTest(change=change):
                self.run_lua(CAPSULE_IMPACT+r"""
                    confirm()
                    local p=lift(0,0,28)
                """+change+r"""
                    assert(run(t,p) and not t.cameraReady and t.cameraMisses==1)
                    assert(fc.destroy(t))
                """)
        for delta in ("0,0,36.1", "25,0,18", "32,0,0", "24,0,28"):
            with self.subTest(delta=delta):
                self.run_lua(CAPSULE_IMPACT+f"""
                    confirm()
                    assert(run(t,lift({delta})) and not t.cameraReady)
                    assert(fc.destroy(t))
                """)
        self.run_lua(CAPSULE_IMPACT+r"""
            confirm()
            local ok,why=fc.base(t,lift(0,0,351))
            assert(not ok and why=="family_camera_diverged" and not t.cameraReady)
            assert(fc.destroy(t))
        """)

    def test_capsule_compensation_stops_after_two_consecutive_ticks(self):
        self.run_lua(CAPSULE_IMPACT+r"""
            confirm()
            for i=1,2 do
                assert(run(t,lift(0,0,i==1 and 28 or -28)) and t.cameraReady and t.liftTicks==i)
            end
            for i=1,5 do
                assert(run(t,lift(0,0,28)) and not t.cameraReady and t.cameraMisses==i)
            end
            local ok,why=fc.base(t,lift(0,0,28))
            assert(not ok and why=="family_camera_diverged" and t.cameraMisses==6)
            assert(fc.destroy(t))
        """)

    def test_slow_arena_impact_preserves_verified_component_without_fresh_damage(self):
        self.run_lua(SLOW_IMPACT+r"""
            confirm();confirm() -- initial two diagnostic samples
            local reads,read=0,c.K2_GetComponentToWorld
            function c:K2_GetComponentToWorld() reads=reads+1;return read(self) end
            for i=1,72 do now=now+.016;confirm() end
            assert(reads==0)
            for i=1,5 do
                now=now+.080
                local p=impact()
                p.yaw=p.yaw+.01*(i-1)
                assert(run(t,p) and t.cameraReady and t.cameraMisses==0)
                assert(t.cameraGap>3.5 and t.cameraGap<3.6 and not t.hitFrame)
                close(t.last.x,33);close(t.last.yaw,30);close(t.last.roll,0)
            end
            assert(reads==5 and t.shakeTicks==5)
            now=now+.080
            assert(run(t,sample(29.913,50,162,30)) and t.cameraReady and t.shakeTicks==0)
            assert(fc.destroy(t))
        ""","CH_FPPCharacter_DLC_C")

    def test_slow_arena_impact_rejects_unconfirmed_stale_or_untracked_poses(self):
        self.run_lua(SLOW_IMPACT+r"""
            now=now+.080
            assert(run(t,impact()) and not t.cameraReady)
            assert(fc.destroy(t))
        """)
        for change in ("dt=.016", "dt=.13", "p.roll=0;p.yaw=32", "p.pitch=0;p.yaw=30",
                       "c.cur.Rotation={W=1,X=0,Y=0,Z=0}", "p.x=29.4", "x=x+1",
                       "c.cur.Translation=vec(30.1,47.7,162.6)",
                       "c.cur.Translation=vec(32.8,50,162)",
                       "c.cur.Translation=vec(30.55,47.63,162.37)",
                       "t.shakeTicks=32", "t.shakeTicks=5;t.shakeStart=now-.40"):
            with self.subTest(change=change):
                self.run_lua(SLOW_IMPACT+r"""
                    confirm()
                    t.hitFrame,t.hitTime=t.familyFrame,now
                    local dt,p=.080,impact()
                """+change+r"""
                    now=now+dt
                    assert(run(t,p) and not t.cameraReady and t.cameraMisses==1)
                    assert(fc.destroy(t))
                ""","CH_FPPCharacter_DLC_C")

    def test_slow_impact_stuck_manager_reports_sixth_miss_and_cannot_rearm(self):
        self.run_lua(SLOW_IMPACT+r"""
            confirm()
            local log={}
            function print(line) log[#log+1]=line end
            now=now+.080
            assert(run(t,impact()) and t.cameraReady)
            for i=1,5 do
                now=now+.080
                assert(run(t,impact()) and not t.cameraReady and t.cameraMisses==i)
            end
            now=now+.080
            local ok,why=fc.base(t,impact())
            assert(not ok and why=="family_camera_diverged" and t.cameraMisses==6)
            assert(log[#log]:find("misses=6 ",1,true))
            assert(fc.destroy(t))
        """)
        self.run_lua(SLOW_IMPACT+r"""
            confirm()
            for i=1,7 do
                now=now+.080
                local p=impact()
                if i%2==0 then
                    p.roll,p.yaw,p.pitch=-p.roll,29.64,-p.pitch
                    c.cur.Translation=vec(30.37,48.44,162.65)
                end
                assert(run(t,p))
                assert(t.cameraReady==(i<=6) and not t.waveSeen)
            end
            assert(fc.destroy(t))
        """)

    def test_shake_does_not_hide_stuck_manager_or_lost_component(self):
        self.run_lua(r"""
            local t=assert(fc.create(sample()));assert(run(t,sample()))
            assert(run(t,sample(33,50,162,30)))
            assert(run(t,sample(33,50,162,32)));assert(t.cameraReady)
            for i=1,5 do
                assert(run(t,sample(33,50,162,32)));assert(not t.cameraReady and t.cameraMisses==i)
            end
            local ok,reason=fc.base(t,sample(33,50,162,32))
            assert(not ok and reason=="family_camera_diverged");assert(fc.destroy(t))
            t=assert(fc.create(sample()));assert(run(t,sample()))
            assert(run(t,sample(33,50,162,30)))
            c.cur.Rotation={W=1,X=0,Y=0,Z=0}
            assert(run(t,sample(33,50,162,32)));assert(not t.cameraReady)
            assert(fc.destroy(t))
        """)

    def test_shake_bound_rejects_long_or_large_drift(self):
        self.run_lua(r"""
            local t=assert(fc.create(sample()));assert(run(t,sample()))
            assert(run(t,sample(33,50,162,30)))
            for i=1,17 do
                assert(run(t,sample(33,50,162,28+4*(i%2))))
                assert(t.cameraReady==(i<=16))
            end
            assert(run(t,sample(33,50,162,30)));assert(t.cameraReady)
            assert(run(t,sample(33,50,162,36)));assert(not t.cameraReady)
            assert(run(t,sample(33,50,162,30)));assert(t.cameraReady)
            assert(run(t,sample(38,50,162,32)));assert(not t.cameraReady)
            assert(fc.destroy(t))
        """)

    def test_recent_player_damage_allows_brief_stronger_shake_only(self):
        self.run_lua(r"""
            local now=10
            os.clock=function() return now end
            local t=assert(fc.create(sample()));assert(run(t,sample()))
            local p=sample(33,50,162,30);p.familyHit=true
            assert(run(t,p));assert(t.cameraReady)
            for i=1,12 do
                now=now+.015
                assert(run(t,sample(34,50,162,35.2+.1*i)));assert(t.cameraReady)
            end
            now=now+.25
            assert(run(t,sample(33,50,162,35.2)));assert(not t.cameraReady)
            p=sample(33,50,162,30);p.familyHit=true
            assert(run(t,p));assert(t.cameraReady)
            assert(run(t,sample(34,50,162,40)));assert(not t.cameraReady)
            assert(fc.destroy(t))
        """)

    def test_shake_can_precede_health_poll_but_foreign_translation_cannot(self):
        self.run_lua(r"""
            local now=10
            os.clock=function() return now end
            local t=assert(fc.create(sample()));assert(run(t,sample()))
            assert(run(t,sample(33,50,162,30)))
            for i=1,25 do
                now=now+.015
                local yaw=i<4 and (31.7+i*.5) or (35.2+i*.05)
                assert(run(t,sample(34.1,50.4,162,yaw)));assert(t.cameraReady)
            end
            now=now+.10
            assert(run(t,sample(34.1,50.4,162,36)));assert(not t.cameraReady)
            assert(run(t,sample(33,50,162,30)));assert(t.cameraReady)
            c.cur.Translation.X=80
            assert(run(t,sample(33,50,162,32)));assert(not t.cameraReady)
            assert(fc.destroy(t))
        """)

    def test_impact_roll_at_health_floor_and_stationary_camera(self):
        self.run_lua(r"""
            local t=assert(fc.create(sample()));assert(run(t,sample()))
            assert(run(t,sample(33,50,162,30)))
            for i=1,18 do
                local p=sample(33,50,162,30-2.459+.01*i)
                p.pitch=-.234;p.roll=5.856
                assert(run(t,p));assert(t.cameraReady)
                close(t.last.roll,0);close(t.last.yaw,30)
            end
            assert(run(t,sample(33,50,162,30)));assert(t.cameraReady)
            assert(run(t,sample(33,50,162,36)));assert(not t.cameraReady)
            assert(fc.destroy(t))
        """)

    def test_arena_repeated_impacts_at_health_floor_preserve_lock(self):
        self.run_lua(r"""
            local now=10
            os.clock=function() return now end
            local t=assert(fc.create(sample()));assert(run(t,sample()))
            assert(run(t,sample(33,50,162,30)))
            -- Three UB11 manager deltas, relative to their requested poses.
            -- Timing and interpolation are synthetic. No HP change at the floor.
            local function burst(i)
                local a=(i%3)
                if a==0 then return sample(34.003,50.472,160.918,31.835,-.330,-2.826) end
                if a==1 then return sample(32.347,50.476,163.106,31.455,-2.016,1.973) end
                return sample(34.088,50.373,161.358,30.747,-3.714,2.735)
            end
            for _,fps in ipairs({40,90}) do
                for i=1,3*fps do
                    now=now+1/fps
                    local p=burst(math.floor(i/(fps*.11)))
                    p.pitch=p.pitch+.01*(i%9)
                    assert(run(t,p))
                    assert(t.cameraReady and t.cameraMisses==0,"miss at frame "..i.." fps="..fps)
                    close(t.last.yaw,30);close(t.last.roll,0);close(t.last.x,33)
                end
                assert(run(t,sample(33,50,162,30)));assert(t.cameraReady and t.shakeTicks==0)
            end
            assert(fc.destroy(t))
        ""","CH_FPPCharacter_DLC_C")

    def test_repeated_impacts_do_not_hide_drift_timeout_or_wrong_component(self):
        self.run_lua(r"""
            local now=10
            os.clock=function() return now end
            local function impact(i)
                local k=i%2==0 and 1 or -1
                return sample(33+k,50,162,30+k,0,3*k)
            end
            for _,mode in ipairs({"yaw_bias","static_translation","static_roll","timeout","wrong","far","large"}) do
                local t=assert(fc.create(sample()));assert(run(t,sample()))
                assert(run(t,sample(33,50,162,30)))
                for i=1,20 do
                    now=now+.02
                    assert(run(t,impact(i)));assert(t.cameraReady)
                end
                local function bad(i)
                    local p=impact(i)
                    if mode=="yaw_bias" then p.yaw=35
                    elseif mode=="static_translation" then p.x=34
                    elseif mode=="static_roll" then p.roll=3
                    elseif mode=="wrong" then c.cur.Rotation={W=1,X=0,Y=0,Z=0}
                    elseif mode=="far" then p.x=39
                    elseif mode=="large" then p.pitch=10 end
                    return p
                end
                if mode=="timeout" then now=now+.46 end
                for i=1,31 do
                    now=now+.02
                    local ok,why=fc.base(t,bad(i))
                    if not ok then
                        assert(why=="family_camera_diverged" and t.cameraMisses==6)
                        break
                    end
                    if mode=="timeout" or mode=="wrong" or mode=="far" or mode=="large" then
                        assert(not t.cameraReady and t.cameraMisses==i)
                    end
                    assert(i<31,"stayed locked on "..mode)
                    assert(fc.render(t,t.shot,t.last,t.last,t.last))
                end
                assert(fc.destroy(t))
            end
        ""","CH_FPPCharacter_DLC_C")

    def test_follow_pawn_and_reject_unrelated_motion(self):
        self.run_lua(r"""
            local t=assert(fc.create(sample()));assert(run(t,sample()))
            for i=1,90 do
                x=x+3;y=y-2
                local p=sample(x+13,y,z+82,30)
                assert(run(t,p));assert(t.cameraReady and t.cameraRawGap>3.5)
                close(t.cameraGap,0);close(t.last.gain,1)
            end
            assert(fc.destroy(t))
            -- A foreign jump cannot hide behind an anchor change.
            local p=sample(x+2,y,z+80)
            t=assert(fc.create(p));assert(run(t,p));x=x+500
            assert(not fc.base(t,sample(x+13,y,z+82,30)));assert(not t.cameraReady)
            assert(fc.destroy(t))
        """)

    def test_bounded_camera_response_and_zero_drift(self):
        self.run_lua(r"""
            local t=assert(fc.create(sample()))
            local center={x=22,y=50,z=160,yaw=0,pitch=0,roll=0}
            local lean={x=26,y=52,z=158,yaw=0,pitch=0,roll=0}
            local p=sample()
            for i=1,50 do
                assert(fc.base(t,p))
                assert(fc.render(t,p,lean,lean,lean))
                local v=c.cur.Translation
                assert(t.last.gain>=1 and t.last.gain<=1.35)
                p=sample(22+.78*(v.X-22),50+.78*(v.Y-50),160+.78*(v.Z-160))
            end
            assert(t.cameraReady and t.cameraGap<.01 and t.last.gain>1.25)
            assert(fc.base(t,p));assert(fc.render(t,p,center,center,center))
            local v=c.cur.Translation
            close(v.X,22);close(v.Y,50);close(v.Z,160)
            assert(fc.destroy(t))
        """)

    def test_setter_failure_and_ownership(self):
        self.run_lua(r"""
            local t=assert(fc.create(sample()))
            c.die=true
            assert(not run(t,sample()))
            c.defer=true;assert(not fc.destroy(t));assert(c.bUsePawnControlRotation)
            c.defer=false;assert(fc.destroy(t));assert(not c.bAbsoluteLocation)
            c.die=false;c.ignored=true
            t=assert(fc.create(sample()));assert(not run(t,sample()))
            assert(fc.destroy(t));assert(c.restores==2)
            c.ignored=false
            t=assert(fc.create(sample()));assert(run(t,sample()))
            c.parent=obj()
            assert(fc.destroy(t));assert(c.restores==2)
            assert(c.bUsePawnControlRotation and not c.bAbsoluteLocation)
        """)


if __name__ == "__main__":
    unittest.main()
