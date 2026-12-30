"""Replay manual extraction on both native payload and loose visual paths."""
from pathlib import Path
import unittest

from lupa.lua54 import LuaRuntime

BASE = Path(__file__).parent
OLD = BASE.parents[2] / "src/rcvr"
SCENE = """
local G,V=require("grasp"),require("reload_visual")
local function vec(x,y,z) return {x=x,y=y,z=z} end
local function at(x,y,z) return {p=vec(x,y,z),q={x=0,y=0,z=0,w=1}} end
local function obj()
    return {IsValid=function(self) return not self.dead end}
end
local spawned,destroyed,lookup,draws,parts=0,0,0,0,0
local world=obj()
local broken,prop,used
function StaticFindObject(path)
    lookup=lookup+1
    local o=obj()
    function o:GetFullName()return "StaticMesh "..path end
    if prop and path:find("SM_BulletSingle",1,true) then function o:GetBounds()return prop end end
    return o
end
function FName(s)return s end
local family=false
function world:SpawnActor(cls,p)
    assert(p.X>0)
    spawned=spawned+1
    local o=obj()
    function o:SetActorEnableCollision(b) assert(b==false) end
    function o:K2_DestroyActor()
        assert(not self.dead)
        self.dead=true
        destroyed=destroyed+1
    end
    function o:AddComponentByClass(cls,manual,t,defer)
        assert(not manual and not defer)
        local m=obj()
        function m:SetMobility(v) assert(v==2) end
        function m:K2_SetWorldTransform(p,sweep,hit,teleport)
            assert(not sweep and teleport and self==o.root)
            draws=draws+1
        end
        if not o.root then o.root=m;return m end
        if prop then used=t else assert(t.Scale3D.X>0 and t.Scale3D.X<.3) end
        m.offset=t
        parts=parts+1
        function m:SetVisibility(x)
            if x then assert(self.captureOnly==(not family) and self.solid==0) end
            self.visible=x
        end
        function m:SetCollisionEnabled(x)self.solid=x end
        function m:SetGenerateOverlapEvents(x)assert(not x) end
        function m:SetCastShadow(x)assert(not x) end
        function m:SetHiddenInGame(x)assert(not x) end
        function m:SetVisibleInSceneCaptureOnly(x)self.captureOnly=x end
        function m:SetStaticMesh(obj) assert(not self.visible);return not broken end
        function m:SetVectorParameterValueOnMaterials(name,color)assert(name=="Color" and color.X>0) end
        return m
    end
    return o
end
local w={pose=at(46,0,148),palm=at(43,0,141),side="r"}
local eye={x=0,y=0,z=160,yaw=0,pitch=0}
local ctx={s={world=world},dt=.01,eyes={eye},pose={origin=vec(0,0,0)}}
local t
local function bind(name)
    w.class="WP_"..name.."_C"
    local spec=V.dimensions(w.class)
    t={w=w,class=w.class,spec=spec,seat=V.frame(G,spec),auto=name=="BerettaAuto9",
        alt={fit=at(0,0,0),magPoint=vec(8,0,-12)},mesh=obj(),
        item=setmetatable({}, {__newindex=function()error("inventory write")end})}
end
local function tick(eject,n)
    for i=1,n or 1 do C.step(t,ctx,w,eject) end
end
"""


