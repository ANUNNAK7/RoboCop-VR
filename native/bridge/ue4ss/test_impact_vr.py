"""Native map contacts and repeated body hits. Uses only local Lua fixtures."""
import unittest

from lupa.lua54 import LuaRuntime

if __package__:
    from . import test_hands_vr as fixtures, test_contact_vr as contact
else:
    import test_hands_vr as fixtures, test_contact_vr as contact


WORLD = r"""
local M=require("impact_vr")
local Glass=require("glass_vr")
local s={pawn=pawn,pc=pc,body=body,sys=server,lib=lib,kind=cls,eye=v(0,0,178),time=1,ns=1e9,
    travel=v(0,0,0),dt=.014,punch={}}
local w={held=true,side="r",actor=obj(),palm=joint(55,-20,130),muzzle=v(10,-20,130),dir=v(1,0,0)}
local c={p=P,dt=.014}
local tap={point=v(65,0,125),normal=v(-1,0,0)}
local l,r={grip=true,fist=true},{grip=true,fist=true}
local pane,root,interaction,interactor=obj(),obj(),obj(),obj()
local native,traceEvents,used,launches,fx,impulses=0,0,0,0,0,0
local id="BP_DSTR_GlassWall_01"
local folder="Physical/Arch/"
local function short()return "BlueprintGeneratedClass /Game/Blueprints/MapObjects/"..folder..id.."."..id.."_C" end
pane.bHidden,pane.bCanBeDamaged=false,true
pane.RootComponent,pane.Interactive,pane.Breachable=root,interaction,interaction
function root:GetOwner()return pane end
function pane:GetOwner()return self.owner end
function pane:GetAttachParentActor()return self.mount end
function pane:GetClass()return self end
function pane:GetFullName()return short()end
function pane:K2_GetActorLocation()return pt(65,0,125)end
function interactor:AreInteractionsBlocked()return self.blocked==true end
pawn.PawnInteractionComponent=interactor
interaction.bEnableInteractionPossibility=true
function interaction:GetOwner()return pane end
function interaction:OnFPPInteraction(p)
    assert(p==pawn and self.bEnableInteractionPossibility)
    used=used+1
end
function lib:ApplyDamage(a,n,ctl,p,damage)
    assert(a==pane and ctl==pc and p==pawn and damage==cls)
    native=native+1
    self.amount=n
    if self.fails then error("rejected") end
end
local candidate="BP_PhysicalDestructibleGlass_Base_C"
function FindAllOf(k)
    searches=searches+1
    if k=="CH_Enemy_Base_C" then return noEnemy and {} or {enemy} end
    if k==candidate then return {pane} end
    return {}
end
function server:LineTraceSingle(p,a,b,channel,complex,ignore,debug,out)
    traceEvents=traceEvents+1
    assert(p==pawn and channel==0 and ignore[1]==pawn and ignore[2]==owner)
    if ignore[3]==enemy or ignore[3]==pane then return self.occluded==true end
    out.Time=self.time or .7
    out.bStartPenetrating=self.inside
    return not self.gone
end
local function noop()end
local function frame(dt,weapon,query,strike)
    s.time=s.time+(dt or .014);s.ns=s.time*1e9
    P.ns=s.ns
    M.impact(s,c,weapon,l,r,query or noop,strike or noop)
    c.palmContact,c.weaponContact,c.weaponSpeed=nil,nil,nil
end
local function blow(speed)
    c.palmContact={l={hit=tap,speed=speed or 310}}
    frame()
end
local function settle()for i=1,14 do frame() end end
local function lookup(path)
    local o=obj()
    function o:GetFullName()
        local kind=path:find("MI_") and "MaterialInstanceConstant" or path:find("/M_") and "Material" or
            path:find("/P_") and "NiagaraSystem" or "SkeletalMesh"
        return kind.." "..path
    end
    return o
end
local niagara=obj()
function niagara:SpawnSystemAtLocation(p,model,point,rot,scale,destroy,play,pool,pre)
    assert(p==pawn and scale.X>0 and pre and destroy and play and pool==0)
    fx=fx+1
    if not self.cull then return obj() end
end
local oldFind=StaticFindObject
function StaticFindObject(path)
    if path:find("Default__Niagara") then return niagara end
    if path:find("DMG_Projectiles") then return end
    if path:find("/Game/") then
        if missing and path:find(missing,1,true) then return end
        return lookup(path)
    end
    return oldFind(path)
end
enemy.bCanBeDamaged=true
hp.bCanBeDamagedAfterDeath=true
hp.bAllowBloodyDismember=true
hp.BoneDamageThreshold=50
hp.TimeToClearAccumulatedDamage=1
hp.Health=0
target.rag=true
function target:GetBoneMass(k) return 4 end
function target:GetPhysicsLinearVelocity()return pt(self.velocity or 0,0,0)end
function target:IsBoneHiddenByName(k)return self.hidden==k end
function target:HideBoneByName(k,op)
    assert(op==0 and self.cover and self.cover.visible and self.cover.leader==self and self.cover.collision==0)
    self.hidden=k
end
function target:AddImpulseAtLocation(delta,point,k)
    assert(delta.X>0 and point.X>0 and k)
    impulses=impulses+1
end
function enemy:AddComponentByClass(kind)
    local o=obj()
    target.cover=o
    function o:GetOwner()return enemy end
    function o:SetVisibility(flag)self.visible=flag end
    function o:IsVisible()return self.visible end
    function o:SetCollisionEnabled(n)self.collision=n end
    function o:GetCollisionEnabled()return self.collision end
    function o:SetGenerateOverlapEvents(b)assert(not b)end
    function o:SetSkinnedAssetAndUpdate(model)self.SkinnedAsset=model end
    function o:K2_AttachToComponent(m)self.parent=m;return true end
    function o:GetAttachParent()return self.parent end
    function o:SetLeaderPoseComponent(m)self.leader=m end
    function o:SetHiddenInGame(b)assert(not b)end
    function o:K2_DestroyComponent()self.gone=true end
    return o
end
local row={hp=hp,mesh=target,actor=enemy}
local hit={actor=enemy,row=row,component=target,bone="lowerarm_r",boneIndex=target:GetBoneIndex("lowerarm_r"),
    point=v(57,35,121),t=.95,normal=v(-1,0,0)}
local function query()return hit end
local function hand()M.hit(s,hit,w.dir,235,"punch")end
local function pre()
    s.lastWeapon=nil
    w.muzzle=v(10,35,121)
    frame(.014,w,query)
    pawn.WeaponComponent=obj()
    local t={side=w.side,ns=s.ns,real=true,auto=true,pawn=pawn,slot=pawn.WeaponComponent,item=w.actor,neutral=true}
    local stats={hit=hit.point,shots=0,ammo=8}
    function w.actor:GetHitDamage()return 28 end
    c.impactFire(t,c,w,stats,.9)
    return t,stats
end
local function post(t,stats)
    frame(.02,w,query)
    stats.shots,stats.ammo=1,7
    t.shooting,t.ns=true,s.ns
    c.impactFire(t,c,w,stats,.9)
end
"""


