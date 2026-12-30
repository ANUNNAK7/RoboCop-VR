"""Game-thread contact fixtures, never open a game or an XR runtime."""
from pathlib import Path
import unittest

from lupa.lua54 import LuaRuntime

bridge = Path(__file__).resolve().parent
scripts = bridge / "RCVRStereo" / "Scripts"

scene = r"""
local serial=0
local function obj()
    serial=serial+1
    return {serial=serial,IsValid=function(self)return not self.gone end,
        GetAddress=function(self)return self.serial end}
end
function v(x,y,z)return {x=x,y=y,z=z} end
function pt(x,y,z)return {X=x,Y=y,Z=z} end
local function joint(x,y,z)return {p=v(x,y,z),q={x=0,y=0,z=0,w=1}} end
local function trans(x,y,z)
    return {Translation=pt(x,y,z),Rotation={X=0,Y=0,Z=0,W=1},Scale3D=pt(1,1,1)}
end
function FName(k)return k end
calls,shots,searches,visibility,probes=0,0,0,0,0
messages=""
function print(s)messages=messages..s end
pc,pawn,world,owner,mesh,server,lib,cls=obj(),obj(),obj(),obj(),obj(),obj(),obj(),obj()
pawn.Controller=pc
function pc:IsLocalPlayerController()return true end
function pc:GetViewTarget()return pawn end
function pc:IsLookInputIgnored()return false end
function lib:GetPlayerController(a,index)return pc end
function lib:ApplyDamage(a,n,who,cause,kind)
    assert(a==enemy and who==pc and cause==pawn and kind==cls)
    shots=shots+1
    hp.Health=math.max(0,hp.Health-n)
    return n
end
decals={}
function lib:SpawnDecalAttached(material,size,component,bone,point,rot,space,ttl)
    if failDecal then error("decal unavailable") end
    assert(material==cls and component==target and target:GetBoneIndex(bone)>=0 and space==1)
    local row={component=component,bone=bone,point=point,rot=rot,ttl=ttl,size=size}
    decals[#decals+1]=row
    return obj()
end
function server:LineTraceSingle(a,b,c,mask,detail,ignore)
    visibility=visibility+1
    assert(a==pawn and mask==0 and ignore[3]==enemy)
    return occluded==true
end
function server:SphereTraceSingle(a,b,c,r,mask,detail,ignore,debug,out)
    if r>.78 then return false end -- free-palm, separate from the spike
    assert(a==pawn and r==.78)
    probes=probes+1
    if wall then out.Time=.5;out.Normal=pt(-1,0,0);return true end
    return false
end
local handleClass=obj()
function StaticFindObject(name)
    if name:find("Default__KismetSystemLibrary") then return server end
    if name:find("Default__GameplayStatics") then return lib end
    if name:find("PhysicsHandleComponent") then return handleClass end
    if name:find("Cone") and noCone then return end
    if name:find("BasicShapeMaterial") and noTint then return end
    if name:find("M_GoreshotDecal") and noWound then return end
    return cls
end
function mesh:GetBoneIndex(k)
    if k=="hand_r" or k=="dataspike_base" or k=="dataspike_needle" then return 3 end
    return -1
end
function mesh:GetBoneTransformByName(k,space)
    assert(space==1)
    if k=="hand_r" then return trans(40,20,126) end
    if k=="dataspike_base" then return trans(50,20,126) end
    if k=="dataspike_needle" then return trans(36.59,20,126) end
end
local function pass()end
parts={}
function owner:AddComponentByClass(kind)
    local m=obj()
    if kind==handleClass then
        handle=m
        function m:GetOwner()return owner end
        function m:SetComponentTickEnabled(b)self.ticking=b end
        function m:GetGrabbedComponent()return self.c end
        function m:GrabComponentAtLocation(c,b,p)
            self.attempts=(self.attempts or 0)+1
            if self.attempts<=(refusals or 0) then return end
            self.c,self.bone,self.at=c,b,p
        end
        function m:SetTargetLocation(t)self.target=t end
        function m:ReleaseComponent()self.c=nil;self.releases=(self.releases or 0)+1 end
        m.SetInterpolationSpeed,m.SetLinearStiffness,m.SetLinearDamping=pass,pass,pass
        return m
    end
    parts[#parts+1]=m
    function m:GetOwner()return owner end
    function m:SetVisibility(flag)self.visible=flag end
    function m:SetVisibleInSceneCaptureOnly(flag)self.capture=flag end
    function m:SetCollisionEnabled(flag)self.collision=flag end
    function m:K2_SetRelativeTransform(t,...)self.t=t end
    function m:K2_SetWorldTransform(t,...)self.world=t end
    function m:K2_AttachToComponent(actor,key,a,b,c,weld)
        assert(actor==target and target:GetBoneIndex(key)>=0 and a==1 and b==1 and c==1 and not weld)
        self.bone=key
        return true
    end
    function m:K2_DetachFromComponent()self.bone=nil end
    function m:SetVectorParameterValueOnMaterials(name,color)
        assert(name=="Color")
        self.tint=color
    end
    function m:SetScalarParameterValueOnMaterials(name,value)self[name]=value end
    for _,k in ipairs({"SetCastShadow","SetMobility","SetLightingChannels","SetMaterial",
        "SetGenerateOverlapEvents","SetStaticMesh","SetHiddenInGame"}) do m[k]=pass end
    return m
end
enemy,hp,target,kind=obj(),obj(),obj(),obj()
hp.Health=210
hp.MaxHealth=210
function hp:IsAlive()return self.Health>0 end
enemy.HealthComponent=hp
enemy.Mesh=target
enemy.x,enemy.y,enemy.z=57,-20,90
function kind:GetFullName()
    if civilian then return "BlueprintGeneratedClass /Game/Blueprints/RoboCop/CH_Civilian.CH_Civilian_C" end
    return "BlueprintGeneratedClass /Game/Blueprints/Enemies/CH_Enemy_GangA_Rifle.CH_Enemy_GangA_Rifle_C"
end
function enemy:GetClass()return kind end
function enemy:K2_GetActorLocation()return pt(self.x,self.y,self.z)end
function enemy:GetAttachParentActor()return nil end
function enemy:LaunchCharacter(u,x,y)
    assert(x and y)
    calls=calls+1
    last=u
    peak=math.max(peak or 0,u.X)
end
function target:GetOwner()return enemy end
function target:K2_GetComponentLocation()return enemy:K2_GetActorLocation()end
local bones={"head","neck_01","spine_03","spine_02","spine_01","pelvis",
    "thigh_l","thigh_r","upperarm_l","upperarm_r","hand_r","lowerarm_r"}
function target:GetNumBones()return #bones end
function target:GetBoneIndex(k)for i,n in ipairs(bones) do if k:lower()==n then return i-1 end end return -1 end
function target:GetBoneName(i)return bones[i+1] end
function target:GetSocketLocation(k)
    local p=enemy:K2_GetActorLocation()
    p.Z=p.Z+({head=72,neck_01=61,spine_03=40,spine_02=22,spine_01=14,pelvis=0,
     upperarm_l=44,upperarm_r=47,thigh_l=-11,thigh_r=-11,hand_r=25,lowerarm_r=31})[k]
    p.Y=p.Y+(({upperarm_l=-35,upperarm_r=45,thigh_l=-12,thigh_r=12,hand_r=51,lowerarm_r=55})[k] or 0)
    return p
end
function target:GetSocketTransform(k)
    local p=self:GetSocketLocation(k)
    return trans(p.X,p.Y,p.Z)
end
target.GetCenterOfMass=target.GetSocketLocation
function target:IsBoneHiddenByName(k)return false end
function target:IsAnySimulatingPhysics()return self.any==true end
function target:IsSimulatingPhysics(k)return self.rag==true or self.sim[k]==true end
target.sim={}
function target:GetCollisionEnabled()return self.mode or 1 end
function target:SetCollisionEnabled(n)self.mode=n end
function target:SetAllBodiesBelowPhysicsBlendWeight(k,n)self.weight=n end
function target:SetAllBodiesBelowSimulatePhysics(k,b)self.sim[k]=b end
function target:GetPhysicsLinearVelocity()return pt(0,0,0)end
function target:AddImpulseToAllBodiesBelow(u,k)self.impulse=u end
function FindAllOf(k)
    searches=searches+1
    assert(k=="CH_Enemy_Base_C")
    return noEnemy and {} or {enemy}
end
local function arm(y)return {hand=joint(40,y,126),finger=v(48,y,126),edge=v(0,0,1)}end
pose={left=arm(-20),right=arm(20),yaw=0,origin=v(0,0,0)}
body={mesh=mesh,actor=owner,bind={left=arm(-20),right=arm(20)}}
P={ns=1e9,armInput=true,token=11,leftGrip=0,rightGrip=0,leftTrigger=0,rightTrigger=0,ry=0,rx=0}
S={pawn=pawn,pc=pc,world=world,x=0,y=0,z=178,yaw=0}
function tick(n,w)
    for i=1,n or 1 do
        P.ns=P.ns+14000000
        ctx={s=S,p=P,body=body,digits=body.digits,pose=pose,pulse=pulse,dt=.014,eyes={[1]=v(S.x,S.y,S.z),[4]={},[5]={}}}
        hands.step(ctx,w)
    end
    return ctx
end
function spike()
    P.rightGrip,P.rightTrigger=1,1
    tick()
    P.ry=1
    tick()
    assert(ctx.spikeCue=="spikeExtend",messages)
    P.ry=0
    tick(10)
    assert(ctx.spikeActive==true,messages)
end
function thrust()
    for i=1,7 do pose.right.hand.p.x=40+i*3;tick() end
end
function withdraw()
    for i=6,0,-1 do pose.right.hand.p.x=40+i*3;tick() end
end
function punch()
    P.rightGrip,P.rightTrigger=1,1
    pose.right.hand.p=v(20,20,126)
    tick()
    for i=1,7 do
        pose.right.hand.p.x=20+i*6
        tick()
    end
end
function catch()
    tick(5)
    P.leftGrip=1
    tick()
    assert(ctx.handGrab=="l",messages)
end
function release()
    for i=1,6 do
        pose.left.hand.p.x=pose.left.hand.p.x+4
        tick()
    end
    P.leftGrip=0
    tick()
end
tick()
"""


