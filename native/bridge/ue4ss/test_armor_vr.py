"""Replay confirmed health changes and game-owned shield collision locally."""
import unittest

if __package__:
    from . import test_hands_vr as fixtures
else:
    import test_hands_vr as fixtures


scene = r"""
local serial=5000
local function make()
    serial=serial+1
    return {id=serial,IsValid=function(self)return not self.gone end,
        GetAddress=function(self)return self.id end}
end
armor=package.loaded.armor_vr
player,controller,source,weapon,gun,particle=make(),make(),make(),make(),make(),make()
player.Health=100
pawn.HealthComponent=player
source.Controller=controller
source.WeaponComponent=weapon
function controller:K2_GetPawn()return source end
function controller:GetControlRotation()return {Pitch=0,Yaw=aim or 180,Roll=0} end
function source:K2_GetActorLocation()return pt(600,aimY or 0,(aimZ or 135)-39) end
function source:GetFullName()return "CH_Enemy_GangA_Rifle_C /Game/Maps/QA" end
function weapon:IsShooting()return shooting~=false end
function weapon:GetCurrentWeapon(n)assert(not n);return gun end
function gun:GetFullName()return (gunId or "WPE_AKM_GangA_C").." /Game/Maps/QA" end
local base=StaticFindObject
function StaticFindObject(path)
    if path:find("P_Impact_Metal_") then
        if missingFX then return nil end
        particle.path=path
        return particle
    end
    return base(path)
end
function particle:GetFullName()return "ParticleSystem "..self.path end
effects,pulses,updates={},{},{}
function pulse(id,kind)pulses[#pulses+1]=id.."/"..kind end
function lib:SpawnEmitterAtLocation(a,fx,at,rot,size,destroy,mode,active)
    assert(a==pawn and fx==particle and destroy and mode==0 and active)
    effects[#effects+1]={at=at,rot=rot,scale=size.X,path=fx.path}
    return make()
end
function enemy:GetActorEnableCollision()return collision~=false end
target.mask={[16]=2,[17]=2}
function target:GetCollisionObjectType()return self.objectType or 28 end
function target:GetCollisionProfileName()
    return {ToString=function()return self.profile or "Custom" end}
end
function target:GetCollisionResponseToChannel(k)
    assert(k==16 or k==17)
    return self.mask[k]
end
function target:SetCollisionResponseToChannel(k,value)
    assert(k==16 or k==17)
    updates[#updates+1]={k,value}
    self.mask[k]=value
    if self.fail and k==17 and value==2 then error("test") end
end
pawn.LastHitBy=controller
tick(8)
function bullet(n)
    player.Health=player.Health-n
    tick(5)
end
function cover()
    aimY,enemy.y=-8,-11
    catch()
    tick(4)
    function lib:ApplyDamage(a,n,who,cause,kind)
        assert(a==enemy and who==controller and cause==gun and kind)
        hits=(hits or 0)+1
        applied=n
        hp.Health=math.max(0,hp.Health-n)
        enemy.LastHitBy=controller
        if hp.Health==0 then target.rag=true end
        return n
    end
end
"""


