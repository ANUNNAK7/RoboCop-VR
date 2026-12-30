"""Quest X latch, input ownership, time limits and occluded enemy selection."""
from pathlib import Path
import unittest

from lupa.lua54 import LuaRuntime

SOURCE = Path(__file__).parent / "RCVRStereo" / "Scripts" / "scanner.lua"

MOCK = """
function live(o) return not o.expired end
local function obj(t) t=t or {};t.IsValid=live;return t end
local function loc(a)return {X=a.x,Y=a.y,Z=31}end
local world=obj{GetAddress=function()return 10 end}
pc=obj{GetAddress=function()return 11 end}
otherWorld=obj{GetAddress=function()return 12 end}
otherPC=obj{GetAddress=function()return 13 end}
unknown={IsValid=function()return false end}
function enemy(x,y)
    local o=obj{x=x,y=y,K2_GetActorLocation=loc,bCanBeDamaged=true,
        HealthComponent=obj{Health=100},class="CH_Enemy_GangA_Pistol_C"}
    function o:GetClass()return self end
    function o:GetWorld()return self.world or world end
    function o:GetAddress()return self end
    function o:GetFName()return self end
    function o:ToString()return self.class end
    actors[#actors+1]=o
    return o
end
actors,opens,releases,traces,lists={},0,0,0,0
pawn=obj{DetectiveModeComponent=obj{bDetectiveModeActive=false},AimingComponent=obj{bAimActive=false}}
function pawn:OnDetectiveModeInputPressed()
    opens=opens+1
    self.DetectiveModeComponent.bDetectiveModeActive=true
end
function pawn:OnDetectiveModeInputReleased()
    releases=releases+1
    self.DetectiveModeComponent.bDetectiveModeActive=false
end
local sys,lib=obj(),obj()
function lib:GetPlayerController(a,index)
    assert(index==0)
    return a.controller or otherPC
end
function FindAllOf(name)
    lists=lists+1
    if exact then
        local found={}
        for _,a in ipairs(actors) do
            if a.class==name then found[#found+1]=a end
        end
        if #found>0 then return found end
        return nil
    end
    assert(name=="CH_Enemy_Base_C")
    return actors
end
function sys:LineTraceSingle(owner,a,b,q,complex,ignore,debug,out,skip)
    traces=traces+1
    assert(owner==pawn and a.X==0 and a.Y==0 and b.Z==47)
    assert(q==0 and complex and #ignore==1 and skip and ignore[1].x==b.X)
    return ignore[1].blocked==true
end
function StaticFindObject(name)
    if name:find("KismetSystemLibrary") then return sys end
    if name:find("GameplayStatics") then return lib end
    if name:find("CH_Enemy_") then
        if exact and (name:find("GangA_Pistol_C") or name:find("GangA_Rifle_C")) then return obj() end
        return unknown
    end
    error(name)
end
p={ns=0,token=1,armInput=true}
ctx={s={pawn=pawn,world=world,pc=pc},eyes={{x=0,y=0,z=45,yaw=0,pitch=0}},p=p}
function step(ms,x)
    p.ns=p.ns+ms*1000000
    p.x=x or false
    return m.step(ctx)
end
function tap()
    step(10,true)
    return step(95)
end
print=function(s)log=(log or "")..s end
"""


