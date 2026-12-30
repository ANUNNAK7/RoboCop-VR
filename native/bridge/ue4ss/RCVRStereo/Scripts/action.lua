-- Game-thread port of 0.0.49 nearby.lua and interact.lua. Read current
-- UE4SS handles by address (each reflection read can return a new wrapper).
-- Never write inventory, quest state, camera, interaction filters or focus.
local M={}
local helper="/Game/Blueprints/MapObjects/Interactives/B_InteractionHelper.B_InteractionHelper_C"
local loot="/Game/Blueprints/MapObjects/Interactives/B_LootItem.B_LootItem_C"
local maps={L01_PrologueTVstation_Gameplay={[0]=true,[2]=true,[3]=true,[4]=true},
    L07_Hospital_Gameplay={[3]=true},L21_OCPHQ_Gameplay={[2]=true,[10]=true},
    L27_OCPHQ_Gameplay={[1]=true},DLC_L11_GP_MQ={[1]=true},DLC_L10_GP_LivingQuarters02={[0]=true,[1]=true}}
local titles={call="ВЫЗВАТЬ ЛИФТ",lift="ЛИФТ",door="ОТКРЫТЬ",use="ДЕЙСТВИЕ",lever="РЫЧАГ",
    switch="НАЖАТЬ",talk="ГОВОРИТЬ",weapon="ВЗЯТЬ ОРУЖИЕ",take="ВЗЯТЬ",
    charge="ЗАРЯД OCP",aid="АПТЕЧКА"}
local state
local function log(fmt,...) print("[RCVR2] ACTION "..string.format(fmt,...).."\n") end
local markers={}
local function mark(key,fmt,...)
    if not markers[key] then markers[key]=true;log(fmt,...) end
end
local function get(o,k) return o[k] end
local function field(o,k)
    if o then local ok,v=pcall(get,o,k);if ok then return v end end
end
local function invoke(o,k,...)
    local f=field(o,k)
    if f then local ok,v=pcall(f,o,...);if ok then return v end end
end
local function resolve(o) if o:IsValid() then return o end end
local function live(o)
    if o then local ok,v=pcall(resolve,o);if ok then return v end end
end
local function ref(o,k) return live(field(o,k)) end
local function same(a,b) return a and b and (a==b or a:GetAddress()==b:GetAddress()) end
local function name(o) return o and o:GetFullName():gsub("%z+$","") or "" end
local function short(o) return name(o):match("^([^ ]+)") or "" end
local function id(o) return name(o):match("([^%. ]+)$") or "?" end
local function path(a) return name(a:GetClass()):match("^BlueprintGeneratedClass (.+)$") end
local function valid(n) return type(n)=="number" and n>-1e8 and n<1e8 end
-- Input on a ThrowingMechanicReceiverComponent starts the flat game's
-- carry animation. Never forward a key to one, including an AI receiver.
-- BP_CheckRecordingMonitor is the recording terminal, not a throwable TV.
local function manual(n)
    if n:find("^wp_") then return false end
    return n:find("throw",1,true) or n:find("grab",1,true) or n:find("carry",1,true)
        or n:find("^ch_enemy") or n:find("^bp_dstr_") or n:find("^bp_explosivemonitor")
        or n=="bp_speaker_c" or n=="bp_speaker_prison_c"
end
function M.handsOnly(o)
    if not live(o) then return false end
    local n=short(o):lower()
    if manual(n) then return true end
    if n:find("component",1,true) then
        local a=live(invoke(o,"GetOwner"))
        if a and manual(short(a):lower()) then return true end
    end
    return false
end
-- UE4SS may return a truthy TrivialObject for an absent property.
-- Optional actor flags must compare explicitly, mandatory component
-- flags below must be real and have the expected value.
local function value(v)
    if type(v)=="boolean" or valid(v) or type(v)=="string" then return tostring(v) end
    return "unknown"
end
local function deny(key,reason,actual)
    mark("deny "..key.." "..reason,"reject %s %s=%s",key,reason,value(actual))
end
local function pos(v)
    if v and valid(v.X) and valid(v.Y) and valid(v.Z) then return {X=v.X,Y=v.Y,Z=v.Z} end
end
local function dist(x,y,z) return math.sqrt(x*x+y*y+z*z) end
local function direction(s,v)
    local x,y,z=v.X-s.eye.X,v.Y-s.eye.Y,v.Z-s.eye.Z
    local d=dist(x,y,z)
    return d,(x*s.fx+y*s.fy+z*s.fz)/math.max(.01,d),x,y,z
end
local function look(s,h)
    local y,p=math.rad(h.yaw),math.rad(h.pitch)
    s.eye={X=h.x,Y=h.y,Z=h.z}
    s.fx,s.fy,s.fz=math.cos(y)*math.cos(p),math.sin(y)*math.cos(p),math.sin(p)
end
local function permitted(s)
    local pc=s.pc
    return live(pc) and pc.bIsInteracting==false and pc.bAttemptingInteraction==false
        and pc.bKeyIsPressed~=true and pc.bInteractionTextHidden~=true
        and pc:AreInteractionsBlocked()==false and s.pawn:CanInteract()==true
        and invoke(pc,"IsAnyInteractiveFilterEnabled")==false
end
local function release(s)
    if s and s.pressed then
        s.pressed=nil
        if live(s.pc) and live(s.pawn) and same(ref(s.pawn,"PawnInteractionComponent"),s.pc) then
            invoke(s.pc,"OnInteractionReleased")
        end
    end
end
local function weapon(s)
    return short(ref(s.pawn,"Weapon"))