class NativeArmor(unittest.TestCase):
    def setUp(self):
        test = fixtures.NativeHands()
        test.setUp()
        self.lua = test.lua
        self.lua.execute(scene)

    def test_idle_then_one_shell_effect_no_duplicate_damage(self):
        self.lua.execute("""
            tick(200)
            assert(searches==0 and #effects==0)
            bullet(25)
            assert(#effects==1 and effects[1].path:find("Metal_Medium") and messages:find("zone=chest"),messages)
            tick(60)
            assert(#effects==1 and player.Health==75 and shots==0 and #updates==0)
        """)

    def test_wrist_first_then_visor_is_small_and_outside_near_clip(self):
        self.lua.execute("""
            function controller:GetControlRotation()return {pitch=0,Yaw=180,Roll=0} end
            pose.left.hand.p=v(42,0,135)
            bullet(7)
            assert(#effects==1 and effects[1].at.X>42 and pulses[1]=="l/impact",messages)
            assert(effects[1].rot.pitch~=nil and effects[1].rot.pitch==effects[1].rot.Pitch)
            tick(10)
            aimZ=178
            bullet(25)
            assert(#effects==2 and effects[2].scale==.046 and math.abs(effects[2].at.X-26)<.01,messages)
            assert(messages:find("zone=face") and effects[2].path:find("Small"))
            bullet(4)
            assert(#effects==2 and shots==0 and player.Health==64)
        """)

    def test_exclude_nonshooters_reload_discontinuity_and_missing_assets(self):
        self.lua.execute("""
            pawn.LastHitBy=pc;bullet(2)
            pawn.LastHitBy=controller;shooting=false;bullet(3)
            shooting=true;gunId="WPE_RPG_C";bullet(5)
            gunId=nil;P.token=22;bullet(4)
            player={Health=2,IsValid=player.IsValid,GetAddress=player.GetAddress,id=8800}
            pawn.HealthComponent=player
            tick(8)
            assert(#effects==0 and shots==0,messages)
            missingFX=true;bullet(1)
            assert(#effects==0 and messages:find("fx=false") and shots==0,messages)
        """)

    def test_native_enemy_takes_damage_in_front_without_replaying_player_damage(self):
        self.lua.execute("""
            aimY,enemy.y=-8,-11
            catch()
            tick(4)
            assert(#updates==0 and messages:find("hold weapon=true projectile=true"),messages)
            enemy.LastHitBy=controller
            hp.Health=187
            tick(6)
            assert(#effects==0 and #pulses==1 and pulses[1]=="l/impact",messages)
            assert(messages:find("held_hp_loss=23.00") and messages:find("estimated_cover="))
            tick(5)
            assert(player.Health==100 and hp.Health==187 and shots==0 and #pulses==1)
            -- A separate real player hit is neither suppressed nor refunded.
            bullet(6)
            assert(#effects==1 and player.Health==94 and hp.Health==187 and shots==0,messages)
        """)

    def test_own_hits_and_misses_never_count_as_shield(self):
        self.lua.execute("""
            catch()
            enemy.LastHitBy=pc
            hp.Health=180
            tick(6)
            enemy.LastHitBy=controller;aim=0
            hp.Health=160
            tick(6)
            assert(#effects==0 and #pulses==0 and not messages:find("held_hp_loss") and shots==0,messages)
        """)

    def test_confirmed_enemy_round_once_at_full_loss_then_death_in_grip(self):
        self.lua.execute("""
            cover()
            bullet(25)
            assert(not hits and hp.Health==210)
            tick(6)
            assert(hits==1 and applied==25 and hp.Health==185 and player.Health==75,messages)
            assert(messages:find("shield through") and ctx.handGrab=="l" and #pulses==1)
            tick(30)
            assert(hits==1 and hp.Health==185 and #pulses==1)
            hp.Health=20
            tick(10)
            bullet(25);tick(6)
            assert(applied==20 and hp.Health==0 and hits==2 and handle.c==target,messages)
            tick(20)
            assert(hits==2 and ctx.handGrab=="l" and handle.c==target and player.Health==50)
        """)

    def test_simultaneous_or_delayed_native_damage_wins_without_replay(self):
        for delay in (0,1,2,4,5):
            with self.subTest(delay=delay):
                self.setUp()
                self.lua.execute("""
                    cover()
                    player.Health=75
                    tick(%d)
                    enemy.LastHitBy=controller;hp.Health=190
                    tick(30)
                    assert(player.Health==75 and hp.Health==190 and not hits,messages)
                    assert(not messages:find("shield through"))
                """ % delay)

    def test_release_miss_scripted_immunity_and_switch_cancel_deferred_hit(self):
        for event in ("P.leftGrip=0", "P.leftLost=true", "P.token=99", "hands.reset()",
                      "hp.bCanHealthBeDecreased=false", "enemy.bCanBeDamaged=false",
                      "source.gone=true", "gun.gone=true", "enemy.bArrested=true",
                      "target.gone=true", "P.preview=true", "P.questWheel={}",
                      "function weapon:GetCurrentWeapon()return nil end"):
            with self.subTest(event=event):
                self.setUp()
                self.lua.execute("""
                    cover()
                    player.Health=75
                    tick(2)
                """ + event + """
                    ;tick(20)
                    assert(not hits and hp.Health==210,messages)
                """)

    def test_no_blind_damage_through_wall_or_from_unverified_shooter(self):
        for evidence in ("occluded=true", "aim=0", "aim=177", "shooting=false",
                         "gunId='WPE_RPG_C'", "enemy.y=56", "pawn.LastHitBy=pc",
                         "source.Controller=pc"):
            with self.subTest(evidence=evidence):
                self.setUp()
                self.lua.execute("cover();" + evidence + """
                    ;bullet(25);tick(15)
                    assert(not hits and hp.Health==210,messages)
                """)

    def test_sustained_fire_records_distinct_hp_steps_and_respects_floor(self):
        self.lua.execute("""
            cover()
            hp.ImmortalityThreshold=184
            player.Health=90;tick(2)
            player.Health=80;tick(2)
            player.Health=70;tick(2)
            tick(20)
            assert(hits==3 and hp.Health==184 and applied==6,messages)
            bullet(20);tick(10)
            assert(hits==3 and hp.Health==184)
        """)

    def test_custom_shot_channels_only_restore_on_release_and_tracking_loss(self):
        for event in ("P.leftGrip=0", "P.preview=true", "P.leftLost=true", "P.token=50", "hands.reset()"):
            with self.subTest(event=event):
                self.setUp()
                self.lua.execute("""
                    target.mask={[16]=0,[17]=1}
                    catch()
                    assert(target.mask[16]==2 and target.mask[17]==2 and #updates==2)
                """ + event + """
                    ;tick()
                    assert(target.mask[16]==0 and target.mask[17]==1 and #updates==4 and shots==0)
                """)

    def test_do_not_revert_later_game_changes_or_replace_profiles(self):
        self.lua.execute("""
            target.mask={[16]=0,[17]=1}
            catch()
            target.mask[16]=1
            P.leftGrip=0;tick()
            assert(target.mask[16]==1 and target.mask[17]==1 and #updates==3)
            target.profile="Scripted"
            catch();hands.reset()
            assert(#updates==3)
            target.profile=nil;target.fail=true
            P.leftGrip=0;tick(8)
            catch()
            assert(target.mask[16]==1 and target.mask[17]==1 and #updates==7)
        """)

    def test_haptic_feedback_for_actual_punch_and_spike_contact(self):
        self.lua.execute("""
            enemy.y=20
            punch()
            assert(pulses[1]=="r/impact",messages)
        """)
        self.setUp()
        self.lua.execute("""
            enemy.y=20
            enemy.x=85
            spike();thrust()
            assert(pulses[1]=="r/spike",messages)
        """)
        self.setUp()
        self.lua.execute("""
            noEnemy,wall=true,true
            spike();tick(10)
            assert(#pulses==1 and pulses[1]=="r/wall",messages)
        """)


if __name__ == "__main__":
    unittest.main()