class ScannerTest(unittest.TestCase):
    def setUp(self):
        self.lua = LuaRuntime(unpack_returned_tuples=True)
        self.lua.execute(MOCK)
        self.lua.globals().m = self.lua.execute(SOURCE.read_bytes())

    def test_short_tap_and_camera_lifecycle(self):
        self.lua.execute("""
            step(0,true); step(300,true);step(100)
            p.a=true;step(5,true);p.a=false;step(10)
            p.preview=true;tap();p.preview=false
            assert(opens==0 and traces==0 and lists==0)
            assert(tap() and opens==1)
            for i=1,80 do step(10) end
            assert(log:find("readback detect=true") and lists==1 and releases==0)
            assert(not tap() and releases==1)
            tap();p.armInput=false;step(10);m.reset()
            assert(opens==2 and releases==2)
            p.armInput=true;tap();p.token=2;step(10)
            assert(opens==3 and releases==3)
            tap();pawn.expired=true;m.reset()
            assert(releases==3)
        """)

    def test_borrowed_input_and_absent_api(self):
        self.lua.execute("""
            pawn.DetectiveModeComponent.bDetectiveModeActive=true
            tap();tap()
            assert(opens==0 and releases==0 and pawn.DetectiveModeComponent.bDetectiveModeActive)
            pawn.DetectiveModeComponent.bDetectiveModeActive=false
            pawn.OnDetectiveModeInputReleased=nil
            assert(tap())
            m.reset()
            assert(opens==0 and releases==0)
        """)

    def test_cone_liveness_and_occlusion(self):
        self.lua.execute("""
            enemy(-500,0);enemy(10000,0);enemy(15,0);enemy(500,1100)
            enemy(300,0).HealthComponent.Health=0
            enemy(400,0).bHidden=true
            enemy(420,0).bArrested=true
            enemy(440,0).world={IsValid=live,GetAddress=function()return 22 end}
            enemy(460,0).bCanBeDamaged=false
            enemy(500,0).blocked=true
            local a,b=enemy(750,0),enemy(1000,300)
            a.HealthComponent.MaxHealth=200
            local s=assert(tap())
            assert(s.actor==a and s.count==2 and s.point.z==47 and traces==3)
            assert(s.vitals==50 and s.role=='ПИСТОЛЕТ' and s.index==1 and #s.visible==2)
            a.x=755
            step(16)
            assert(s.point.x==755 and traces==3)
            for i=1,10 do step(100) end
            assert(s.actor==b and s.locks==2 and lists==1 and s.vitals==nil and s.index==2)
            b.expired=true
            step(10);assert(not s.point)
            step(100);assert(s.actor==a)
            a.blocked=true
            step(100);assert(not s.point and s.count==0)
            step(1100);assert(lists==2)
        """)

    def test_selection_budget_and_idle(self):
        self.lua.execute("""
            for i=1,150 do enemy(200+i,0).blocked=true end
            local s=assert(tap())
            assert(#s.actors==64 and traces==7 and lists==1)
            for i=1,99 do step(10) end
            assert(traces==70 and lists==1)
            m.reset()
            for i=1,1000 do step(10) end
            assert(traces==70 and lists==1)
        """)

    def test_streamed_level_and_missing_flags(self):
        self.lua.execute("""
            local a=enemy(321,0)
            a.world,a.controller=otherWorld,pc
            a.bHidden,a.bActorIsBeingDestroyed,a.bArrested,a.CanBeArrested=unknown,unknown,unknown,unknown
            pawn.bActorIsBeingDestroyed=unknown
            pawn.DetectiveModeComponent.bDetectiveModeActive=unknown
            pawn.DetectiveModeComponent.bIsDetectiveModeActive=unknown
            local b=enemy(220,0)
            b.world,b.controller=otherWorld,otherPC
            enemy(300,0).HealthComponent.Health=0
            enemy(310,0).bHidden=true
            enemy(315,0).bArrested=true
            enemy(410,0).HealthComponent=unknown
            local s=assert(tap())
            assert(s.actor==a and traces==1 and #s.actors==1,log)
            for _,bit in ipairs({"raw=6","stream=1","kept=1","world=1","arrested=1","health=1",
                "dead=1","hidden=1","cone=1","detect=unknown"}) do assert(log:find(bit),log) end
            m.reset();assert(releases==1)
        """)

    def test_exact_lookup_staggered(self):
        self.lua.execute("""
            exact=true
            local a,b=enemy(500,0),enemy(630,0)
            b.class="CH_Enemy_GangA_Rifle_C"
            local s=assert(tap())
            assert(#s.actors==0 and lists==1)
            step(100)
            assert(s.count==1 and lists==2 and s.actor==a,log)
            step(100)
            assert(s.count==2 and lists==3,log)
            for i=1,14 do step(100) end
            assert(lists==3 and #s.actors==2)
            assert(log:find("fallback exact classes") and log:find("GangA_Rifle_C raw=1"),log)
        """)


    def test_selected_objective_uses_current_hud_and_ignores_map_enemies(self):
        self.lua.execute("""
            local reads=0
            local function widget(k)
                local o={IsValid=live}
                function o:GetClass()return self end
                function o:GetFName()return self end
                function o:ToString()return k end
                function o:IsVisible()return not self.hidden end
                return o
            end
            local function panel(...)
                local box=widget("CanvasPanel")
                local children={...}
                function box:GetChildrenCount()return #children end
                function box:GetChildAt(i)return children[i+1] end
                return box
            end
            local function marker(cls,tracked,x)
                local actor=widget(cls)
                actor.bIsTracked=tracked
                function actor:GetWorld()return self.world or ctx.s.world end
                function actor:K2_GetActorLocation()return {X=x,Y=5,Z=15} end
                local o=widget("WB_Marker_C")
                o.TargetActor=actor
                return o
            end
            local hud=widget("WB_HUD_C")
            function hud:GetOwningPlayer()reads=reads+1;return self.owner or pc end
            local main,side=widget("WB_SingleObjectiveInfo_C"),widget("WB_SingleObjectiveInfo_C")
            main.bTracked=false;main.Text="Ложная цель"
            side.bTracked=true;side.ObjectiveName="Court"
            side.WB_LetteredText=widget("WB_LetteredText_C")
            side.WB_LetteredText.TextBlock=widget("TextBlock")
            function side.WB_LetteredText.TextBlock:GetText()return "<Green>Здание суда</>" end
            local stage=widget("WB_SingleObjectiveInfoStage_C")
            stage.Text={ToString=function()return "Поднимитесь на верхний этаж здания" end}
            side.VerticalBox_Stages=panel(stage)
            hud.CurrentObjectiveInfo=widget("WB_CurrentObjectiveInfo_C")
            hud.CurrentObjectiveInfo.MainObjectiveWidget=main
            hud.CurrentObjectiveInfo.SecondaryObjectivesBox=panel(side)
            local wrong=marker("B_3dObjectiveTargetActor_C",false,30)
            local tracked=marker("B_3dObjectiveTargetActor_C",true,2000)
            local bomb=marker("B_3dObjectiveTargetActor_C",true,10)
            bomb.bIsExplosionIndicator=true
            local stale=marker("B_3dObjectiveTargetActor_C",true,25)
            stale.TargetActor.world=otherWorld
            hud.CanvasPanel_ObjectiveMarkers=panel(wrong,bomb,tracked,stale)
            hud.CustomMarker=marker("B_3DCustomMarkerActor_C",false,500)
            pawn.FPPHudWidget=widget("WB_HUDFPP_C")
            pawn.FPPHudWidget["WB HUD"]=hud
            local s=assert(tap())
            assert(s.goal and s.goal.lines[1]=="Здание суда",log)
            assert(table.concat(s.goal.lines," "):find("верхний этаж здания"))
            assert(s.goal.point.x==2000 and s.goal.customPoint.x==500 and reads==1,log)
            for i=1,20 do step(10) end
            assert(reads==1 and lists==1,log)
            tracked.TargetActor.bIsTracked=false
            tracked.TargetActor.Objective="Court"
            hud.CustomMarker.expired=true
            step(40)
            assert(s.goal.point.x==2000 and not s.goal.customPoint and reads==2)
            tracked.TargetActor.expired=true
            step(240)
            assert(not s.goal.point and s.goal.lines[1]=="Здание суда")
            local searches=0
            local real=FindAllOf
            local actor=tracked.TargetActor
            function tracked:GetAddress()return 55 end
            function wrong:GetAddress()return 56 end
            tracked.TargetActor=nil;actor.expired=false;actor.MarkerWidget=tracked
            function FindAllOf(k)
                if k~="B_3dObjectiveTargetActor_C" then return real(k) end
                searches=searches+1
                return {actor}
            end
            for i=1,5 do step(240);assert(s.goal.point.x==2000) end
            actor.MarkerWidget=wrong;hud.CanvasPanel_ObjectiveMarkers=panel(tracked)
            step(240)
            assert(not s.goal.point and searches==1)
            actor.MarkerWidget=tracked
            tracked.TargetActor=marker("B_ObjectiveTarget_C",false,15800).TargetActor
            step(240)
            assert(s.goal.point.x==15800 and searches==1)
            tracked.TargetActor.bActorIsBeingDestroyed=true
            step(240)
            assert(not s.goal.point)
            tracked.TargetActor.bActorIsBeingDestroyed=false
            actor.MarkerWidget=wrong
            step(240)
            assert(not s.goal.point)
            hud.owner=otherPC;step(240)
            assert(not s.goal)
            m.reset()
            local count,prior=reads,lists
            for i=1,100 do step(15) end
            assert(reads==count and lists==prior and searches==1)
        """)

if __name__ == "__main__":
    unittest.main()
