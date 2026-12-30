"""UE4SS palm sweeps, real grasp planning and contact/weapon priority without a game."""
import unittest

if __package__:
    from . import test_hands_vr as fixtures
else:
    import test_hands_vr as fixtures


planes = r"""
hands.reset()
local G=require("grasp")
noEnemy=true
queries,boxes=0,0
local function hit(a,b,rx,ry,out)
    queries=queries+1
    local best=2
    local function try(axis,wall,r,n)
        if not wall then return end
        local u,d=a[axis]+r-wall,b[axis]-a[axis]
        if u<0 and (d<=0 or u+d<0) then return end
        local t=u>=0 and 0 or -u/d
        if t>=best then return end
        best=t
        out.Time,out.Normal,out.ImpactNormal=t,n,n
        out.bStartPenetrating,out.PenetrationDepth=u>=0,math.max(0,u)
        out.ImpactPoint=pt(a.X+(b.X-a.X)*t-r*n.X,a.Y+(b.Y-a.Y)*t-r*n.Y,a.Z+(b.Z-a.Z)*t)
    end
    try("X",wallX,rx,pt(-1,0,0))
    try("Y",wallY,ry,pt(0,-1,0))
    return best<=1
end
function server:SphereTraceSingle(w,a,b,r,c,detail,ign,debug,out)
    assert(w==pawn and ign[1]==pawn and ign[2]==owner and c==0 and not detail)
    assert(ign[3]==ignored)
    return hit(a,b,r,r,out)
end
function server:BoxTraceSingle(w,a,b,half,q,c,detail,ign,debug,out)
    assert(q.pitch~=nil and q.pitch==q.Pitch)
    boxes=boxes+1
    local x,y=math.abs(math.cos(math.rad(q.Yaw))),math.abs(math.sin(math.rad(q.Yaw)))
    return hit(a,b,half.X*x+half.Y*y,half.X*y+half.Y*x,out)
end
function digits()
    local function bind(a)
        return {hand=a.hand,finger={p=a.finger},edge=a.edge}
    end
    local d={l=bind(body.bind.left),r=bind(body.bind.right),keys={},mesh=mesh}
    function mesh:SetBoneTransformByName(k,t,space)assert(space==1)end
    for _,side in ipairs({"l","r"}) do
        for i,k in ipairs({"index","middle","ring","pinky","thumb"}) do
            for j=1,3 do
                local key=k.."_0"..j.."_"..side
                local p=d[side].hand.p
                d.keys[key]={p=v(p.x+(k=="thumb" and 3 or 11)+j*2,p.y,p.z+6-i*2.35),
                    q={x=0,y=0,z=0,w=1},key=key,transform={Translation={},Rotation={}}}
            end
        end
    end
    G.prepare(d,function(k)return d.keys[k] end)
    body.digits=d
    function flex()
        for _,id in ipairs({"l","r"}) do
            local arm=d[id]
            arm.last=id=="l" and pose.left or pose.right
            if arm.wallNs==P.ns then G.flex(d,id,arm.wallPlan,ctx.dt) end
        end
    end
end
function contact(id)
    assert(not messages:find("disabled"),messages)
    local wrist=ctx.wallWrist and ctx.wallWrist[id]
    assert(wrist,messages.." expected wall contact "..id)
    return wrist.p
end
function near(a,b,eps)assert(math.abs(a-b)<(eps or .015),a.." vs "..b)end
function looseGun()
    local q={x=0,y=0,z=0,w=1}
    local palm={p=v(30,0,126),q=q}
    return {held=false,shown=true,palm=palm,pose={p=v(34,-4,128),q=q},
        alt={fit={p=v(4,-4,2),q=q},volume={centre=0,range=80,rear=-22,
            {x0=0,x1=54,y=2.8,z0=-7,z1=8}}},
        sim={mode="free",pose=palm,v=v(0,0,0),rest=1,age=7}}
end
function asleep(w)
    local s=w.sim
    assert(s.v.x==0 and s.v.y==0 and s.v.z==0 and s.rest==1,messages)
end
"""


