"""Use the shared solver and a measured hand, without a running game."""
from pathlib import Path
import unittest

from lupa.lua54 import LuaRuntime


SCRIPTS = Path(__file__).parent / "RCVRStereo/Scripts"
OLD = SCRIPTS.parents[4] / "src/rcvr"


RIG = r"""
local G=require("grasp")
local S=require("support")
local F=require("grip_fingers")
local I={x=0,y=0,z=0,w=1}
-- The same palm-local knuckles and link lengths as tests/test_grasp.lua.
local geometry={
    index={9.81,.60,3.30,2.61,3.11}, middle={9.98,0,0,3.06,3.21},
    ring={9.19,.16,-2.84,2.83,3.18}, pinky={8.09,.60,-5.32,2.11,2.46},
    thumb={.72,2.09,3.45,4.12,3.17}}
local rig={l={},r={},keys={},mesh={writes=0}}
function rig.mesh:SetBoneTransformByName(k,xf,space)
    assert(space==1 and rig.keys[k])
    self.writes=self.writes+1
    self[k]=xf
end
local frames={
    l={p={x=17,y=-42,z=8},q={x=.5,y=-.5,z=.5,w=.5}},
    r={p={x=-7,y=33,z=-6},q={x=0,y=0,z=.6,w=.8}}}
local function key(name,i,side) return name.."_0"..i.."_"..side end
for side,frame in pairs(frames) do
    local arm=rig[side]
    local function pos(x,y,z) return G.place(frame,{p={x=x,y=y,z=z},q=I}) end
    arm.hand=pos(-4,0,0)
    arm.last={hand=arm.hand}
    arm.edge=G.axes(frame.q).up
    for name,row in pairs(geometry) do
        -- The right reference hand starts curled and fanned. Its fitted
        -- chain should still mirror the straight left reference.
        local x,y,z=row[1],row[2],row[3]
        for i=1,3 do
            local k=key(name,i,side)
            local j=pos(x,side=="l" and y or -y,z)
            j.transform={Translation={},Rotation={}}
            j.key=k
            rig.keys[k]=j
            local a=side=="r" and i*(name=="thumb" and -.9 or .5) or 0
            local b=side=="r" and .04*row[3] or 0
            local d=row[i+3] or 0
            x=x+d*math.cos(a)*math.cos(b)
            y=y+d*math.sin(a)*math.cos(b)
            z=z+d*math.sin(b)
        end
    end
    arm.finger=rig.keys[key("middle",1,side)]
end
local function prepare() G.prepare(rig,function(k) return rig.keys[k] end) end
prepare()
local function plan(side,r,face,blend,contact)
    local alt={profile={radius=r},axis=face,blend=blend or 1,
        forePose=face=="cup" and "cup" or G.foreStyle(r)}
    if face=="cup" then alt.cup={} end
    local arm=rig[side]
    local p=G.fore(G.plan(arm,.78,{index=.72,thumb=true},.1,true),alt)
    local fitted=F.fit(p,arm,side,alt,contact)
    local nodes=G.shape(arm,side,fitted)
    local tips={}
    for _,v in ipairs(nodes) do tips[v.name]=v end
    return fitted,tips,nodes
end
"""


