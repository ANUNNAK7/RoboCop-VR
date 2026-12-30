"""Receiver-relative free rack gestures, with no UObjects or headset."""
from pathlib import Path
import unittest

from lupa.lua54 import LuaRuntime


SCRIPTS = Path(__file__).parent / "RCVRStereo/Scripts"
OLD = SCRIPTS.parents[4] / "src/rcvr"


FIXTURE = r"""
local G,S,Inv=require("grasp"),require("support"),require("inventory")
local Rack=require("rack_vr")
local auto="WP_BerettaAuto9_C"
local function frame(x,y,z,q)
    return {p={x=x,y=y,z=z},q=q or {x=0,y=0,z=0,w=1}}
end
local function setup(class,side)
    local other=side=="r" and "l" or "r"
    local t={side=side,other=other,class=class,auto=class==auto}
    local profile=S.profiles[class] or {group="pistol",radius=3.4}
    local pump=profile.token=="shell"
    local fit=frame(5,-3,1,{x=0,y=0,z=-math.sqrt(.5),w=math.sqrt(.5)})
    local a={class=class,profile=profile,shotgun=pump,detachable=not pump,
        pistol=profile.group=="pistol",fit=fit,span=42,forward=29,volume={centre=-3,{z1=7.6}},
        contact={x=29,y=-3,z=4},socket=frame(profile.mount and profile.mount.muzzle or 30,0,0)}
    if not t.auto then t.alt=a;Inv.bindPort(a,G,{}) end
    local w={alt=a,held=true,side=side,palm=frame(5,-15,130,{x=.5,y=-.5,z=.5,w=.5})}
    local ctx={dt=.015}
    local x,y,z
    if t.auto then x,y,z=8.8,-3+.06113,7.41731
    elseif a.leverPoint then x,y,z=a.leverPoint.x,a.leverPoint.y,a.leverPoint.z
    elseif pump then x,y,z=29,-3,4
    else x,y,z=a.pistol and 6 or 11,-3,8 end
    local function step(dx,grip,index,dy,dz,enabled,flags)
        w.pose=G.place(w.palm,fit)
        local free=G.place(w.palm,frame(x-dx,y+(dy or 0),z+(dz or 4)))
        free.grip=grip==true
        free.index=index or 0
        for k,v in pairs(flags or {}) do free[k]=v end
        return Rack.step(t,ctx,w,free,enabled~=false)
    end
    local function seated(dx,grip,index,loading,flags,dy,dz)
        w.pose=G.place(w.palm,fit)
        local free=G.place(w.palm,frame(x-dx,y+(dy or 0),z+(dz or 4)))
        free.grip=grip==true
        free.index=index or 0
        for k,v in pairs(flags or {}) do free[k]=v end
        return Rack.charge(t,ctx,w,free,loading~=false)
    end
    return step,t,w,ctx,seated
end
"""