class NativeContact(unittest.TestCase):
    def setUp(self):
        fixtures.NativeHands.setUp(self)
        self.lua.execute(planes)

    def test_palm_stops_then_wraps_and_pulls_original_limb_through_death(self):
        self.lua.execute("""
            local G=require("grasp")
            digits()
            noEnemy=false
            pose.left.hand.p=v(16,-55,134)
            tick(40);flex()
            assert(searches==0)
            for i=1,13 do pose.left.hand.p.x=16+i*2;tick();flex() end
            assert(searches==1 and shots==0 and calls==0 and not ctx.wallHit)
            local stopped=contact("l")
            assert(stopped.x<35 and pose.left.hand.p.x==42)
            P.leftGrip=1
            tick();flex()
            near(contact("l").x,stopped.x,1.1)
            assert(ctx.handGrab=="l" and messages:find("zone=arm bone=upperarm_l"),messages)
            tick(12);flex()
            local a=body.digits.l
            local cache=a.bodyGrip
            assert(cache and cache.r==6.4 and a.wallPlan.assist==1)
            assert(a.wallPlan.gesture==cache.key and not target.sim.upperarm_l)
            local nodes=G.shape(a,"l",a.wallPlan)
            local tips={}
            for _,p in ipairs(nodes) do tips[p.name]=p end
            assert(tips.thumb.x<cache.x and tips.middle.x>cache.x)
            for _,name in ipairs({"middle","ring","pinky","index","thumb"}) do
                local p=tips[name]
                local radius=math.sqrt((p.x-cache.x)^2+(p.y-cache.y)^2)
                assert(radius>cache.r and radius<cache.r+2.9,name.." "..radius)
            end
            pose.left.hand.p.y=-59
            tick();flex()
            assert(last.Y<0 and a.bodyGrip==cache and shots==0)
            hp.Health=0
            tick(5);flex()
            assert(ctx.handGrab=="l" and not handle and a.bodyGrip==cache)
            target.rag=true;tick(2);flex()
            assert(ctx.handGrab=="l" and handle.bone=="upperarm_l" and a.bodyGrip==cache)
            pose.left.hand.p.y=-64;tick();flex()
            near(handle.target.Y,-64)
            assert(a.wallPlan.assist==1 and a.wallNs==P.ns)
            P.leftGrip=0;tick();flex()
            assert(not ctx.handGrab and not handle.c and not a.wallPlan.gesture)
            assert(not messages:find("fallback"),messages)
        """)

    def test_touch_requires_revalidated_actor_and_clear_grab_path(self):
        for event in ("occluded=true", "enemy.bHidden=true", "enemy.bArrested=true",
                      "target.gone=true", "hp.bCanHealthBeDecreased=false"):
            with self.subTest(event=event):
                self.setUp()
                self.lua.execute("""
                    digits();noEnemy=false
                    pose.left.hand.p=v(16,-55,134)
                    tick();flex()
                    pose.left.hand.p.x=40;tick();flex()
                    contact("l")
                """ + event + """
                    ;P.leftGrip=1
                    tick(7)
                    assert(not ctx.handGrab and calls==0 and shots==0 and not handle,messages)
                """)

    def test_fast_open_palm_keeps_entry_side_and_contacts_follow_bone(self):
        self.lua.execute("""
            digits();noEnemy=false
            pose.left.hand.p=v(16,-55,134)
            tick();flex()
            local reads=0
            local read=target.GetSocketLocation
            function target:GetSocketLocation(k)
                reads=reads+1
                return read(self,k)
            end
            pose.left.hand.p.x=51
            tick();flex()
            local first=contact("l")
            assert(first.x<34 and not ctx.wallHit and not ctx.handGrab)
            for i=1,12 do
                tick();flex()
                near(contact("l").x,first.x,.5)
            end
            assert(reads<12*10 and searches==1)
            enemy.x=53;tick(4);flex()
            assert(contact("l").x<first.x-2)
            pose.left.hand.p.x=17;tick();flex()
            assert(not ctx.wallWrist and shots==0 and calls==0)
        """)

    def test_dead_leg_can_be_grabbed_from_outside_and_dragged_without_overriding_right_spike(self):
        self.lua.execute("""
            digits();noEnemy=false
            hp.Health=0;target.rag=true
            pose.left.hand.p=v(20,-32,79)
            tick();flex()
            pose.left.hand.p.x=38;tick();flex()
            contact("l")
            P.leftGrip=1
            tick(12);flex()
            assert(handle.bone=="thigh_l",messages)
            assert(body.digits.l.bodyGrip.r==8.6)
            local first=handle.target.X
            pose.left.hand.p.x=32;tick()
            near(handle.target.X,first-6)
            spike()
            assert(ctx.spikeActive and ctx.handGrab=="l" and handle.bone=="thigh_l")
            assert(not ctx.wallWrist.r and shots==0 and calls==0)
            P.leftLost=true;tick()
            assert(not handle.c and not ctx.wallWrist)
        """)

    def test_auto9_free_palm_sweeps_slide_grip_and_moving_weapon(self):
        self.lua.execute("""
            local w={held=true,auto9=true,side="r",alt={volume={centre=-3.88}},
                palm={p=v(30,0,120),q={x=0,y=0,z=0,w=1}}}
            local p=pose.left.hand.p
            tick(2,w)
            assert(not ctx.wallWrist)
            -- Cross the whole slide in one 14 ms sample.
            p.y=8;tick(1,w)
            near(contact("l").y,-9.05)
            assert(not ctx.wallWrist.r and not ctx.wallHit and not ctx.palmContact)
            assert(p.y==8 and w.palm.p.y==0 and not w.leftTarget)
            p.x,p.y=44,-3
            tick(8,w)
            near(contact("l").y,-9.05)
            near(contact("l").x,44)
            p.y=-18;tick(1,w)
            assert(not ctx.wallWrist)
            -- The gun moves, the controller does not.
            w.palm.p.y=-13;tick(1,w)
            near(contact("l").y,-22.05)
            assert(p.y==-18 and not ctx.wallHit)
            w.palm.p.y=0;tick(1,w)
            p.x,p.z=34,118;tick(1,w)
            p.y=-5;tick(1,w)
            near(contact("l").y,-8.95)
            assert(searches==0)
        """)

    def test_weapon_clearance_mirrors_draw_and_yields_to_grip_and_rack(self):
        self.lua.execute("""
            local q={x=0,y=0,z=0,w=1}
            local w={held=true,side="l",palm={p=v(30,0,120),q=q},pose={p=v(34,4,122),q=q},
                alt={fit={p=v(4,-4,2),q=q},volume={centre=-4,range=90,rear=-32,
                    {x0=-5,x1=68,y=3,z0=2,z1=10}}}}
            local p=pose.right.hand.p
            p.x=72;tick(2,w)
            p.y=6;tick(1,w)
            near(contact("r").y,10.02)
            assert(not ctx.wallWrist.l and p.y==6)
            for _,k in ipairs({"carry","supported","spinning","docked","fromSlot","rightTarget"}) do
                w[k]=true;tick(1,w);assert(not ctx.wallWrist,k)
                w[k]=nil
            end
            w.reloadHand="r";tick(1,w);assert(not ctx.wallWrist)
            w.reloadHand=nil;tick(1,w)
            near(contact("r").y,10.02)
            w.side="r";tick(1,w)
            assert(not ctx.wallWrist or not ctx.wallWrist.r)
            w.held=false;tick(1,w)
            assert(not ctx.wallWrist and searches==0)
        """)

    def test_open_palm_taps_held_weapon_once_per_contact(self):
        self.lua.execute("""
            local w=looseGun()
            w.held,w.side,w.sim.mode=true,"r","held"
            local p=pose.left.hand.p
            p.y=-8;tick(1,w)
            p.y=-6;tick(1,w)
            p.y=-4.5;tick(1,w)
            assert(w.tap and w.tap.y>0 and w.tap.y<=.9 and w.tap.side=="r",messages)
            assert(w.sim.v.y==0 and w.held)
            w.tap=nil
            p.y=-3;tick(1,w)
            assert(not w.tap)
            p.y=-8;tick(3,w)
            p.y=-4.5;tick(1,w)
            assert(w.tap)
        """)

    def test_loose_initial_overlap_and_stationary_hand_do_not_launch_weapon(self):
        self.lua.execute("""
            local w=looseGun()
            local p=pose.left.hand.p
            p.y=-4
            tick(1,w)
            assert(contact("l").y<=-5.7 and p.y==-4)
            asleep(w)
            tick(16,w)
            assert(contact("l").y<=-5.7 and not ctx.wallWrist.r)
            asleep(w)
            assert(not w.held and not w.side and not ctx.wallHit and not ctx.palmContact)
        """)

    def test_loose_weapon_wakes_in_direction_of_either_open_palm(self):
        for side, sign in (("left", 1), ("right", -1)):
            with self.subTest(side=side):
                self.lua.execute("""
                    local side,sign=...
                    local w=looseGun()
                    pose.left.hand.p.y,pose.right.hand.p.y=-20,20
                    local p=pose[side].hand.p
                    for _,distance in ipairs({12,10.5,9,7.5,6}) do
                        p.y=-distance*sign
                        tick(1,w)
                        asleep(w)
                    end
                    -- 1.5 cm per 14 ms, without pressing grip or trigger.
                    p.y=-4.5*sign
                    tick(1,w)
                    assert(contact(side:sub(1,1)).y*sign<=-5.7)
                    local sim=w.sim
                    assert(sim.v.y*sign>0,"expected normal impulse")
                    assert(sim.rest==0 and sim.age<6,"portable prop will sleep again")
                    assert(sim.mode=="free" and not w.held and not w.side)
                    local speed=sim.v.y*sign
                    tick(8,w)
                    assert(sim.v.y*sign<=speed+.001,"stationary palm adds energy")
                    assert(not ctx.wallHit and not ctx.palmContact and not messages:find("disabled"),messages)
                """, side, sign)

    def test_loose_weapon_no_contact_when_holstered_or_hidden(self):
        self.lua.execute("""
            local w=looseGun()
            local p=pose.left.hand.p
            for _,state in ipairs({"holstered","hidden"}) do
                w.shown,w.docked=state~="hidden",state=="holstered"
                for _,y in ipairs({-10,-8,-6,-4,-2}) do
                    p.y=y
                    tick(1,w)
                    asleep(w)
                    assert(not ctx.wallWrist and not messages:find("disabled"),messages)
                end
            end
        """)

    def test_weapon_cannot_push_free_hand_through_another_wall(self):
        self.lua.execute("""
            local w={held=true,auto9=true,side="r",alt={volume={centre=-3.88}},
                palm={p=v(30,-12,120),q={x=0,y=0,z=0,w=1}}}
            pose.left.hand.p.y=-13.6
            wallY=-9
            tick(1,w)
            near(contact("l").y,-12.1)
            assert(not ctx.wallHit and not ctx.palmContact)
            wallY=nil
            tick(1,w)
            near(contact("l").y,-10.71)
        """)

    def test_live_digit_pads_do_not_penetrate_gun(self):
        self.lua.execute("""
            local G=require("grasp")
            digits()
            local w={held=true,side="r",alt={volume={centre=0,range=80,rear=-22,
                    {x0=0,x1=54,y=2.8,z0=-7,z1=8}}},
                palm={p=v(30,0,126),q={x=0,y=0,z=0,w=1}}}
            tick(2,w);flex()
            pose.left.hand.p.y=-1
            for i=1,36 do
                local old=queries
                P.leftTrigger=math.sin(i*.25)*.5+.5
                tick(1,w);flex()
                local wrist=ctx.wallWrist.l
                local palm=G.place(wrist,body.bind.left.handSocket)
                palm.side="l"
                assert(#body.digits.l.nodes>20)
                assert(not G.separate(palm,body.digits.l.nodes,w.palm,nil,w.alt.volume))
                assert(queries-old<=2 and not ctx.wallHit)
            end
            assert(searches==0 and not messages:find("disabled"))
        """)

    def test_open_hand_stays_on_near_face_slides_then_clears_end(self):
        self.lua.execute("""
            digits()
            local w={held=true,side="r",alt={volume={centre=0,range=80,rear=-22,
                    {x0=0,x1=54,y=2.8,z0=-7,z1=8}}},
                palm={p=v(30,0,126),q={x=0,y=0,z=0,w=1}}}
            local p=pose.left.hand.p
            for i=1,30 do tick(1,w);flex() end
            local relaxed=body.digits.l.wallPlan.pinky
            for _,y in ipairs({-4,4,15,28,40}) do
                p.y=y;tick(1,w);flex()
                assert(contact("l").y < -5 and p.y==y)
            end
            for i=1,30 do
                p.x=40+i
                local old=queries
                tick(1,w);flex()
                near(contact("l").x,p.x)
                assert(contact("l").y < -5 and queries-old<=2)
            end
            assert(body.digits.l.wallPlan.pinky<relaxed*.3)
            assert(P.leftGrip==0 and not ctx.wallHit and not w.supported and not w.leftTarget)
            p.x=98;tick(1,w);flex()
            assert(not ctx.wallWrist and not messages:find("disabled"),messages)
        """)

    def test_actual_sidearm_tip_and_carry_have_free_palm_contact(self):
        self.lua.execute("""
            local q={x=0,y=0,z=0,w=1}
            local w={held=true,auto9=true,side="r",palm={p=v(30,0,120),q=q},
                pose={p=v(35,-4,120),q=q},alt={fit={p=v(5,-4,0),q=q},
                span=39,hull={{z=7}},volume={centre=-4},cup={p=v(5,-4,-9)}}}
            local p=pose.left.hand.p
            p.x=63
            tick(2,w)
            p.y=-3;tick(1,w)
            near(contact("l").y,-9.17)
            w.carry={side="r"}
            w.contact={side="r"}
            w.pose.p.y=-6;tick(1,w)
            near(contact("l").y,-11.17)
            w.reloadHand="l";tick(1,w)
            assert(not ctx.wallWrist and not messages:find("disabled"),messages)
        """)

    def test_resting_palm_confirms_plane_and_rechecks_edge_on_motion(self):
        self.lua.execute("""
            -- The box nominates a second pad near a seam. Count actual
            -- fingertip sweeps separately from the other hand and box.
            local box,sphere=server.BoxTraceSingle,server.SphereTraceSingle
            local secondary=0
            function server:BoxTraceSingle(...)
                local ok=box(self,...)
                if ok then
                    local out=select(10,...)
                    out.ImpactPoint.X=out.ImpactPoint.X-6.5
                    out.ImpactPoint.Z=out.ImpactPoint.Z+2
                end
                return ok
            end
            function server:SphereTraceSingle(...)
                local a=select(2,...)
                if a.X>50 and a.X<56 then secondary=secondary+1 end
                return sphere(self,...)
            end
            wallX=60
            tick(2)
            pose.left.hand.p.x=58
            tick()
            local x=contact("l").x
            local old=queries
            secondary=0
            tick(8)
            near(contact("l").x,x)
            assert(queries-old==8*3 and secondary==0 and not ctx.wallHit)
            pose.left.hand.p.y=-6
            tick()
            assert(secondary>0)
            tick()
            secondary=0
            wallX=62
            tick()
            near(contact("l").x,x+2)
            assert(secondary>0)
            wallX=59
            tick()
            near(contact("l").x,x-1)
            wallX=nil
            tick(4) -- bounded recovery of the displaced wrist
            assert(not ctx.wallWrist)
        """)

    def test_idle_sliding_and_oblique_corner(self):
        self.lua.execute("""
            tick(12)
            assert(queries==24 and searches==0 and not ctx.wallWrist)
            wallX=60
            pose.left.hand.p.x=58
            tick()
            local x=contact("l").x
            near(x,60-4-7-2.7-.1)
            assert(ctx.wallHit and not ctx.wallWrist.r)
            assert(pose.left.hand.p.x==58)
            pose.left.hand.p.y=-6
            tick()
            near(contact("l").x,x)
            near(contact("l").y,-6)
            assert(not ctx.wallHit)
            wallY=31
            pose.left.hand.p.y=36
            tick()
            near(contact("l").x,x)
            near(contact("l").y,31-3-.1)
            assert(boxes>0)
            pose.left.hand.p=v(38,-20,126)
            tick()
            assert(not ctx.wallWrist and not ctx.wallHit and searches==0)
        """)

    def test_real_digit_shapes_follow_open_hand_and_fist(self):
        self.lua.execute("""
            digits()
            pose.left.hand.p.x=18
            pose.right.hand.p.x=18
            wallX=55
            tick();flex()
            pose.left.hand.p.x=45
            tick();flex()
            local d=body.digits.l
            assert(#d.nodes>20 and d.wallNs==P.ns and d.shapePlan==d.wallPlan)
            local x=contact("l").x
            assert(x<38 and x>34,x)
            P.leftGrip,P.leftTrigger=1,1
            for i=1,16 do tick();flex() end
            assert(contact("l").x>x+2)
            assert(not ctx.wallHit)
            P.leftGrip,P.leftTrigger=0,0
            for i=1,14 do tick();flex() end
            near(contact("l").x,x,.3)
            assert(not ctx.wallHit)
        """)

    def test_palm_aligns_gradually_and_tracks_moving_surface(self):
        self.lua.execute("""
            digits()
            local roll=math.rad(22)*.5
            pose.left.hand.q={x=math.sin(roll),y=0,z=0,w=math.cos(roll)}
            pose.left.hand.p.y,pose.right.hand.p.y=-50,-60
            wallY=-7
            tick();flex()
            pose.left.hand.p.y=-5
            tick();flex()
            local first=ctx.wallWrist.l.q.x
            assert(first>.06 and first<math.sin(roll))
            for i=1,16 do tick();flex() end
            near(ctx.wallWrist.l.q.x,0,.001)
            near(contact("l").y,-9.7)
            near(pose.left.hand.q.x,math.sin(roll))
            wallY=-8.5
            tick();flex()
            near(contact("l").y,-11.2)
            assert(not ctx.wallHit)
            wallY=nil
            tick(3)
            assert(not ctx.wallWrist)
        """)

    def test_ownership_grab_reload_and_discontinuity(self):
        self.lua.execute("""
            wallX=55
            tick()
            pose.left.hand.p.x=52
            pose.right.hand.p.x=52
            ignored=enemy
            local w={held=true,side="r",actor=enemy}
            tick(1,w)
            contact("l")
            assert(not ctx.wallWrist.r)
            local total=queries
            w.reloadHand="l"
            tick(3,w)
            assert(not ctx.wallWrist and total==queries)
            w.reloadHand=nil
            w.supported=true
            tick(3,w)
            assert(not ctx.wallWrist and total==queries)
            ignored=nil
            P.armInput=false
            tick()
            assert(not ctx.wallWrist and total==queries)
            P.armInput=true
            tick()
            contact("r")
            assert(not ctx.wallHit)
            S.x=100
            tick()
            assert(not ctx.wallWrist and not ctx.wallHit)
            wallX=nil
            noEnemy=false
            pose.left.hand.p.x=40
            catch()
            wallX=49
            tick()
            contact("r")
            assert(ctx.handGrab=="l" and not ctx.wallWrist.l)
        """)

    def test_large_wrist_roll_and_trace_budget(self):
        self.lua.execute("""
            digits()
            wallX,wallY=60,29
            for i=1,245 do
                local t=i*.21
                local q={x=0,y=0,z=math.sin(t),w=math.cos(t)}
                pose.left.hand.q=q
                pose.right.hand.q=q
                local old=queries
                pose.left.hand.p.x=50+7*math.sin(4*t)
                pose.right.hand.p.y=22+8*math.cos(3*t)
                tick();flex()
                assert(queries-old<=36)
            end
            assert(queries>=490 and searches==0 and not messages:find("disabled"),messages)
            assert(messages:find("CONTACT frames=240 queries="),messages)
        """)

    def test_equipment_ik_transforms_wall_world_pose_once(self):
        for name in ("pose", "arms"):
            self.lua.globals().package.loaded[name] = self.lua.execute(
                (fixtures.bridge.parents[2] / "src/rcvr" / (name + ".lua")).read_bytes())
        self.lua.execute("""
            package.loaded.hands_vr=hands
            package.loaded.avatar={mask=function()return true end}
            for _,name in ipairs({"action","scanner","weapon","fire","audio_vr"}) do
                package.loaded[name]={}
            end
            local function joint(x,y,z)return {q={x=0,y=0,z=0,w=1},p=v(x,y,z)}end
            for _,side in ipairs({"left","right"}) do
                local sign=side=="left" and -1 or 1
                local arm=body.bind[side]
                arm.upper,arm.lower,arm.cuff=joint(0,20*sign,145),joint(19,26*sign,121),joint(27,24*sign,121)
                pose[side].upper,pose[side].lower=arm.upper,arm.lower
            end
            pose.origin,pose.yaw=v(500,-400,30),90
            wallY=-340
        """)
        self.lua.globals().equipment = self.lua.execute((fixtures.scripts / "equipment_vr.lua").read_bytes())
        self.lua.execute("""
            P.family=true
            local G=require("grasp")
            local place=G.place
            local wrists,palms=0,0
            G.place=function(parent,target)
                if target==pose.left.hand or target==pose.right.hand then wrists=wrists+1 end
                if target==body.bind.left.handSocket or target==body.bind.right.handSocket then palms=palms+1 end
                return place(parent,target)
            end
            equipment.step(S,P,{},ctx.eyes,body,pose)
            wrists,palms=0,0
            P.ns=P.ns+14000000
            pose.left.hand.p.x=58
            equipment.step(S,P,{},ctx.eyes,body,pose)
            assert(not messages:find("SUSPEND"),messages)
            assert(wrists==2 and palms==2,wrists.." wrists, "..palms.." palms")
            local l=pose.left
            assert(l.ik and l.cuff and body.wallSample.left)
            near(l.hand.p.x,60-4-7-2.7-.1)
            near(l.hand.p.y,-20)
            near(l.hand.p.z,126)
            near(body.wallSample.left.raw.y,-400+58)
            near(body.wallSample.left.target.y,-400+l.hand.p.x)
            near(pose.right.hand.p.x,40)
        """)

    def test_contact_error_does_not_break_other_gestures(self):
        self.lua.execute("""
            local old=server.SphereTraceSingle
            function server:SphereTraceSingle(...)error("trace backend")end
            tick()
            assert(messages:find("palm contacts disabled") and not ctx.wallWrist)
            server.SphereTraceSingle=old
            spike()
            assert(ctx.spikeActive)
        """)


if __name__ == "__main__":
    unittest.main()