class GripFingers(unittest.TestCase):
    def run_lua(self, code):
        lua = LuaRuntime(unpack_returned_tuples=True)
        for path in (OLD / "grasp.lua", OLD / "support.lua", SCRIPTS / "grip_fingers.lua"):
            lua.globals().package.loaded[path.stem] = lua.execute(path.read_bytes())
        return lua.execute(RIG + code)

    def test_akm_contact_is_on_visible_blade_in_both_hands(self):
        self.run_lua(r"""
            local function v(x,y,z) return {x=x,y=y,z=z} end
            local function point(p) return {p=p,q=I} end
            local function gap(a,b)
                return math.sqrt((a.x-b.x)^2+(a.y-b.y)^2+(a.z-b.z)^2)
            end
            local probe={field=function()end}
            local real={pin=v(.091,4.551,3.725),mag=v(.091,16.256,-2.879)}
            local names={"weapon_root","weapon_body","weapon_triger","weapon_magazine","weapon_slider"}
            local mesh={reads=0}
            function mesh:GetNumBones() return #names end
            function mesh:GetBoneName(i)
                assert(names[i+1])
                return {to_string=function()return names[i+1] end}
            end
            function mesh:GetSocketTransform(k,space)
                assert(space==2)
                self.reads=self.reads+1
                local p=k:to_string()=="weapon_magazine" and real.mag or real.pin
                return {Translation={X=p.x,Y=p.y,Z=p.z}}
            end
            local function bind(muzzle)
                local c=math.sqrt(.5)
                local a={socket={p=v(.08,muzzle,7.48),q={x=0,y=0,z=c,w=c}}}
                a.fit=S.fit(G,G.equippedFit(rig),a.socket,"FPP")
                F.bind(S,a,probe,{},mesh,"WP_AKM_C",rig)
                return a
            end
            local a=bind(76.13)
            assert(a.gripKey=="weapon_triger" and a.indexRest and #a.bones==#names)
            assert(a.bones[4]=="weapon_magazine" and a.bones[5]=="weapon_slider")
            assert(gap(a.magPoint,G.place(a.fit,point(real.mag)).p)<1e-5)
            local reads=mesh.reads
            for _,side in ipairs({"r","l"}) do
                local arm=rig[side]
                local model=S.world(a,G,frames[side],side)
                local prior=1
                for _,input in ipairs({0,.5,1}) do
                    local raw=F.index(arm,side,a,input)
                    local plan=G.plan(arm,1,{index=raw},.1,true)
                    local nearest=math.huge
                    for _,p in ipairs(G.shape(arm,side,plan)) do
                        if p.name=="index" then
                            local pad=G.relative(model,G.place(frames[side],point(p))).p
                            -- SK_AKM blade surface near the contact point,
                            -- independent of the hinge and virtual pivot.
                            local face=v(math.max(-.49,math.min(.49,pad.x)),.173,-1.30)
                            nearest=math.min(nearest,gap(pad,face)-p.r)
                        end
                    end
                    assert(nearest>-.1 and nearest<.24 and nearest<prior,nearest)
                    prior=nearest
                end
                local other=side=="r" and "l" or "r"
                local transfer=S.receive(a,G,model,other)
                assert(gap(S.world(a,G,transfer,other).p,model.p)<1e-5)
            end
            assert(mesh.reads==reads)
            local unknown=bind(73)
            assert(not unknown.indexRest and gap(unknown.landmark,real.pin)<1e-5)
        """)

    def test_fixed_blade_does_not_change_native_bone_numbers_or_pass_fake_key_to_engine(self):
        self.run_lua(r"""
            local keys={"weapon_root","weapon_body","weapon_pompa","weapon_bullet","weapon_bolt"}
            local mesh={}
            function mesh:GetNumBones() return #keys end
            function mesh:GetBoneName(i)
                assert(keys[i+1])
                return {to_string=function()return keys[i+1] end}
            end
            function mesh:GetSocketTransform(k,space)
                assert(k:to_string()=="weapon_pompa" and space==2)
                return {Translation={X=2.57,Y=-5,Z=37}}
            end
            local a={socket={p={x=2.61,y=-9.69,z=83.43},q={x=-.5,y=.5,z=-.5,w=-.5}}}
            a.fit=S.fit(G,G.equippedFit(rig),a.socket,"FPP")
            F.bind(S,a,{field=function()end},{},mesh,"WP_ShotgunRemington_C",rig)
            assert(a.gripKey=="surface_trigger" and a.indexRest)
            assert(a.slideKey:to_string()=="weapon_pompa" and #a.bones==#keys)
            for i,k in ipairs(keys) do assert(a.bones[i]==k) end
        """)

    def test_primary_index_meets_trigger_and_leaves_spin_and_unmarked_grips_unchanged(self):
        self.run_lua(r"""
            for _,side in ipairs({"r","l"}) do
                local arm=rig[side]
                local pin=G.triggerPivot(arm,side)
                local function padError(amount)
                    local q=G.plan(arm,1,{index=amount},.1,true)
                    local err=math.huge
                    for _,p in ipairs(G.shape(arm,side,q)) do
                        if p.name=="index" then
                            err=math.min(err,math.sqrt((p.x-pin.x+.1)^2+(p.y-pin.y)^2+(p.z-pin.z+1.25)^2))
                        end
                    end
                    return err
                end
                assert(padError(0)>.9)
                for _,name in ipairs({"weapon_triger","weapon_trigger","trigger"}) do
                    local alt={gripKey=name,landmark=pin}
                    local rest=padError(F.index(arm,side,alt,0))
                    local half=padError(F.index(arm,side,alt,.5))
                    assert(rest>.18 and rest<.32 and half<rest and half>.1)
                    assert(padError(F.index(arm,side,alt,1))<.01)
                end
                assert(F.index(arm,side,{},.35)==.35)
                assert(F.index(arm,side,{landmark=pin,gripKey="magazine"},0)==0)
            end
        """)

    def test_profiles_and_mirrored_hands(self):
        self.run_lua(r"""
            local n=0
            for class,profile in pairs(S.profiles) do
                local m=profile.mount or profile
                for _,face in ipairs({"under","side","upper","vertical","angled"}) do
                    local r=m.radius
                    local left,l=plan("l",r,face)
                    local right,t=plan("r",r,face)
                    assert(left.assist==1 and right.assist==1 and rig.l.supportFit)
                    local pad=G.foreCenter(rig.r,"r",r)
                    for finger in pairs(geometry) do
                        local p,q=t[finger],l[finger]
                        assert(math.abs(p.x-q.x)+math.abs(p.y+q.y)+math.abs(p.z-q.z)<1e-5)
                        local err=math.abs(math.sqrt((p.x-pad.x)^2+(p.y-pad.y)^2)-r)
                        assert(err<.05,class.." "..face.." "..finger.." "..err)
                    end
                    assert(t.thumb.x<pad.x and t.middle.x>pad.x)
                    assert(t.index.z>t.middle.z+2 and t.middle.z>t.ring.z+2 and t.ring.z>t.pinky.z+1.6)
                    assert(t.index.z-t.pinky.z<7.6)
                    n=n+1
                end
            end
            assert(n>=140)
        """)

    def test_radius_changes_are_continuous(self):
        self.run_lua(r"""
            local previous
            for ri=300,580,5 do
                local r=ri/100
                local _,tips,nodes=plan("l",r,"under")
                local pad=G.foreCenter(rig.l,"l",r)
                assert(tips.thumb.x<pad.x and tips.middle.x>pad.x)
                for _,p in ipairs(nodes) do
                    if p.name~="palm" then
                        assert(math.sqrt((p.x-pad.x)^2+(p.y-pad.y)^2)>r-.25)
                    end
                end
                if previous then
                    for finger in pairs(geometry) do
                        local p,q=tips[finger],previous[finger]
                        assert((p.x-q.x)^2+(p.y-q.y)^2+(p.z-q.z)^2<.2^2)
                    end
                end
                previous=tips
            end
        """)

    def test_reload_and_missing_bones(self):
        self.run_lua(r"""
            local arm=rig.l
            local original=arm.digits[1][1].fore
            local p=plan("l",4,"under")
            for _,kind in ipairs({"fist","pinch","top","side","carry","shell","twirl","magazine"}) do
                local t={free="l",grasp=kind,weight=1}
                local reload=G.support(p,t,"l")
                assert(F.fit(reload,arm,"l",{}).gesture==kind)
            end
            assert(original==arm.digits[1][1].fore)
            local trigger=G.plan(arm,1,{index=.95},.1,true)
            assert(not F.fit(trigger,arm,"l",{profile={radius=4}}).gesture)
            rig.keys[key("pinky",3,"l")]=nil
            prepare()
            local fallback=plan("l",4,"under")
            assert(fallback.gesture=="fore")
            assert(F.fit(.78,nil,"l",{})==.78)
        """)

    def test_blending_cache_and_contact(self):
        self.run_lua(r"""
            local arm=rig.l
            local half=plan("l",4,"under",.5)
            assert(half.assist==.5)
            local p,tips,nodes=plan("l",4,"under")
            G.flex(rig,"l",p,.1)
            local n,cache=rig.mesh.writes,arm.supportFit
            for i=1,50 do
                local nextPlan,_,nextNodes=plan("l",4,"under")
                G.flex(rig,"l",nextPlan,.1)
                assert(nextNodes==nodes and rig.mesh.writes==n and arm.supportFit==cache)
            end
            local pad=G.foreCenter(arm,"l",3.7)
            local contact={face="upper",radius=3.7,pad=pad,side="l"}
            -- Two replans before the next visible frame must invalidate
            -- the prior pose even when the analog squeeze stays fixed.
            plan("l",4,"vertical")
            local other,t=plan("l",4,"under",1,contact)
            G.flex(rig,"l",other,.1)
            assert(rig.mesh.writes==n+15 and arm.supportFit.face=="upper")
            assert(math.abs(t.thumb.z-tips.thumb.z)>.1)
            local right=plan("r",4,"side",1,contact)
            G.flex(rig,"r",right,.1)
            assert(rig.r.supportFit.face=="side" and rig.r.supportFit.r==4)
            assert(arm.supportFit.face=="upper" and arm.supportFit.r==3.7)
            -- Verify written knuckles, not only the cached collision nodes.
            for _,chain in ipairs(arm.digits) do
                local transforms=rig.mesh[chain[3].key]
                local q,p=transforms.Rotation,transforms.Translation
                assert(math.abs(q.X^2+q.Y^2+q.Z^2+q.W^2-1)<1e-5)
                local joint=G.relative(frames.l,{p={x=p.X,y=p.Y,z=p.Z},q=I}).p
                local tip=t[chain.name]
                local d=math.sqrt((tip.x-joint.x)^2+(tip.y-joint.y)^2+(tip.z-joint.z)^2)
                assert(d>.8 and d<2)
            end
            prepare()
            local new=plan("l",4,"under")
            assert(arm.supportFit.digits==arm.digits and new.assist==1)
        """)

    def test_inserted_magazine_uses_identical_pocket_on_both_hands(self):
        self.run_lua(r"""
            for _,side in ipairs({"l","r"}) do
                for _,kind in ipairs({"short","long","box","curved"}) do
                    local pocket=G.reloadPocket(side,kind)
                    local contact={magazine=true,magPose=pocket.gesture,side=side,radius=3.6,pad=pocket.p,face="vertical"}
                    local pose,t=plan(side,4,"vertical",.5,contact)
                    assert(pose.gesture==pocket.gesture and math.abs(pose.assist-.5)<.001)
                    local closed,tips=plan(side,4,"vertical",1,contact)
                    assert(closed.assist==1 and closed.gesture==pocket.gesture)
                    for name in pairs(geometry) do assert(t[name] and tips[name]) end
                    local release=plan(side,4,"vertical",1)
                    assert(release.gesture~=pocket.gesture)
                end
            end
        """)

    def test_pistol(self):
        self.run_lua(r"""
            for _,side in ipairs({"l","r"}) do
                local arm=rig[side]
                local fit,t=plan(side,3.4,"cup")
                assert(arm.supportFit.face=="cup")
                local original=G.plan(arm,.78,{index=.72,thumb=true},.1,true)
                original.gesture,original.assist="cup",1
                local old={}
                for _,v in ipairs(G.shape(arm,side,original)) do old[v.name]=v end
                assert(t.thumb.z<old.thumb.z)
                for _,finger in ipairs({"middle","ring","pinky","index"}) do
                    assert(t[finger].x<old[finger].x-.2)
                end
                assert(t.index.z-t.pinky.z<old.index.z-old.pinky.z)
            end
        """)


if __name__ == "__main__":
    unittest.main()