class Cartridge(unittest.TestCase):
    def replay(self, steps):
        lua = LuaRuntime()
        for name in ("motion", "grasp", "reload_visual", "support"):
            lua.globals().package.loaded[name] = lua.execute((OLD / (name + ".lua")).read_bytes())
        lua.globals().C = lua.execute((BASE / "RCVRStereo/Scripts/cartridge_vr.lua").read_bytes())
        lua.execute(SCENE + steps + "\nC.reset(t);C.reset(t);assert(spawned==destroyed)")

    def test_family_cartridges_in_main_pass(self):
        self.replay("""
            family=true;bind("AKM");t.family=true
            tick(true)
            local r=t.cartridges
            assert(r[1][1].captureOnly==false and r[1][1].visible)
        """)

    def test_native_single_preserves_material_and_rebases_pivot(self):
        self.replay("""
            for _,e in ipairs({{X=2,Y=.5,Z=.5},{X=.5,Y=2,Z=.5},{X=.5,Y=.5,Z=2}}) do
                bind("AKM")
                prop={BoxExtent=e,Origin={X=.1,Y=-.3,Z=.2}}
                tick(true)
                local r=t.cartridges
                assert(r.single and #r[1]==1 and used==r.single)
                local scale=used.Scale3D
                assert(math.abs(scale.X*e.X*(e.X==2 and 2/r.h or 2/r.d)-1)<1e-5)
                local q,p=used.Rotation,used.Translation
                local result=G.place({p=vec(p.X,p.Y,p.Z),q={x=q.X,y=q.Y,z=q.Z,w=q.W}},
                    at(.1*scale.X,-.3*scale.Y,.2*scale.Z)).p
                assert(math.abs(result.x)+math.abs(result.y)+math.abs(result.z)<.00001)
                C.reset(t)
            end
        """)

    def test_projectile_nose_faces_the_front_of_every_magazine(self):
        self.replay("""
            -- LOD0 SM_BulletSingle tapers towards -Y in both games.
            prop={BoxExtent={X=1.405,Y=8.312,Z=1.393},Origin={X=.006,Y=-.444,Z=0}}
            local function magazine(name)
                bind(name)
                local s=t.spec
                local k=s.token
                if k~="spare" and k~="short" and k~="long" and k~="curved" and k~="box" then return end
                t.magazine=true
                for _,side in ipairs({"r","l"}) do
                    w.side=side
                    local b={}
                    if not s.asset then
                        assert(C.payload(t,b,ctx.s,w.pose))
                    else
                        b.owner=world:SpawnActor(nil,{X=46})
                        b.owner:AddComponentByClass(nil,false,{},false)
                    end
                    C.loaded(t,b,true)
                    assert(b.loaded and #b.round==(name=="HKG11" and 2 or 1),name)
                    if name~="HKG11" then
                        local tr=b.round[1].offset
                        local p,q=tr.Translation,tr.Rotation
                        local a={p=vec(p.X,p.Y,p.Z),q={x=q.X,y=q.Y,z=q.Z,w=q.W}}
                        if s.asset then a=G.relative(t.seat,a) end
                        local nose=G.place(a,at(0,-1,0)).p
                        assert(nose.x-a.p.x>.999 and math.abs(nose.z-a.p.z)<.001,name.." "..side)
                    end
                    b.owner:K2_DestroyActor()
                end
            end
            magazine("BerettaAuto9")
            for class in pairs(require("support").classes) do magazine(class:match("^WP_(.*)_C$")) end
        """)

    def test_idle_trajectory_and_culling(self):
        self.replay("""
            bind("BerettaAuto9")
            tick(false,150)
            assert(spawned==0 and lookup==0)
            t.loader={spent={pose=at(-120,0,80)}}
            w.pose.q={x=0,y=0,z=-math.sqrt(.5),w=math.sqrt(.5)}
            tick(true)
            local b=t.cartridges[1]
            assert(spawned==1 and parts==3 and b.shown)
            assert(math.abs(b.pose.p.x-46.75877)<.001 and math.abs(b.pose.p.y-1.52288)<.001)
            local start=b.pose.p.z
            local q=b.pose.q
            tick(false,12)
            assert(b.pose.p.z>start and b.pose.p.y>10 and b.velocity.z<0)
            assert(b.pose.q.w~=q.w and draws==13)
            eye.yaw=180
            tick(false)
            assert(not b.shown and not b.pose and not b[1].visible)
            tick(true,5)
            assert(spawned==1 and draws==13)
            eye.yaw=0
            tick(true)
            assert(spawned==1 and b.shown)
            tick(false,120)
            assert(not b.pose and not b.shown)
        """)

    def test_bounded_and_weapon_relative(self):
        self.replay("""
            bind("AKM")
            w.pose.q={x=1,y=0,z=0,w=0}
            w.side="l"
            tick(true,15)
            assert(spawned==2 and #t.cartridges==2)
            assert(t.cartridges[1].velocity.y<0 and t.cartridges[2].velocity.y<0)
            C.reset(t)
            assert(destroyed==2)
            bind("ShotgunRemington")
            tick(true)
            assert(t.cartridges.shell and t.cartridges.h>7 and spawned==3)
        """)

    def test_actual_payload_and_cleanup(self):
        self.replay("""
            for _,name in ipairs({"Mossberg","Spas12","MossbergBullpup","MM1GL","GrenadeLauncherM79"}) do
                bind(name)
                local removed,placed,hidden=0,0,0
                function t.roundPlace(state,key,s,pose)
                    assert(state==t and s.world==world and key~="drop" and key~="spare")
                    t[key]=t[key] or {}
                    if pose then placed=placed+1 else hidden=hidden+1 end
                    return pose~=nil
                end
                function t.roundDrop(detail)removed=removed+1 end
                tick(true)
                tick(false,125)
                assert(placed>3 and hidden==1 and lookup==0 and spawned==0)
                C.reset(t)
                assert(removed==1 and not t.extracted1)
            end
        """)

    def test_all_supported_ammo_profiles(self):
        self.replay("""
            for class in pairs(require("support").classes) do
                local name=class:match("^WP_(.*)_C$")
                bind(name)
                local k=t.spec.token
                if k~="tube" and k~="cell" then
                    tick(true)
                    local r=assert(t.cartridges,name)
                    assert(r.active and r[1].shown,name)
                    if name=="HKG11" then assert(r.caseless and #r[1]==2) end
                    if name=="SniperRifle" then assert(r.precision and r.h>7) end
                    if name=="Minigun" then assert(r.h>7) end
                    if k=="round" then assert(r.round and r.d>4 and r.h>10) end
                end
                C.reset(t)
            end
        """)

    def test_missing_assets_and_inapplicable_classes(self):
        self.replay("""
            for _,name in ipairs({"Cryo","RocketLauncher","ATGM","NoWeapon"}) do
                bind(name)
                tick(true)
                assert(spawned==0 and lookup==0)
                C.reset(t)
            end
            broken=true
            bind("SmgUzi")
            local warning
            print=function(msg) warning=msg end
            tick(true,10)
            assert(warning and warning:find("VR cartridge hidden",1,true))
            assert(t.cartridges==false and spawned==1 and destroyed==1)
        """)

    def test_detachable_feed_round_and_unweighted_payload_reuse(self):
        self.replay("""
            local function magazine(name)
                bind(name)
                local s=t.spec
                local k=s.token
                if k~="spare" and k~="short" and k~="long" and k~="curved" and k~="box" then return end
                t.magazine=true
                local b={}
                if not s.asset then
                    assert(C.payload(t,b,ctx.s,w.pose))
                    assert(#b==3 and b[1].visible and b.shown)
                else
                    b.owner=world:SpawnActor(nil,{X=46})
                    b.owner:AddComponentByClass(nil,false,{},false)
                end
                C.loaded(t,b,false)
                assert(not b.round)
                C.loaded(t,b,true)
                assert(b.loaded and not b.noTop and #b.round==2,name)
                local m=b.round[1]
                local a=m.offset
                local p,q=a.Translation,a.Rotation
                local x={p=vec(p.X,p.Y,p.Z),q={x=q.X,y=q.Y,z=q.Z,w=q.W}}
                if s.asset then x=G.relative(t.seat,x) end
                assert(m.visible and m.captureOnly and G.axes(x.q).up.x>.999)
                assert(math.abs(x.p.y)<.01 and math.abs(x.p.z-s.tip)<.45,name)
                local objects=parts
                for j=1,20 do C.loaded(t,b,true) end
                assert(objects==parts)
                C.loaded(t,b,false)
                assert(not m.visible)
                if not s.asset then
                    C.payload(t,b,ctx.s,nil)
                    assert(not b.shown and not b[1].visible)
                end
                b.owner:K2_DestroyActor()
            end
            magazine("BerettaAuto9")
            for class in pairs(require("support").classes) do magazine(class:match("^WP_(.*)_C$")) end
            bind("ShotgunRemington")
            local b={}
            assert(C.payload(t,b,ctx.s,w.pose) and b[1].visible and #b==3)
            b.owner:K2_DestroyActor()
        """)

    def test_rail_is_reversible_for_both_hands_and_rotated_side_feeds(self):
        self.replay("""
            for _,name in ipairs({"SmgUzi","SterlingMk6","SteyrAUG","AKM","HKG11","Pistol","BrowningM60","FnMinimi"}) do
                for _,side in ipairs({"l","r"}) do
                    bind(name)
                    w.side=side
                    w.pose=at(55,side=="l" and -27 or 27,154)
                    local seat=t.seat or at(0,0,-8)
                    local row={ammo=side=="l" and 3 or 0}
                    C.eject(t,w,row,G.place(w.pose,seat),.01,0)
                    local feed=t.feed
                    assert(feed.loaded==(side=="l"))
                    local depth=0
                    for j=1,24 do
                        w.pose.q={x=math.sin(.03*j),y=0,z=0,w=math.cos(.03*j)}
                        row.drop=nil
                        C.eject(t,w,row,nil,.01,0)
                        local p=G.relative(G.place(w.pose,seat),row.drop)
                        assert(math.abs(p.p.x)+math.abs(p.p.y)<1e-5 and math.abs(p.q.w)>.999999,name)
                        assert(p.p.z<depth)
                        depth=p.p.z
                        if feed.velocity then break end
                    end
                    assert(feed.velocity and math.abs(depth+feed.span)<.00001)
                    local port=G.place(w.pose,at(1,2,-3))
                    local a={detachable=true,spare=at(5,2,1),hand=at(6,2,1),portHint=port,insertion=.5,
                        pick={seat=G.relative(port,G.place(w.pose,seat)),entry=at(0,0,-30),insert=.08,alignTime=.08}}
                    C.insert(t,a)
                    local delta=G.relative(row.drop,a.spare)
                    assert(math.abs(delta.p.x)+math.abs(delta.p.y)+math.abs(delta.p.z)<.00001,name)
                    assert(math.abs(G.relative(a.spare,a.hand).p.x-1)<.00001)
                    w.pose.p.x=500
                    row.drop=nil
                    C.eject(t,w,row,nil,.02,0)
                    assert(row.drop.p.x<160 and not row.drop.sleeping)
                    for j=1,110 do row.drop=nil;C.eject(t,w,row,nil,.02,0) end
                    assert(not t.feed and not row.drop)
                end
            end
        """)


if __name__ == "__main__":
    unittest.main()