class ImpactTests(unittest.TestCase):
    def run_lua(self, code, planes=False):
        lua = LuaRuntime(unpack_returned_tuples=True)
        old = fixtures.bridge.parents[2] / "src/rcvr"
        for module in ("motion", "grasp", "sweep", "palms", "armor", "impact"):
            lua.globals().package.loaded[module] = lua.execute((old / f"{module}.lua").read_bytes())
        for module in ("glass_vr", "impact_vr", "contact_vr", "props_vr", "armor_vr"):
            lua.globals().package.loaded[module] = lua.execute((fixtures.scripts / f"{module}.lua").read_bytes())
        lua.globals().hands = lua.execute((fixtures.scripts / "hands_vr.lua").read_bytes())
        lua.execute(fixtures.scene + WORLD + (contact.planes if planes else "") + code)

    def test_idle_contacts_and_shared_cooldown(self):
        self.run_lua("""
            for i=1,300 do frame(.014,w) end
            assert(searches==0 and traceEvents==0)
            blow(110)
            assert(searches==0)
            blow()
            assert(native==1 and lib.amount==1000 and used==0 and searches==1)
            assert(not Glass.reserve(pane:GetAddress(),s.ns))
            blow();settle()
            assert(native==1)
            frame(.15);blow()
            assert(native==2 and searches==1)
            local attempts=traceEvents
            settle()
            assert(traceEvents==attempts)
        """)

    def test_palm_integration(self):
        self.run_lua("""
            wallX=60
            P.leftGrip,P.leftTrigger=1,1
            pose.left.hand.p.x=20
            tick(3)
            local event=false
            for i=1,7 do
                pose.left.hand.p.x=20+i*6
                tick()
                event=event or ctx.palmContact and ctx.palmContact.l
            end
            assert(event and event.speed>=120,messages)
            assert(native==1,messages)
        """, planes=True)

    def test_fast_knuckles_hit_complex_only_physical_object_once(self):
        self.run_lua("""
            noEnemy=true
            id,folder,candidate="BP_DSTR_Bottle_01","Physical/","BP_PhysicalBase_C"
            function server:LineTraceSingle(p,a,b,channel,complex,ignore,debug,out)
                if not complex or ignore[3]==pane or a.X>60 or b.X<60 then return false end
                out.Time=(60-a.X)/(b.X-a.X)
                out.ImpactNormal=pt(-1,0,0)
                return true
            end
            punch()
            tick(10)
            assert(native==1 and messages:find("knuckle BP_DSTR_Bottle_01"),messages)
        """)

    def test_body_breaks_pane_resumes_only_after_clear_then_stops_on_wall(self):
        self.run_lua("""
            hp.Health=210
            target.rag=false
            candidate="BP_SkeletalDestr_Base_C"
            local glassHP=obj()
            pane.Health=glassHP
            glassHP.Health=100
            function glassHP:GetOwner()return pane end
            local blocked=true
            function server:LineTraceSingle(p,a,b,ch,complex,ignore,debug,out)
                if not blocked or ignore[4]==pane or not (a.X<170 and b.X>=170) then return false end
                assert(ignore[3]==enemy)
                out.Time=(170-a.X)/(b.X-a.X)
                return true
            end
            function lib:ApplyDamage(a,n,ctl,p,damage)
                if a==pane then
                    assert(n==1000 and damage==cls)
                    native=native+1;glassHP.Health=0
                else
                    assert(a==enemy and not blocked)
                    shots=shots+1;hp.Health=math.max(0,hp.Health-n)
                end
            end
            catch();release()
            local before=calls
            for i=1,3 do enemy.x=enemy.x+25;tick() end
            tick(3)
            assert(native==1 and shots==0 and calls==before,messages)
            blocked=false;tick()
            assert(calls==before+1 and last.X>1600 and shots==0,messages)
            for i=1,4 do enemy.x=enemy.x+25;tick() end
            tick(4)
            assert(native==1 and shots==1 and hp.Health==0,messages)
        """)

    def test_ragdoll_throw_through_glass_only_applies_impulses(self):
        self.run_lua("""
            local blocked=true
            local pushes=0
            function target:AddImpulseToAllBodiesBelow(imp,bone,change,include)
                assert(imp.X>1500 and bone=="pelvis" and change and include)
                pushes=pushes+1
            end
            function server:LineTraceSingle(p,a,b,ch,complex,ignore,debug,out)
                if not blocked or ignore[4]==pane or not (a.X<170 and b.X>=170) then return false end
                assert(ignore[3]==enemy)
                out.Time=(170-a.X)/(b.X-a.X)
                return true
            end
            catch();release();tick()
            for i=1,4 do enemy.x=enemy.x+25;tick() end
            tick(2)
            assert(native==1 and pushes==1 and calls==0 and shots==0,messages)
            blocked=false;tick()
            assert(pushes==2 and calls==0 and shots==0,messages)
        """)

    def test_office_sill_with_no_visibility_response_does_not_kill_npc(self):
        setup = """
            hp.Health=58;target.rag=false
            id="BP_DSTR_GlassWall_08"
            candidate=id.."_C"
            pane.StaticMesh=root
            function root:GetCollisionEnabled()return 3 end
            function root:GetClosestPointOnCollision(at,out,bone)
                out.X,out.Y,out.Z=174,at.Y,at.Z+33
                return math.sqrt((174-at.X)^2+33^2)
            end
            function server:LineTraceSingle()return false end
            function lib:ApplyDamage(a,n)
                if a==pane then native=native+1 else shots=shots+1;hp.Health=0 end
            end
            catch();release()
            local before=calls
            for i=1,3 do enemy.x=enemy.x+25;tick() end
            tick(7)
            assert(hp.Health==58 and native==1 and shots==0 and calls==before,messages)
        """
        self.run_lua(setup+"""
            tick(17)
            assert(native==1 and hp.Health==58 and shots==0 and calls==before,messages)
        """)
        self.run_lua(setup+"""
            pane.Broken=true
            tick()
            assert(native==1 and shots==0 and hp.Health==58 and calls==before+1,messages)
            for i=1,4 do enemy.x=enemy.x+25;tick() end
            tick(5)
            assert(shots==1 and native==1,messages)
        """)

    def test_npc_glass_double_physics_step_and_midflight_health_loss(self):
        self.run_lua("""
            hp.Health=96;target.rag=false
            id="BP_Destructible_GlassWallBASE_01"
            candidate=id.."_C"
            pane.StaticMesh=root
            function root:GetCollisionEnabled()return 3 end
            function root:GetClosestPointOnCollision(at,out,bone)
                out.X,out.Y,out.Z=185,at.Y,at.Z
                return math.abs(185-at.X)
            end
            function server:LineTraceSingle()return false end
            function lib:ApplyDamage(a,n)
                if a==pane then native=native+1;pane.Broken=true
                else shots=shots+1;hp.Health=0 end
            end
            catch();release()
            local before=calls
            tick();enemy.x=enemy.x+82;hp.Health=63;tick()
            assert(native==1 and shots==0 and calls==before,messages)
            tick()
            assert(calls==before+1 and last.X>1600 and last.X<2200,messages)
            for i=1,3 do enemy.x=enemy.x+34;tick() end
            tick(4)
            assert(native==1 and hp.Health==0 and shots==1,messages)
        """)

    def test_oblique_npc_capsule_after_missed_frame_not_a_teleport(self):
        setup = """
            hp.Health=96;target.rag=false
            id="BP_Destructible_GlassWallBASE_01"
            candidate=id.."_C"
            pane.StaticMesh=root
            function root:GetCollisionEnabled()return 3 end
            function root:GetClosestPointOnCollision(at,out,bone)
                out.X,out.Y,out.Z=142,at.Y,at.Z
                return math.abs(142-at.X)
            end
            function server:LineTraceSingle()return false end
            catch();release()
            P.ns=P.ns+54000000
            enemy.x=enemy.x+40
        """
        self.run_lua(setup+"""
            enemy.y=enemy.y+90;tick()
            assert(native==1 and shots==0 and messages:find("via=mesh/centre"),messages)
        """)
        self.run_lua(setup+"""
            enemy.y=enemy.y+290;tick()
            assert(native==0 and shots==0 and messages:find("throw end jump"),messages)
        """)

    def test_ragdoll_head_hits_high_glass_even_with_inherited_launch(self):
        setup = """
            id="BP_Destructible_GlassWallBASE_01"
            candidate=id.."_C"
            pane.StaticMesh=root
            local count=0
            function target:GetPhysicsLinearVelocity()return pt(3000,0,800) end
            function target:AddImpulseToAllBodiesBelow()count=count+1 end
            function root:GetCollisionEnabled()return 3 end
            function root:GetClosestPointOnCollision(at,out,bone)
                out.X,out.Y,out.Z=144,at.Y,math.max(158,at.Z)
                return math.sqrt((out.X-at.X)^2+(out.Z-at.Z)^2)
            end
            function server:LineTraceSingle(p,a,b,ch,complex,ignore,debug,out)
                return self.occluded and ignore[4]==pane or false
            end
            catch();release()
        """
        self.run_lua(setup+"""
            enemy.x=enemy.x+78;tick()
            assert(native==1 and messages:find("via=mesh/head") and count==0,messages)
            tick(5)
            assert(native==1 and shots==0 and count==0)
        """)
        for change in ("server.occluded=true", "function target:IsBoneHiddenByName(k)return k=='head' end"):
            self.run_lua(setup+change+"""
                enemy.x=enemy.x+78;tick(4)
                assert(native==0 and shots==0 and count==0,messages)
            """)

    def test_reject_foreign_unavailable_hidden_or_occluded(self):
        for change in (
            'folder="Events/"', 'id="BP_DSTR_GlassWall_Event_01"', 'pane.mount=obj()',
            'pane.owner=obj()', 'pane.bHidden=true', 'pane.bCanBeDamaged=false',
            'pane.bBroken=true', 'server.inside=true', 'server.time=.21',
            'server.occluded=true', 'tap.depth=1', 'tap.overlap=true', 'P.preview=true',
            'P.leftLost=true', 'P.armInput=false', 'P.a=true', 'l.fist=false', 'l.busy=true',
        ):
            with self.subTest(change=change):
                self.run_lua(change + ';blow();settle();assert(native==0 and used==0)')

    def test_thrown_object_can_break_glass_but_not_activate_story_door(self):
        throw = """
            c.propContact,c.propSpeed=tap,440
            frame()
            c.propContact,c.propSpeed=nil,nil
            settle()
        """
        self.run_lua(throw + 'assert(native==1 and used==0)')
        self.run_lua("""
            id,folder="BP_SingleDoor","Interactives/Doors/"
            candidate="BP_InteractiveDoor_Base_C"
            pane.bLocked,pane.bInteractive,pane.bClosed=false,true,true
        """ + throw + 'assert(native==0 and used==0)')

    def test_authorised_wall_and_door(self):
        self.run_lua("""
            id,folder="B_BreachableWallCourthouse_01",""
            pawn.BreachOverlapActor=pane
            blow(165)
            assert(used==0 and native==0)
            blow(270)
            assert(used==1 and native==0)
            blow()
            assert(used==1 and native==0)
        """)
        for change in ("", "pane.bLocked=true", "interactor.blocked=true",
                       "interaction.bEnableInteractionPossibility=false", "interaction.bPerformSkillCheck=true"):
            with self.subTest(change=change):
                self.run_lua("""
                    id,folder="BP_SingleDoor","Interactives/Doors/"
                    candidate="BP_InteractiveDoor_Base_C"
                    pane.bLocked,pane.bInteractive,pane.bClosed=false,true,true
                """ + change + "\nblow();settle();assert(native==0 and used==" + ("0" if change else "1") + ")")

    def test_weapon_edge_rear_pad_and_no_walking_damage(self):
        self.run_lua("""
            frame(nil,w)
            c.weaponContact,c.weaponSpeed=tap,250
            s.travel=v(3.5,0,0)
            frame(nil,w)
            assert(native==0)
            s.travel=v(0,0,0)
            c.weaponContact,c.weaponSpeed=tap,250
            frame(nil,w)
            assert(native==1)
            frame(.32,w)
            w.alt={hull={{x=-22,y=0,z=0,r=4,name="rear"}}}
            local function kick(session,hit,dir,power)
                assert(session==s and dir.x>.99 and power>=175)
                launches=launches+1
            end
            w.palm=joint(60,-20,130)
            frame(.014,w,query,kick)
            assert(launches==1 and native==1)
        """)

    def test_shield_reaction_skips_impulse_until_release(self):
        self.run_lua("""
            s.hold={row=row,bone=hit.bone}
            M.hit(s,hit,w.dir,0,"shot",21)
            assert(impulses==0 and fx==1 and not target.hidden,messages)
            s.hold=nil;frame(.15)
            M.hit(s,hit,w.dir,0,"shot",21)
            assert(impulses==1 and fx==2,messages)
        """)

    def test_body_debit_before_damage_and_threshold(self):
        self.run_lua("""
            local t,stats=pre()
            assert(t.corpse and impulses==0 and fx==0)
            post(t,stats)
            assert(impulses==1 and fx==1 and not target.hidden)
            frame(.09)
            t,stats=pre()
            target.velocity=600
            post(t,stats)
            assert(impulses==1 and not target.hidden)
            frame(.12)
            assert(not target.hidden)
            frame(.02)
            assert(target.hidden=="lowerarm_r" and target.cover.visible and native==0,messages)
            assert(fx==4 and shots==0)
        """)

    HEAD = """
            local old,skin,wound,h=obj(),obj(),obj(),obj()
            local slots={[0]=skin,[1]=wound}
            enemy.Head=h
            h.SkinnedAsset=old
            function h:GetOwner()return enemy end
            function h:GetAttachParent()return target end
            function h:IsVisible()return true end
            function h:ComponentHasTag(tag)return tag=="Head" end
            function h:GetNumMaterials()return 2 end
            function h:GetMaterial(i)return slots[i] end
            function h:SetMaterial(i,mat)slots[i]=mat end
            function h:GetMaterialIndex(id)return id=="Skin" and 0 or self.fail and -1 or 1 end
            function h:SetSkinnedAssetAndUpdate(asset)self.SkinnedAsset=asset end
            bones[1],bones[#bones+1]="root","head"
            local key=target:GetBoneIndex("Head")
            local oldName,oldSocket=target.GetBoneName,target.GetSocketLocation
            function target:GetBoneName(i)return i==key and "Head" or oldName(self,i) end
            function target:GetSocketLocation(k)
                assert(k~="head","must use the original Head FName")
                return oldSocket(self,k:lower())
            end
            target.GetCenterOfMass=target.GetSocketLocation
            hit.point,hit.bone,hit.boneIndex=v(57,-20,162),"Head",key
        """

    def test_head_model_and_missing_material_rollback(self):
        self.run_lua(self.HEAD + """
            hand()
            frame(.14)
            assert(h.SkinnedAsset~=old and slots[0]~=skin and slots[1]~=wound)
            assert(row.released.head and not target.hidden and shots==0)
            hand()
            assert(fx==2 and #s.impactState.pending==0)
        """)
        self.run_lua(self.HEAD + """
            h.fail=true
            hand()
            frame(.14)
            assert(h.SkinnedAsset==old and slots[0]==skin and slots[1]==wound)
            assert(not row.released and not target.hidden and shots==0)
            assert(messages:find("IMPACT kept head slots"),messages)
        """)

    def test_single_verified_head_round_real_bone_query(self):
        setup = self.HEAD + """
            w.muzzle=v(10,-20,165)
            pawn.WeaponComponent=obj()
            local t={side=w.side,real=true,auto=true,pawn=pawn,slot=pawn.WeaponComponent,
                item=w.actor,neutral=true}
            local stats={hit=v(900,-20,165),shots=0,ammo=8}
            function w.actor:GetHitDamage()return 21 end
            local function step(shots)
                local f=tick(1,w)
                t.ns=P.ns
                stats.shots,stats.ammo=shots,stats.ammo-shots
                f.impactFire(t,f,w,stats,.9)
                t.shooting=true
            end
            local hat=obj()
            enemy.Hat=hat
            function hat:GetOwner()return enemy end
            function hat:GetAttachParent()return h end
            function hat:IsVisible()return not self.hidden end
            function hat:SetVisibility(on)self.hidden=not on end
        """
        for variant in ('', 'missing="P_ImpactHeadshot_01"', '''
            target.rag,target.any=false,true
            function target:GetBoneMass()error("no physics at socket")end
            function target:GetCenterOfMass()error("no physics at socket")end
            function target:GetPhysicsLinearVelocity()error("no physics at socket")end
        ''', '''
            t.auto=false
            w.alt={profile={token="short"}}
        '''):
            with self.subTest(case=variant):
                self.run_lua(setup + variant + """
                    step(0)
                    assert(t.corpse and t.corpse.hit.bone=="Head",messages)
                    step(1)
                    assert(h.SkinnedAsset==old and not hat.hidden)
                    tick(12,w)
                    assert(h.SkinnedAsset:GetFullName():find("SK_HeadGore_01"),messages)
                    assert(hat.hidden and slots[0]~=skin and slots[1]~=wound)
                    assert(hp.BoneDamageThreshold==50 and not target.hidden and shots==0)
                    assert(impulses==(target.rag and 1 or 0) and not messages:find("fire error"),messages)
                    assert(messages:find("IMPACT model head"),messages)
                    assert(fx==(missing and 3 or 2),messages)
                    local total=fx
                    step(0);step(1);tick(12,w)
                    assert(fx==total,messages)
                """)
        for change in (
            'hp.Health=1;step(0);hp.Health=0;step(1)',
            'step(0);step(0)', 'step(0);step(1);hp.Health=2',
            'step(0);step(1);target.hidden="Head"',
            'target.rag=false;step(0);step(1)',
            'step(0);step(1);enemy.Head=obj()',
            'missing="MI_Head_Gore_02";step(0);step(1)',
            'missing="SK_HeadGore_01";step(0);step(1)',
            'niagara.cull=true;step(0);step(1)',
        ):
            with self.subTest(change=change):
                self.run_lua(setup + change + """
                    tick(12,w)
                    assert(h.SkinnedAsset==old and not hat.hidden and shots==0,messages)
                    assert(not messages:find("IMPACT model head"),messages)
                """)

    def test_real_bone_query_before_floor_or_empty_sky(self):
        setup = """
            w.muzzle=v(10,35,121)
            pawn.WeaponComponent=obj()
            local t={side=w.side,real=true,auto=true,pawn=pawn,slot=pawn.WeaponComponent,
                item=w.actor,neutral=true}
            local stats={hit=v(far,35,121),shots=0,ammo=8}
            function w.actor:GetHitDamage()return 37 end
            local trace=server.LineTraceSingle
            function server:LineTraceSingle(p,a,b,channel,complex,ignore,debug,out)
                if ignore[3]==enemy then
                    if not complex then return eyeBlock==true end
                    return b.X>=blockAt
                end
                return trace(self,p,a,b,channel,complex,ignore,debug,out)
            end
            local function step(shots)
                local f=tick(1,w)
                t.ns=P.ns
                stats.shots,stats.ammo=shots,stats.ammo-shots
                assert(f.impactFire,messages)
                f.impactFire(t,f,w,stats,.9)
                t.shooting=true
            end
            step(0)
        """
        for depth in (75, 601, 15010):
            with self.subTest(depth=depth):
                self.run_lua(f"far,blockAt={depth},74\n" + setup + """
                    assert(t.corpse and t.corpse.hit.bone:match("arm_r$"),messages)
                    step(1);step(0)
                    assert(t.corpse and not target.hidden,messages)
                    step(1)
                    tick(12,w)
                    assert(target.hidden=="lowerarm_r" and target.cover.visible,messages)
                    assert(shots==0 and searches==1,messages)
                """)
        for blocker in ('blockAt=41', 'blockAt,eyeBlock=74,true'):
            self.run_lua("far=601;" + blocker + "\n" + setup + """
                assert(not t.corpse,messages)
                step(1);step(0);step(1)
                tick(12,w)
                assert(not target.hidden and impulses==0 and fx==0,messages)
            """)

    def test_four_covers_attached_variants_and_decal(self):
        for key, parent, model in (
            ("lowerarm_r", "upperarm_r", "SK_HandGore_R"),
            ("lowerarm_l", "upperarm_l", "SK_HandGore_L"),
            ("calf_r", "thigh_r", "SK_LegGore_R"),
            ("calf_l", "thigh_l", "SK_LegGore_L"),
        ):
            with self.subTest(key=key):
                self.run_lua(f'local part,parent,model="{key}","{parent}","{model}"\n' + """
                    bones[#bones+1]=part
                    function target:GetSocketLocation(k)return pt(57,35,121)end
                    target.GetCenterOfMass=target.GetSocketLocation
                    hit.bone,hit.boneIndex=part,target:GetBoneIndex(part)
                    hp.Health,hp.bAllowBloodyDismember=-20,false
                    enemy.ArmoredBoneHit=true
                    missing="P_ImpactMeshes_"..(part:match("calf") and "02" or "01")
                    local follow,stamp
                    function niagara:SpawnSystemAttached(system,anchor,bone,pos,rot,space,auto,on,pool,pre)
                        assert(anchor==target and bone==parent and space==1 and auto and on and pool==0 and pre)
                        follow=system:GetFullName()
                        return obj()
                    end
                    function lib:SpawnDecalAttached(mat,size,component,bone,point,rot,space,ttl)
                        assert(mat:GetFullName():find("M_GoreshotDecal_01"))
                        assert(component==target and bone==parent and space==1 and ttl==0 and size.X==30)
                        stamp=true
                    end
                    local t,stats=pre()
                    assert(t.corpse,messages)
                    frame(.02,w,query)
                    t.shooting,t.ns=true,s.ns
                    stats.shots,stats.ammo=2,6
                    c.impactFire(t,c,w,stats,.9)
                    frame(.14)
                    assert(target.hidden==part and stamp and follow:find("P_ImpactMeshes_"),messages)
                    assert(target.cover.SkinnedAsset:GetFullName():find(model),messages)
                    assert(native==0 and shots==0 and impulses==1)
                """)

    def test_pending_native_reaction_and_error_diagnostics(self):
        self.run_lua("""
            hand()
            enemy.LimbDetachmentSoundPlaying=true
            frame(.14)
            assert(not target.hidden)
            enemy.LimbDetachmentSoundPlaying=false
            frame(.08)
            assert(target.hidden=="lowerarm_r",messages)
        """)
        self.run_lua("""
            local function bad()error("test failure")end
            local t,stats=pre()
            c.impactQuery=bad
            for _=1,20 do c.impactFire(t,c,w,stats,.9) end
            local _,count=messages:gsub("IMPACT fire error","")
            assert(count==1 and messages:find("test failure") and not t.corpse,messages)
            assert(not target.hidden and impulses==0 and fx==0)
        """)
        self.run_lua("""
            missing="SK_HandGore_R"
            hand();frame(.14)
            assert(not target.hidden and messages:find("SK_HandGore_R not resident"),messages)
        """)

    def test_distant_pool_and_no_sampling_after_reset(self):
        self.run_lua("""
            s.pool={row}
            enemy.x=977
            hit.point=v(977,35,121)
            frame(.014,w)
            local seen=0
            function c.impactBone(verified,from,finish,radius,time)
                assert(verified==row and from==w.muzzle and finish.x>enemy.x)
                seen=seen+1
                return hit
            end
            pawn.WeaponComponent=obj()
            w.muzzle=v(10,35,121)
            local t={side=w.side,ns=s.ns,real=true,auto=true,pawn=pawn,slot=pawn.WeaponComponent,
                item=w.actor,neutral=true}
            local stats={hit=hit.point,shots=0,ammo=8}
            c.impactFire(t,c,w,stats,.9)
            assert(seen==1 and t.corpse and searches==0)
            post(t,stats)
            assert(impulses==1 and fx==1 and shots==0)
            M.reset(s)
            assert(not s.impactState and not s.lastWeapon)
        """)

    def test_no_killing_shot_replay_permanent_damage_or_bare_cuts(self):
        self.run_lua("""
            hp.Health=1
            local t,stats=pre()
            hp.Health=0
            post(t,stats)
            assert(not target.hidden and impulses==0 and fx==0)
            t,stats=pre()
            stats.ammo=7
            t.shooting=true
            c.impactFire(t,c,w,stats,.9)
            assert(impulses==0 and fx==0)
            M.hit(s,hit,w.dir,0,"spike")
            assert(fx==1)
            frame(.14)
            assert(not target.hidden)
        """)
        for change in (
            'missing="SK_HandGore"', 'missing="P_ImpactMeshes_"', 'niagara.cull=true',
            's.hold={row=row,bone="hand_r"}', 'target.rag=false', 'enemy.bHidden=true',
            'enemy.HealthComponent=obj()', 'hp.Health=1', 'hp.TickableDeathStrategy=obj()',
            'hp.bCanBeDamagedAfterDeath=false', 'M.reset(s)',
        ):
            with self.subTest(change=change):
                self.run_lua('hand();' + change + ';frame(.14);assert(not target.hidden and native==0)')


if __name__ == "__main__":
    unittest.main()