end
-- Distinguish an attempted dispatch from an observed result. A hidden drop
-- alone is not proof of equipping the requested weapon.
local function watch(s,finish)
    local w=s.watch
    if not w or not finish and s.now<w.next then return end
    local t=w.item
    local a=live(t.a)
    local i=live(t.i)
    local gone=not a or not t.story and a.bHidden==true or a.bActorIsBeingDestroyed==true
    local after=t.kind=="weapon" and live(s.pawn) and weapon(s) or ""
    local deadline=s.now>=w.deadline
    local result
    if a and name(a)~=t.path then result="recycled"
    elseif after~=w.before and after:match("^WP_") and not after:match("^WP_NoWeapon")
        and ((t.expected and t.expected==after) or not t.expected and gone) then result="equipped"
    elseif gone and (t.kind~="weapon" or deadline or finish) then result="removed"
    elseif not gone and t.story and a.PlayerCanInteract==false then result="disabled"
    elseif not gone and t.breach and field(ref(a,"Breachable"),"bBreached")==true then result="breached"
    elseif not gone and t.kind=="door" and (a.bOpening==true or a.bClosed==false) then result="opened"
    elseif not gone and valid(w.amount) and valid(a.Amount) and a.Amount<w.amount then result="quantity_changed"
    elseif not gone and i and (i.bEnableInteractionPossibility==false or not t.breach and invoke(i,"IsActive")==false) then result="inactive"
    elseif deadline or finish then result=finish and "interrupted" or "unchanged" end
    if result then
        log("result %s %s source=%s before=%s after=%s",result,t.id,w.source,w.before,after)
        s.watch=nil
    else w.next=s.now+.10 end
end
function M.reset()
    local s=state
    state=nil
    if s then pcall(release,s);pcall(watch,s,true) end
end
-- Losing one tracked sample must release the use key, but it does not
-- change the room. Keep the candidate lists until the equipment timeout.
function M.suspend()
    local s=state
    if not s then return end
    release(s)
    s.target,s.start,s.offer,s.touch,s.toolHold=nil,nil,nil,nil,nil
    s.down,s.next=true,0
    return true
end

