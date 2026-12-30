"""Replay grip edges through the actual hand and prop modules, without UE or XR."""
import unittest

if __package__:
    from . import test_hands_vr as fixtures
else:
    import test_hands_vr as fixtures


scene = r"""
local id=1000
local function make()
    id=id+1
    return {id=id,IsValid=function(self)return not self.gone end,
        GetAddress=function(self)return self.id end}
end
noEnemy=true
prop,receiver,c,interact=make(),make(),make(),make()
prop.StaticMesh=c
prop.path="Interactives/Throwable/Exploding/BP_ExplosiveMonitor_Throwable"
function prop:GetClass()return self end
function prop:GetFullName()
    return "BlueprintGeneratedClass /Game/Blueprints/MapObjects/"..self.path.."."..self.path:match("([^/]+)$").."_C"
end
function prop:GetAttachParentActor()return self.parent end
function prop:GetOwner()return self.owner end
function prop:K2_GetActorLocation()return pt(self.x or 49,-20,126)end
function c:GetOwner()return prop end
c.active,c.Mobility,c.mass=true,2,0
function c:GetMass()return self.mass end
function c:IsAnySimulatingPhysics()return self.active end
function c:IsSimulatingPhysics(b)assert(b=="None");return self.active end
function c:GetCenterOfMass(b)return prop:K2_GetActorLocation()end
function c:GetClosestPointOnCollision(hand,out,b)
    local p=prop:K2_GetActorLocation()
    out.X,out.Y,out.Z=p.X,p.Y,p.Z
    return math.sqrt((hand.X-p.X)^2+(hand.Y-p.Y)^2+(hand.Z-p.Z)^2)
end
function c:GetPhysicsLinearVelocity(b)return pt(135,0,0)end
function c:AddImpulse(imp,b,v)
    assert(not handle.c and not handle.ticking and v==true)
    self.impulse=imp
end
receiver.MeshName,receiver.PhysicalBodyGrabBone="StaticMesh","None"
receiver.bIsInteracting,receiver.bEnableInteractionPossibility=false,true
receiver.bPerformSkillCheck,receiver.bCheckAttributeLevel=false,false
function receiver:GetOwner()return prop end
function receiver:GetThrowInstigatorController()return self.thrower end
function receiver:EnablePhysicsOnThrowingObject()
    assert(pc.AimingTarget==prop)
    self.calls=(self.calls or 0)+1
    c.active=true
end
pawn.PawnInteractionComponent=interact
interact.bIsInteracting=false
function interact:AreInteractionsBlocked()return self.blocked==true end
function pawn:CanInteract()return true end
function server:LineTraceSingle(a,b,c,mask,detail,ignore)
    assert(ignore[3]==enemy or ignore[3]==prop)
    return occluded==true
end
local base=FindAllOf
scans=0
function FindAllOf(k)
    if k=="CH_Enemy_Base_C" then return base(k) end
    scans=scans+1
    if k=="ThrowingMechanicReceiverComponent" then return physical and {} or {receiver} end
    assert(k=="BP_PhysicalBase_C")
    return physical and {prop} or {}
end
function bottle()
    physical=true
    prop.path="Physical/BP_DSTR_Bottle_01"
    c.mass=1
end
function c:AddImpulseAtLocation(imp,point,bone)
    assert(self.active and bone=="None" and not self.gone and not (handle and handle.c==self))
    self.pushes=(self.pushes or 0)+1
    self.lastPush=imp
end
function looseBottle()
    bottle()
    function c:GetPhysicsLinearVelocity()return pt(self.dx or 0,0,0)end
    function package.loaded.contact_vr.step(_,s,ctx)
        if touch then
            ctx.pushContact={l={surfaceSpeed=135,surface={normal=v(-1,0,0),point=v(49,-20,126)}}}
        end
    end
end
function checkGrip(w)
    P.leftGrip=1
    P.ns=P.ns+14000000
    local claim=hands.blockDraw(ctx,w)
    P.ns=P.ns-14000000
    tick(1,w)
    return claim
end
"""


