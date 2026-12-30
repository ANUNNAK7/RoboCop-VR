"""Strict, in-memory UE4SS pane fallback. No game, files or VR input."""
from pathlib import Path
import unittest

from lupa.lua54 import LuaRuntime

SCRIPT = Path(__file__).parent / "RCVRStereo/Scripts/glass_vr.lua"

FIXTURE = r"""
local calls,scans,traces,serial=0,0,0,100
local function live(o)
    o=o or {}
    serial=serial+1
    o.id=serial
    function o:IsValid()return not self.stale end
    function o:GetAddress()return self.id end
    return o
end
local pawn,pc,item=live(),live(),live()
pawn.Controller=pc
function pc:GetViewTarget()return pawn end
function pc:IsLookInputIgnored()return self.ignore==true end
local slot=live()
pawn.WeaponComponent=slot
function slot:IsNoWeaponModeEnabled()return self.story==true end
function slot:HasWeaponEquipped()return true end
function slot:IsReloading()return self.reload==true end
local sys,lib,kind=live(),live(),live()
local a=live({bCanBeDamaged=true,bHidden=false})
local hc=live({Health=87,bCanHealthBeDecreased=true})
local root=live()
a.RootComponent,a.HealthComponent=root,hc
function root:GetOwner()return a end
function hc:GetOwner()return a end
local cls="BlueprintGeneratedClass /Game/Blueprints/MapObjects/Physical/Arch/BP_DSTR_GlassWall_01.BP_DSTR_GlassWall_01_C"
function a:GetClass()return self end
function a:GetFullName()return cls end
function a:GetOwner()return self.owner end
function a:GetAttachParentActor()return self.parent end
function a:K2_GetActorLocation()return {X=123,Y=2,Z=3} end
function lib:GetPlayerController(o,i)assert(o==a and i==0);return pc end
function lib:ApplyDamage(o,n,c,p,k)
    assert(o==a and n==1000 and c==pc and p==pawn and k==kind)
    calls=calls+1
    if self.throw then error("simulated reflected failure") end
end
local wall=false
function sys:LineTraceSingle(p,x,y,channel,complex,ignore,debug,out)
    assert(p==pawn and channel==0 and complex and ignore[1]==item and debug==0)
    assert(x.X==10 and x.Y==2 and x.Z==3 and y.X==112)
    traces=traces+1
    if ignore[2] then assert(ignore[2]==a);return wall end
    out.Time=(self.d or 100)/102
    out.bStartPenetrating=self.inside
    return not self.gone
end
function StaticFindObject(name)
    return ({["/Script/Engine.Default__GameplayStatics"]=lib,
        ["/Script/Engine.Default__KismetSystemLibrary"]=sys,
        ["/Script/Engine.DamageType"]=kind})[name]
end
function FindAllOf(name)
    assert(name=="BP_PhysicalDestructibleGlass_Base_C")
    scans=scans+1
    return {a}
end
local w={held=true,side="r",actor=item,muzzle={x=10,y=2,z=3},dir={x=1,y=0,z=0}}
local t={real=true,auto=true,pawn=pawn,pc=pc,slot=slot,item=item,ns=0,wait=0,side="r",neutral=true}
local stats={ammo=5,shots=0,hit={x=110,y=2,z=3}}
local function tick(ms,n,held)
    t.ns=ms*1e6
    stats.shots=n or 0
    stats.ammo=stats.ammo-stats.shots
    Glass.step(t,w,stats,held==false and 0 or .86)
end
local function shot()
    tick(10)
    t.shooting=true
    tick(26,1)
    t.shooting=false
end
"""