-- UEHelpers uses FindAllOf to return a plain table of UObject handles.
-- Stagger the exact class requests. Never fetch a weak candidate, a hit
-- object or a reflected array (including GetOverlappingActors).
local function members(s,q)
    mark(q.kind.." start","find %s",q.class)
    local result=FindAllOf(q.class)
    mark(q.kind.." done","found %s count=%d",q.class,result and #result or 0)
    return result or {}
end
local color={R=0,G=0,B=0,A=0}
local function visible(s,t,v,d)
    local sys=live(s.sys) or live(StaticFindObject("/Script/Engine.Default__KismetSystemLibrary"))
    s.sys=sys
    if not sys then return false end
    -- First exclude only our weapon and the designated actor. A blocking
    -- wall still fails the test. For a strict interaction, re-enable the
    -- actor and require a hit on the same ray. No FHitResult weak reads.
    local strict=t.i.bEnforceVisibilityCheck~=false
    if t.story and not strict then
        local f=math.min(.35,11/d)
        v={X=v.X+(s.eye.X-v.X)*f,Y=v.Y+(s.eye.Y-v.Y)*f,Z=v.Z+(s.eye.Z-v.Z)*f}
    end
    local gun=ref(s.pawn,"Weapon")
    local ignore={t.a,gun}
    local seen=false
    mark("ray","visibility start")
    for pass=1,(t.story or t.panel) and 2 or 1 do
        if sys:LineTraceSingle(s.pawn,s.eye,v,0,pass==2,ignore,0,{},true,color,color,0)~=false then
            return false
        end
        if strict and not seen then
            seen=sys:LineTraceSingle(s.pawn,s.eye,v,0,pass==2,{gun},0,{},true,color,color,0)==true
        end
    end
    mark("ray done","visibility complete")
    return seen or not strict
end
local function storyLabel(full)
    -- UE4SS prints a colon between the streamed world and PersistentLevel.
    full=full:gsub(":PersistentLevel%.",".PersistentLevel.")
    local level,index=full:match("%.([%w_]+)%.PersistentLevel%.B_InteractionHelper_C_(%d+)$")
    if maps[level] and maps[level][tonumber(index)] then return "call" end
    if full:find(".L03_INT_Courthouse_Gameplay.PersistentLevel.B_InteractionHelper_Room",1,true)
        and full:match("_Room[AB]Door[%a]*$") then return "door" end
    return "use"
end
local function kindOf(asset)
    local n=asset:lower()
    if n:find("medkit") or n:find("firstaid") then return "aid" end
    if n:find("ocp_battery") then return "charge" end
    if not (n:find("ammo") or n:find("upgrade") or n:find("weaponcase") or n:find("wp_fake")
        or n:find("wp_noweapon") or n:find("wp_mounted"))
        and (n:find("/meshes/weapons/",1,true) or n:find("wp_") or n:find("weaponpickup")) then return "weapon" end
end
local function classify(s,t)
    local a,i=t.a,t.i
    local kind=kindOf(t.name)
    if a.CustomWeapon==true then kind="weapon" end
    for _,obj in ipairs({a,i}) do
        if obj.bQuestItem==true or obj.bIsQuestItem==true then return end
        for _,k in ipairs({"ItemClass","LootItemClass","WeaponClass"}) do
            local asset=name(ref(obj,k))
            local n=asset:lower()
            local class=n:match("%.([%w_]+_c)$")
            if class and manual(class) then return end
            if n:find("quest") or n:find("inteldata") or n:find("skillitem") or n:find("archiveindex") then return end
            t.expected=t.expected or asset:match("%.(WP_[%w_]+_C)$")
            kind=kind or kindOf(asset)
        end
    end
    if t.stock and not kind and valid(a.WeaponAmmoAmount) and a.WeaponAmmoAmount>0 then kind="weapon" end
    return kind or "take"
end
local function component(a,known)
    local i=known or ref(a,"Interactive") or ref(a,"InteractionComponent")
    if i and i.GetInteractionLocation and same(live(invoke(i,"GetOwner")),a) then return i end
end
-- These classes belong exclusively to the data spike, never to the
-- general palm/loot scan. Store them in the same batched room refresh.
local sockets={}
for _,k in ipairs({"DataSpikeUseObject_Base","DataSpike_Computer","DataSpike_DownloadData",
    "DataSpike_EnergyRecharger","DataSpike_EnergyRecharger_Big","DataSpike_PunchMele","DataSpike_ReceptionStation"}) do
    local asset="BP_"..k
    sockets[asset.."_C"]="/Game/Blueprints/MapObjects/Interactives/"..asset.."."..asset.."_C"
end
local panels={
    BP_SingleDoor_C=true,BP_DoubleDoor_C=true,BP_DoubleDoor_Industrial_C=true,
    BP_InteractiveDoor_Base_C=true,BP_InteractiveOCPGate_C=true,BP_InteractiveOCPGate_Double_C=true,
    BP_InteractiveDoubleElevatorDoor_C=true,BP_InteractiveDoubleElevatorDoor_DLC_C=true,
    BP_InteractiveGarageDoor_C=true,BP_InteractiveGarageDoor_DLC_C=true,BP_InteractiveGarageDoorBig_C=true,
    BP_InteractiveGarageDoor_Side_C=true,BP_InteractiveGarageDoor_Wide_C=true,BP_OpenableGate_C=true,
    BP_PrisonGate01_C=true,BP_AnimatedButton_C=true,BP_ElevatorButton_C=true,
    BP_PoliceStation_ElectricSwitch_C=true,BP_Policestation_FuseBox_C=true,BP_SecurityTerminal_C=true,
    BP_CheckRecordingMonitor_C=true,BP_Cell_Opener_C=true,BP_Lever_Opener_C=true,
    BP_Lever_OpenerDown_C=true,BP_Lever_Opener_Down_C=true,BP_Lever_Opener_Dlc_C=true,
    BP_Lever_C=true,BP_Locker_Opener_C=true,BP_PrisonArmoryControlPanel_C=true,
    BP_Elevator_C=true,BP_Elevator_OCPHQ_C=true,BP_Elevator_DLC_C=true,
    BP_Elevator_DLC_Child_L03_C=true,BP_Elevator_DoubleSides_DLC_C=true
}
-- These inherit B_InteractionHelper. The root is at floor level in L01,
-- 149 cm from the interaction point. Check the actual named component
-- and the marker's PlayerCanInteract gate, not the legacy panel toggle.
local levers={
    BP_Lever_Opener_C="/Game/Blueprints/MapObjects/Interactives/BP_Lever_Opener.BP_Lever_Opener_C",
    BP_Lever_OpenerDown_C="/Game/Blueprints/MapObjects/Interactives/BP_Lever_OpenerDown.BP_Lever_OpenerDown_C",
    BP_Lever_Opener_Down_C="/Game/Blueprints/DLC/BP_Lever_Opener_Down.BP_Lever_Opener_Down_C",
    BP_Lever_Opener_Dlc_C="/Game/Blueprints/DLC/BP_Lever_Opener_Dlc.BP_Lever_Opener_Dlc_C"
}
-- Only known button components and verified lift calls accept a palm.
-- A nearby talk/door/loot prompt must never become an automatic press.
local sensors={BP_AnimatedButton_C=true,BP_ElevatorButton_C=true,
    BP_PoliceStation_ElectricSwitch_C=true,BP_PrisonArmoryControlPanel_C=true,
    BP_Cell_Opener_C=true,BP_Locker_Opener_C=true}
local function panelKind(low)
    return low:find("elevator") and "lift" or (low:find("door") or low:find("gate")) and "door" or "switch"
end
local function inspect(s,a,known,full,key)
    local n=full:match("^([^ ]+)") or ""
    local low=n:lower()
    local lever=levers[n]~=nil
    local story=n=="B_InteractionHelper_C" or lever
    local stock=n=="B_LootItem_C"
    local panel=panels[n]
    local item=low:find("^b_ammo") or low:find("^b_crime") or low:find("^b_resource")
        or low:find("^b_traderesource") or low=="b_ocp_battery01_c" or low=="b_ocp_chip_c"
        or low=="b_chipitem_c" or low=="bp_crimevhs_c" or low:find("^wp_") and kindOf(n)
    if not (story or stock or panel or item) or manual(low) or low:find("spike") or low:find("quest") then return end
    local class=path(a)
    if not class or story and class~=(levers[n] or helper) or stock and class~=loot then return deny(key,"class",class) end
    if item and not (class:match("^/Game/Blueprints/Items/") or
        class:match("^/Game/Blueprints/WeaponsNew/") or class:match("^/Game/Blueprints/Weapons/DLC1/")) then return end
    if panel and not (class:match("^/Game/Blueprints/MapObjects/") or class:match("^/Game/Blueprints/DLC/")) then return end
    local breach=panel and panelKind(low)=="door" and ref(a,"Breachable")
    if breach and (not breach.OnFPPInteraction or breach.bEnableInteractionPossibility~=true
        or breach.bCanCharacterBreach~=true or breach.bBreached==true) then breach=nil end
    local i=component(a,breach or known)
    if not i or not i.OnFPPInteraction or not i.GetInteractionLocation then return deny(key,"component",false) end
    local tag=short(i):lower()
    if tag:find("spike") or (not breach and tag:find("breach")) or manual(tag) or tag:find("arrest") then return end
    local t={a=a,i=i,name=n,id=key,path=full,story=story,stock=stock,panel=panel,item=item,
        breach=breach~=nil and breach~=false,objective=story or panel}
    if lever then t.kind="lever"
    elseif story then t.kind=storyLabel(full)
    elseif panel then t.kind=panelKind(low)
    else t.kind=classify(s,t) end
    if t.kind then return t end
    return deny(t.id,"quest",true)
end
local function duration(s,t)
    local i=t.i
    local timer=i.TimeToStartInteraction
    if not valid(timer) or timer<0 or timer>5 then return end
    if t.kind~="weapon" and i.InteractionMethod==0 then return 0 end
    if i.bOverrideInteractionTime==true and timer>0 then return timer end
    -- The reflected preset is an inline C++ array. Use the measured
    -- controller duration rather than indexing a transient wrapper.
    local d=.8
    if i.PredefinedHoldKeyInteractionTime==1 then
        if math.abs(d-.4)<.001 then return 1 end
        if math.abs(d-.8)<.001 then return 1.8 end
        return timer
    end
    return d
end
local function validate(s,t,keep)
    local a,i=t.a,t.i
    if not live(a) or not live(i) or name(a)~=t.path or not same(i:GetOwner(),a) then return deny(t.id,"owner",false) end
    if not t.story and a.bHidden~=false then return deny(t.id,"hidden",a.bHidden) end
    if a.bActorIsBeingDestroyed==true then return deny(t.id,"destroying",true) end
    if a.PlayerCanInteract==false then return deny(t.id,"PlayerCanInteract",false) end
    local marker=t.story and a.PlayerCanInteract==true and same(ref(a,"Interactive"),i)
    local lever=marker and t.kind=="lever"
    local station=lever and t.name=="BP_Lever_Opener_C" and t.id=="BP_Lever_Opener_C_1"
        and t.path:find("L01_PrologueTVstation",1,true)
    if t.breach and (not same(ref(a,"Breachable"),i) or i.bCanCharacterBreach~=true
        or i.bBreached==true or a.bClosed~=true) then return deny(t.id,"breach",false) end
    -- A lever's enabled, named Interactive owns the action. Its actor
    -- can retain the skill UI flag even when the receiver has no check.
    if not t.breach and ((a.bSkillCheckActive==true and not marker) or (a.bLocked==true and not station)) then
        return deny(t.id,"locked",true)
    end
    if not marker and not t.breach and (a.bInteractive==false or a.IsInteractive==false) then return deny(t.id,"interactive",false) end
    if a.bOpening==true or a.bClosed==false or a.LockerAlreadyOpened==true then return deny(t.id,"alreadyOpen",true) end
    if i.bEnableInteractionPossibility~=true then return deny(t.id,"enabled",i.bEnableInteractionPossibility) end
    if i.bIsInteracting~=false then return deny(t.id,"interacting",i.bIsInteracting) end
    if i.bPerformSkillCheck~=false then return deny(t.id,"skill",i.bPerformSkillCheck) end
    if i.bCheckAttributeLevel~=false then return deny(t.id,"attribute",i.bCheckAttributeLevel) end
    if i.bUseShootAsInteractionKey~=false then return deny(t.id,"shoot",i.bUseShootAsInteractionKey) end
    if not (marker or t.breach) and i.bShowInputActionToInteract~=true then return deny(t.id,"prompt",i.bShowInputActionToInteract) end
    if not valid(i.RequiredAttributeLevel) or i.RequiredAttributeLevel>0 then return deny(t.id,"level",i.RequiredAttributeLevel) end
    if i.InteractionMethod~=0 and i.InteractionMethod~=1 then return deny(t.id,"method",i.InteractionMethod) end
    if not (lever or t.breach) and invoke(i,"IsActive")~=true then return deny(t.id,"active",false) end
    if t.stock or t.item then
        local owner=live(invoke(a,"GetOwner"))
        if t.item and owner or same(owner,s.pawn) or live(invoke(a,"GetAttachParentActor"))
            or a.bQuestItem==true or a.bIsQuestItem==true or i.bQuestItem==true or i.bIsQuestItem==true then
            return deny(t.id,"ownedOrQuest",true)
        end
        local binding=ref(a,"InteractionComponent")
        if t.stock and binding and not same(binding,i) then return deny(t.id,"binding",false) end
        if t.kind=="weapon" then
            local wc=ref(s.pawn,"WeaponComponent")
            if not wc or invoke(wc,"IsNoWeaponModeEnabled")~=false or invoke(wc,"IsEquipingWeapon")~=false then
                return deny(t.id,"slotBusy",true)
            end
        end
    elseif t.story and (not same(ref(a,"Interactive"),i) or a.PlayerCanInteract~=true
        or i.InteractiveFilter~=0 or not i.ForceBeginInteraction) then return deny(t.id,"storyFilter",i.InteractiveFilter) end
    local limit=i.DistanceToActivateInteraction
    local wait=t.breach and 0 or duration(s,t)
    if not valid(limit) or limit<=0 then return deny(t.id,"range",limit) end
    if not wait then return deny(t.id,"time",i.TimeToStartInteraction) end
    local v=pos(invoke(i,"GetInteractionLocation"))
    if not v then return deny(t.id,"point",false) end
    if t.kind=="door" and v.Z<s.eye.Z-115 then
        -- Some door components report their floor hinge, not the handle.
        local origin=pos(invoke(a,"K2_GetActorLocation"))
        if origin and math.abs(v.Z-origin.Z)<40 then v.Z=v.Z+110 end
    end
    local d,dot,x,y,z=direction(s,v)
    if d<1 then return end
    if t.stock or t.item then
        limit=360
        local floor=z<=-80 and z>=-235 and x*x+y*y<=(keep and 165 or 145)^2
        if d>470 then return deny(t.id,"distance",math.floor(d)) end
        if dot<(floor and (keep and -.64 or -.36) or keep and d<230 and -.60
            or keep and .05 or .22) then return deny(t.id,"dot",math.floor(dot*100)*.01) end
    else
        local door=t.kind=="door"
        local reach=door and 235 or t.story and 265 or 220
        limit=math.min(t.story and 420 or 360,math.max(reach,limit))
        if math.abs(z)>185 or d>425 then return end
        local near=x*x+y*y<=(keep and 145 or 110)^2
        if not near and dot<(d<=limit and (keep and -.72 or t.story and -.38 or -.08)
            or keep and -.1 or .17) then return end
    end
    if not visible(s,t,v,d) then return deny(t.id,"visibility",false) end
    if d>limit then
        local p=pos(s.pawn:K2_GetActorLocation())
        if p and direction(s,p)<145 then d=math.min(d,dist(v.X-p.X,v.Y-p.Y,v.Z-p.Z)) end
    end
    if t.tool or t.kind=="call" or sensors[t.name] then t.pad=v end
    t.d,t.dot,t.wait,t.approach=d,dot,wait,d>limit
    t.score=dot*340-d+(keep and 50 or 0)+(t.story and s.fz>-.24 and 300 or 0)
        +(t.objective and d<190 and (keep and 135 or 55) or 0)-(t.approach and 650 or 0)
    return true
end
-- Streamed actors can report their package's world instead of the
-- persistent outer. Verify the local controller in that actor's world
-- before accepting a cross-level association. Reject unrelated worlds.
local function inWorld(s,a)
    local world=live(invoke(a,"GetWorld"))
    if world and same(world,s.world) then return true,"same" end
    local lib=live(s.library) or live(StaticFindObject("/Script/Engine.Default__GameplayStatics"))
    s.library=lib
    local match=lib and s.controller and same(live(invoke(lib,"GetPlayerController",a,0)),s.controller)
    return match==true,match and "stream" or world and "other" or "missing"
end
-- Input-only interactions keep the game's own timing and restrictions.
-- In particular, a locked door can offer a breach on a second component.
local function nativeKind(a,i,n,tag)
    if manual(tag) or manual(n:lower()) or tag:find("arrest") or tag:find("spike") then return end
    if tag:find("dialog") or tag:find("talk") or same(ref(a,"DialogueInteractiveComponent"),i) then
        return "talk"
    end
    if n:find("^CH_") then return end
    if levers[n] then return "lever" end
    if panels[n] then return panelKind(n:lower()) end
    if n=="B_BreachableWall_C" or n=="B_BreachableWallCourthouse_01_C" then return "use" end
    if n=="B_InteractionHelper_C" then return storyLabel(name(a)) end
    if n:find("^B_IntelData") or n=="B_ArchiveIndexItem_C"
        or n=="B_SkillItem_C" or n=="B_WeaponUpgradeBoardItem_C"
        or n=="BP_MurphyUse_Pickup_C" then return "take" end
    if n=="BP_InteractionObject_C" or a.bQuestItem==true or i.bQuestItem==true
        or a.bIsQuestItem==true or i.bIsQuestItem==true
        or i.bPerformSkillCheck==true or i.bCheckAttributeLevel==true then return "use" end
end
local function remember(s,q,o,owners)
    if not live(o) then return end
    local a,known=o,nil
    local address,record,full,n
    if q.kind=="room" then
        a,known=live(invoke(o,"GetOwner")),o
        if not a then return end
        address=a:GetAddress()
        record=owners[address]
        full=record and record.full or name(a)
        n=full:match("^([^ ]+)") or ""
        local tag=short(o):lower()
        if manual(tag) or manual(n:lower()) then
            q.guardBuild[#q.guardBuild+1]=o
            return
        end
        if not sockets[n] and not panels[n] and not n:match("^B_") and not n:match("^WP_")
            and n~="BP_CrimeVHS_C" and not nativeKind(a,o,n,tag) then return end
        if n=="B_LootItem_C" or n=="B_InteractionHelper_C" then return end
    end
    -- A door or objective can expose separate use, lock and breach
    -- components. Share only the actor snapshot within this read-only
    -- game-thread slice. Keep each component and its own live use gates.
    if not record then
        if not a.K2_GetActorLocation or same(a,s.pawn) or a.bActorIsBeingDestroyed==true then return end
        local position=pos(a:K2_GetActorLocation())
        if not position then return end
        local ok,world=inWorld(s,a)
        full=full or name(a)
        record={a=a,i=known,full=full,pos=position,id=full:match("([^%. ]+)$") or "?",world=world,ok=ok,hidden=a.bHidden==true}
        if address then owners[address]=record end
    else
        record={a=a,i=known,pos=record.pos,id=record.id,world=record.world,ok=record.ok,hidden=record.hidden}
    end
    local v=record
    v.lever=levers[n or full:match("^([^ ]+)")]~=nil
    if known and sockets[n] then
        if v.ok and sockets[n]==path(a) and not v.hidden then
            q.ports=q.ports or {}
            q.ports[#q.ports+1]=v
        end
        return
    end
    q.build[#q.build+1]=v
    mark(q.kind.." world","sample %s %s world=%s hidden=%s",q.kind,v.id,v.world,tostring(v.hidden))
end
-- UE4SS already provided a plain array. Consume it once per refresh in
-- small slices. In between, cull cached positions before querying UE.
-- Only a newly validated component can actually handle a button press.
-- Only refresh the drop list after confirmed shots. Coalesce bursts and
-- reserve one trailing scan for actors spawned after the killing shot.
local function refreshDrops(s,shots,emptyPress)
    local q=s.loot
    local shot=shots>0 and shots<=4
    if shot then s.tail=s.now+.75 end
    local tail=s.tail and s.now>=s.tail
    if tail then s.tail=nil end
    if q.last and (tail or emptyPress or (shot and s.now+.12>=q.last+1.15)) then
        local due=s.now+(tail and 0 or emptyPress and .01 or .12)
        q.next=math.min(q.next,math.max(q.last+1.15,due))
    end
end
local function collect(s)
    for _,q in ipairs(s.sources) do
        if not q.raw and s.now>=q.next and s.now>=s.lookup then
            q.last,q.next=s.now,s.now+q.rate
            s.lookup=s.now+.24
            local ok,v=pcall(members,s,q)
            if not ok then
                if not q.failed then log("scan %s %s",q.kind,tostring(v));q.failed=true end
                v={}
            end
            q.raw,q.count,q.at,q.build=v,#v,0,{}
            if q.kind=="room" then q.guardBuild={} end
        end
        if q.raw then
            local last=math.min(q.at+8,q.count)
            local owners=q.kind=="room" and {}
            for k=q.at+1,last do
                local ok,err=pcall(remember,s,q,q.raw[k],owners)
                if not ok then mark(q.kind.." error","object error %s %s",q.kind,tostring(err)) end
            end
            q.at=last
            if last==q.count then
                if q.kind=="room" then
                    s.ports,q.ports=q.ports,nil
                    s.guards,q.guardBuild=q.guardBuild,nil
                end
                q.items,q.raw,q.build=q.build,nil,nil
                if q==s.loot and not s.down then s.next=0 end
                mark(q.kind.." pass","checked %s %d/%d",q.kind,#q.items,q.count)
                if q.kind=="room" and not q.reported then
                    q.reported=true
                    s.report,s.reportedAt=s.now,nil
                end
            end
            return
        end
    end
end
local function diagnostics(s,q)
    local near={}
    for _,v in ipairs(q.items) do
        local d=direction(s,v.pos)
        for k=1,3 do
            if not near[k] or near[k].d>d then
                table.insert(near,k,{d=d,v=v})
                near[4]=nil
                break
            end
        end
    end
    for j,row in ipairs(near) do
        local v=row.v
        local a=live(v.a)
        if a then
            local d,_,x,y,z=direction(s,v.pos)
            local i=live(v.i) or ref(a,"Interactive") or ref(a,"InteractionComponent")
            local slot=q.kind=="loot" and id(ref(a,"ItemClass")) or "-"
            local ability=field(a,"PlayerCanInteract")
            if type(ability)~="boolean" then ability=field(i,"bEnableInteractionPossibility") end
            log("near %s#%d %s %s d=%.0f delta=(%.0f,%.0f,%.0f) yaw=%.1f world=%s hidden=%s enabled=%s closed=%s",
                q.kind,j,v.id,slot,d,x,y,z,math.deg(math.atan(y,x)),v.world,tostring(a.bHidden),
                value(ability),value(field(a,"bClosed")))
        end
    end
end
-- The range bit says nothing about *which* actor would get a native
-- press. Both fields below are ObjectProperty in the shipping reflection
-- dump. The weak candidate and weak hit object are never dereferenced.
local function nativeTarget(s,rows,prior,breach)
    if s.pc.bInteractionCandidateInActivationRange~=true then return end
    local bound=ref(s.pc,"InteractionWith")
    local aim=ref(s.controller,"AimingTarget")
    if M.handsOnly(bound) or M.handsOnly(aim) then return end
    local function offer(a,i)
        if not live(a) or not live(i) or same(a,s.pawn) or a.bActorIsBeingDestroyed==true
            or not same(live(invoke(i,"GetOwner")),a) or i.bEnableInteractionPossibility~=true
            or i.bUseShootAsInteractionKey==true or i.bShowInputActionToInteract==false then return end
        if bound and not same(bound,i) and not same(bound,a) then return end
        local n,tag=short(a),short(i):lower()
        local kind=nativeKind(a,i,n,tag)
        if not kind or a.bHidden==true and n~="B_InteractionHelper_C"
            or a.PlayerCanInteract==false or a.bOpening==true or a.bClosed==false then return end
        if prior and (not same(prior.a,a) or not same(prior.i,i) or prior.path~=name(a)
            or kind~=prior.kind) then return end
        -- With no strong selection use the *component's* live gaze test.
        -- An actor pivot, a range bit or a cached room label alone cannot
        -- distinguish the door handle from a monitor standing beside it.
        local lever=kind=="lever"
        if lever and (a.PlayerCanInteract~=true or not same(ref(a,"Interactive"),i)
            or path(a)~=levers[n]) then return end
        local overlap=breach and same(a,breach.a) and same(i,breach.i)
            and same(ref(s.pawn,"BreachOverlapActor"),a)
            and (not aim or same(aim,a) or same(aim,i))
        if not bound and not overlap and not (lever and (same(aim,a) or same(aim,i))) and invoke(i,"IsLookingAt",s.pawn)~=true then return end
        if not inWorld(s,a) then return end
        local at=pos(invoke(i,"GetInteractionLocation"))
        if not at then return end
        local d,dot=direction(s,at)
        local limit=i.DistanceToActivateInteraction
        if d>500 or not valid(limit) or limit<=0 or d>limit+125 then return end
        local t={a=a,i=i,path=name(a),id=id(a),kind=kind,native=true,wait=0,d=d,dot=dot}
        if lever then t.wait=duration(s,t) or 0 end
        return t
    end
    local t
    if prior then
        t=offer(prior.a,prior.i)
    elseif bound and short(bound):lower():find("component") then
        t=offer(live(invoke(bound,"GetOwner")),bound)
    else
        for _,row in ipairs(rows) do
            local v=row.v
            if live(v.a) and id(v.a)==v.id then
                t=offer(v.a,live(v.i) or component(v.a))
                if t then break end
            end
        end
    end
    if not t then return end
    -- This list is collected by the existing batched room walk. Only
    -- consult it when a positive, named native offer could actually fire.
    -- Reject ambiguity even if a stale door/quest label is still displayed.
    if not bound and not s.guards then return end
    for _,r in ipairs(s.guards or {}) do
        if live(r) and r.bEnableInteractionPossibility==true and invoke(r,"IsLookingAt",s.pawn)==true then
            local a=live(invoke(r,"GetOwner"))
            local at=a and pos(invoke(a,"K2_GetActorLocation"))
            if at and direction(s,at)<=320 and a.bHidden~=true and inWorld(s,a) then return end
        end
    end
    return t
end
local function scan(s)
    local best
    local prior=s.target
    if prior and not prior.native and validate(s,prior,true) then best=prior end
    local shortlist={}
    for _,q in ipairs(s.sources) do
        for _,v in ipairs(q.items) do
            if v.ok then
                local d,dot=direction(s,v.pos)
                if d<=650 then
                    local score=d-250*dot-(v.lever and d<320 and 215 or 0)
                    for k=1,6 do
                        if not shortlist[k] or shortlist[k].score>score then
                            table.insert(shortlist,k,{v=v,score=score})
                            shortlist[7]=nil
                            break
                        end
                    end
                end
            end
        end
    end
    for _,row in ipairs(shortlist) do
        local v=row.v
        local a=live(v.a)
        -- A native hover may still be on the disabled normal handle
        -- when the separate breach receiver becomes available.
        local full=a and (not prior or prior.native or not best or not same(prior.a,a)
            or v.i and not same(v.i,prior.i)) and name(a)
        if full and (full:match("([^%. ]+)$") or "?")==v.id then
            mark("inspect","inspect %s",v.id)
            local t=inspect(s,a,live(v.i),full,v.id)
            if t and validate(s,t,false) and (not best or t.score>best.score) then best=t end
        end
    end
    if s.report<=s.now then
        local at=s.reportedAt
        s.report=s.now+2
        if not at or direction(s,at)>90 or s.now>s.lastReport+15 then
            s.reportedAt,s.lastReport=s.eye,s.now
            local counts={}
            for _,q in ipairs(s.sources) do
                counts[#counts+1]=q.kind.."="..#q.items
                diagnostics(s,q)
            end
            log("scan %s eye=(%.0f,%.0f,%.0f) range=%s",table.concat(counts," "),s.eye.X,s.eye.Y,s.eye.Z,
                tostring(s.pc.bInteractionCandidateInActivationRange))
        end
    end
    if not best or best.approach then return nativeTarget(s,shortlist) or best end
    return best
end
-- A breach receiver is not a normal handle. OnFPPInteraction alone
-- left the TV station doors closed. Prefer the same pawn press/release
-- as a native prompt, even when VR offered the label first.
local function breachRoute(s,t)
    if s.pc.bInteractionCandidateInActivationRange~=true then return end
    local bound=ref(s.pc,"InteractionWith")
    local aim=ref(s.controller,"AimingTarget")
    if M.handsOnly(bound) or M.handsOnly(aim) then return end
    if bound and not same(bound,t.a) and not same(bound,t.i)
        and not same(live(invoke(bound,"GetOwner")),t.a) then return end
    local rows={{v=t}}
    for _,q in ipairs(s.sources) do
        if q.kind=="room" then
            for _,v in ipairs(q.items) do
                if v.ok and v.id==t.id and live(v.a) and same(v.a,t.a) and live(v.i) and not same(v.i,t.i) then
                    rows[#rows+1]={v=v}
                end
            end
        end
    end
    local selected=nativeTarget(s,rows,nil,t)
    if selected and selected.kind=="door" and selected.path==t.path and same(selected.a,t.a) then
        selected.breach=true
        return selected
    end
end
local function dispatch(s,t,ctx)
    if t.breach and not t.native then return end
    local src=t.tool and "data_spike" or t.native and "press" or t.story and "marker_begin" or t.stock and "loot_actor" or "component"
    local w={item=t,source=src,amount=field(t.a,"Amount"),next=s.now+.08,deadline=s.now+2.2,before=weapon(s)}
    s.watch=w
    s.target,s.start,s.offer=nil,nil,nil
    s.cool=s.now+.35
    log("press %s %s source=%s cm=%.0f hold=%.2f",t.kind,t.id,src,t.d,t.wait)
    -- OnInteractionPressed can synchronously unequip the weapon. Record
    -- the hand before entering UE, even if the camera changes next tick.
    local intent=t.kind=="door" or t.kind=="lever" or t.native and t.path:find("^B_BreachableWall")
    local receipt
    if ctx and ctx.beforeSceneAction and (t.native or t.story or t.kind=="door" or t.kind=="use") then
        receipt=ctx.beforeSceneAction()
    end
    local ok
    if t.native then
        s.pressed=t
        s.since=s.now
        ok=s.pc:OnInteractionPressed()
    elseif t.story then ok=t.i:ForceBeginInteraction(s.pawn)
    elseif t.stock and t.a.OnInteractFPP then ok=t.a:OnInteractFPP(s.pawn)
    else ok=t.i:OnFPPInteraction(s.pawn) end
    if ok==false then
        log("result rejected %s",t.id)
        s.watch=nil
        release(s)
    elseif ctx and ctx.s and intent then
        -- Sequencer can take over on the next tick using a generic camera.
        -- Only pass a short-lived cue. No actor is accessed after dispatch.
        ctx.s.sceneIntent=t.kind
        ctx.s.actionGrip=receipt
    end
end
local function closeTo(h,v,r)
    return h and (h.x-v.X)^2+(h.y-v.Y)^2+(h.z-v.Z)^2<=r*r
end
local function touch(s,ctx,manual)
    local p,t=ctx.p,s.target
    if s.latched then
        if closeTo(ctx.eyes[4],s.latched,20) or closeTo(ctx.eyes[5],s.latched,20) then return end
        s.latched=nil
    end
    if manual or not t or not t.pad or t.approach or not p.armInput or p.preview or p.y or
       p.b or p.rightLost or ctx.noTouch then s.touch=nil;return end
    local c=s.touch
    local radius=c and 16 or 12
    local which=not p.leftLost and not ctx.leftBusy and (p.leftGrip or 0)<.34 and
        (p.leftTrigger or 0)<.45 and closeTo(ctx.eyes[4],t.pad,radius) and 4 or
        not ctx.rightBusy and (p.rightGrip or 0)<.34 and (p.rightTrigger or 0)<.45
        and closeTo(ctx.eyes[5],t.pad,radius) and 5
    if not which then s.touch=nil;return end
    if not c or c.which~=which or c.id~=t.id or s.now-c.last>.12 then
        c={which=which,id=t.id,start=s.now}
        s.touch=c
    end
    c.last=s.now
    return c
end
local function update(s,ctx,shots)
    local p=ctx.p
    s.now=p.ns*1e-9
    if s.toolSeen and s.now-s.toolSeen>.11 then s.toolHold,s.toolLock,s.toolSeen=nil,nil,nil end
    local down=p.armInput and not p.preview and p.a==true
    local contact=touch(s,ctx,down)
    local edge=down and not s.down
    local lifted=not down and s.down
    s.down=down
    watch(s,false)
    if p.armInput and not p.preview then
        refreshDrops(s,shots or 0,edge and not s.target and not s.pressed and not s.watch)
    end
    collect(s)
    if s.pressed then
        if not down or s.now-s.since>5
            or s.pc:AreInteractionsBlocked()~=false or s.pc.bIsInteracting==true then
            release(s)
        elseif s.now>=s.next and not nativeTarget(s,nil,s.pressed) then
            release(s)
            return
        else
            if s.now>=s.next then s.next=s.now+.05 end
            if s.pressed.breach then return end
            return {label=titles[s.pressed.kind],hold=true,objective=s.pressed.kind=="door" or s.pressed.kind=="lever"}
        end
    end
    if not down then s.start=nil end
    if down and not edge and not s.start then return end
    if not edge and not lifted and s.now<s.next then return s.offer end
    s.tick=s.tick+1
    s.next=s.now+((down or contact) and .04 or .10)
    s.offer=nil
    if s.now<s.cool or not permitted(s) then s.target,s.start=nil,nil;return end
    look(s,ctx.eyes[1])
    local t=s.target
    if (down or contact) and t then
        -- A pressed over an existing label belongs only to that object.
        -- Never transfer a continuing hold to a new object.
        local validTarget
        if t.native then
            validTarget=nativeTarget(s,nil,t)
        else
            validTarget=validate(s,t,true)
        end
        if not validTarget then
            log("cancel %s",t.id)
            s.target,s.start=nil,nil
            return
        end
    else
        t=scan(s)
    end
    if t and (not s.target or s.target.id~=t.id or s.target.kind~=t.kind) then
        log("offer %s %s cm=%.0f dot=%.2f hold=%.2f native=%s",t.kind,t.id,t.d,t.dot,t.wait,tostring(t.native==true))
    end
    s.target=t
    if not t then
        if edge then log("press none") end
        return
    end
    if t.breach then
        -- The proximity offer is wider than UE's breach volume. Direct
        -- component calls outside that volume are silent no-ops in L01.
        -- Keep a held A on this exact validated door only, never on tap-up.
        local ready=not t.approach and breachRoute(s,t)
        if down then
            s.start=s.start or s.now
            if ready then dispatch(s,ready,ctx);return end
        end
        local guide=not ready and (t.d<85 and "ШАГ НАЗАД" or t.d<160 and "ВСТАНЬ ПЕРЕД ДВЕРЬЮ")
        s.offer={label="ВЫБИТЬ ДВЕРЬ",objective=true,approach=not ready,guide=guide}
        return s.offer
    end
    if down and not t.approach then
        s.start=s.start or s.now
        if t.native or s.now-s.start>=t.wait then dispatch(s,t,ctx);return end
    end
    -- Revalidate the very same component (including LOS) before dispatch.
    -- The dwell is part of the hold time. Disarm until both hands leave.
    if contact and t.id==contact.id and not t.approach and t.pad and
        closeTo(ctx.eyes[contact.which],t.pad,16) and s.now-contact.start>=math.max(.18,t.wait) then
        s.latched,s.touch=t.pad,nil
        log("palm %s side=%d",t.id,contact.which)
        dispatch(s,t,ctx)
        return
    end
    s.offer={label=t.breach and "ВЫБИТЬ ДВЕРЬ" or titles[t.kind],touch=contact~=nil,hold=t.wait>0,
        approach=t.approach==true,objective=t.objective or t.kind=="door" or t.kind=="lever" or t.kind=="call"}
    return s.offer
end
local function probePort(s,v,tip)
    local a,i=live(v.a),live(v.i)
    if not a or not i or not same(ref(a,"Interactive"),i) or not same(invoke(i,"GetOwner"),a)
        or id(a)~=v.id or path(a)~=sockets[short(a)] or not i.OnFPPInteraction
        or not inWorld(s,a) then return end
    local t={tool=true,panel=true,kind="switch",name=short(a),a=a,i=i,path=name(a),id=v.id}
    if not validate(s,t,false) or t.approach or not closeTo(tip,t.pad,13) then return end
    if i.IsLookingAt and invoke(i,"IsLookingAt",s.pawn)~=true then return end
    return t
end
local function spikeContact(s,ctx)
    local p,tip=ctx.p,ctx.spikeTip
    if not ctx.spikeActive or not tip or not p.armInput or p.preview or p.rightLost or
        p.a or p.b or p.y or p.questWheel or ctx.noTouch or s.down or s.start or s.pressed or
        s.watch or s.now<s.cool then s.toolHold=nil;return end
    if s.toolLock then
        if closeTo(tip,s.toolLock,22) then return end
        s.toolLock=nil
    end
    if s.toolHold and not closeTo(tip,s.toolHold.pad,13) then s.toolHold=nil end
    if s.toolLast and s.now-s.toolLast<.055 then
        if s.toolHold then ctx.action=s.toolHold.label end
        return
    end
    s.toolLast=s.now
    look(s,ctx.eyes[1])
    local best,d
    -- Actor pivots may be near the floor. Select by interaction socket.
    for _,v in ipairs(s.ports) do
        if closeTo(tip,v.pos,240) and live(v.i) then
            local at=pos(invoke(v.i,"GetInteractionLocation"))
            if at and closeTo(tip,at,13) then
                local gap=dist(tip.x-at.X,tip.y-at.Y,tip.z-at.Z)
                if not d or gap<d then best,d=v,gap end
            end
        end
    end
    local t=best and permitted(s) and probePort(s,best,tip)
    if not t then s.toolHold=nil;return end
    local h=s.toolHold
    if not h or h.id~=t.id or not same(h.i,t.i) then
        if d>9 then s.toolHold=nil;return end
        h={start=s.now,id=t.id,i=t.i,pad=t.pad,label={spike=true,label="УДЕРЖИВАЙ"}}
        s.toolHold=h
    end
    ctx.action=h.label
    if s.now-h.start<math.max(.12,t.wait) then return end
    s.toolLock,s.toolHold=t.pad,nil
    ctx.action=nil
    dispatch(s,t)
end
function M.spike(ctx)
    local s=state
    if not s or not s.ports or not s.now or s.token~=ctx.p.token or
        not same(ctx.s.pawn,s.pawn) or not same(ctx.s.world,s.world) then return end
    s.toolSeen=s.now
    local ok,err=pcall(spikeContact,s,ctx)
    if not ok then
        s.toolHold=nil
        mark("port failure","data spike skipped %s",tostring(err))
    end
end
function M.step(ctx,shots)
    local p=ctx.p
    local pawn=ctx.s.pawn
    if not (p.armInput or p.preview) or not ctx.eyes[1] then M.reset();return end
    local s=state
    local now=p.ns*1e-9
    if not s or s.token~=p.token then
        M.reset()
        mark("awake","defer startup 1.15s")
        state={token=p.token,ready=now+1.15}
        return
    end
    if now<s.ready then return end
    if not s.pc then
        mark("init","init")
        local pc=ref(pawn,"PawnInteractionComponent")
        local world=live(ctx.s.world)
        if not pc or not world then return end
        s.pc,s.pawn,s.world=pc,pawn,world
        s.next,s.tick,s.report,s.cool,s.lookup,s.sources=0,0,now+1.1,0,0,{}
        s.controller=live(ctx.s.pc)
        s.down=p.a==true
        for _,q in ipairs({{"story","B_InteractionHelper_C",8,0},{"loot","B_LootItem_C",5,.35},
                           {"room","InteractiveComponent",18,.75}}) do
            s.sources[#s.sources+1]={kind=q[1],class=q[2],rate=q[3],items={},next=now+q[4]}
            if q[1]=="loot" then s.loot=s.sources[#s.sources] end
        end
        mark("armed","input ready")
    end
    if not same(s.pawn,pawn) or not live(s.pc) then M.reset();return end
    local ok,result=pcall(update,s,ctx,shots)
    if ok then return result end
    if s.lastError~=tostring(result) then log("error %s",tostring(result));s.lastError=tostring(result) end
    pcall(release,s)
    s.target,s.start,s.offer,s.watch=nil,nil,nil,nil
    s.cool=s.now+.75
end
return M
