"""Exercise the actual weapon HUD with only the Slate helper contract."""
from pathlib import Path
import unittest

from lupa.lua54 import LuaRuntime

src = Path(__file__).parent / "RCVRStereo" / "Scripts"
fixture = """
function V(x,y,z)return {x=x,y=y,z=z} end
I={x=0,y=0,z=0,w=1}
half=math.sqrt(.5)
function eye(y)return {x=0,y=y,z=0,rx=0,ry=1,rz=0,ux=0,uy=0,uz=1,xscale=.5,yscale=.5}end
s={head=eye(0),eye(-3.2),eye(3.2)}
p,stats={},{}
w={pose={p=V(50,9,-7),q=I},held=true,side="r",kind="pistol",auto9=true}
ui={green={G=1},shade={G=.01}}
nodes,writes,flips=0,0,0
function ui.project(c,pt)
    if pt.x>9 then return .5+.5*(pt.y-c.y)/pt.x,.5-.5*pt.z/pt.x end
end
function ui.show(g,b)if g.on~=b then flips=flips+1;g.on=b end end
function ui.hide(s,k)for _,c in ipairs(s) do if c[k] then ui.show(c[k],false) end end end
function ui.layout(slot,x,y,r,b)
    assert(x>=0 and y>=0 and r<=1 and b<=1 and r>x and b>y)
    writes=writes+1
end
function ui.add(s,o,x,y,r,b,color)
    assert(color.G>0)
    ui.layout({},x,y,r,b)
    nodes=nodes+1
    return {on=true,slot={},obj=o}
end
function ui.anchor(s,i,k,pt,width,height)
    local c=s[i]
    if not c[k] then
        local obj={}
        if not restricted then
            function obj:SetRenderTransformAngle(n)writes=writes+1 end
        end
        c[k]={obj=obj}
    end
    local g=c[k]
    ui.show(g,true)
    g.x,g.y=ui.project(c,pt)
    g.width,g.height=width,height
    g.pos=V(pt.x,pt.y,pt.z)
    return g
end
function tick(n)
    assert(hud.step(ui,s,{p=p},w,stats,n))
end
"""


class WeaponHUD(unittest.TestCase):
    def setUp(self):
        self.lua = LuaRuntime(unpack_returned_tuples=True)
        self.lua.globals().hud = self.lua.execute((src / "weapon_hud.lua").read_bytes())
        self.lua.execute(fixture)

    def test_auto9_digits_and_reuse(self):
        self.lua.execute("""
            tick(22)
            local a,b=s[1].receiver,s[2].receiver
            assert(a.x>b.x and a.pos.y==b.pos.y and a.pos.x==45.15)
            assert(a.pos.z==-2.25 and a.pos.y==13.2 and a.columns==2 and a.height<.048)
            assert(a[1].rim.on and a[1].core.on and not a[3].core.on)
            local n,e,f=nodes,writes,flips
            for i=1,100 do tick(22) end
            assert(writes==e and nodes==n and flips==f)
            tick(21)
            assert(nodes==n and writes==e and flips>f)
            stats.noMagazine=true;tick(21)
            assert(a.ammo==0 and b.ammo==0)
            stats.noMagazine=false;tick(50)
            assert(a.ammo==50 and b.ammo==50)
            tick(9999);tick(0)
            assert(a.columns==1 and not a[7].core.on and not a[8].core.on)
            w.carry={side="l"};tick(3)
            assert(not a.on and not b.on)
            w.carry=nil;tick(3)
            assert(a.on and b.on)
            w.spinning=true;tick(3)
            assert(not a.on and not b.on)
            w.spinning=false;w.pose.p.y=46;tick(99)
            assert(not a.on and not b.on)
            w.pose.p=V(50,0,0);w.pose.q={x=0,y=0,z=-half,w=half}
            w.side="l";tick(8)
            assert(a.on and a.pos.y>0)
            w.side="r";tick(8)
            assert(a.pos.y<0)
            w.held=false;tick(8)
            assert(not a.on and not b.on)
        """)

    def test_receiver_fit_and_rolled_port(self):
        self.lua.execute("""
            w.auto9=false
            w.alt={fit={p=V(0,0,0),q={x=0,y=0,z=half,w=half}},
                landmark=V(3,1,1),nodes={V(0,2,5)},profile={group="compact",radius=3}}
            stats.portFrame={p=V(55,8,-5),q={x=half,y=0,z=0,w=half}}
            stats.sideFeed=true
            tick(14)
            local a,g=s[1].receiver,s[1].portArrow
            assert(math.abs(a.pos.z+2.7)<1e-6 and math.abs(a.pos.y-8.6)<1e-6)
            assert(math.abs(g.pos.y-8.3)<1e-6 and math.abs(g.pos.z+3.6)<1e-6)
            assert(g.on and g.style=="bars" and g.width<=.095)
            assert(s[2].portArrow.on and s[2].portArrow.x<g.x)
            stats.portFrame=nil;tick(15)
            assert(not g.on)
        """)

    def test_pump_and_nonrotating_adapter(self):
        for flat in ("true", "false"):
            self.lua.execute("""
                restricted=""" + flat + """
                s={head=eye(0),eye(-3.2),eye(3.2)}
                w.kind="shotgun"
                stats.slideFrame={p=V(50,3,-4),q=I}
                stats.pumpReturn=false
                p.simpleReload=false
                tick(5)
                local g=s[1].rackArrow
                assert(g.style==(restricted and "dots" or "bars"))
                local a=g.angle
                stats.pumpReturn=true;tick(5)
                assert(math.abs(math.abs(a-g.angle)-180)<.01)
                local n,e=nodes,writes
                for i=1,32 do tick(5) end
                assert(n==nodes and writes==e)
                p.simpleReload=true;tick(5)
                assert(not g.on and not s[2].rackArrow.on)
            """)


if __name__ == "__main__":
    unittest.main()
