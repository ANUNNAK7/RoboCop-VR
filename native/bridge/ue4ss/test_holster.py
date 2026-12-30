"""Replay both slot gestures with the same input paths and meshes as weapon.lua."""
import unittest

import test_weapon as fixture


SCENE = """
local function obj()
    return {IsValid=function()return true end,GetAddress=function(self)return self end}
end
function FName(k)return k end
function v(x,y,z)return {x=x,y=y,z=z} end
local m=obj()
local anchors={pelvis={0,0,100},thigh_r={0,9,100},calf_r={0,9,60},
    weapon_leg={-8,16,95},thigh_weapon_slide={-8,16,65},
    thigh_open_side_01_move={0,10,90},thigh_open_front={0,12,93},
    thigh_open_side_02_rotate={2,12,89},thigh_open_side_03_move={-3,11,89},
    thigh_open_side_04_rotate={-3,12,89},thigh_open_side_05={-3,12,88}}
local keys={}
for name in pairs(anchors) do keys[name]=name end
function m:GetBoneTransformByName(k,space)
    local p=assert(anchors[k])
    assert(space==1)
    local sn=k=="weapon_leg" and math.sin(.28) or 0
    return {Translation={X=p[1],Y=p[2],Z=p[3]},
            Rotation={X=0,Y=0,Z=sn,W=math.sqrt(1-sn*sn)},Scale3D={X=1,Y=1,Z=1.01}}
end
writes,added,calls=0,0,0
bones={}
function m:SetBoneTransformByName(k,t,space)
    assert(anchors[k] and space==1 and t.Scale3D.Z==1.01)
    assert(k~="pelvis" and k~="calf_r" and k~="thigh_r")
    writes=writes+1
    bones[k]=t
    if k=="thigh_weapon_slide" then slide=t.Translation.Y end
end
local actor=obj()
function actor:AddComponentByClass()
    added=added+1
    error("holster may only use the avatar skeleton")
end
function closed()
    for k,t in pairs(bones) do
        local p=anchors[k]
        near(t.Translation.X,p[1])
        near(t.Translation.Y,p[2])
        near(t.Translation.Z,p[3])
        near(t.Rotation.Z,k=="weapon_leg" and math.sin(.28) or 0)
    end
    assert(added==0)
end
CTX.body.mesh=m
CTX.body.actor=actor
CTX.body.digits=CTX.digits
CTX.digits.keys=keys
CTX.body.bind.rightAxis=v(0,1,0)
CTX.body.bind.head=v(0,0,170)
CTX.bodyYaw=0
CTX.hide=function(mesh)
    assert(mesh==PAWN.Weapon.WeaponMesh)
    C.hidden=C.hidden+1
    return true
end
CTX.eyes={v(200,100,180),nil,nil,v(215,70,152),v(225,125,155)}
P.preview,P.armInput,P.rightGrip,P.token=false,true,0,77
local pc=obj()
function pc:IsLocalPlayerController()return true end
function pc:IsLookInputIgnored()return false end
function pc:GetViewTarget()return PAWN end
CTX.s.pc,PAWN.Controller=pc,pc
local slot=PAWN.WeaponComponent
function slot:IsEquipingWeapon()return busy end
function slot:IsReloading()return reload end
function slot:IsShooting()return shooting end
function PAWN:NextWeapon()calls=calls+1 end
local auto=PAWN.Weapon
local rifle=setmetatable(obj(),{__index=auto})
function equip(toAK)
    model=toAK and "WP_AKM_C" or "WP_BerettaAuto9_C"
    PAWN.Weapon=toAK and rifle or auto
end
function hip()CTX.eyes[5]=v(196,125,105) end
function shoulder()CTX.eyes[5]=v(185,121,170) end
function away()CTX.eyes[5]=v(231,111,156) end
function open()hip();P.rightTrigger=1;return tick(25) end
function begin(ak)
    equip(ak)
    assert(not tick(3),log)
end
function afterScene(side,class)
    CTX.s.worldId,CTX.s.pawnId=81,15
    CTX.resumeGrip={side=side,class=class or model,world=81,pawn=15,token=P.token,untilNs=P.ns+2000000000}
    return CTX.resumeGrip
end
"""