class RackGestures(unittest.TestCase):
    def run_lua(self, code):
        lua = LuaRuntime(unpack_returned_tuples=True)
        for name in ("grasp", "support", "inventory", "motion", "surface_grip", "rack_vr"):
            directory = SCRIPTS if name in ("surface_grip", "rack_vr") else OLD
            lua.globals().package.loaded[name] = lua.execute((directory / f"{name}.lua").read_bytes())
        lua.execute(FIXTURE + code)

    def test_human_sig_grips_the_slide_on_both_sides(self):
        self.run_lua(r"""
            for _,side in ipairs({"r","l"}) do
                for _,dy in ipairs({-4,4}) do
                    local step,t,w=setup("WP_SigSauer_C",side)
                    w.murphy,w.nativeClass=true,"WP_SigSauer_MetaHuman_C"
                    step(0,true,1,dy)
                    local out=assert(step(3,true,1,dy))
                    assert(out.rackStyle=="over" and out.pad==G.topGrip(t.other,"over"))
                    assert(out.anchor>=-6.1 and out.anchor<=2.4)
                    assert(G.support({supportStep=1},out,t.other).gesture=="top")
                end
            end
        """)

    def test_both_hands_all_profiles_and_repeat(self):
        self.run_lua(r"""
            local classes={auto}
            for class in pairs(S.profiles) do classes[#classes+1]=class end
            assert(#classes>=29)
            for _,class in ipairs(classes) do
                for _,side in ipairs({"r","l"}) do
                    for _,grip in ipairs({true,false}) do
                        local step,t,w=setup(class,side)
                        local index=grip and 0 or .85
                        local function at(x) return step(x,grip,index) end
                        local pump=w.alt.shotgun
                        local full=pump and 12.5 or G.slideTravel
                        assert(not at(0) and not at(.85) and not at(.35))
                        for k=1,2 do
                            local out=assert(at(2),class)
                            assert(out.active and out.free==t.other and out.locked)
                            assert(out.cue==(pump and "pumpBack" or "rack") and not out.eject)
                            assert(out.hand and out.pose and out.weight>0)
                            local p=G.support({supportStep=1},out,t.other)
                            assert(p.gesture and p.assist>0)
                            if w.alt.leverFace then
                                assert(out.rackStyle==(grip and "fist" or "pinch"),class)
                                assert(out.rackFace==w.alt.leverFace)
                            end
                            out=at(full*.5)
                            assert(not out.cue and not out.eject and math.abs(out.slide-.5)<.001)
                            out=at(full+.5)
                            assert(out.eject and out.back and out.slide==1 and out.travel==full)
                            if pump then assert(out.pump.back) end
                            for i=1,4 do
                                out=at(full)
                                assert(not out.eject and not out.cue and not out.cycle)
                            end
                            assert(out.weight==1)
                            out=at(0)
                            assert(out.cycle and not out.locked and out.travel==0)
                            assert((out.cue=="pumpHome")==pump)
                            assert(not at(0).cycle)
                        end
                    end
                end
            end
        """)

    def test_no_capture_of_passive_support(self):
        self.run_lua(r"""
            local step,t,w=setup("WP_AKM_C","r")
            local c={side="l",face="under",center={x=43,y=-3,z=4}}
            w.contact=c
            assert(not step(0,true) and not step(5,true) and not step(8,true))
            assert(w.contact==c and not t.rack.active)
            local fire,s,v=setup(auto,"l")
            v.contact={side="r",face="cup"}
            assert(not fire(0,true) and not fire(4,true))
            v.contact=nil
            assert(not fire(0,true))
            -- Translate and turn the entire weapon with both hands together.
            v.palm=frame(88,44,154,{x=0,y=0,z=.6,w=.8})
            assert(not fire(0,true))
            assert(not fire(1.7,true,0,6))
            assert(not fire(1.7,true,0,6))
            assert(fire(4,true,0,6).rackStyle=="side")
        """)

    def test_direction_and_controller_choose_pose(self):
        self.run_lua(r"""
            local function grip(class,side,trigger,y,z)
                local step=setup(class,side)
                assert(not step(0,not trigger,trigger and 1 or 0,y,z))
                return step(2,not trigger,trigger and 1 or 0,y,z).rackStyle
            end
            for _,side in ipairs({"r","l"}) do
                local ak="WP_AKM_C"
                assert(grip(ak,side,false,1,7)=="over")
                assert(grip(ak,side,true,1,-7)=="under")
                assert(grip(ak,side,true,1,1)=="pinch")
                assert(grip(ak,side,false,1,1)=="fist")
                assert(grip(auto,side,false,-7,1)=="side")
                assert(grip(auto,side,true,-7,1)=="pinch")
            end
        """)

    def test_return_and_short_stroke(self):
        self.run_lua(r"""
            for _,class in ipairs({auto,"WP_ShotgunRemington_C"}) do
                for _,short in ipairs({true,false}) do
                    local step,t,w=setup(class,"r")
                    local pull=short and 2 or w.alt.shotgun and 11 or 6
                    assert(not step(0,true))
                    local out=step(pull,true)
                    assert(out.eject==not short)
                    local cycles=0
                    for i=1,12 do
                        local old=out and out.travel or 0
                        out=step(pull,false)
                        if out then
                            if out.cycle then cycles=cycles+1 end
                            assert(not out.eject and out.travel<=old)
                            if short then assert(not out.cue and not out.cycle) end
                        end
                    end
                    assert(not out and not t.rack and cycles==(short and 0 or 1))
                end
            end
        """)

    def test_cancel_tracking_and_disable(self):
        self.run_lua(r"""
            local step,t,w,ctx=setup("WP_SmgUzi_C","l")
            for _,flag in ipairs({{tracked=false},{sceneBlocked=true},{reserved=true}}) do
                assert(not step(0,true) and step(2,true))
                assert(not step(6,true,0,0,4,true,flag) and not t.rack)
            end
            assert(not step(0,true) and not step(25,true) and not t.rack)
            assert(not step(0,true) and step(2,true))
            assert(not step(3,true,0,0,4,false) and not t.rack)
            assert(not step(0,true) and step(2,true))
            ctx.dt=.4
            assert(not step(6,true) and not t.rack)
        """)

    def test_release_sample_reaches_stop(self):
        self.run_lua(r"""
            local step,t=setup(auto,"l")
            assert(not step(0,false,.7))
            assert(step(1.4,false,.45).cue=="rack")
            local out=step(6.7,false,.1)
            assert(out.eject and not out.cycle)
            local n=0
            for i=1,10 do
                out=step(6.7,false,0)
                if out then
                    assert(not out.eject)
                    if out.cycle then n=n+1 end
                end
            end
            assert(n==1 and not t.rack)
        """)

    def test_single_interval_free_pull_both_hands_all_profiles(self):
        self.run_lua(r"""
            local classes={auto}
            for class in pairs(S.profiles) do classes[#classes+1]=class end
            for _,class in ipairs(classes) do
                for _,side in ipairs({"r","l"}) do
                    for _,trigger in ipairs({true,false}) do
                        local step,t,w,ctx=setup(class,side)
                        ctx.dt=.032
                        local function start()assert(not step(0,not trigger,trigger and .8 or 0))end
                        local full=w.alt.shotgun and 11 or 6.2
                        start()
                        local out=assert(step(full,false),class)
                        assert(out.cue==(w.alt.shotgun and "pumpBack" or "rack"))
                        assert(out.back and out.eject and not out.cycle and out.weight==1)
                        local count=0
                        for k=1,7 do
                            local returned=step(full,false)
                            if returned then
                                assert(not returned.eject)
                                if returned.cycle then count=count+1 end
                            end
                        end
                        assert(count==1 and not t.rack)
                        start();assert(not step(2,false) and not t.rack)
                        start();assert(not step(full,false,0,10) and not t.rack)
                        start();assert(not step(full,false,0,0,4,true,{tracked=false}) and not t.rack)
                        w.contact={side=t.other,face="under"}
                        start();w.contact=nil
                        assert(not step(full,false) and not t.rack)
                    end
                end
            end
        """)

    def test_reload_hint_and_animated_palm_share_the_moving_rail(self):
        self.run_lua(r"""
            local classes={auto,"WP_SigSauer_MetaHuman_C"}
            for class in pairs(S.profiles) do classes[#classes+1]=class end
            local function near(a,b)assert(math.abs(a-b)<.00001)end
            for _,class in ipairs(classes) do
                for _,side in ipairs({"r","l"}) do
                    local officer=class=="WP_SigSauer_MetaHuman_C"
                    local _,t,w,ctx,act=setup(officer and "WP_SigSauer_C" or class,side)
                    if officer then w.murphy,w.nativeClass=true,class end
                    ctx.dt=1/90
                    w.pose=G.place(w.palm,w.alt.fit)
                    local hint=assert(Rack.hint(t,w))
                    local out=assert(act(0,true))
                    local d=G.relative(hint,G.place(w.pose,out.localPose))
                    near(d.p.x,0);near(d.p.y,0);near(d.p.z,0);near(math.abs(d.q.w),1)
                    local cache=t.railGuide
                    w.palm=frame(-57,130,19,{x=.5,y=.5,z=.5,w=.5})
                    local rear=assert(act(6,true))
                    local moved=assert(Rack.hint(t,w))
                    assert(cache==t.railGuide and rear.back and rear.weight==1)
                    local at=G.relative(moved,rear.pose)
                    near(at.p.x,rear.anchor-rear.span)
                    local actual=G.relative(rear.pose,rear.hand)
                    near(actual.p.x,rear.pad.p.x);near(actual.p.y,rear.pad.p.y);near(actual.p.z,rear.pad.p.z)
                    local cycle=assert(act(1,true))
                    assert(cycle.cycle and cycle.sealed and cycle.weight==1)
                    if not w.alt.shotgun then
                        local latched=assert(act(1,true,0,false))
                        assert(latched.weight==1 and not latched.cycle)
                    end
                end
            end
        """)

    def test_pump_uses_contact_roll(self):
        self.run_lua(r"""
            local step,t,w=setup("WP_Mossberg_C","r")
            local c={side="l",face="side",q={x=.5,y=.5,z=.5,w=.5},
                center={x=31,y=-2,z=4.5},pad={x=6,y=4,z=-1}}
            w.contact=c
            assert(not step(0,true))
            local out=step(2,true)
            w.contact=nil
            for i=1,6 do out=step(5,true) end
            local p=G.relative(w.palm,G.place(out.hand,{p=c.pad,q=c.q})).p
            assert(math.abs(p.x-26)<1e-4 and math.abs(p.y+2)<1e-4 and math.abs(p.z-4.5)<1e-4)
        """)

    def test_reload_rail_all_profiles_held_and_release(self):
        self.run_lua(r"""
            local classes={auto}
            for class in pairs(S.profiles) do classes[#classes+1]=class end
            for _,class in ipairs(classes) do
                for _,side in ipairs({"r","l"}) do
                    for _,trigger in ipairs({true,false}) do
                        for _,up in ipairs({true,false}) do
                            local _,t,w,ctx,act=setup(class,side)
                            local pump=w.alt.shotgun
                            local full=pump and 5.5 or 4.2
                            local function sample(x,held,loading)
                                return act(x,held and not trigger,held and trigger and .8 or 0,loading)
                            end
                            assert(not sample(0,false))
                            assert(sample(0,true).hand)
                            assert(not sample(.4,true).cue)
                            local begin=sample(.6,true)
                            assert(begin.cue==(pump and "pumpBack" or "rack"))
                            assert(not begin.eject and begin.weight>0)
                            local back=sample(full,true)
                            assert(back.slide==1 and not back.cue and not back.eject)
                            assert(not back.cycle and back.back and back.locked)
                            for _=1,3 do assert(not sample(full+.45,true).cycle) end
                            local finish=sample(up and full or 1.3,not up)
                            assert(finish.cycle and not finish.eject and finish.sealed,class)
                            assert((finish.cue=="pumpHome")==pump)
                            for _=1,12 do
                                local again=sample(.5,not up,false)
                                assert(not again or not (again.cycle or again.eject or again.cue))
                            end
                            if up or pump then assert(not t.charge)
                            else assert(t.charge.weight==1 and t.charge.hand) end
                        end
                    end
                end
            end
        """)

    def test_charge_requires_motion_and_tracked_input(self):
        self.run_lua(r"""
            for _,class in ipairs({auto,"WP_SigSauer_C","WP_Mossberg_C","WP_AKM_C","WP_MossbergBullpup_C"}) do
                local _,t,w,ctx,act=setup(class,"r")
                local span=w.alt.shotgun and 6 or 5
                -- A held return and button release must not count twice.
                assert(act(0,true))
                assert(not act(1.6,true).cycle)
                assert(not act(1.6,false) and not t.charge)
                assert(act(0,true))
                assert(not act(31,true) and not t.charge)
                for _,flags in ipairs({{reserved=true},{tracked=false},{sceneBlocked=true},{busy=true}}) do
                    assert(act(0,true))
                    assert(not act(span,true,0,true,flags))
                    assert(not t.charge)
                end
                assert(act(0,true))
                assert(not act(span,true,0,true,nil,25))
                assert(not t.charge)
                assert(act(0,true))
                local last=act(span,false)
                assert(last and last.sealed and last.cycle and not last.eject)
                assert(not act(span,false,0,false).cycle)
                -- A fresh gesture in motion follows the same receiver.
                t.charge=nil
                ctx.dt=.04
                assert(act(0,true))
                w.palm=frame(-57,130,19,{x=.5,y=.5,z=.5,w=.5})
                assert(not act(0,true).cycle)
                assert(act(span,true).back and not act(span,true).cycle)
                assert(act(.3,true).cycle)
            end
        """)

    def test_controller_reach_limit_and_moving_pair(self):
        self.run_lua(r"""
            local classes={auto}
            for class in pairs(S.profiles) do classes[#classes+1]=class end
            for _,class in ipairs(classes) do
                for _,side in ipairs({"r","l"}) do
                    local _,t,w,ctx,act=setup(class,side)
                    ctx.dt=.078
                    local function sample(x,grip,index,y)
                        w[side]={pickup=w.palm.p}
                        local p=G.place(w.palm,frame(19-x,y or 0,0))
                        -- Both wrists stay almost fixed at the IK limit.
                        return act(.1*x,grip,index,true,{pickup=p.p})
                    end
                    assert(sample(0,true,0))
                    w.palm=frame(-57,130,19,{x=.5,y=.5,z=.5,w=.5})
                    assert(not sample(0,true,0).cue)
                    local back=sample(7,true,.7)
                    assert(back.back and back.assisted and back.cue and not back.cycle,class)
                    assert(not sample(8,false,.7).cycle)
                    local home=sample(5,false,.7)
                    assert(home.sealed and home.cycle and not home.eject,class)
                    t.charge=nil
                    assert(sample(0,true,0))
                    assert(not sample(8,false,0,18) and not t.charge)
                    assert(sample(0,true,0))
                    assert(not sample(25,false,0) and not t.charge)
                    assert(sample(0,true,0))
                    w.blocked=true
                    assert(not sample(8,false,0) and not t.charge)
                end
            end
        """)

    def test_stop_overrun_and_single_sample_pump(self):
        self.run_lua(r"""
            for _,class in ipairs({auto,"WP_SigSauer_C","WP_Mossberg_C","WP_AKM_C","WP_SmgUzi_C"}) do
                local _,t,w,ctx,act=setup(class,"r")
                ctx.dt=.09
                assert(act(0,true))
                assert(act(7,true).back)
                assert(act(22,true).back)
                local endstroke=act(39,true)
                assert(endstroke.cycle and endstroke.sealed and not endstroke.eject)
                t.charge=nil
                assert(act(0,true))
                local release=act(5,false)
                assert(release.cycle and not release.eject)
                if w.alt.shotgun then
                    assert(release.cue=="pumpBack" and release.returnCue=="pumpHome")
                else assert(release.cue=="rack" and not release.returnCue) end
            end
        """)

    def test_pump_uses_double_grip_pad_and_slide_axis(self):
        self.run_lua(r"""
            for _,side in ipairs({"r","l"}) do
                for _,dy in ipairs({-6,6}) do
                    local _,t,w,ctx,act=setup("WP_Mossberg_C",side)
                    local a=w.alt
                    a.hull={{y=-3,z=5},{y=-3,z=4},{y=-3,z=4}}
                    a.leftFit=a.fit
                    ctx.dt=.08
                    local grasp=act(0,true,0,true,nil,dy,-5)
                    local c=assert(grasp.brace)
                    assert(c.side==t.other and c.radius==a.profile.radius)
                    local function check(out,x)
                        local pad=G.relative(w.palm,G.place(out.hand,{p=c.pad,q=w.palm.q})).p
                        assert(math.abs(pad.x-x)<.001 and math.abs(pad.y+3)<.001 and math.abs(pad.z-4)<.001)
                        local q=G.relative(w.palm,out.hand).q
                        assert(math.abs(math.abs(c.q.x*q.x+c.q.y*q.y+c.q.z*q.z+c.q.w*q.w)-1)<.001)
                    end
                    check(grasp,29)
                    check(act(5,true,0,true,nil,dy,-5),29-12.5)
                    local done=act(1,true,0,true,nil,dy,-5)
                    check(done,29)
                    assert(done.cycle and done.brace==c)
                end
            end
        """)

    def test_bullpup_high_approach_lands_on_inclined_handle(self):
        self.run_lua(r"""
            for _,side in ipairs({"r","l"}) do
                local _,t,w,ctx,act=setup("WP_MossbergBullpup_C",side)
                local a=w.alt
                a.axis=assert(a.profile.mount.axis)
                a.hull={{y=-3,z=5},{y=-3,z=4},{y=-3,z=4}}
                a.leftFit=a.fit
                local first=act(0,true,0,true,nil,5,9)
                local c=assert(first.brace)
                assert(c.face=="vertical" and math.abs(c.q.y-math.sin(.125))<.0001)
                local back=act(6,true,0,true,nil,5,7)
                local pad=G.relative(w.palm,G.place(back.hand,{p=c.pad,q=w.palm.q})).p
                assert(back.weight==1 and math.abs(pad.x-16.5)<.001 and math.abs(pad.z-4)<.001)
                assert(act(2,true,0,true,nil,5,7).cycle)
            end
        """)


if __name__ == "__main__":
    unittest.main()
