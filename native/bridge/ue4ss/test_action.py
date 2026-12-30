"""Replay 0.0.49 TV lobby and courthouse interaction gates without a game."""
from pathlib import Path
import unittest

from lupa.lua54 import LuaRuntime

SCRIPT = Path(__file__).parent / "RCVRStereo" / "Scripts" / "action.lua"
MOCK = r"""
local function yes() return true end
local function no() return false end
local world={}
function obj(path)
    return {IsValid=function(self)return not self.gone end,
        GetWorld=function()return world end,
        GetFullName=function()return path end,GetAddress=function(self)return self.address or self end}
end
function pt(x,y,z) return {X=x,Y=y,Z=z} end
events={}
function print(msg) events[#events+1]=msg end
function saw(pattern) return table.concat(events):find(pattern,1,true)~=nil end
function valid() assert(not saw("ACTION error") and not saw("scan room "),table.concat(events)) end
calls={level=0,room=0,casts=0,marker=0,component=0,loot=0,press=0,release=0}
pc=obj("PawnInteractionComponent Test")
pc.bIsInteracting=false
pc.bAttemptingInteraction=false
pc.AreInteractionsBlocked=function() return not not blocked end
pc.IsAnyInteractiveFilterEnabled=function()return not not filter end
pc.PredefinedKeyHoldInteractionTimes={.8,1.8}
function pc:OnInteractionPressed() calls.press=calls.press+1 end
function pc:OnInteractionReleased() calls.release=calls.release+1 end
pawn=obj("CH_FPPCharacter_C TV")
pawn.CanInteract=yes
pawn.PawnInteractionComponent=pc
pawn.Weapon=obj("WP_BerettaAuto9_C Auto9")
pawn.WeaponComponent=obj("WeaponComponent Test")
pawn.WeaponComponent.IsNoWeaponModeEnabled=function()return not not noWeapon end
pawn.WeaponComponent.IsEquipingWeapon=no
function pawn:K2_GetActorLocation() return pt(0,0,90) end
local sys=obj("KismetSystemLibrary")
function FindAllOf(class)
    if class=="InteractiveComponent" then
        calls.room=calls.room+1
        local parts={}
        for j,o in ipairs(room or {}) do parts[j]=o.Interactive end
        return parts
    end
    calls.level=calls.level+1
    if class=="B_LootItem_C" then
        calls.queries=(calls.queries or 0)+1
        return floor
    end
    return story
end
function sys:LineTraceSingle(_,a,b,channel,complex,ignore,debug,out)
    calls.casts=calls.casts+1
    assert(next(out)==nil)
    if not wall and (not visible or ignore[1]==visible) then return false end
    return true
end
function StaticFindObject(path)
    if path:find("KismetSystemLibrary") then return sys end
    if path:find("GameplayStatics") then
        local lib=obj("GameplayStatics")
        function lib:GetPlayerController(actor,index)
            assert(index==0)
            if actor.streamed then return ctx.s.pc end
        end
        return lib
    end
    error("unapproved lookup")
end
function actor(id,v,prefix)
    local blueprint=id:gsub("_C$","")
    prefix=prefix or "MapObjects/Interactives/"
    local class=obj("BlueprintGeneratedClass /Game/Blueprints/"..prefix..blueprint.."."..id)
    local a=obj(id.." /Game/Maps/Test.L01_PrologueTVstation_Gameplay.PersistentLevel."..id.."_0")
    a.GetClass=function() return class end
    a.GetOwner=function() return owner end
    a.GetAttachParentActor=function()return parent end
    a.at=v
    function a:K2_GetActorLocation() return self.at end
    a.bHidden=false
    a.PlayerCanInteract=true
    local i=obj("InteractiveComponent Test")
    i.GetOwner=function()return a end
    i.GetInteractionLocation=function()return a.at end
    i.bEnableInteractionPossibility=true
    i.bIsInteracting=false
    i.bPerformSkillCheck=false
    i.bCheckAttributeLevel=false
    i.RequiredAttributeLevel=0
    i.bUseShootAsInteractionKey=false
    i.bShowInputActionToInteract=true
    i.bEnforceVisibilityCheck=false
    i.InteractionMethod=1
    i.InteractiveFilter=0
    i.TimeToStartInteraction=1
    i.PredefinedHoldKeyInteractionTime=0
    i.DistanceToActivateInteraction=200
    i.IsActive=yes
    function i:ForceBeginInteraction(p)
        assert(p==pawn)
        calls.marker=calls.marker+1
        a.PlayerCanInteract=false
    end
    function i:OnFPPInteraction(p)
        assert(p==pawn)
        calls.component=calls.component+1
        if a.Amount then a.Amount=a.Amount-1 end
        if a.bClosed then a.bClosed=false end
    end
    function a:OnInteractFPP(p)
        assert(p==pawn and i.DistanceToActivateInteraction==200)
        calls.loot=calls.loot+1
        a.gone=true
        if equip then pawn.Weapon=obj("WP_UZI_C Uzi") end
    end
    a.Interactive=i
    return a,i
end
function drop()
    local a,i=actor("B_LootItem_C",pt(200,20,5))
    i.TimeToStartInteraction=.5
    i.bOverrideInteractionTime=true
    a.ItemClass=obj("BlueprintGeneratedClass /Game/Blueprints/WeaponsNew/WP_UZI.WP_UZI_C")
    floor={a}
    return a,i
end
local p={a=false,ns=1000000000,token=11,armInput=true}
head={x=0,y=0,z=170,pitch=0,yaw=14}
world=obj("World")
ctx={p=p,s={pawn=pawn,pc=obj("Controller"),world=world},eyes={head}}
local reset=M.reset
function restart()
    M.step(ctx)
    p.ns=p.ns+1200000000
    M.step(ctx)
    p.ns=p.ns+400000000
    M.step(ctx)
    p.ns=p.ns+400000000
    M.step(ctx)
end
local initialized=false
function M.reset()
    reset()
    initialized=false
end
function frame(n,down,shots)
    if not initialized then
        p.a=false
        restart()
        initialized=true
    end
    p.a=not not down
    local action
    for j=1,n do
        p.ns=p.ns+10000000
        action=M.step(ctx,shots)
        ctx.action=action
        if ctx.spikeTip then M.spike(ctx) end
    end
    valid()
    return action
end
"""