MURPHY = """
CTX.s.murphy=true
model="WP_SigSauer_MetaHuman_C"
muzzlePoint={X=-.07,Y=17.89,Z=7.77}
function belt()
    H.right.hand.p=v(-22,-7,112)
    CTX.eyes[5]=v(180,94,123)
end
"""


class Holster(unittest.TestCase):
    setUp = fixture.Weapon.setUp
    tearDown = fixture.Weapon.tearDown

    def replay(self, steps):
        self.run_lua(SCENE + steps)

    def test_scene_returns_same_grip_without_slot_change_or_trigger_edge(self):
        self.replay("""
            for _,ak in ipairs({false,true}) do
                for _,side in ipairs({"r","l"}) do
                    W.reset();equip(ak)
                    P.rightGrip,P.leftGrip=side=="r" and .43 or 0,side=="l" and .43 or 0
                    P.rightTrigger,P.leftTrigger=side=="r" and .81 or 0,side=="l" and .81 or 0
                    local back=afterScene(side)
                    local before=C.spawns
                    assert(not tick() and not back.done)
                    local w=assert(tick(),log)
                    assert(back.done and w.held and w.side==side and not w.docked)
                    assert(w.alt.taken and w[side].index==0 and not w.fromSlot and not w.spinning)
                    assert(C.spawns==before+1 and calls==0)
                    local arm=side=="r" and H.right or H.left
                    local start=w.palm.p.x
                    for i=1,20 do
                        arm.hand.p.x=arm.hand.p.x+.8
                        assert(tick()==w and w.side==side and w[side].index==0 and w.held)
                    end
                    assert(w.palm.p.x>start+14)
                    arm.hand.p.x=arm.hand.p.x-16
                    P.leftTrigger,P.rightTrigger=0,0
                    tick()
                    if side=="r" then P.rightTrigger=1 else P.leftTrigger=1 end
                    assert(tick()==w and w[side].index==1)
                    P.rightTrigger,P.leftTrigger,P.leftGrip,P.rightGrip=0,0,0,0
                    assert(not tick().held and not w.docked)
                    assert(not tick(8).held and C.spawns==before+1 and calls==0)
                end
            end
        """)

    def test_relaxed_hand_has_two_seconds_after_body_returns(self):
        self.replay("""
            equip(false);afterScene("l")
            local w=assert(tick(193),log)
            assert(w.side=="l" and w.held and not w.alt.taken and not w.docked)
            P.leftGrip=1
            assert(tick(30)==w and w.side=="l" and w.held and w.alt.taken)
            W.reset();P.leftGrip=0
            afterScene("r")
            w=assert(tick(180),log)
            assert(w.held and not w.alt.taken)
            tick(40)
            assert(w.docked and not w.held and not w.shown and calls==0)
            W.reset();equip(true);afterScene("l")
            local rifle=assert(tick(175),log)
            assert(rifle.held and rifle.side=="l" and not rifle.alt.taken)
            P.leftGrip=1
            assert(tick(55).held and rifle.alt.taken and rifle.side=="l")
        """)

    def test_scene_waits_for_same_equipped_weapon_and_real_wrist(self):
        self.replay("""
            equip(false)
            local back=afterScene("l","WP_AKM_C")
            P.leftGrip=1
            assert(not tick(10) and C.spawns==0 and not back.done)
            equip(true)
            busy=true;assert(not tick(7))
            busy=false;noWeapon=true;assert(not tick(7))
            noWeapon=false;P.leftLost=true;assert(not tick(7))
            P.leftLost=false;CTX.blockDraw="l";assert(not tick(7))
            CTX.blockDraw=nil
            function slot:GetCurrentWeapon(empty)assert(empty==false);return self.active end
            slot.active=auto
            assert(not tick(7) and calls==0 and C.spawns==0 and not back.done)
            slot.active=PAWN.Weapon
            local w=assert(tick(5),log)
            assert(w.held and w.side=="l" and back.done and w.actor==PAWN.Weapon)
            assert(calls==0 and C.spawns==1)
        """)

    def test_empty_scene_keeps_rifle_hidden_until_shoulder_or_holster_draw(self):
        self.replay("""
            equip(true)
            local empty=afterScene(false)
            P.rightGrip=1
            assert(not tick(20) and empty.done and calls==0 and C.spawns==0 and C.hidden==20)
            P.rightGrip=0;tick(4);P.rightGrip=1
            assert(not tick(18) and calls==0)
            P.rightGrip=0;shoulder();tick(4);P.rightGrip=1
            local w=assert(tick(6),log)
            assert(w.held and w.class=="WP_AKM_C" and calls==0)
            W.reset();away();P.rightGrip=0
            equip(false);empty=afterScene(false)
            assert(not tick(10) and empty.done)
            w=assert(open(),log)
            assert(w.docked and not w.held)
            P.rightGrip=1
            assert(tick(24).held and w.side=="r" and calls==0)
        """)

    def test_resume_cancelled_on_new_session_map_or_pawn(self):
        self.replay("""
            for _,k in ipairs({"token","world","pawn","untilNs"}) do
                W.reset();equip(false)
                local stale=afterScene("r")
                stale[k]=1
                assert(not tick(10) and stale.done and calls==0)
            end
        """)

    def test_murphy_after_scene_keeps_belt_or_returns_left_sig(self):
        self.replay(MURPHY + """
            local empty=afterScene(false)
            local w=assert(tick(15),log)
            assert(empty.done and not w.held and w.docked and w.shown)
            belt();P.rightGrip=1
            assert(tick(20).held and w.side=="r")
            W.reset();away();P.rightGrip=0;P.leftGrip=1
            local back=afterScene("l")
            w=assert(tick(10),log)
            assert(back.done and w.held and not w.docked and w.side=="l" and calls==0)
            assert(w.class=="WP_SigSauer_C" and w.nativeClass==back.class)
        """)

    def test_murphy_stows_the_same_sig_in_the_uniform_without_powered_panels(self):
        self.replay(MURPHY + """
            local w=assert(tick(3),log)
            assert(w.held and w.side=="r" and w.actor==PAWN.Weapon)
            P.rightGrip=1
            tick(10)
            belt()
            tick(8)
            P.rightGrip=0
            assert(tick(16)==w and w.docked and not w.held and w.shown,log)
            -- Tip sits in the tapered lower pocket while the grip clears
            -- the 111.8 cm rim. Local +Y is the SIG's muzzle axis.
            near(w.pose.p.x,180.6);near(w.pose.p.y,94.3);near(w.pose.p.z,123)
            assert(w.dir.z<-.99 and w.muzzle.x>178 and w.muzzle.x<180)
            assert(w.muzzle.y>100 and w.muzzle.y<103 and w.muzzle.z>104 and w.muzzle.z<107)
            P.rightGrip=1
            assert(tick(3)==w and w.held and w.side=="r" and w.pose.p.z>128 and w.dir.z<-.99)
            tick(18)
            assert(not w.fromSlot and not w.spinning and not w.docked)
            assert(C.spawns==1 and calls==0 and writes==0 and added==0)
            assert(not CTX.hip.hip.open and not CTX.hip.opened)
        """)

    def test_murphy_grace_belt_follows_uniform_and_recovery_requires_new_squeeze(self):
        self.replay(MURPHY + """
            local w=assert(tick(180),log)
            assert(w.held and not w.alt.taken)
            tick(42)
            assert(w.docked and w.shown)
            H.yaw=-90
            tick()
            near(w.pose.p.x,194.3);near(w.pose.p.y,119.4);near(w.pose.p.z,123)
            shoulder();P.rightGrip=1;tick(8)
            hip();tick(8)
            assert(w.docked and calls==0)
            P.rightGrip=0;tick()
            CTX.blockDraw="r";P.rightGrip=1;tick()
            CTX.blockDraw=nil;tick()
            assert(w.docked)
            P.rightGrip=0;tick()
            P.rightTrigger=1;P.rightGrip=1;tick(22)
            assert(w.held and w.r.index==0 and not w.spinning)
            P.rightTrigger=0;tick()
            P.rightTrigger=1;tick()
            assert(w.r.index==1)
            away();P.rightTrigger=0;P.rightGrip=0;tick(8)
            assert(w.sim.mode=="free" and not w.docked)
            hip();P.rightGrip=1;tick(18)
            assert(w.held and w.side=="r" and C.spawns==1 and calls==0)
            assert(writes==0 and added==0)
        """)

    def test_murphy_dlc_sig_while_robocop_inventory_stays_disabled(self):
        self.replay(MURPHY + """
            noWeapon=true
            function slot:HasWeaponEquipped()return false end
            function slot:GetCurrentWeapon(empty)assert(empty==false);return self.current end
            local sig=setmetatable({bHidden=false},{__index=auto})
            PAWN.Weapon=sig
            PAWN.bInputEnabled=true
            assert(not tick(4))
            slot.current=sig
            sig.bHidden=true
            assert(not tick(4))
            sig.bHidden=false
            local w=assert(tick(4),log)
            assert(w.held and w.side=="r" and w.actor==sig)
            P.rightGrip=1
            tick(12);belt();P.rightGrip=0;tick(21)
            assert(w.docked)
            P.rightGrip=1;tick(20)
            assert(w.held and not w.docked)
            PAWN.bInputEnabled=false
            assert(not tick(20))
        """)

    def test_murphy_stowed_sig_survives_short_pose_loss_only_in_this_session(self):
        self.replay(MURPHY + """
            local w=assert(tick(225),log)
            assert(w.docked)
            W.suspend()
            W.reset()
            P.ns=P.ns+220000000
            w=assert(tick(5),log)
            assert(w.docked and not w.held and not w.fromSlot,log)
            belt()
            P.rightGrip=1
            tick(21)
            assert(w.held and w.side=="r" and not w.docked)
            P.rightGrip=0
            tick(21)
            assert(w.docked)
            W.reset()
            P.token=78
            w=assert(tick(5),log)
            assert(w.held and not w.docked)
            tick(225)
            W.reset()
            P.ns=P.ns+3000000000
            assert(tick(4).held,log)
        """)

    def test_murphy_cross_draw_return_and_no_robot_shoulder(self):
        self.replay(MURPHY + """
            local w=assert(tick(225),log)
            assert(w.docked and not w.held)
            shoulder()
            P.rightGrip=1
            tick(12)
            assert(w.docked and calls==0)
            P.rightGrip=0
            away()
            CTX.eyes[4]=v(180,94,123)
            H.left.hand.p=v(-22,-7,112)
            P.leftLost=true
            P.leftGrip=1
            tick(5)
            P.leftLost=false
            tick(5)
            assert(w.docked)
            P.leftGrip=0
            tick(4)
            P.leftGrip=1
            tick(23)
            assert(w.held and w.side=="l" and not w.docked,log)
            P.leftGrip=0
            tick(25)
            assert(w.docked and not w.held and w.actor==PAWN.Weapon,log)
            assert(C.spawns==1 and calls==0)
        """)

    def test_murphy_belt_reaches_real_hip_while_looking_down(self):
        self.replay(MURPHY + """
            -- L04 officer replay. A steep nod moves the visible uniform
            -- 26 cm behind the eye, the real hand stays at the right hip.
            local notices={}
            print=function(x)
                log=x
                if x:find("Murphy release") then notices[#notices+1]=x end
            end
            local function setup(yaw)
                local a=math.rad(yaw)
                local function world(f,r,z)
                    return v(-307.09+f*math.cos(a)-r*math.sin(a),
                             388.49+f*math.sin(a)+r*math.cos(a),168.37+z)
                end
                H.yaw=yaw-90
                H.origin=world(-22.4,0,-168.37)
                CTX.eyes[1]=world(0,0,0)
                H.right.hand.p=v(-23.5,16.9,107.37)
                CTX.eyes[5]=world(-5.5,23.5,-61)
                return world
            end
            local world=setup(-13.5)
            P.rightGrip=1
            local w=assert(tick(28),log)
            P.rightGrip=0;tick(18)
            assert(w.docked and w.shown and not w.held and #notices==1,log)
            assert(notices[1]:find("gun=") and notices[1]:find("belt=") and notices[1]:find("d=23."))
            local slot=world(-28.1,19.4,-55.37)
            near(w.pose.p.x,slot.x);near(w.pose.p.y,slot.y)
            for _,yaw in ipairs({-13.5,79,167}) do
                world=setup(yaw)
                tick(2)
                P.rightGrip=1;tick(21)
                assert(w.held and not w.docked)
                CTX.eyes[5]=world(-6,29,-76)
                P.rightGrip=0;tick(18)
                assert(w.docked)
                for _,miss in ipairs({world(-7,1,-61),world(20,25,-61),world(-5,25,-31)}) do
                    CTX.eyes[5]=miss
                    P.rightGrip=1;tick(2)
                    assert(w.docked)
                    P.rightGrip=0;tick(2)
                end
            end
            assert(#notices==4 and C.spawns==1 and calls==0)
        """)

    def test_murphy_respects_story_lock_and_busy_hand(self):
        self.replay(MURPHY + """
            noWeapon=true
            assert(not tick(10) and C.spawns==0)
            noWeapon=false
            CTX.blockDraw="r"
            local w=assert(tick(3),log)
            assert(w.docked and not w.held)
            belt();CTX.blockDraw=nil
            busy=true;P.rightGrip=1;tick(6)
            busy=false;tick(4)
            assert(w.docked and not w.held)
            P.rightGrip=0;tick()
            P.rightGrip=1;tick(20)
            assert(w.held and calls==0 and writes==0)
        """)

    def test_shell_before_carriage_and_socket(self):
        self.replay("""
            begin(false)
            hip()
            P.rightTrigger=1
            tick(3)
            assert(bones.thigh_open_side_02_rotate.Rotation.Z>0)
            assert(bones.thigh_open_side_04_rotate.Rotation.Z<0)
            assert(bones.thigh_open_front.Translation.X>0)
            near(slide,16)
            near(bones.weapon_leg.Translation.Y,16)
            local w=assert(tick(2),log)
            assert(slide>16)
            near(bones.weapon_leg.Translation.X,-8)
            for i=1,16 do
                local previous=slide
                w=assert(tick(),log)
                assert(slide>=previous)
                local a,b=bones.weapon_leg.Translation,bones.thigh_weapon_slide.Translation
                near(a.X,b.X)
                near(a.Y,b.Y)
                near(a.Z-b.Z,30)
                near(a.X+200,w.pose.p.x)
                near(a.Y+100,w.pose.p.y)
                near(a.Z+10,w.pose.p.z)
                near(w.pose.q.z,math.sin(.28))
            end
            near(w.pose.p.x,201)
            near(w.pose.p.y,129.2)
            near(w.pose.p.z,108)
            away()
            tick(22)
            near(slide,16)
            assert(bones.thigh_open_side_01_move.Translation.X>0)
            tick(5)
            closed()
        """)

    def test_partial_open_resets_when_tracking_or_story_control_is_lost(self):
        for interrupt in ("P.armInput=false", "noWeapon=true", "CTX.dt=.18", "W.reset()"):
            with self.subTest(interrupt=interrupt):
                self.replay("""
                    begin(false)
                    hip()
                    P.rightTrigger=1
                    local w=assert(tick(10),log)
                    assert(w.docked and slide>16)
                    """ + interrupt + """
                    tick()
                    closed()
                    W.reset()
                    CTX.dt,P.rightTrigger,P.armInput,noWeapon=.01,0,true,false
                """)

    def test_missing_bones_preserve_draw_without_placeholder_mesh(self):
        for missing in ("keys.weapon_leg=nil", "keys.thigh_weapon_slide=nil", "CTX.digits.keys={}"):
            with self.subTest(missing=missing):
                self.replay(missing + """
                    begin(false)
                    CTX.eyes[5]=v(196,123,90)
                    P.rightTrigger=1
                    local w=assert(tick(25),log)
                    assert(w.docked and not w.held and added==0)
                    P.rightGrip=1
                    tick(21)
                    assert(w.held and not w.fromSlot and w.r.index==0,log)
                    W.reset()
                    closed()
                    P.rightTrigger,P.rightGrip=0,0
                """)

    def test_open_tray_follows_moving_leg(self):
        self.replay("""
            local gait={}
            CTX.body.gait=gait
            begin(false)
            local w=assert(open(),log)
            assert(w.docked and added==0)
            local original,panel=w.pose.p,slide
            local s,c=math.sin(.13),math.cos(.13)
            -- The same component-space rotation about thigh_r as gait.lua.
            gait.delta={x=math.sin(.065),y=0,z=0,w=math.cos(.065)}
            gait.shift=v(0,9-9*c+100*s,100-9*s-100*c)
            tick()
            local moved=9+(original.y-100-9)*c-(original.z-10-100)*s+100
            assert(math.abs(w.pose.p.y-moved)<.001 and slide>panel+2,log)
            near(bones.weapon_leg.Translation.Y,w.pose.p.y-100)
            local count=writes
            tick(6)
            assert(writes==count)
            gait.delta,gait.shift=nil,nil
            tick()
            assert(math.abs(w.pose.p.y-original.y)<.001 and math.abs(slide-panel)<.001,log)
            assert(added==0 and bones.weapon_leg.Rotation.X==0)
            W.reset()
        """)

    def test_late_samples_and_reacquisition_preserve_the_drawn_pistol(self):
        self.replay("""
            begin(false)
            local w=assert(open(),log)
            P.rightTrigger,P.rightGrip=0,1
            tick(21)
            away()
            tick(27)
            local hipState=CTX.hip
            assert(w.held and not w.docked)
            for _,dt in ipairs({.08,.033,.1,.036,.12,.02}) do
                CTX.dt=dt
                H.right.hand.p.x=H.right.hand.p.x+2
                local x=w.palm.p.x
                assert(tick()==w and w.held and not w.docked and CTX.hip==hipState,log)
                near(w.palm.p.x,x+2)
            end
            W.suspend()
            W.suspend()
            hip()
            P.rightTrigger,P.leftGrip,P.turn=1,1,1
            H.left.hand.p=H.right.hand.p
            assert(tick()==w and w.held and w.side=="r" and not w.supported and not w.spinning,log)
            assert(CTX.hip==hipState and not CTX.hip.opened and C.spawns==1)
            P.leftGrip,P.turn=0,nil
            tick(5)
            assert(not CTX.hip.opened and w.held and not w.docked,log)
            P.rightTrigger=0
            tick()
            P.rightTrigger=1
            assert(tick()==w and CTX.hip.opened and w.r.index==0,log)
        """)

    def test_return_interpolates_and_clears_carry_grip(self):
        self.replay("""
            begin(false)
            local w=assert(open(),log)
            P.rightTrigger=0
            P.rightGrip=1
            tick(21)
            away()
            tick(27)
            hip()
            tick(2)
            P.rightTrigger=1
            w.carry={side="r",link=require("grasp").relative(w.r,w.palm)}
            tick()
            assert(not CTX.hip.opened and w.r.index==0,log)
            P.rightTrigger=0
            tick()
            w.carry=nil
            P.rightTrigger=1
            tick(21)
            assert(CTX.hip.opened and w.held and slide>28,log)
            w.contact,w.carry={},{side="r"}
            local handX=w.pose.p.x
            P.rightGrip,P.rightTrigger=0,0
            tick()
            assert(w.docked and not w.held and not w.carry and not w.contact,log)
            assert(w.pose.p.x<handX and w.pose.p.x>201 and w.stowFrom)
            tick(12)
            assert(not w.stowFrom)
            near(w.pose.p.x,201)
            near(w.pose.p.y,129.2)
        """)

    def test_authored_panels_mask_and_stow(self):
        self.replay("""
            begin(false)
            hip()
            assert(not tick(20) and added==0 and writes==0)
            local w=assert(open(),log)
            assert(w.docked and not w.held and added==0 and slide>28 and calls==0,log)
            local saved=writes
            tick(12)
            assert(saved==writes)
            P.rightGrip=1
            tick(20)
            assert(w.held and w.r.index==0 and not w.fromSlot,log)
            away()
            tick(27)
            assert(w.r.index==0 and slide==16)
            P.rightTrigger=0
            tick()
            hip()
            tick(2)
            P.rightTrigger=1
            tick(21)
            assert(w.held and w.r.index==0 and slide>28,log)
            P.rightTrigger=0;tick();P.rightTrigger=1;tick()
            assert(w.r.index==1,log)
            P.rightGrip,P.rightTrigger=0,0
            tick(3)
            assert(w.docked and not w.held,log)
            away()
            assert(not tick(30) and slide==16 and calls==0)
            open()
            assert(added==0)
            W.reset()
            closed()
        """)

    def test_delayed_inventory_and_quick_return(self):
        self.replay("""
            begin(false)
            shoulder()
            tick(4)
            local before=C.hidden
            P.rightGrip=1
            assert(not tick(4) and calls==1,log)
            assert(C.hidden==before+4)
            busy=true
            PAWN.Weapon=nil
            assert(not tick(5))
            assert(C.hidden==before+4)
            equip(true)
            assert(not tick(6) and calls==1)
            assert(C.hidden==before+10)
            busy=false
            local w=assert(tick(5),log)
            assert(C.hidden==before+15)
            assert(w.class=="WP_AKM_C" and w.held and calls==1,log)
            away();tick(10);P.rightGrip=0;tick(8)
            assert(not w.held)
            open()
            assert(calls==2,log)
            P.rightGrip=1
            tick(10)
            away();tick(6)
            equip(false)
            w=assert(tick(24),log)
            assert(w.auto9 and w.held and w.r.index==0 and calls==2,log)
        """)

    def test_rotated_shoulder_and_recover_equipped(self):
        self.replay("""
            begin(true)
            CTX.bodyYaw=90
            CTX.eyes[5]=v(179,85,170)
            tick(8)
            P.rightGrip=1
            local w=assert(tick(4),log)
            assert(w.held and not w.auto9 and calls==0,log)
            away();P.rightGrip=0;tick(7)
            assert(not w.held)
            CTX.eyes[5]=v(179,85,170)
            P.rightGrip=1
            tick(4)
            assert(w.held and calls==0,log)
        """)

    def test_reserved_palm_and_front_fist_cannot_draw(self):
        self.replay("""
            begin(false)
            CTX.eyes[5]=v(206,126,180)
            tick(6);P.rightGrip=1;tick(8)
            assert(calls==0,log)
            P.rightGrip=0;shoulder();tick(6)
            CTX.blockDraw="r";P.rightGrip=1;tick(8)
            assert(calls==0,log)
            CTX.blockDraw=nil;tick(4)
            assert(calls==0,log)
            P.rightGrip=0;away();tick(6)
            shoulder();tick(6);P.rightGrip=1;tick(3)
            assert(calls==1,log)
        """)

    def test_story_input_and_pause(self):
        self.replay("""
            begin(false)
            noWeapon=true
            open()
            P.rightGrip=1
            shoulder()
            assert(not tick(10) and added==0 and calls==0)
            W.reset()
            noWeapon=false
            P.armInput,P.preview=false,true
            tick(6)
            assert(calls==0)
            W.reset()
            P.armInput,P.preview,P.rightGrip,P.rightTrigger=true,false,0,0
            begin(false)
            for _,key in ipairs({"a","b","x","y"}) do
                P[key]=true
                P.rightGrip=1;tick(2)
                P[key]=false;P.rightGrip=0;tick(3)
                assert(calls==0)
            end
        """)

    def test_free_grip_keeps_auto9_in_holster_and_rifle_available(self):
        for ak in (False, True):
            with self.subTest(ak=ak):
                self.replay("begin(" + str(ak).lower() + """)
                    CTX.dt=1/64
                    for i=1,16*64 do
                        local t=i/64
                        P.y=t>1 and t<2.35
                        P.b=t>9.6 and t<9.83
                        P.rightGrip=t>2.65 and .98 or 0
                        P.leftGrip=(t>6.05 and t<8.95) and .98 or 0
                        P.rightTrigger=((t>4.65 and t<4.81) or (t>13.7 and t<13.86)) and .91 or 0
                        CTX.eyes[5]=v(241,111.5+5.5*math.sin(1.6*t),162)
                        if model=="WP_AKM_C" and t>2.2 and t<3.12 then shoulder() end
                        local w=tick()
                        if t>2.65 and """ + str(ak).lower() + """ then
                            assert(w and w.held and w.side=="r" and w.r.index==P.rightTrigger,log)
                        else assert(not w,log) end
                    end
                    assert(writes==0 and calls==0 and added==0)
                    W.reset()
                """)


if __name__ == "__main__":
    unittest.main()