class NativeHands(unittest.TestCase):
    def setUp(self):
        self.lua = LuaRuntime(unpack_returned_tuples=True)
        for name in ("motion", "grasp", "sweep", "palms", "armor"):
            self.lua.globals().package.loaded[name] = self.lua.execute(
                (bridge.parents[2] / "src/rcvr" / (name + ".lua")).read_bytes())
        self.lua.globals().package.loaded.contact_vr = self.lua.execute((scripts / "contact_vr.lua").read_bytes())
        self.lua.globals().package.loaded.props_vr = self.lua.execute((scripts / "props_vr.lua").read_bytes())
        self.lua.globals().package.loaded.armor_vr = self.lua.execute((scripts / "armor_vr.lua").read_bytes())
        self.lua.globals().hands = self.lua.execute((scripts / "hands_vr.lua").read_bytes())
        self.lua.execute(scene)

    def test_combat_squad_resolves_each_class_path_once(self):
        self.lua.execute("""
            local paths=0
            local full=kind.GetFullName
            function kind:GetFullName() paths=paths+1;return full(self) end
            local list={}
            for i=1,143 do
                list[i]=setmetatable({serial=1000+i,x=900+i},{__index=enemy})
            end
            list[144]=enemy
            function FindAllOf(k) assert(k=="CH_Enemy_Base_C");return list end
            catch()
            assert(paths==1,paths)
        """)

    def test_squad_reads_each_distant_actor_once_on_refresh(self):
        self.lua.execute("""
            local reads={mesh=0,component=0,hp=0,hidden=0,position=0}
            local h=setmetatable({serial=4999}, {__index=function(_,key)
                if key=="Health" then reads.hp=reads.hp+1 end
                return hp[key]
            end})
            local list={}
            local meta={__index=function(_,key)
                if key=="Mesh" then reads.mesh=reads.mesh+1
                elseif key=="HealthComponent" then reads.component=reads.component+1;return h
                elseif key=="bHidden" then reads.hidden=reads.hidden+1 end
                return enemy[key]
            end}
            for i=1,143 do
                local a=setmetatable({serial=1000+i,x=900+i},meta)
                function a:K2_GetActorLocation()
                    reads.position=reads.position+1
                    return pt(self.x,self.y,self.z)
                end
                list[i]=a
            end
            list[144]=enemy
            function FindAllOf(k) assert(k=="CH_Enemy_Base_C");return list end
            catch()
            for key,n in pairs(reads) do assert(n==143,key.."="..n) end
            -- The same instant also validates the nearest actor again
            -- during the actual grab. A component swap must drop it.
            enemy.HealthComponent=h
            tick()
            assert(ctx.handGrab==nil)
        """)

    def test_family_spike_in_main_pass(self):
        self.lua.execute("""
            noEnemy=true; P.family=true; body.family=true
            spike()
            assert(#parts==2 and parts[1].visible and parts[1].capture==false
                and parts[2].capture==false and parts[2].collision==0)
        """)

    def test_claim_person_before_loose_weapon(self):
        self.lua.execute("""
            tick(4)
            P.leftGrip=1;P.ns=P.ns+14000000
            assert(hands.blockDraw(ctx,nil)=="l",messages)
            local before=searches
            hands.step(ctx,nil)
            assert(searches==before and ctx.handGrab=="l",messages)
            P.ns=P.ns+14000000
            assert(hands.blockDraw(ctx,nil)=="l")
            P.leftGrip=0
            assert(not hands.blockDraw(ctx,nil))
        """)

    def test_murphy_never_triggers_powered_melee(self):
        self.lua.execute("""
            S.murphy=true
            P.rightGrip,P.rightTrigger=1,1
            tick()
            P.ry=1
            tick(12)
            thrust()
            punch()
            assert(not ctx.spikeCue and not ctx.spikeActive and not ctx.spikeWrist)
            assert(not ctx.handGrab and not handle and shots==0 and calls==0,messages)
            assert(#parts==0)
            hands.reset("change")
            P.ry=0
            P.rightGrip,P.rightTrigger=0,0
            S.murphy=false
            noEnemy=true
            tick()
            spike()
        """)

    def test_draw_up_latched_withdraw_wall(self):
        self.lua.execute("""
            noEnemy=true
            spike()
            assert(#parts==2 and parts[1].visible and parts[2].capture and parts[2].collision==0)
            local length=(parts[1].t.Scale3D.Z+parts[2].t.Scale3D.Z)*100
            assert(math.abs(length-13.41*1.35)<.00001)
            assert(math.abs(parts[1].t.Translation.X-(50+.355*length))<.001)
            wall=true
            tick(6)
            assert(ctx.spikeWrist.p.x<33)
            P.ry=1
            tick()
            assert(ctx.spikeCue=="spikeRetract")
            tick(10)
            assert(not parts[1].visible and not ctx.spikeActive)
            tick(3)
            assert(not parts[1].visible)
            P.ry=0;tick();P.ry=1;tick()
            P.rightTrigger=0;tick()
            assert(ctx.spikeCue=="spikeRetract")
            P.armInput=false;tick()
            assert(not ctx.spikeCue and not parts[2].visible and #parts==2)
        """)

    def test_idle_occupied_tracking(self):
        self.lua.execute("""
            tick(1000)
            assert(searches==0 and probes==0)
            P.rightGrip,P.rightTrigger,P.ry=1,1,1
            tick(25,{held=true,side="r"})
            assert(#parts==0 and searches==0)
            P.ry=0;P.rightGrip=0;tick()
            spike()
            tick(4,{held=true,side="l",supported=true})
            assert(not parts[1].visible and not ctx.spikeCue)
            P.armInput=false
            tick(50)
            assert(not ctx.handGrab and calls==0 and shots==0)
        """)

    def test_grip_throw_and_confirmed_impact(self):
        self.lua.execute("""
            catch()
            assert(target.mode==3 and target.weight==1)
            release()
            assert(not ctx.handGrab and peak>1600 and target.mode==1 and target.weight==0,messages)
            assert(shots==0)
            for i=1,4 do enemy.x=enemy.x+25;tick() end
            tick(4)
            assert(shots==1 and hp.Health==0,messages)
            assert(searches<=2)
        """)

    def test_grip_does_not_override_weapon_or_walk(self):
        self.lua.execute("""
            P.leftGrip=1
            tick(3,{side="r",held=true})
            assert(ctx.handGrab=="l" and calls>0)
            for i=1,6 do
                S.x=S.x+3;pose.left.hand.p.x=pose.left.hand.p.x+3;enemy.x=enemy.x+3
                tick()
            end
            P.leftGrip=0;tick()
            assert(not messages:find("throw") and not ctx.handGrab)
            P.leftGrip=1;tick()
            assert(ctx.handGrab=="l")
            tick(1,{held=true,supported=true,side="r"})
            assert(not ctx.handGrab and target.mode==1)
        """)

    def test_loss_resets_without_throw(self):
        self.lua.execute("""
            catch()
            tick(3)
            P.armInput=false;tick()
            assert(target.mode==1 and target.weight==0 and not messages:find("throw"))
            P.armInput=true; P.leftGrip=0;tick()
            catch()
            pose.left.hand.p.x=2000;tick()
            assert(not ctx.handGrab and not messages:find("throw") and shots==0 and target.mode==1)
        """)

    def test_punch_and_filters(self):
        self.lua.execute("""
            enemy.y=20
            punch()
            assert(shots==1 and peak>800,messages)
        """)
        for reason in ("occluded=true", "civilian=true", "enemy.bArrested=true", "hp.bCanHealthBeDecreased=false",
                       "P.preview=true", "pc.bCinematicMode=true"):
            self.setUp()
            self.lua.execute(reason + """
                P.leftGrip=1;tick(7)
                enemy.y=20
                punch()
                assert(shots==0 and calls==0 and not ctx.handGrab)
            """)

    def test_strike_events_report_pre_hit_state_and_never_repeat(self):
        self.lua.execute("""
            local advance=tick
            local heard={}
            function tick(n,w)
                for i=1,n or 1 do
                    advance(1,w)
                    if ctx.hitCue then heard[#heard+1]=ctx.hitCue end
                end
            end
            enemy.y=20
            hp.Health=600
            punch();tick(24)
            assert(#heard==1 and heard[1].hp==hp and not heard[1].final,messages)
            hp.Health=70
            punch();tick(24)
            assert(#heard==2 and heard[2].final and not heard[2].hp,messages)
            target.rag=true
            punch();tick(24)
            assert(#heard==3 and not heard[3].hp and not heard[3].final and shots==2,messages)
        """)

    def test_ragdoll_transition_and_grab_again(self):
        self.lua.execute("""
            catch()
            target.rag=true;hp.Health=0
            tick(2)
            assert(handle.c==target and handle.ticking and ctx.handGrab=="l",messages)
            P.leftGrip=0;tick()
            assert(not handle.c and not handle.ticking and handle.releases==1)
            catch()
            release()
            tick()
            assert(target.impulse.X>1600 and handle.releases==2)
        """)

    def test_lethal_spike_binds_torso_on_same_tick(self):
        self.lua.execute("""
            enemy.x=61
            catch()
            local apply=lib.ApplyDamage
            function lib:ApplyDamage(...)
                local n=apply(self,...)
                target.rag=true
                enemy.bCanBeDamaged=false
                hp.bCanHealthBeDecreased=false
                return n
            end
            pose.right.hand.p=v(14,-19,166)
            spike()
            for i=1,10 do
                pose.right.hand.p.x=14+i*3;tick()
                if shots>0 then break end
            end
            assert(shots==1 and hp.Health==0 and ctx.handGrab=="l",messages)
            assert(handle and handle.c==target and handle.bone=="spine_03",messages)
            assert(handle.target and handle.target.X==44 and handle.at.X>44)
            pose.left.hand.p.x=46;tick(8)
            assert(handle.target.X==50 and handle.attempts==1 and not handle.releases,messages)
        """)

    def test_reaction_immunity_then_delayed_ragdoll_and_constraint_replacement(self):
        self.lua.execute("""
            catch()
            hp.bCanHealthBeDecreased=false;enemy.bCanBeDamaged=false
            tick(8)
            assert(ctx.handGrab=="l" and calls>0 and not messages:find("grip end"))
            hp.Health=-15
            function hp:IsAlive()return not died end
            tick(7)
            assert(ctx.handGrab=="l" and not handle and target.mode==3)
            died=true;tick(33) -- only the four temporary limbs simulate
            assert(ctx.handGrab=="l" and not handle)
            refusals=1;target.rag=true;tick(10)
            assert(handle.c==target and handle.attempts==2 and handle.ticking,messages)
            handle.c=nil;tick()
            assert(handle.c==target and handle.attempts==3 and ctx.handGrab=="l")
            function target:IsBoneHiddenByName(name)return name=="spine_03" end
            tick()
            assert(handle.c==target and handle.bone=="spine_02" and handle.releases==1)
            P.leftGrip=0;tick()
            assert(handle.releases==2 and not handle.ticking and messages:find("reason=grip%-up"))
            assert(not messages:find("throw") and searches==1)
        """)

    def test_angular_jump_and_single_frame_hitch_preserve_only_grip(self):
        self.lua.execute("""
            catch()
            pose.left.hand.q={x=1,y=0,z=0,w=0}
            tick()
            assert(ctx.handGrab=="l" and not messages:find("grip end"),messages)
            P.ns=P.ns+72000000
            assert(hands.blockDraw(ctx,nil)=="l")
            ctx.dt=.072
            ctx.handGrab=nil
            hands.step(ctx,nil)
            assert(ctx.handGrab=="l" and not messages:find("grip end"),messages)
            P.leftGrip=0;tick()
            assert(not messages:find("throw") and shots==0 and target.mode==1,messages)
        """)

    def test_surface_anchor_follows_original_bone_rotation_and_scale(self):
        self.lua.execute("""
            catch()
            tick(6)
            hp.Health=0;target.rag=true;tick()
            assert(handle.bone=="spine_03")
            local x,y,z=handle.at.X-enemy.x,handle.at.Y-enemy.y,handle.at.Z-enemy.z-40
            assert(x< -7)
            -- The original torso anchor moves and turns by 90 degrees.
            -- A lower spine bone now happens to be closer to the palm.
            local read=target.GetSocketTransform
            function target:GetSocketTransform(k)
                local t=read(self,k)
                if k=="spine_03" then
                    t.Rotation={X=0,Y=0,Z=math.sqrt(.5),W=math.sqrt(.5)}
                    t.Translation.Z=t.Translation.Z+24
                    t.Scale3D.X=1.1
                end
                return t
            end
            local old=target.GetCenterOfMass
            function target:GetCenterOfMass(k)
                if k=="spine_02" then return pt(44,-20,126) end
                return old(self,k)
            end
            handle.c=nil;tick()
            assert(handle.bone=="spine_03" and handle.attempts==2,messages)
            assert(math.abs(handle.at.X-(enemy.x-y))<.001)
            assert(math.abs(handle.at.Y-(enemy.y+x*1.1))<.001)
            assert(math.abs(handle.at.Z-(enemy.z+64+z))<.001)
        """)

    def test_delayed_physics_preserves_lift_and_brakes_only_once(self):
        self.lua.execute("""
            catch()
            enemy.z=enemy.z+12
            tick(8)
            local movement={enabled=true}
            function movement:IsValid()return true end
            function movement:GetOwner()return enemy end
            function movement:IsActive()return self.enabled end
            function movement:IsFalling()return true end
            enemy.CharacterMovement=movement
            hp.Health=0
            local before=calls
            local start=enemy.z
            -- Reproduce the observed 0.27 s montage with a falling capsule.
            for i=1,19 do
                tick()
                assert(ctx.handGrab=="l" and not handle)
                enemy.z=enemy.z+last.Z*.014-490*.014*.014
            end
            assert(calls>before and math.abs(enemy.z-start)<.1,messages)
            movement.enabled=false
            before=calls;tick(3)
            assert(calls==before and not handle)
            local impulses=0
            function target:GetPhysicsLinearVelocity()return pt(80,12,-260) end
            function target:AddImpulseToAllBodiesBelow(v,b,vel,include)
                impulses=impulses+1
                assert(b=="pelvis" and vel and include and v.X==0 and v.Y==0 and v.Z==260)
            end
            -- Native physics starts lower than the last supported pose.
            enemy.z=start-30;target.rag=true;tick()
            assert(handle.c==target and handle.target.Z>134 and calls==before,messages)
            assert(math.abs(handle.target.Z-handle.at.Z-30)<.01)
            assert(impulses==1 and messages:find("brake=260"))
            handle.c=nil;tick(6)
            assert(impulses==1 and handle.c==target and ctx.handGrab=="l")
            P.leftGrip=0;tick()
            assert(not handle.c and not messages:find("throw"))
        """)

    def test_limb_grip_waits_for_real_torso_and_returns_to_same_limb(self):
        self.lua.execute("""
            pose.left.hand.p=v(40,-55,134)
            catch()
            hp.Health=0
            tick(6)
            assert(not target.sim.upperarm_l and target.sim.upperarm_r and not handle)
            target.rag=true;tick()
            assert(handle.bone=="upperarm_l" and ctx.handGrab=="l",messages)
            function target:IsBoneHiddenByName(k)return k=="upperarm_l" end
            tick()
            assert(handle.bone~="upperarm_l" and handle.c==target and ctx.handGrab=="l")
        """)

    def test_torso_simulation_precedes_death_notification(self):
        self.lua.execute("""
            catch()
            local before=calls
            function hp:IsAlive()return true end
            function target:GetPhysicsLinearVelocity()return pt(0,0,180) end
            hp.Health=0;target.rag=true;tick()
            assert(ctx.handGrab=="l" and handle.c==target and handle.bone=="spine_03")
            assert(not target.impulse and calls==before)
            P.leftGrip=0;tick()
            assert(not handle.c and not target.impulse)
        """)

    def test_disabled_capsule_and_released_grip_never_receive_pending_motion(self):
        self.lua.execute("""
            catch()
            tick()
            local movement={}
            function movement:IsValid()return true end
            function movement:GetOwner()return enemy end
            function movement:IsActive()return true end
            function movement:IsFalling()return false end
            enemy.CharacterMovement=movement
            local before=calls
            hp.Health=0;tick(5)
            assert(calls==before and not handle)
            function movement:IsFalling()return true end
            P.leftGrip=0;tick()
            target.rag=true;tick(6)
            assert(calls==before and not handle and not target.impulse and not ctx.handGrab)
        """)

    def test_throw_during_death_waits_for_pelvis(self):
        self.lua.execute("""
            catch()
            hp.Health=0
            function hp:IsAlive()return not died end
            tick(2)
            local launches=calls
            release()
            assert(calls==launches and not ctx.handGrab and not target.impulse and not handle,messages)
            tick(7)
            died=true;target.rag=true;tick(2)
            assert(target.impulse and target.impulse.X>1600 and shots==0 and calls==launches,messages)
            target.impulse=nil;tick(5)
            assert(not target.impulse)
        """)

    def test_negative_hp_corpse_and_fainted_guard(self):
        self.lua.execute("""
            hp.Health=-8;hp.bCanHealthBeDecreased=false;enemy.bCanBeDamaged=false
            function target:K2_GetComponentLocation()return pt(-900,0,10)end
            target.rag=true;catch()
            assert(handle.c==target and shots==0)
            function hp:IsFainted()return true end
            tick()
            assert(not ctx.handGrab and not handle.c and messages:find("reason=fainted"))
            P.leftGrip=0;tick()
            P.leftGrip=1;tick(10)
            assert(not ctx.handGrab and not handle.c and shots==0)
        """)

    def test_cosmetic_target_cannot_steal_an_existing_grip(self):
        self.lua.execute("""
            catch()
            local w={held=true,side="r",spinning=true,leftTarget={}}
            tick(5,w)
            assert(ctx.handGrab=="l" and not messages:find("grip end"),messages)
            w.reloadHand="l";tick(1,w)
            assert(not ctx.handGrab and target.mode==1 and messages:find("reason=busy"))
        """)

    def test_no_physics_timeout_and_foreign_handle_are_safe(self):
        self.lua.execute("""
            catch()
            hp.Health=0;tick(90)
            assert(not ctx.handGrab and not handle and messages:find("reason=torso%-timeout"))
            assert(target.mode==1 and target.weight==0 and not messages:find("throw"))
            P.leftGrip=0;tick()
            target.rag=true;catch()
            handle.c=mesh;tick(4)
            assert(handle.c==mesh and not handle.releases and handle.ticking)
            P.leftGrip=0;tick()
            assert(handle.c==mesh and not handle.releases)
        """)

    def test_spike_zones_and_single_hit_per_entry(self):
        for height, y, expected in ((126,20,140),(166,20,0),(151,20,0),(116,-31,180)):
            self.setUp()
            self.lua.execute(f"""
                enemy.x,enemy.y=92,{y}
                pose.right.hand.p.z={height}
                spike()
                assert(shots==0 and calls==0)
                for i=1,8 do pose.right.hand.p.x=40+i*3;tick() end
                tick(10)
                assert(shots==1 and math.abs(hp.Health-{expected})<.01 and calls==0,messages)
            """)

    def test_spike_held_target(self):
        self.lua.execute("""
            enemy.x=61
            catch()
            pose.right.hand.p=v(14,-19,126)
            spike()
            for i=1,5 do pose.right.hand.p.x=14+i*3;tick() end
            assert(ctx.handGrab=="l" and shots==1 and hp.Health==140,messages)
            assert(#decals==1 and parts[3].visible and parts[3].capture and parts[3].collision==0)
        """)

    def test_spike_straight_wet_tip_and_bone_decal(self):
        self.lua.execute("""
            enemy.x,enemy.y=92,20
            spike()
            assert(not parts[3] and #decals==0)
            assert(parts[1].Roughness_Multiplier<.5 and parts[2].ClearCoatRoughness<.1)
            thrust()
            tick(12)
            assert(shots==1 and #decals==1 and parts[3].visible and ctx.spikeWrist,messages)
            local slot,tip,wet=decals[1],parts[2],parts[3]
            assert(slot.bone:match("spine") and slot.ttl==18 and slot.point.X>75 and slot.point.X<80)
            assert(math.abs(slot.rot.Yaw)<.01 and wet.tint.X>wet.tint.Y*12 and wet.Roughness<.2)
            assert(wet.t.Scale3D.Z<tip.t.Scale3D.Z)
            local function apex(obj) return obj.t.Translation.X+50*obj.t.Scale3D.Z end
            assert(math.abs(apex(wet)-apex(tip))<.001)
            withdraw()
            assert(not ctx.spikeWrist and wet.visible)
            local before=wet.t.Scale3D.Z
            thrust()
            assert(shots==2 and #decals==2 and wet.t.Scale3D.Z>before and #parts==3)
            P.rightGrip,P.rightTrigger=0,0
            tick(12)
            assert(not wet.visible and not parts[1].visible)
            pose.right.hand.p.x=40
            spike()
            assert(not wet.visible and #decals==2)
        """)

    def test_spike_no_mark_for_armor_wall_or_unconfirmed_hit(self):
        for scenario in ("enemy.ArmoredBoneHit=true", "occluded=true", "hp.bCanHealthBeDecreased=false",
                         "hp.ImmortalityThreshold=210", "civilian=true", "noEnemy=true;wall=true"):
            self.setUp()
            self.lua.execute(f"""
                enemy.x,enemy.y=92,20
                {scenario}
                spike()
                thrust()
                assert(#decals==0 and #parts==2 and ctx.spikeActive,messages)
            """)

    def test_puncture_fallback_and_tracking_reset(self):
        for scenario in ("target.bReceivesDecals=false", "failDecal=true", "noWound=true"):
            self.setUp()
            self.lua.execute(f"""
                enemy.x,enemy.y=92,20
                {scenario}
                spike()
                thrust()
                assert(shots==1 and #decals==0 and #parts==5 and ctx.spikeWrist,messages)
                assert(parts[4].visible and parts[5].visible and parts[5].bone:match("spine"))
                assert(parts[4].tint.X>parts[5].tint.X and parts[5].world.Translation.X<parts[4].world.Translation.X)
                P.armInput=false
                tick()
                for _,obj in ipairs(parts) do assert(not obj.visible and not obj.bone) end
                assert(target.mode==nil)
            """)

    def test_puncture_capacity_expiry_and_reuse(self):
        self.lua.execute("""
            enemy.x,enemy.y=92,20
            target.bReceivesDecals=false
            spike()
            for i=1,14 do
                hp.Health=210
                thrust()
                withdraw()
            end
            assert(shots==14 and #parts==27 and #body.handInsert.marks==12,messages)
            tick(1300)
            assert(ctx.spikeActive and not parts[3].visible and not body.handInsert.checkMarks)
            for i=4,#parts do assert(not parts[i].visible and not parts[i].bone) end
            hp.Health=210
            thrust()
            assert(parts[3].visible and parts[4].visible and #parts==27)
        """)

    def test_missing_cosmetics_do_not_break_latch(self):
        self.lua.execute("""
            enemy.x,enemy.y=92,20
            noWound,noTint=true,true
            spike()
            thrust()
            tick(12)
            assert(shots==1 and #decals==0 and #parts==2 and ctx.spikeWrist,messages)
            assert(hp.Health==140 and ctx.spikeActive and not messages:find("spike disabled"))
        """)

    def test_spike_requires_a_new_stroke(self):
        for z,y,blows in ((126,20,3),(116,-31,7)):
            self.setUp()
            self.lua.execute(f"""
                enemy.x,enemy.y=92,{y}
                pose.right.hand.p.z={z}
                spike()
                for n=1,{blows} do
                    for i=1,7 do pose.right.hand.p.x=40+i*3;tick() end
                    tick(4)
                    for i=6,0,-1 do pose.right.hand.p.x=40+i*3;tick() end
                    assert(shots==n and calls==0,messages)
                end
                assert(hp.Health==0,messages)
            """)

    def test_cooked_primitive_resolved_only_once(self):
        self.lua.execute("""
            noCone=true
            loads=0
            function LoadAsset(path)
                loads=loads+1
                assert(path=="/Engine/BasicShapes/Cone.Cone")
                function cls:GetFullName()return "StaticMesh "..path end
                return cls
            end
            spike()
            P.rightTrigger=0;tick(12)
            spike()
            assert(loads==1 and #parts==2)
        """)

    def test_invalid_reflection_and_paused_grip(self):
        self.lua.execute("""
            enemy.AIThrowingMechanicReceiver={IsValid=false}
            catch()
            P.ns=P.ns+100000000
            tick()
            assert(not ctx.handGrab and target.mode==1 and not messages:find("throw"))
            tick(15)
            assert(not ctx.handGrab)
            P.leftGrip=0;tick()
            catch()
            hp.gone=true
            tick(20)
            assert(not ctx.handGrab and target.mode==1 and shots==0)
        """)


    def test_punch_has_soft_knee_and_preserves_lateral_momentum(self):
        self.lua.execute("""
            function target:GetPhysicsLinearVelocity()return pt(680,480,135) end
            local apply=lib.ApplyDamage
            function lib:ApplyDamage(...)
                target.rag=true
                return apply(self,...)
            end
            punch()
            assert(shots==1 and peak>1050 and peak<1120 and last.Z==188,messages)
            assert(target.impulse.X<450 and target.impulse.Y==0 and target.impulse.Z<85,messages)
        """)

    def test_spike_wrist_stops_at_surface_and_withdrawal_rearms_once(self):
        for z,y,limit in ((126,20,7.6),(166,20,5.1),(116,-31,3.7)):
            self.setUp()
            self.lua.execute(f"""
                enemy.x,enemy.y=92,{y}
                pose.right.hand.p.z={z}
                local events={{}}
                package.loaded.audio_vr={{stab=function(alive,ns,health)
                    events[#events+1]={{alive=alive,ns=ns,health=health}}
                end}}
                local apply=lib.ApplyDamage
                function lib:ApplyDamage(...)
                    local n=apply(self,...)
                    if hp.Health<=0 then target.rag=true end
                    return n
                end
                spike();thrust()
                for i=1,12 do pose.right.hand.p.x=61+i*3;tick() end
                assert(ctx.spikeWrist and not ctx.hitCue and shots==1 and calls==0,messages)
                assert(#events==1 and events[1].alive and events[1].health==hp and events[1].ns<P.ns)
                local tip=parts[2].t
                local apex=tip.Translation.X+50*tip.Scale3D.Z
                assert(math.abs(apex-decals[1].point.X-{limit})<.1,apex)
                if hp.Health==0 then
                    assert(handle and handle.c==target and handle.target.X==decals[1].point.X,messages)
                end
                for i=18,0,-1 do pose.right.hand.p.x=40+i*3;tick() end
                assert(not ctx.spikeWrist and (not handle or not handle.c))
                local alive=hp.Health>0
                thrust()
                assert(#events==2 and events[2].alive==alive and calls==0 and not target.impulse,messages)
                P.rightGrip=0;tick()
                assert(not handle or not handle.c)
            """)

    def test_pin_survives_death_handoff_and_releases_on_reset(self):
        self.lua.execute("""
            enemy.x,enemy.y=92,20
            pose.right.hand.p.z=166
            function hp:IsAlive()return not target.rag end
            spike();thrust()
            assert(hp.Health==0 and ctx.spikeWrist and not handle,messages)
            enemy.x=enemy.x+9
            tick(6)
            assert(ctx.spikeWrist and shots==1 and calls==0,messages)
            target.rag=true;tick(4)
            assert(handle and handle.c==target and not target.impulse)
            P.ns=P.ns+54000000
            tick()
            assert(ctx.spikeWrist and handle.c==target and shots==1 and calls==0,messages)
            hands.reset("lost")
            assert(handle.releases==1 and not handle.c and not handle.ticking)
        """)

if __name__ == "__main__":
    unittest.main()