class Action(unittest.TestCase):
    def setUp(self):
        lua = LuaRuntime()
        lua.globals().M = lua.execute(SCRIPT.read_bytes())
        lua.execute(MOCK)
        self.run_lua = lua.execute

    def tearDown(self):
        self.run_lua("M.reset();valid()")

    def test_refresh_loot_on_fire_and_one_trailing_pass(self):
        self.run_lua("""
            frame(100)
            assert(calls.queries==1)
            drop()
            assert(frame(24,false,1).label=="ВЗЯТЬ ОРУЖИЕ")
            frame(300,false,1)
            local n=calls.queries
            assert(n==4)
            frame(190)
            assert(calls.queries==n+1)
            frame(40)
            assert(calls.queries==n+1 and calls.room==1 and calls.level==n+2)
        """)

    def test_delayed_drop_after_single_shot(self):
        self.run_lua("""
            frame(100)
            frame(1,false,1)
            frame(40)
            assert(calls.queries==2)
            drop()
            assert(frame(100).label=="ВЗЯТЬ ОРУЖИЕ")
            frame(120)
            assert(calls.queries==3 and calls.loot==0)
        """)

    def test_empty_press_updates_drops_without_grabbing_late_actor(self):
        self.run_lua("""
            frame(100)
            drop()
            frame(85,true)
            assert(calls.queries==2 and calls.loot==0)
            assert(frame(10).label=="ВЗЯТЬ ОРУЖИЕ")
            frame(85,true)
            assert(calls.loot==1)
        """)

    def test_startup_delay_and_no_weak_access(self):
        # InteractionWith and AimingTarget are strong ObjectProperty fields
        # in the game dump. The weak candidate still must never be touched.
        forbidden = ("CurrentInteractionCandidate", "CurrentInteractingActor",
                     "HitObjectHandle", ":GetAllActorsOfClass(", ":GetOverlappingActors(",
                     ":K2_GetComponentsByClass(", ":Get()")
        for token in forbidden:
            self.assertNotIn(token, SCRIPT.read_text(encoding="utf-8"))
        self.run_lua(r"""
            local p=ctx.p
            M.step(ctx)
            p.ns=p.ns+1100000000
            M.step(ctx)
            assert(calls.level==0 and calls.room==0)
            p.a=true
            pc.bInteractionCandidateInActivationRange=true
            p.ns=p.ns+100000000
            M.step(ctx)
            assert(calls.press==0)
            p.a=false
            p.ns=p.ns+100000000
            M.step(ctx)
            assert(calls.level==1 and calls.room==0)
        """)

    def test_mismatched_world_and_visibility(self):
        self.run_lua(r"""
            a,i=drop()
            local old=a.GetWorld
            a.GetWorld=function()return obj("AnotherWorld")end
            assert(not frame(24))
            a.GetWorld=old
            M.reset()
            i.bEnforceVisibilityCheck=true
            assert(not frame(24))
            visible=a
            assert(frame(24).label=="ВЗЯТЬ ОРУЖИЕ")
            wall=obj("StaticMeshActor column")
            assert(not frame(24))
        """)

    def test_data_spike_only_uses_tip_and_native_filters(self):
        self.run_lua(r"""
            a,i=actor("BP_DataSpike_Computer_C",pt(68,13,157))
            room={a}
            i.InteractionMethod=0
            local focus=true
            function i:IsLookingAt(p) assert(p==pawn);return focus end
            ctx.eyes[5]={x=65,y=10,z=157}
            frame(140)
            assert(calls.component==0)
            ctx.spikeActive=true
            ctx.spikeTip={x=62,y=13,z=157}
            wall=true;frame(52);wall=false
            focus=false;frame(47);focus=true
            a.bLocked=true;frame(40);a.bLocked=false
            ctx.p.preview=true;frame(35);ctx.p.preview=false
            assert(calls.component==0)
            frame(450)
            assert(calls.component==1 and saw("source=data_spike"),table.concat(events))
            ctx.spikeTip.x=12;frame(30)
            ctx.spikeTip.x=68;frame(45)
            assert(calls.component==2)
        """)

    def test_data_spike_long_hold_and_exact_map_path(self):
        self.run_lua(r"""
            a,i=actor("BP_DataSpike_DownloadData_C",pt(71,12,164))
            unrelated=actor("BP_DataSpike_Computer_C",pt(75,12,164),"MapObjects/Fakes/")
            room={unrelated,a}
            ctx.spikeActive=true
            ctx.spikeTip={x=75,y=12,z=164}
            frame(40);ctx.spikeTip.x=15;frame(20)
            ctx.spikeTip.x=75;frame(45)
            assert(ctx.action.spike and calls.component==0)
            frame(56)
            assert(calls.component==1 and calls.press==0)
        """)

    def test_palm_contact_on_button_only(self):
        self.run_lua(r"""
            a,i=actor("BP_ElevatorButton_C",pt(71,12,164))
            room={a}
            frame(10)
            ctx.eyes[4]={x=66,y=10,z=164}
            ctx.leftBusy=true
            frame(120)
            ctx.leftBusy=false
            local offer=frame(35)
            assert(offer.touch and calls.component==0)
            ctx.eyes[4].x=0
            frame(12)
            ctx.eyes[4].x=70
            frame(60)
            assert(calls.component==0)
            wall=true
            frame(50)
            assert(calls.component==0)
            wall=false
            frame(350)
            assert(calls.component==1 and saw("palm "))
            ctx.eyes[4].x=10
            frame(20)
            ctx.eyes[4].x=70
            frame(105)
            assert(calls.component==2)
        """)

    def test_palm_cannot_take_loot(self):
        self.run_lua(r"""
            a,i=drop()
            a.at=pt(65,13,139)
            ctx.eyes[5]={x=64,y=10,z=138}
            frame(235)
            assert(calls.loot==0)
            frame(80,true)
            assert(calls.loot==1)
        """)

    def test_story_off_centre_hold(self):
        self.run_lua(r"""
            -- L01 helper 0 from run-046/lift4. The headset is aimed 14
            -- degrees to the right of the actor, no flat-game candidate.
            head.x,head.y,head.z=5648.077,-7630.508,378.877
            head.yaw,head.pitch=-75,-24.6
            function pawn:K2_GetActorLocation()return pt(5651.760,-7627.803,288.050)end
            a,i=actor("B_InteractionHelper_C",pt(5650,-7781,310))
            a.bHidden=true
            a.GetWorld=function()return obj("L01_PrologueTVstation_Gameplay")end
            a.streamed=true
            story={a}
            local offer=frame(5)
            assert(offer.hold and offer.label=="ВЫЗВАТЬ ЛИФТ")
            frame(79,true)
            assert(calls.marker==0)
            frame(50,true)
            assert(calls.marker==1 and calls.press==0 and saw("result disabled"))
        """)

    def test_hidden_and_inactive_props(self):
        self.run_lua(r"""
            a,i=drop()
            local b,j=actor("B_InteractionHelper_C",pt(90,0,170))
            a.bHidden=true
            b.PlayerCanInteract=false
            b.bHidden=true
            story={b}
            assert(not frame(50))
            frame(160,true)
            assert(calls.loot==0 and calls.marker==0)
            b.PlayerCanInteract=true
            j.bCheckAttributeLevel=true
            assert(not frame(30))
            frame(130,true)
            assert(calls.marker==0)
        """)

    def test_cached_room_budget(self):
        self.run_lua(r"""
            room={}
            local reads=0
            for j=1,546 do
                local a=actor("BP_SingleDoor_C",pt(2300+j,0,170),"MapObjects/Interactives/Doors/")
                function a:K2_GetActorLocation() reads=reads+1;return self.at end
                room[j]=a
            end
            room[546].at=pt(120,0,170)
            assert(not frame(50))
            assert(reads<=8*51)
            local offer=frame(30)
            assert(offer.label=="ОТКРЫТЬ")
            frame(230)
            assert(calls.room==1 and reads==546)
        """)

    def test_door_snapshot_is_per_slice_and_components_stay_distinct(self):
        self.run_lua("""
            room={}
            local a,i=actor("BP_DoubleDoor_C",pt(1000,0,170))
            local pos,world,full=0,0,0
            local getWorld,getName=a.GetWorld,a.GetFullName
            function a:GetWorld() world=world+1;return getWorld(self) end
            function a:GetFullName() full=full+1;return getName(self) end
            function a:K2_GetActorLocation() pos=pos+1;return self.at end
            for j=1,32 do
                local c=setmetatable({bEnableInteractionPossibility=j==25},{__index=i})
                room[j]={Interactive=c}
            end
            frame(2)
            assert(pos==3 and world==3 and full==3,pos.." "..world.." "..full)
            -- A new slice must read the live pivot. The first 24 disabled
            -- components cannot mask the actual use component of this door.
            a.at=pt(120,0,170)
            local offer=frame(18)
            assert(pos==4 and world==4 and offer.label=="ОТКРЫТЬ")
            room[25].Interactive.bEnableInteractionPossibility=false
            assert(not frame(1,true) and calls.component==0)
        """)

    def test_courthouse_weapon_positions(self):
        self.run_lua(r"""
            -- Recorded eye, centre and drop positions in run-046/sigFixed
            -- and uziOpen2. Replay with a horizontal headset gaze.
            local function check(x,y,px,py,tx,ty,tz,name)
                M.reset()
                calls.loot=0
                head.x,head.y,head.z=x,y,228.190
                head.pitch,head.yaw=0,90
                function pawn:K2_GetActorLocation()return pt(px,py,138.150)end
                a,i=drop()
                a.at=pt(tx,ty,tz)
                a.ItemClass=obj("BlueprintGeneratedClass /Game/Blueprints/WeaponsNew/Test."..name)
                i.DistanceToActivateInteraction=250
                function a:OnInteractFPP(p)
                    assert(p==pawn and i.DistanceToActivateInteraction==250)
                    pawn.Weapon=obj(name.." test")
                    calls.loot=calls.loot+1
                    a.gone=true
                end
                local offer=frame(5)
                assert(offer.hold and not offer.approach and offer.label=="ВЗЯТЬ ОРУЖИЕ")
                frame(48,true)
                assert(calls.loot==0)
                frame(40,true)
                assert(calls.loot==1 and saw("after="..name))
            end
            check(715.950,1134.508,715.848,1136.815,793.097,1267.124,50.187,"WP_SigSauer_C")
            check(336.463,1285.765,336.361,1288.072,353.438,1396.306,53.833,"WP_SmgUZI_C")
        """)

    def test_battery_with_ue4ss_missing_properties(self):
        self.run_lua(r"""
            local missing={IsValid=function()return false end}
            local mt={__index=function()return missing end}
            a,i=drop()
            a.InteractionComponent=i
            a.Interactive=nil
            i.InteractionMethod=0
            a.ItemClass=obj("BlueprintGeneratedClass /Game/Blueprints/Items/B_OCP_Battery01.B_OCP_Battery01_C")
            a.at=pt(66,-244,115)
            a.gone,i.gone=false,false
            a.address,i.address=a,i
            a.bActorIsBeingDestroyed=false
            i.bIsInteracting=false
            setmetatable(a,mt)
            setmetatable(i,mt)
            head.yaw=-75
            local offer=frame(5)
            assert(offer and offer.label=="ЗАРЯД OCP",table.concat(events))
            frame(40,true)
            assert(calls.loot==1 and saw("result removed"))
        """)

    def test_weapon_hold_after_gaze_changes(self):
        self.run_lua(r"""
            equip=true
            a,i=drop()
            local offer=frame(1)
            assert(offer.hold and offer.label=="ВЗЯТЬ ОРУЖИЕ")
            frame(47,true)
            assert(calls.loot==0)
            head.yaw=68
            frame(74,true)
            assert(calls.loot==1 and calls.press==0 and saw("result equipped"))
        """)

    def test_hidden_does_not_confirm_weapon(self):
        self.run_lua(r"""
            a,i=drop()
            frame(4)
            frame(300,true)
            assert(calls.loot==1 and saw("result removed") and not saw("result equipped"))
        """)

    def test_no_pickup_behind_wall_during_hold(self):
        self.run_lua(r"""
            a,i=drop()
            assert(frame(4))
            frame(40,true)
            wall=obj("StaticMeshActor column")
            frame(20,true)
            wall=nil
            frame(100,true)
            assert(calls.loot==0)
        """)

    def test_disallowed_pickups(self):
        self.run_lua(r"""
            a,i=drop()
            parent=obj("StaticMeshActor Table")
            assert(not frame(5))
            frame(110,true)
            parent=nil
            noWeapon=true
            frame(12)
            frame(110,true)
            noWeapon=false
            i.bCheckAttributeLevel=true
            frame(12)
            frame(110,true)
            i.bCheckAttributeLevel=false
            a.bQuestItem=true
            frame(12)
            frame(110,true)
            assert(calls.loot==0)
        """)

    def test_door_gates_and_pickup_quantity(self):
        self.run_lua(r"""
            a,i=actor("BP_SingleDoor_C",pt(128,0,170),"MapObjects/Interactives/Doors/")
            a.bClosed=true
            a.bLocked=true
            i.InteractionMethod=0
            room={a}
            assert(not frame(12))
            a.bLocked=false
            assert(frame(12))
            frame(30,true)
            assert(calls.component==1 and saw("result opened"))
            M.reset()
            a,i=actor("B_OCP_Battery01_C",pt(72,0,5),"Items/")
            room={a}
            a.Amount=2
            i.InteractionMethod=0
            assert(frame(15).label=="ЗАРЯД OCP")
            frame(30,true)
            assert(calls.component==2 and saw("result quantity_changed"))
        """)

    def test_native_dialogue_held_and_release(self):
        self.run_lua(r"""
            a,i=actor("CH_NPC_C",pt(155,0,170))
            a.DialogueInteractiveComponent=i
            pc.InteractionWith=i
            pc.bInteractionCandidateInActivationRange=true
            assert(frame(20).label=="ГОВОРИТЬ")
            frame(50,true)
            assert(calls.press==1 and calls.release==0)
            M.reset()
            assert(calls.release==1)
        """)

    def test_untyped_range_cannot_offer_or_start_interaction(self):
        self.run_lua(r"""
            pc.bInteractionCandidateInActivationRange=true
            pc.CurrentInteractionCandidate={Get=function() error("weak candidate") end}
            assert(not frame(12))
            frame(30,true)
            frame(240)
            assert(calls.press==0 and calls.release==0 and not saw("result removed"))
        """)

    def test_throwables_and_people_have_no_button_prompt(self):
        self.run_lua(r"""
            pc.bInteractionCandidateInActivationRange=true
            for _,n in ipairs({"BP_ExplosiveMonitor_Throwable_C","BP_Old_TV_Throwable_C",
                    "BP_Speaker_C","CH_Enemy_GangA_Pistol_C","CH_NPC_C","BP_DSTR_Throwable_Chair1_C"}) do
                M.reset()
                a,i=actor(n,pt(70,0,170))
                function i:IsLookingAt()return true end
                room={a}
                pc.InteractionWith=i
                ctx.s.pc.AimingTarget=a
                assert(not frame(12),n)
                frame(110,true)
                assert(calls.press==0 and calls.component==0 and calls.release==0,n)
            end
            assert(M.handsOnly(obj("AIThrowingMechanicReceiverComponent Enemy")))
            assert(M.handsOnly(obj("ThrowingMechanicReceiverComponent Monitor")))
            assert(not M.handsOnly(obj("BP_CheckRecordingMonitor_C Terminal")))
        """)

    def test_prologue_lever_uses_story_point_and_hold(self):
        self.run_lua(r"""
            local a,i=actor("BP_Lever_Opener_C",pt(1486,-9745,-484))
            function i:GetInteractionLocation()return pt(1471.27,-9797.51,-345.44) end
            i.DistanceToActivateInteraction=150
            a.IsInteractive,a.bInteractive=false,false
            head.x,head.y,head.z,head.yaw=1461,-9883,-323,167
            function pawn:K2_GetActorLocation() return pt(1461,-9883,-410) end
            pc.bInteractionCandidateInActivationRange=true
            story,room={a},{a}
            a.PlayerCanInteract=false
            assert(not frame(12))
            a.PlayerCanInteract=true
            local o=assert(frame(12),table.concat(events))
            assert(o.label=="РЫЧАГ" and o.hold and not o.approach)
            frame(40,true)
            assert(calls.marker==0)
            wall=true
            frame(60,true)
            assert(calls.marker==0 and not ctx.s.sceneIntent)
            wall=false
            frame(12)
            frame(91,true)
            assert(calls.marker==1 and calls.press==0 and calls.component==0)
            assert(ctx.s.sceneIntent=="lever")
            frame(35)
            assert(not frame(12))
        """)

    def test_station_quest_after_skill_ui_with_no_flat_candidate(self):
        self.run_lua(r"""
            local a,i=actor("BP_Lever_Opener_C",pt(1486,-9745,-484))
            function a:GetFullName() return "BP_Lever_Opener_C /Game/Maps/L01_PrologueTVstation_Gameplay.L01_PrologueTVstation_Gameplay:PersistentLevel.BP_Lever_Opener_C_1" end
            function i:GetInteractionLocation()return pt(1471.27,-9797.51,-345.44) end
            i.DistanceToActivateInteraction,i.DistanceToDetectInteraction=150,155
            a.bInteractive,a.bSkillCheckActive,a.bLocked=false,true,true
            i.bShowInputActionToInteract=false
            function i:IsActive()return false end
            pc.bInteractionCandidateInActivationRange=false
            head.x,head.y,head.z,head.yaw=1262,-9940,-320,35
            story,room={a},{a}
            a.PlayerCanInteract=false
            assert(not frame(14))
            a.PlayerCanInteract=true
            local o=assert(frame(16),table.concat(events))
            assert(o.objective and not o.approach and o.label=="РЫЧАГ")
            head.x,head.y,head.z,head.yaw=1475,-9809,-339,-90
            frame(95,true)
            assert(calls.marker==1 and calls.press==0 and ctx.s.sceneIntent=="lever")
        """)

    def test_breach_component_without_flat_gaze(self):
        self.run_lua(r"""
            local a,i=actor("BP_DoubleDoor_C",pt(208,3,0))
            a.bClosed,a.bLocked,a.bInteractive=true,true,false
            a.Breachable=i
            i.bCanCharacterBreach,i.bBreached=true,false
            function i:GetFullName() return "BreachableComponent Test" end
            function i:IsActive() return false end
            i.DistanceToActivateInteraction,i.DistanceToDetectInteraction=60,85
            pc.bInteractionCandidateInActivationRange=false
            room={a}
            local o=assert(frame(16),table.concat(events))
            assert(o.objective and o.label=="ВЫБИТЬ ДВЕРЬ" and o.approach)
            i.bCanCharacterBreach=false
            frame(1,true)
            assert(calls.component==0)
            i.bCanCharacterBreach=true
            wall=true
            assert(not frame(20))
            wall=false
            assert(frame(20))
            frame(2,true)
            assert(not ctx.s.sceneIntent and calls.marker==0 and calls.component==0 and calls.press==0)
            pc.bInteractionCandidateInActivationRange=true
            pc.InteractionWith=i
            i.DistanceToActivateInteraction=170
            frame(12,true)
            assert(ctx.s.sceneIntent=="door" and calls.press==1 and calls.marker==0 and calls.component==0)
        """)

    def test_station_breach_prefers_pawn_even_when_vr_offer_was_first(self):
        self.run_lua(r"""
            local a,i=actor("BP_DoubleDoor_C",pt(3696,-10800,-400))
            function a:GetFullName() return "BP_DoubleDoor_C /Game/Maps/L01_PrologueTVstation_Gameplay.L01_PrologueTVstation_Gameplay:PersistentLevel.BP_DoubleDoor_C_2" end
            a.bClosed,a.bInteractive,a.Breachable=true,false,i
            i.bCanCharacterBreach,i.bBreached=true,false
            function i:GetFullName() return "BreachableComponent Test" end
            function i:GetInteractionLocation()return pt(3696,-10800,-249) end
            function i:IsLookingAt()return pc.bInteractionCandidateInActivationRange end
            function i:OnFPPInteraction()error("no-op on TV station door")end
            head.x,head.y,head.z,head.yaw=3490,-10793,-219,0
            room={a}
            local o=assert(frame(16))
            assert(o.label=="ВЫБИТЬ ДВЕРЬ" and o.approach)
            head.x=3605
            pc.bInteractionCandidateInActivationRange=true
            function pc:OnInteractionPressed()
                calls.press=calls.press+1
                i.bBreached=true
            end
            ctx.beforeSceneAction=function()return {side="r"}end
            frame(16,true)
            frame(8)
            assert(calls.press==1 and calls.release==1 and calls.marker==0 and calls.component==0)
            assert(ctx.s.sceneIntent=="door" and ctx.s.actionGrip.side=="r" and saw("result breached"))
        """)

    def test_breach_named_overlap_without_flat_gaze(self):
        self.run_lua(r"""
            local a,i=actor("BP_DoubleDoor_C",pt(98,0,152))
            a.bClosed,a.Breachable=true,i
            i.bCanCharacterBreach,i.bBreached=true,false
            function i:IsLookingAt()return false end
            room={a}
            pawn.BreachOverlapActor=a
            pc.bInteractionCandidateInActivationRange=true
            local o=assert(frame(16))
            assert(o.label=="ВЫБИТЬ ДВЕРЬ" and not o.approach and not o.guide)
            frame(1,true)
            frame(10)
            assert(calls.press==1 and calls.release==1 and calls.marker==0 and calls.component==0)
        """)

    def test_breach_early_tap_cannot_fire_after_release(self):
        self.run_lua(r"""
            local a,i=actor("BP_DoubleDoor_C",pt(40,0,155))
            a.bClosed,a.Breachable=true,i
            i.bCanCharacterBreach,i.bBreached=true,false
            room={a}
            local o=assert(frame(16))
            assert(o.approach and o.guide=="ШАГ НАЗАД")
            frame(4,true)
            frame(2,false)
            pc.InteractionWith=i
            pc.bInteractionCandidateInActivationRange=true
            o=assert(frame(18))
            assert(not o.approach and not o.guide)
            assert(calls.press==0 and calls.marker==0 and not ctx.s.sceneIntent)
        """)

    def test_breach_does_not_press_another_target(self):
        self.run_lua(r"""
            local a,i=actor("BP_DoubleDoor_C",pt(180,0,155))
            local other,receiver=actor("BP_SingleDoor_C",pt(150,0,155))
            a.bClosed,a.Breachable=true,i
            i.bCanCharacterBreach,i.bBreached=true,false
            room={a}
            assert(frame(16).label=="ВЫБИТЬ ДВЕРЬ")
            pc.bInteractionCandidateInActivationRange=true
            pc.InteractionWith=receiver
            frame(15,true)
            assert(calls.press==0 and calls.marker==0 and calls.component==0 and not ctx.s.sceneIntent)
        """)

    def test_quest_lever_rejects_disabled_or_unbound_and_allows_named_native_press(self):
        self.run_lua(r"""
            local a,i=actor("BP_Lever_Opener_Down_C",pt(105,10,165),"DLC/")
            story,room={a},{a}
            pc.bInteractionCandidateInActivationRange=true
            i.InteractiveFilter=1
            assert(not frame(12))
            i.InteractiveFilter=0
            a.bLocked=true
            assert(not frame(12))
            ctx.s.pc.AimingTarget=a
            i.bEnableInteractionPossibility=false
            assert(not frame(12))
            i.bEnableInteractionPossibility=true
            local o=assert(frame(12),table.concat(events))
            assert(o.label=="РЫЧАГ" and o.hold)
            frame(3,true)
            frame(6)
            assert(calls.press==1 and calls.release==1 and calls.marker==0 and calls.component==0)
        """)

    def test_weak_door_or_breach_needs_its_own_gaze_confirmation(self):
        self.run_lua(r"""
            pc.bInteractionCandidateInActivationRange=true
            for k,n in ipairs({"BP_DoubleDoor_C","BP_SingleDoor_C","B_BreachableWall_C"}) do
                M.reset()
                -- TV station, pivot near the floor. A locked door can
                -- have a separate, active receiver for breaching it.
                a,i=actor(n,pt(198,29,-14))
                a.bClosed=true
                a.bLocked=true
                function i:GetFullName() return "BreachableComponent Test" end
                room={a}
                assert(not frame(12))
                function i:IsLookingAt(p) assert(p==pawn);return true end
                assert(frame(12).label==(k<3 and "ОТКРЫТЬ" or "ДЕЙСТВИЕ"))
                ctx.s.sceneIntent=nil
                frame(3,true)
                assert(ctx.s.sceneIntent==(k<3 and "door" or "use"))
                frame(6)
                assert(calls.press==k and calls.release==k and calls.component==0)
            end
        """)

    def test_gaze_on_throw_receiver_cancels_native_door_label(self):
        self.run_lua(r"""
            local door,i=actor("BP_SingleDoor_C",pt(155,0,170))
            local tv,r=actor("BP_ExplosiveMonitor_Throwable_C",pt(85,0,170))
            function i:IsLookingAt() return true end
            function r:IsLookingAt() return onTV end
            function r:GetFullName() return "ThrowingMechanicReceiverComponent Monitor" end
            door.bLocked=true
            room={door,tv}
            pc.bInteractionCandidateInActivationRange=true
            assert(frame(12).label=="ОТКРЫТЬ")
            onTV=true
            assert(not frame(1,true))
            frame(66,true)
            assert(calls.press==0)
            assert(not frame(12))
            onTV=false
            assert(frame(12).label=="ОТКРЫТЬ")
            ctx.s.pc.AimingTarget=tv
            assert(not frame(1,true))
            assert(calls.press==0)
        """)

    def test_native_skill_hold_released_on_switch_to_person(self):
        self.run_lua(r"""
            a,i=actor("BP_SecurityTerminal_C",pt(147,0,160))
            i.bCheckAttributeLevel=true
            pc.bInteractionCandidateInActivationRange=true
            pc.InteractionWith=i
            assert(frame(12))
            frame(11,true)
            assert(calls.press==1 and calls.release==0 and calls.component==0)
            local npc,r=actor("CH_Enemy_Base_C",pt(99,0,154))
            pc.InteractionWith=r
            frame(10,true)
            assert(calls.release==1)
            pc.InteractionWith=i
            frame(35,true)
            assert(calls.press==1 and calls.release==1)
        """)

    def test_weak_story_and_direct_recording_terminal(self):
        self.run_lua(r"""
            a,i=actor("B_IntelData_C",pt(150,0,170),"Items/")
            function i:IsLookingAt() return true end
            room={a}
            pc.bInteractionCandidateInActivationRange=true
            assert(frame(12).label=="ВЗЯТЬ")
            frame(22,true)
            assert(calls.press==1)
            M.reset()
            pc.bInteractionCandidateInActivationRange=false
            a,i=actor("BP_CheckRecordingMonitor_C",pt(140,0,153))
            room={a}
            assert(frame(12).label=="НАЖАТЬ")
            frame(120,true)
            assert(calls.component==1 and calls.press==1)
        """)

    def test_scan_frequency_and_preview(self):
        self.run_lua(r"""
            a,i=drop()
            ctx.p.preview=true
            ctx.p.armInput=false
            frame(300,true)
            assert(calls.loot==0 and calls.press==0)
            assert(calls.level==2 and calls.room<=13 and calls.casts<40)
            assert(saw("ACTION near loot"))
        """)


if __name__ == "__main__":
    unittest.main()