class NativeProps(unittest.TestCase):
    def setUp(self):
        fixture = fixtures.NativeHands()
        fixture.setUp()
        self.lua = fixture.lua
        self.lua.execute(scene)

    def test_monitor_sweeps_invisible_pane_at_2800_on_a_50ms_step(self):
        for variant in ("direct", "opaque", "outside", "away"):
            with self.subTest(variant=variant):
                self.setUp()
                for module in ("glass_vr", "props_vr"):
                    self.lua.globals().package.loaded[module] = self.lua.execute(
                        (fixtures.scripts / f"{module}.lua").read_bytes())
                self.lua.globals().variant=variant
                self.lua.execute("""
                    local m=require("props_vr")
                    local s={pawn=pawn,pc=pc,body=body,sys=server,lib=lib,kind=cls,eye=v(0,0,180),
                        anchor=v(0,0,180),time=1,ns=1e9,dt=.014}
                    local function obj(id)
                        return {IsValid=function()return true end,GetAddress=function()return id end}
                    end
                    local pane,mesh=obj(989),obj(990)
                    pane.bHidden,pane.bCanBeDamaged=false,true
                    pane.StaticMesh,pane.RootComponent=mesh,mesh
                    function mesh:GetOwner()return pane end
                    function mesh:GetCollisionEnabled()return 3 end
                    function mesh:GetClosestPointOnCollision(hand,out,b)
                        out.X=variant=="away" and 42 or 141
                        out.Y=variant=="outside" and 12 or hand.Y
                        out.Z=hand.Z
                        return math.sqrt((hand.X-out.X)^2+(hand.Y-out.Y)^2)
                    end
                    function pane:GetOwner()end
                    function pane:GetAttachParentActor()end
                    function pane:GetClass()return self end
                    function pane:GetFullName()
                        return "BlueprintGeneratedClass /Game/Blueprints/MapObjects/Physical/Arch/BP_DSTR_GlassWall_08.BP_DSTR_GlassWall_08_C"
                    end
                    function pane:K2_GetActorLocation()return pt(140,-20,100)end
                    function FindAllOf(k)return k=="BP_DSTR_GlassWall_08_C" and {pane} or {} end
                    function server:LineTraceSingle(_,a,b,channel,detail,ignore,debug,out)
                        assert(ignore[3]==prop)
                        if variant=="opaque" then out.Time=(90-a.X)/(b.X-a.X);return true end
                        return false
                    end
                    local received=0
                    function lib:ApplyDamage(candidate,amt,ctrl,p,kind)
                        assert(candidate==pane and amt==1000 and ctrl==pc and p==pawn and kind==cls)
                        received=received+1
                        pane.Broken=true
                    end
                    c.mass=800;prop.x=189
                    s.propFlight={actor=prop,row={actor=prop},prop=true,radius=18,c=c,bone="None",released=1,
                        at=1,expires=1.9,from=v(49,-20,126),velocity=v(2800,0,0)}
                    local function step()
                        s.time=s.time+.05;s.ns=s.time*1e9
                        m.frame(s,ctx,nil,{}, {},function()return true end)
                    end
                    step()
                    assert(received==(variant=="direct" and 1 or 0),messages)
                    prop.x=329;step()
                    assert(received==(variant=="direct" and 1 or 0),messages)
                """)

    def test_monitor_locks_contact_rotation_until_release(self):
        self.lua.execute("""
            c.mass=800
            local make=owner.AddComponentByClass
            local function yaw(n)
                return {X=0,Y=0,Z=math.sin(math.rad(n/2)),W=math.cos(math.rad(n/2))}
            end
            function c:GetSocketTransform(b,space)
                assert(b=="None" and space==0)
                return {Rotation=yaw(35)}
            end
            function owner:AddComponentByClass(...)
                local m=make(self,...)
                function m:GrabComponentAtLocationWithRotation(c,b,p,r)
                    self:GrabComponentAtLocation(c,b,p)
                    self.first=r
                end
                function m:SetTargetLocationAndRotation(p,r)
                    self.target,self.rotation=p,r
                end
                return m
            end
            assert(checkGrip()=="l" and handle.first and math.abs(handle.first.Yaw-35)<.01,messages)
            assert(handle.bSoftAngularConstraint==false and handle.bSoftLinearConstraint==false)
            for i=1,5 do
                local q=yaw(i*5)
                pose.left.hand.q={x=0,y=0,z=q.Z,w=q.W}
                tick()
                assert(handle.c==c and math.abs(handle.rotation.Yaw-(35+i*5))<.01,messages)
            end
            release()
            assert(not handle.c and c.impulse and c.impulse.X>1000)
        """)

    def test_palm_requires_confirmed_surface_and_rechecks_cache(self):
        self.lua.execute("""
            looseBottle()
            tick(90)
            assert(scans==0 and not c.pushes)
            touch=true; tick(1)
            assert(c.pushes==1 and math.abs(c.lastPush.X-135*.86)<.01)
            assert(scans==2 and not receiver.calls)
            tick(3)
            assert(c.pushes==1)
            c.active=false;tick(7)
            c.active=true;prop.owner=enemy;tick(7)
            prop.owner=nil;occluded=true;tick(7)
            occluded=false;prop.x=56;tick(7)
            prop.x=49;c.dx=150;tick(7)
            assert(c.pushes==1 and scans==2)
            c.dx=0;tick(7)
            assert(c.pushes==2 and scans==2)
        """)

    def test_body_rotates_through_three_heights_only_while_walking(self):
        self.lua.execute("""
            looseBottle()
            local heights={}
            function prop:K2_GetActorLocation()return pt(self.x or 49,0,118)end
            function server:SphereTraceSingle(owner,a,b,r,mask,detail,ignore,debug,out)
                if r<15 then return false end
                heights[#heights+1]=a.Z
                if a.Z==118 and b.X<30 and b.X>=27 then
                    out.Time=.8;out.ImpactNormal=pt(-1,0,0);out.ImpactPoint=pt(49,0,118)
                    return true
                end
                return false
            end
            tick(100)
            assert(#heights==0 and scans==0)
            for i=1,16 do
                S.x=S.x+7;pose.origin.x=S.x
                tick(1)
            end
            assert(heights[1]==118 and heights[2]==26 and heights[3]==75 and #heights==4)
            assert(c.pushes==1 and c.lastPush.X<=135)
            S.x=500;pose.origin.x=500;tick(18)
            assert(#heights==4 and c.pushes==1)
        """)

    def test_flight_traces_actual_path_once_and_excludes_thrown_actor(self):
        self.lua.execute("""
            assert(checkGrip()=="l");tick(6);release()
            local count=0
            function server:SphereTraceSingle(owner,a,b,r,mask,detail,ignore,debug,out)
                if r~=6 then return false end
                assert(ignore[3]==prop)
                count=count+1
                if count==1 then return false end
                out.Time=.7;out.ImpactNormal=pt(-1,0,0)
                out.ImpactPoint=pt(b.X,b.Y,b.Z)
                return true
            end
            for i=1,4 do prop.x=49+i*9;tick(1) end
            assert(count==2 and ctx.propContact and ctx.propSpeed>620 and ctx.propSpeed<650)
            tick(20);assert(count==2 and not ctx.propContact)
        """)

    def test_no_throw_event_after_owner_change_teleport_or_grab(self):
        for change in ("prop.x=450", "c.active=false", "prop.parent=enemy", "P.token=99",
                       "P.leftLost=true", "pc.bIsPaused=true", "P.a=true", "prop.gone=true"):
            with self.subTest(change=change):
                self.setUp()
                self.lua.execute("""
                    assert(checkGrip()=="l");tick(6);release()
                    local count=0
                    function server:SphereTraceSingle(owner,a,b,r)
                        if r==6 then count=count+1 end
                        return false
                    end
                    prop.x=65
                """+change+"""
                    tick(7);assert(count==0 and not ctx.propContact)
                """)

    def test_idle_claim_once_and_launch_without_counting_handle_twice(self):
        self.lua.execute("""
            tick(200)
            assert(scans==0)
            assert(checkGrip()=="l" and handle.c==c and body.propHandle==handle)
            local before=scans
            tick(80)
            assert(ctx.handGrab=="l" and handle.target.X==49 and scans==before and before<=2)
            release()
            assert(not ctx.handGrab and handle.releases==1 and not receiver.calls)
            assert(c.impulse.X>1650 and c.impulse.X<=2800-135 and c.impulse.Y==0)
        """)

    def test_physical_bottle_offhand_with_gun_and_walking_release(self):
        self.lua.execute("""
            bottle()
            local gun={held=true,side="r"}
            assert(checkGrip(gun)=="l" and handle.c==c)
            for i=1,7 do
                S.x=S.x+3;pose.origin.x=S.x
                tick(1,gun)
            end
            P.leftGrip=0
            tick(1,gun)
            assert(not c.impulse and not handle.c and not receiver.calls)
        """)

    def test_inactive_receiver_requires_matching_native_target(self):
        self.lua.execute("""
            c.active=false
            function c:GetClosestPointOnCollision()return -1 end
            function c:K2_GetComponentLocation()return prop:K2_GetActorLocation() end
            interact.bInteractionCandidateInActivationRange=true
            pc.AimingTarget=enemy
            assert(not checkGrip() and not receiver.calls)
            P.leftGrip=0;tick(35)
            pc.AimingTarget=prop
            assert(checkGrip()=="l" and receiver.calls==1 and handle.c==c)
        """)

    def test_partial_grab_and_failed_target_update_release_without_impulse(self):
        self.lua.execute("""
            local make=owner.AddComponentByClass
            function owner:AddComponentByClass(...)
                local m=make(self,...)
                local grab=m.GrabComponentAtLocation
                function m:GrabComponentAtLocation(...)
                    grab(self,...)
                    if not self.releases then error("partial constraint") end
                end
                return m
            end
            assert(checkGrip()=="l" and not ctx.handGrab)
            assert(not handle.c and not handle.ticking and handle.releases==1)
            P.leftGrip=0;tick(35)
            assert(checkGrip()=="l" and handle.c==c)
            function handle:SetTargetLocation()error("target gone") end
            tick()
            assert(not handle.c and not handle.ticking and handle.releases==2 and not c.impulse)
        """)

    def test_reject_unsafe_objects(self):
        for setup in ("prop.parent=pawn", "prop.owner=enemy", "interact.blocked=true",
                      "prop.x=101", "occluded=true", "receiver.thrower=pc",
                      "receiver.bPerformSkillCheck=true", "receiver.bIsInteracting=true",
                      "c.Mobility=0", "bottle();c.active=false", "bottle();c.mass=490",
                      'prop.path="Interactives/Throwable/Exploding/BP_ExplosiveExpoMine_Throwable"',
                      'prop.path="Items/BP_ExplosiveMonitor_Throwable"',
                      'bottle();prop.path="Physical/BP_DSTR_Door_01"'):
            with self.subTest(setup=setup):
                self.setUp()
                self.lua.execute(setup+";assert(not checkGrip() and not handle and not receiver.calls)")

    def test_first_priority_for_npc_and_weapon_support(self):
        self.lua.execute("""
            noEnemy=false
            assert(checkGrip()=="l" and scans==0 and not body.propHandle)
            hands.reset();P.leftGrip=0;tick()
            assert(not checkGrip({held=true,side="r",supported=true}) and scans==0)
        """)

    def test_drop_on_tracking_loss_or_invalidated_body(self):
        for event in ("P.leftLost=true", "P.armInput=false", "P.ns=P.ns+100000000",
                      "P.preview=true", "P.token=99", "c.gone=true", "receiver.bIsInteracting=true",
                      "c.active=false", "pose.left.hand.p.x=500", "prop.x=300", "hands.reset()"):
            with self.subTest(event=event):
                self.setUp()
                self.lua.execute("catch();tick(6);"+event+"""
                    ;tick(8)
                    assert(not handle.c and not handle.ticking and not c.impulse)
                """)


if __name__ == "__main__":
    unittest.main()