class PaneTests(unittest.TestCase):
    def run_lua(self, code):
        lua = LuaRuntime(unpack_returned_tuples=True)
        lua.globals().Glass = lua.execute(SCRIPT.read_bytes())
        lua.execute(FIXTURE + code)

    def test_thrown_character_never_ignores_solid_or_protected_glass(self):
        scene = """
            local enemy=live()
            local body={row={actor=enemy}}
            local s={lib=lib,sys=sys,kind=kind,body={actor=live()},pc=pc,pawn=pawn,ns=1e9,time=1}
            local function test()
                return Glass.body(s,body,{X=2,Y=0,Z=0},{X=102,Y=0,Z=0})
            end
            function sys:LineTraceSingle(p,x,y,channel,complex,ignore,debug,out)
                assert(ignore[1]==pawn and ignore[2]==s.body.actor and ignore[3]==enemy)
                if ignore[4] then assert(ignore[4]==a);return wall end
                out.Time=75/(y.X-x.X)
                return not self.gone
            end
        """
        for change in ("wall=true", "hc.Health=0", "hc.bCanHealthBeDecreased=false",
                       "a.bBroken=true", "a.bCanBeDamaged=false", "cls=cls..'_Event'",
                       "a.owner=live()", "a.parent=live()"):
            with self.subTest(change=change):
                self.run_lua(scene+change+";assert(not test() and calls==0 and not body.pane)")
        self.run_lua(scene+"""
            assert(test()=="wait" and calls==1)
            s.time=1.09
            assert(test()=="wait" and calls==1)
            s.time=1.19
            assert(test()=="wait" and calls==1)
            s.time=1.25
            assert(test()=="blocked" and not body.pane and calls==1)
        """)
        self.run_lua(scene+"""
            a.HealthComponent=nil
            assert(test()=="wait" and calls==1)
            sys.gone=true
            assert(test()=="clear" and not body.pane and calls==1)
        """)

    def test_exact_office_event_signature_and_no_duplicate_on_failure(self):
        setup = """
            local root="/Game/Blueprints/MapObjects/Physical/Arch/"
            local base="BP_Destructible_GlassWallBASE_01"
            local path=root..base.."."..base.."_C:BreakGlas"
            cls="BlueprintGeneratedClass "..root..base.."."..base.."_C"
            a.Broken=false
            local fn=live()
            function fn:GetFullName()return "Function "..path end
            function fn:ForEachProperty(cb)if self.parameter then cb(hc) end end
            function StaticFindObject(p)assert(p==path);return fn end
            function FindAllOf(p)return p==base.."_C" and {a} or {} end
            local direct=0
            function a:BreakGlas()
                direct=direct+1
                if self.fail then error("event returned early") end
                self.Broken=true
            end
            local f={row={actor=live()}}
            local s={lib=lib,sys=sys,kind=kind,body={actor=live()},pc=pc,pawn=pawn,ns=1e9,time=1}
            local function test()
                return Glass.body(s,f,{X=2,Y=0,Z=0},{X=102,Y=0,Z=0})
            end
            function sys:LineTraceSingle(p,x,y,channel,complex,ignore,debug,out)
                out.Time=75/(y.X-x.X)
                return not a.Broken and ignore[4]~=a
            end
        """
        self.run_lua(setup+"""
            assert(test()=="wait" and direct==1 and calls==0)
            assert(test()=="clear" and calls==0 and direct==1)
        """)
        self.run_lua(setup+"""
            fn.parameter=true
            assert(test()=="wait" and direct==0 and calls==1)
        """)
        self.run_lua(setup+"""
            a.fail=true
            assert(test()=="blocked" and direct==1 and calls==0)
            assert(not test() and direct==1 and calls==0)
        """)

    def test_confirmed_shot_previous_ray_and_cooldown(self):
        self.run_lua("""
            shot()
            assert(t.glass.pending and calls==0 and scans==1)
            w.muzzle.x=90
            tick(70,0,false)
            assert(calls==0)
            tick(80,0,false)
            assert(calls==1 and traces==3)
            w.muzzle.x=10
            t.glass=nil
            tick(90)
            t.shooting=true
            tick(120,1);tick(180)
            assert(calls==1)
            tick(391)
            tick(410,1);tick(460)
            assert(calls==2 and not t.glass.failed)
        """)

    def test_pending_revalidation(self):
        for change in (
            "hc.Health=80", "hc.stale=true", "a.bBroken=true", "a.bHidden=true",
            "a.owner=live()", "a.parent=live()", "a.bCanBeDamaged=false",
            "hc.bCanHealthBeDecreased=false", "a.stale=true", "a.HealthComponent=nil",
            "sys.inside=true", "wall=true", "sys.d=92", "sys.gone=true",
            "t.real=false", "stats.busy=true", "stats.locked=true", "w.side='l'",
            "cls=cls..'_Event'", "slot.story=true", "slot.reload=true", "pc.ignore=true",
            "pawn.Controller=live()", "pawn.WeaponComponent=live()", "w.actor=live()",
        ):
            with self.subTest(change=change):
                self.run_lua("shot();assert(t.glass.pending);" + change + """
                    tick(90,0,false)
                    assert(calls==0 and not t.glass.failed)
                """)
        self.run_lua("shot();tick(200,0,false);assert(calls==0 and not t.glass.pending)")

    def test_cannot_infer_shot_or_pick_opaque_target(self):
        for change in (
            "a.HealthComponent=nil", "wall=true", "cls=cls..'_Door'",
            "cls=cls:gsub('Physical/Arch','Physical/DLC/Other')", "hc.Health=0",
            "t.real=false", "t.auto=false;t.alt={profile={token='round'}}",
            "stats.hit.x=260.1", "stats.hit.x=11", "stats.hit.y=20", "w.carry=true",
        ):
            with self.subTest(change=change):
                self.run_lua(change + ";shot();tick(100,0,false);assert(calls==0 and traces<=2)")
        self.run_lua("""
            tick(10);tick(20,1,false);tick(90,0,false)
            assert(calls==0)
            t.shooting=true
            tick(100);tick(115);tick(180)
            assert(calls==0 and scans==1)
        """)

    def test_idle_cost_and_error_isolation(self):
        self.run_lua("""
            for i=1,50 do tick(i,0,false) end
            stats.hit.x=360
            for i=1,80 do tick(i+50) end
            assert(calls==0 and scans==0 and traces==0)
            lib.throw=true
            stats.hit.x=110
            tick(150)
            t.shooting=true
            tick(166,1);tick(220);tick(260,1);tick(400)
            assert(calls==1 and t.glass.failed)
        """)


if __name__ == "__main__":
    unittest.main()
