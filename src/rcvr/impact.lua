-- Single-contact requests to the game's own breakable map props.
-- Only cooked breakables on the two manifests, addressed by exact class.
-- The game decides whether each impact is accepted.
local Impact={}
Impact.__index=Impact
local allowed={}
local function add(path,first,last)
    if first then
        for n=first,last do add(path..string.format("%02d",n)) end
        return
    end
    local id=path:match("([^/]+)$")
    allowed["BlueprintGeneratedClass /Game/Blueprints/MapObjects/"..path.."."..id.."_C"]=id
end
add("BP_BreakableGuardRailing")
add("BP_PhysicalDestructibleGlass_Base")
add("Physical/Arch/BP_Destructible_GlassWallBASE_01")
add("BP_PhysicalDestructiblePaper_Base")
add("B_BreachableWall")
add("B_BreachableWallCourthouse_",1,1)
add("Destructibles/BP_DestructibleMotorbike_Chopper")
add("Destructibles/BP_Destructible_Paper_",1,1)
add("Destructibles/BP_SkeletalDestr_Base")
add("Destructibles/BP_SodaAutomat")
add("Interactives/Throwable/BP_ThrowableBreakableSkeletalMesh")
add("Lights/BP_DestrLight_Arrow")
add("Lights/BP_DestrLight_Arrow_",1,1)
add("Lights/BP_DestrLight_BankWall_",1,1)
add("Lights/BP_DestrLight_Bank_Light_",1,3)
add("Lights/BP_DestrLight_Bank_Light_01_",1,1)
add("Lights/BP_DestrLight_Bank_Light_02a")
add("Lights/BP_DestrLight_Bank_Light_04_Cain")
add("Lights/BP_DestrLight_Bank_Light_DLC_Garden")
add("Lights/BP_DestrLight_Bank_Light_DLC_Garden__",1,3)
add("Lights/BP_DestrLight_Base")
add("Lights/BP_DestrLight_CainOfficeLight")
add("Lights/BP_DestrLight_CeilingChandelier_",1,1)
add("Lights/BP_DestrLight_CeilingLamp_",1,21)
add("Lights/BP_DestrLight_CeilingLamp_07_fast")
add("Lights/BP_DestrLight_CeilingLamp_ActiveShadow")
add("Lights/BP_DestrLight_CeilingLamp_BridgeTech")
add("Lights/BP_DestrLight_CeilingLamp_DLC")
add("Lights/BP_DestrLight_CeilingLamp_DLC_",1,1)
add("Lights/BP_DestrLight_CeilingLamp_Hotel3")
add("Lights/BP_DestrLight_CeilingLamp_TVStationLobby_",1,1)
add("Lights/BP_DestrLight_CeilingLamp_WashGo")
add("Lights/BP_DestrLight_DLC_",1,2)
add("Lights/BP_DestrLight_DLC_Alarm__",1,1)
add("Lights/BP_DestrLight_DLC_WallLamp_",1,1)
add("Lights/BP_DestrLight_GarageLamp_",1,1)
add("Lights/BP_DestrLight_Hotel")
add("Lights/BP_DestrLight_Light_",4,9)
add("Lights/BP_DestrLight_Makeup_Light_",1,2)
add("Lights/BP_DestrLight_Makeup_Light_DLC")
add("Lights/BP_DestrLight_Mall_",1,1)
add("Lights/BP_DestrLight_Mall_DLC")
add("Lights/BP_DestrLight_NeonLamp_",1,6)
add("Lights/BP_DestrLight_NeonLamp_01_DLC")
add("Lights/BP_DestrLight_NeonNuke_",1,1)
add("Lights/BP_DestrLight_Nuke_E")
add("Lights/BP_DestrLight_Nuke_K")
add("Lights/BP_DestrLight_Nuke_N")
add("Lights/BP_DestrLight_Nuke_U")
add("Lights/BP_DestrLight_PoliceStationFast")
add("Lights/BP_DestrLight_PoliceStationFast2")
add("Lights/BP_DestrLight_PoliceStationFast3")
add("Lights/BP_DestrLight_Reflector_",1,2)
add("Lights/BP_DestrLight_SpotLamp_",1,1)
add("Lights/BP_DestrLight_Spotlight_",1,2)
add("Lights/BP_DestrLight_StandingLamp_",1,16)
add("Lights/BP_DestrLight_StandingLamp_Hotel")
add("Lights/BP_DestrLight_StandingLamp_Hotel2")
add("Lights/BP_DestrLight_StandingLamp_Hotel3")
add("Lights/BP_DestrLight_StreetLamp_",1,4)
add("Lights/BP_DestrLight_TVSTation_Light_",4,4)
add("Lights/BP_DestrLight_TVStationChief_",1,1)
add("Lights/BP_DestrLight_TableLamp_",1,7)
add("Lights/BP_DestrLight_WallLamp_",1,10)
add("Lights/BP_DestrLight_WallLamp_14_",2,2)
add("Lights/BP_DestrLight_WallLamp_16_Blueprint")
add("Lights/BP_DestrLight_WallLamp_16_Blueprint",17,17)
add("Lights/BP_DestrLight_WallLamp_BridgeTech")
add("Lights/BP_DestrLight_WallLamp_DLC")
add("Lights/BP_DestrLight_WallLamp_DLC_",2,2)
add("Lights/BP_DestrLight_WallLamp_Hotel4")
add("Lights/BP_DestrLight_WallLamp_MainHUB_",1,1)
add("Lights/BP_DestrLight_WallLamp_OCPHQLobby_",1,1)
add("Lights/BP_DestrLight_WallLamp_Prison_",9,9)
add("Lights/BP_DestrLight_WallLamp_TVStationLobby_01")
add("Lights/BP_DestrLight_WallLamp_TVStationLobby_02")
add("Lights/BP_DestrLight_WallLamp_TVStationLobby_03")
add("Lights/BP_DestrLight_WallLamp_TVStationLobby_04")
add("Lights/BP_DestrLight_WallLamp_TVStationLobby_04_Fast")
add("Lights/BP_DestrLight_WallLamp_TVStationLobby_05")
add("Lights/BP_DestrLight_WallLamp_TVStationLobby_06")
add("Lights/BP_DestrLight_WallLamp_TVStationLobby_07")
add("Lights/BP_DestrLight_WallLamp_TVStationLobby_08")
add("Lights/BP_DestrLight_WallLamp_TVStationLobby_10")
add("Lights/BP_DestrLight_channel9_9")
add("Lights/BP_DestrLight_channel9_A")
add("Lights/BP_DestrLight_channel9_C")
add("Lights/BP_DestrLight_channel9_E")
add("Lights/BP_DestrLight_channel9_H")
add("Lights/BP_DestrLight_channel9_L")
add("Lights/BP_DestrLight_channel9_N")
add("Lights/BP_DestrLight_channel9_N2")
add("Physical/BP_DSTR_AgendaPile_",1,16)
add("Physical/BP_DSTR_Baloon_",1,1)
add("Physical/BP_DSTR_BindersGroup_",1,8)
add("Physical/BP_DSTR_Blinds_",1,1)
add("Physical/BP_DSTR_Bottle_",1,6)
add("Physical/BP_DSTR_Brick_",1,2)
add("Physical/BP_DSTR_Bucket_",1,10)
add("Physical/BP_DSTR_CableLights_",1,1)
add("Physical/BP_DSTR_CainRubble_",1,1)
add("Physical/BP_DSTR_Can_",1,3)
add("Physical/BP_DSTR_CardboardBox_",1,19)
add("Physical/BP_DSTR_Catalogs_",1,10)
add("Physical/BP_DSTR_Chain_",1,3)
add("Physical/BP_DSTR_ChairKong_",1,1)
add("Physical/BP_DSTR_Chair_",1,5)
add("Physical/BP_DSTR_ChemicalBottle_",1,9)
add("Physical/BP_DSTR_Clipboard_",1,1)
add("Physical/BP_DSTR_ConcreteBag_",1,7)
add("Physical/BP_DSTR_Construction_",1,1)
add("Physical/BP_DSTR_Crate_",1,1)
add("Physical/BP_DSTR_Crate_2")
add("Physical/BP_DSTR_Cup_",7,8)
add("Physical/BP_DSTR_Drugs_",1,1)
add("Physical/BP_DSTR_Electronic_",1,4)
add("Physical/BP_DSTR_FileCardboardBox_",1,2)
add("Physical/BP_DSTR_FilePile_",1,3)
add("Physical/BP_DSTR_FireExtinguisher_",2,2)
add("Physical/BP_DSTR_FireExtinguisher_02_backplate")
add("Physical/BP_DSTR_FireExtinguisher_02_hanging")
add("Physical/BP_DSTR_FlagBanner_",1,4)
add("Physical/BP_DSTR_Game_1")
add("Physical/BP_DSTR_GlassCup_",1,1)
add("Physical/BP_DSTR_GlassDisplay_",1,1)
add("Physical/BP_DSTR_Guitar_",1,1)
add("Physical/BP_DSTR_HangingSign_",1,1)
add("Physical/BP_DSTR_Headphones_",1,1)
add("Physical/BP_DSTR_InformationColumn_",1,1)
add("Physical/BP_DSTR_Keyboard_",1,1)
add("Physical/BP_DSTR_LeafletStand_",1,3)
add("Physical/BP_DSTR_MagazineHolder_",1,6)
add("Physical/BP_DSTR_MagazinesStand_",1,1)
add("Physical/BP_DSTR_Magazines_",1,1)
add("Physical/BP_DSTR_Menu_",1,2)
add("Physical/BP_DSTR_MetalSheet_",1,1)
add("Physical/BP_DSTR_Missile_",1,5)
add("Physical/BP_DSTR_Neon_",1,1)
add("Physical/BP_DSTR_NukeBox_",1,3)
add("Physical/BP_DSTR_OCPLogo_",1,1)
add("Physical/BP_DSTR_PhotoFrame_",1,2)
add("Physical/BP_DSTR_PizzaBox_",1,4)
add("Physical/BP_DSTR_PlantBoxPot_",1,1)
add("Physical/BP_DSTR_Plant_01")
add("Physical/BP_DSTR_Plant_02")
add("Physical/BP_DSTR_Plant_04")
add("Physical/BP_DSTR_Plant_05")
add("Physical/BP_DSTR_Plant_06")
add("Physical/BP_DSTR_Plant_07")
add("Physical/BP_DSTR_Plant_08")
add("Physical/BP_DSTR_Plant_09")
add("Physical/BP_DSTR_Plant_10")
add("Physical/BP_DSTR_Pole_",1,1)
add("Physical/BP_DSTR_Poster_",1,10)
add("Physical/BP_DSTR_SandBag_",1,6)
add("Physical/BP_DSTR_SpeakerBig_",1,1)
add("Physical/BP_DSTR_SpeakerSmall_",1,1)
add("Physical/BP_DSTR_SprayCan_",1,2)
add("Physical/BP_DSTR_Stereo_",1,2)
add("Physical/BP_DSTR_Studio_Mic_",1,1)
add("Physical/BP_DSTR_Table_",1,4)
add("Physical/BP_DSTR_Table_05_DLC")
add("Physical/BP_DSTR_Tableware_",1,10)
add("Physical/BP_DSTR_Toolbox_",1,1)
add("Physical/BP_DSTR_TrafficCone_",1,3)
add("Physical/BP_DSTR_TrashBag_",1,1)
add("Physical/BP_DSTR_TrashBin_",1,1)
add("Physical/BP_DSTR_VAT_Desk_",1,1)
add("Physical/BP_DSTR_VAT_Wall_",1,2)
add("Physical/BP_DSTR_VHSTape")
add("Physical/BP_DSTR_VHSTape_Group1")
add("Physical/BP_DSTR_VHSTape_Group2")
add("Physical/BP_DSTR_Vial_",1,3)
add("Physical/BP_DSTR_WaterCooler_",1,2)
add("Physical/BP_DSTR_WateringCan_",1,1)
add("Physical/BP_DSTR_Welder_",1,1)
add("Physical/BP_DSTR_WoodenBox_",1,6)
-- The Arch and DLC directories are separate in the cooked manifests. A
-- concrete panel can be an ordinary component of one of these blueprints.
local function group(folder,spec)
    for token in spec:gmatch("%S+") do
        local stem,a,b=token:match("^(.*):(%d+)%-(%d+)$")
        local prefix="Physical/"..folder.."/BP_DSTR_"
        if a then add(prefix..stem.."_",tonumber(a),tonumber(b))
        else add(prefix..token) end
    end
end
group("Arch",[[
Barrier_01 Bench_01 Chandelier_01 ConcreteWallCorner_01 ConcreteWall:1-3 ConstructionPipe_01
Counter:1-2 Courthouse_Marblewall:1-2 Courthouse_Woodwall:1-2 DryWall:1-3 ExpoWall_01 Fountain_01
GlassPaneFractured_01 GlassRing:1-3 GlassWallLobby:1-2 GlassWall:1-9 LEDDisplay:1-8 OfficeWall:1-2
Pillar:1-18 PlyWoodBoards:1-5 PlyWoodWall:1-6 Railing:1-12 Sculpture_01 Sofa:1-3 TVWall_01
TilesWall_01 Tiles:1-2 VHSStand:1-2 WoodStruct:1-2 WoodenWall_01_HQ WoodenWall_01_LQ WoodenWall_01_MQ
]])
for i=1,6 do add("Physical/Arch/BP_DSTR_PlyWoodWall_0"..i.."_Struct") end
group("DLC",[[
Autocover_01 BigCan:1-3 Bottle_01 Bucket_04 BuildingSculpture_01 CardboardBoxes:15-21
Cardboard:1-7 Cereal:1-7 ChipsPack:1-7 ConcreteBarrier_01 Crate_01 DeltaCity:1-19 DonutPoster_03
DrumChemicals_01 Exhibit_Droid:1-8 Exhibit_EDPiece_01 Exhibit_ED:1-5 Exhibit_JetPack_01 Exhibit_SuicideDrone_01
GlassWall_01 Hallway_Barrier_01 Hallway_Barrier_01_Full Hallway_Column:1-2 HorizontalPillar_01
Jam:1-4 LEDScreen:1-3 LabBox LabBox_04_DLC LabBox_05_DLC LabBox_06_DLC LabBox_Child
Lab_Glass_01_DLC Lab_Glass_02_DLC Megablock_Pillar_01 Megablock_Tile_01 MetalPot:1-2 Monitoring_01
MuseumBanner:1-2 MuseumBench_01 MuseumCutout:1-3 MuseumPillar:1-3 MuseumRailing_01 Museum_Cabinet_01
OfficeTable_01 OldmanStatue_01 Pillar:1-6 Railing:1-8 Server:1-4 Sunbed:1-3 Tableware:8-11
Tank:3-4 VerticalPillar_01 WallLab_01 WallModule_03 WesternCutout:1-4 WoodenBox:4-6 WoodenRailing:1-2
column_03 wall_400_01 wall_400_Full
]])
-- A small set of loose props can have their own HealthComponent. This
-- exception only applies to exact map classes with an already active body.
local portable={}
for item in ([[
BigCan Bottle Brick Bucket Can CardboardBox CardboardBoxes Cardboard Cereal Chair ChairKong ChipsPack
Clipboard ConcreteBag Crate Cup Electronic FileCardboardBox GlassCup Guitar Headphones Jam Keyboard
MetalPot PhotoFrame PizzaBox Plant PlantBoxPot SandBag SpeakerSmall SprayCan Stereo Tableware Toolbox
TrafficCone TrashBag TrashBin VHSTape WateringCan WoodenBox
]]):gmatch("%S+") do portable[item]=true end
function Impact:portable(cls)
    local name=allowed[cls]
    return name and portable[name:match("^BP_DSTR_(%w+)")] or false
end
local function defaults(class)
    return uevr.api:find_uobject("Class /Script/Engine."..class):get_class_default_object()
end
-- UE versions differ in the optional outputs after HitComponent.
local function layout(lib)
    local f=assert(lib:get_class():find_function("BreakHitResult"))
    local field=f:get_child_properties()
    local names,types={},{}
    local n=0
    while field and n<24 do
        local key=field:get_fname():to_string()
        names[key]=n
        types[key]=field:get_class():get_name()
        field=field:get_next()
        n=n+1
    end
    assert(not field and n>=12 and names.Hit==0 and types.Hit=="StructProperty")
    for _,k in ipairs({"HitActor","HitComponent","bBlockingHit","bInitialOverlap"}) do
        assert(names[k]>0 and types[k]==(k:sub(1,1)=="b" and "BoolProperty" or "ObjectProperty"))
    end
    names.count=n-1
    return names
end
function Impact.preflight()
    local lib=defaults("GameplayStatics")
    local ok,s=pcall(layout,lib)
    return {scene=defaults("KismetSystemLibrary").SphereTraceSingle~=nil,
        hit_outputs=ok and s.count or 0,point_event=lib.ApplyPointDamage~=nil,
        game_type=uevr.api:find_uobject("Class /Script/Engine.DamageType")~=nil}
end
function Impact.new(probe,pawn,point)
    return setmetatable({probe=probe,pawn=pawn,point=point,seen={},pending={}},Impact)
end
function Impact:beginFrame()
    self.frame=(self.frame or 0)+1
end
local function identify(self,hit,res,allowInside)
    if self.frame and hit.decoded==self.frame and hit.collider then
        local c=hit.collider
        if not (self.probe.live(c) and self.probe.live(hit.object)) then res.state="stale";return end
        if hit.inside and not allowInside then res.state="overlap";return end
        res.class=hit.class
        return hit.object,c,hit.class
    end
    local lib=self.lib or defaults("GameplayStatics")
    self.lib=lib
    local schema=self.schema or layout(lib)
    self.schema=schema
    local outputs=self.outputs
    if not outputs then
        outputs={}
        for i=1,schema.count do outputs[i]={} end
        self.outputs=outputs
    else
        for i=1,schema.count do outputs[i].result=nil end
    end
    lib:BreakHitResult(hit.native,table.unpack(outputs))
    local block,overlap=outputs[schema.bBlockingHit].result,outputs[schema.bInitialOverlap].result
    -- Some bridges expose both bit fields exclusively on FHitResult.
    -- A partial pair is ambiguous. Never mix the two sources.
    if block==nil and overlap==nil then
        block,overlap=hit.native.bBlockingHit,hit.native.bStartPenetrating
    end
    if type(block)~="boolean" or type(overlap)~="boolean" then
        res.state="missing hit flags";return
    end
    if not block or overlap and not allowInside then
        res.state="overlap";return
    end
    local p=self.probe
    local a=p.live(outputs[schema.HitActor].result)
    local c=p.live(outputs[schema.HitComponent].result)
    if not (a and c) or a==self.pawn or c:GetOwner()~=a then res.state="stale";return end
    local class=p.name(a:get_class())
    res.class=class
    if self.frame then
        hit.decoded,hit.object,hit.collider,hit.class,hit.inside=self.frame,a,c,class,overlap
    end
    return a,c,class
end
-- Only keys already resolved through an exact cooked class/mesh.
-- No scripted Event or NAV walls, car windows, doors, cups or glass rings.
local panes={
    BP_PhysicalDestructibleGlass_Base=true,BP_Destructible_GlassWallBASE_01=true,
    BP_DSTR_GlassPaneFractured_01=true,BP_DSTR_GlassDisplay_01=true,
    BP_DSTR_GlassWallLobby_01=true,BP_DSTR_GlassWallLobby_02=true,
    BP_DSTR_Lab_Glass_01_DLC=true,BP_DSTR_Lab_Glass_02_DLC=true,
    SK_GlassBarriers_02_Destr=true,SK_GlassPaneFractured_01=true,SM_GlassPaneFractured_01_Base=true
}
for i=1,9 do panes["BP_DSTR_GlassWall_0"..i]=true end
function Impact:actor(hit,allowInside)
    if not (hit and hit.native) then return end
    local ok,a,c,cls=pcall(identify,self,hit,{},allowInside)
    if not ok then return end
    -- Reuse the visor's existing target sample. If a native shot already
    -- changed the panel's health, do not add a second damage request.
    if hit.d and a and panes[allowed[cls]] and hit.paneHP==nil then
        local p=self.probe
        local hc=p.live(p.field(a,"HealthComponent"))
        local hp=hc and p.field(hc,"Health")
        hit.paneHP=type(hp)=="number" and hp or false
    end
    return a,c,cls
end
function Impact:inspect(hit)
    local res={state="identified",channel=hit.channel}
    identify(self,hit,res)
    return res
end
-- Plain scenery can share an asset with scripted sequences. Only
-- the stock mesh actor gets this fallback; scripted owners need a class
-- match in the manifest list above.
local meshes={}
local function includeMeshes(folder,names)
    for id in names:gmatch("%S+") do meshes["SkeletalMesh /Game/"..folder.."/"..id.."."..id]=id end
end
includeMeshes("Meshes/Destructibles",[[
SK_ConcreteCorner_01 SK_ConcreteWall_01 SK_Concrete_Barrier_01 SK_Courthouse_Marblewall_01
SK_Courthouse_Marblewall_02 SK_Courthouse_WoodFillarFull_01 SK_Courthouse_WoodFillarHalf_01
SK_Courthouse_Woodrailing_01 SK_Courthouse_Woodwall_01 SK_Courthouse_Woodwall_02
SK_DestructibleBigPillar01 SK_DestructibleConcrWall01 SK_DestructibleConstrWall01
SK_DestructibleOfficeWall01 SK_DestructibleOfficeWall02 SK_DestructiblePhilar01
SK_DestructiblePhilar3x3 SK_DestructiblePillar3x3 SK_DestructibleTiles01 SK_DestructibleTiles02
SK_ConstructionSiteFillar_DSTR_01 SK_ConstructionSiteFillar_DSTR_02 SK_ConstructionSitePipe_DSTR_01
SK_CounterDestr_01 SK_CounterDestr_02 SK_Courthouse_Table_DSTR_01 SK_DSTR_Courthouse_Pillar3
SK_Courthouse_Railing_01_Destr SK_Courthouse_Railing_01a_Destr SK_destructiblePhillar01_long
SK_DestructibleRailing01 SK_DestructibleRailing02 SK_DestructibleRailing03 SK_DestructibleRailing04
SK_DestructibleStairRailing01 SK_DestructibleStairRailing02 SK_GlassBarriers_02_Destr
SK_PillarHmall_DSTR_01 SK_PillarHmall_DSTR_02 SK_PillarHmall_DSTR_03 SK_TVWall_01 SK_TVWall_02
SK_WoodenCrate_01 SK_WoodenWallDestrHQ_01 SK_WoodenWallDestrLQ_01 SK_WoodenWallDestrMQ_01
]])
includeMeshes("Blueprints/MapObjects/Physical/DLC/Meshes",[[
SK_DSTR_ConcreteBarrier_01 SK_DSTR_ConcreteBarrier_02_2m_01 SK_DSTR_Concrete_Barrier_01_01
SK_DSTR_LabWall_01 SK_DSTR_Wall_Module_01_03 SK_DSTR_wall_400_01 SK_DSTR_wall_400_01_full
]])
includeMeshes("Meshes/Assets/Destructible","SK_WoodBoxDestrPlanks")
includeMeshes("Marketplace/Destructibles","SK_DestructibleTiles2x2")
includeMeshes("Effects/GlassPane","SK_GlassPaneFractured_01")
local static={}
local function includeStatic(folder,names)
    for id in names:gmatch("%S+") do static["StaticMesh /Game/"..folder.."/"..id.."."..id]=id end
end
includeStatic("Meshes/AssetsModular",[[
SM_destructibleWall_01 SM_destructibleWall_01a SM_destructibleWall_01_3m SM_destructibleWall_01_3m_a
SM_destructibleWall_01_plaster SM_destructibleWall_02 SM_destructibleWall_02a
]])
includeStatic("Meshes/Destructibles",[[
SM_DestructibleOfficeWall01 SM_DestructibleOfficeWall01_full SM_DestructibleTiles02
SM_DestrWall8x4 SM_DestrWall8x4_Construction SM_DestrWall8x4_DM
]])
includeStatic("Enviro/AbandonedTenement/Meshes","SM_DestructableWoodWall_2M")
includeStatic("Effects/GlassPane","SM_GlassPaneFractured_01_Base")
local function skeleton(p,c)
    local asset=p.live(p.field(c,"SkeletalMesh")) or p.live(p.field(c,"SkinnedAsset"))
    if not asset and c.GetSkeletalMeshAsset then asset=p.live(c:GetSkeletalMeshAsset()) end
    return asset and p.name(asset)
end
local function breakableMesh(p,c,cls,res)
    if cls=="Class /Script/Engine.StaticMeshActor" then
        local asset=p.live(p.field(c,"StaticMesh"))
        local name=asset and p.name(asset)
        if res then res.asset=name end
        return static[name]
    end
    if cls~="Class /Script/Engine.SkeletalMeshActor" then return end
    local name=skeleton(p,c)
    if res then res.asset=name end
    return meshes[name]
end
function Impact:breakable(hit)
    local a,c,cls=self:actor(hit,true)
    return a and c and (allowed[cls] or breakableMesh(self.probe,c,cls))
end
-- Visor already has a simple sweep ending at the nearest complex surface.
-- Let it use a nearer glass collider when there is no triangle hit on it.
function Impact:isPane(hit)
    if not hit or hit.overlap or (hit.depth or 0)>0 then return false end
    local a,c,cls=self:actor(hit)
    if not (a and c) then return false end
    return panes[allowed[cls] or breakableMesh(self.probe,c,cls)]==true
end
local function paneState(p,a,c)
    if c:GetOwner()~=a or p.flag(a,"bBroken")==true or p.flag(a,"bDestroyed")==true then return end
    if c.GetCollisionEnabled then
        local mode=c:GetCollisionEnabled()
        if mode~=1 and mode~=3 and mode~=5 then return end
    end
    local hc=p.live(p.field(a,"HealthComponent"))
    if hc then
        local hp=p.field(hc,"Health")
        if p.flag(hc,"bCanHealthBeDecreased")==false or type(hp)=="number" and hp<=0 then return end
        if type(hp)=="number" and hp<1e8 then return true,hp end
    end
    return true
end
-- Use the game's own heavy damage class when the level already has it.
-- Never load a package on the contact tick. Fallback is the engine event.
local heavy="BlueprintGeneratedClass /Game/Blueprints/Weapons/DamageTypes/DMG_Projectiles_Big.DMG_Projectiles_Big_C"
local function damageType(self,now)
    local p=self.probe
    if self.heavy and p.live(self.heavy) and p.name(self.heavy)==heavy then return self.heavy end
    if now>=(self.nextType or 0) then
        self.nextType=now+5
        local ok,cls=pcall(function()return uevr.api:find_uobject(heavy)end)
        if ok and p.live(cls) and p.name(cls)==heavy then self.heavy=cls;return cls end
    end
end
-- The generic event deliberately has no FHitResult. For a heavy hit on
-- an authored segmented wall, ask the physics asset to release just the
-- actual struck joint. Never select a neighbour or detach a whole actor.
local function segment(self,a,c,hit,res)
    local p=self.probe
    local root=p.live(p.field(a,"RootComponent"))
    if not (root and p.live(a) and p.live(c)) or root.AttachParent~=nil or c:GetOwner()~=a or a:GetOwner()~=nil
        or p.flag(a,"bActorIsBeingDestroyed")==true or p.flag(a,"bHidden")~=false
        or p.flag(a,"bCanBeDamaged")~=true or p.live(p.field(a,"HealthComponent"))
        or not (c.BreakConstraint and c.GetBoneIndex and c.GetBoneMass and c.IsSimulatingPhysics)
        then return end
    local current=skeleton(p,c)
    if not meshes[current] or res.asset and res.asset~=current then return end
    res.asset=current
    local bone=hit.native.BoneName
    if not bone or c:GetBoneIndex(bone)<=0 or c:IsSimulatingPhysics(bone) then return end
    local mass=c:GetBoneMass(bone,true)
    if not (mass>0 and mass<=400) then return end
    local pt=hit.point or p.xyz(hit.native.ImpactPoint)
    if not (pt and pt.x^2+pt.y^2+pt.z^2<1e17) then return end
    local n=hit.normal
    local force=-math.min(45000,mass*math.min(1150,res.amount*1.1))
    local impulse=self.point(n.x*force,n.y*force,n.z*force)
    local pos=self.point(pt.x,pt.y,pt.z)
    res.bone=bone.to_string and bone:to_string() or nil
    c:BreakConstraint(impulse,pos,bone)
    res.segment="requested"
end
-- Validate the previous visor buffer against its recorded endpoint. The
-- game may have already broken that pane, or overwritten the native hit.
-- No trace from the camera, no search behind the first blocker.
local function closeHit(self,old,distance)
    if not (old and old.native and old.d and old.p and not old.character and not old.overlap
        and (old.depth or 0)==0 and type(distance)=="number" and distance>1 and distance<=250) then return end
    local h=old.native
    if h.bBlockingHit==false or h.bStartPenetrating==true then return end
    if type(h.Distance)=="number" and h.Distance>0 and math.abs(h.Distance-distance)>1 then return end
    local n,pt=self.probe.xyz(h.ImpactNormal),self.probe.xyz(h.ImpactPoint)
    if not (n and pt) then return end
    local d,endpt=old.d,old.p
    if not (math.abs(d.x*d.x+d.y*d.y+d.z*d.z-1)<.02 and d.x*n.x+d.y*n.y+d.z*n.z<-.01
        and (pt.x-endpt.x)^2+(pt.y-endpt.y)^2+(pt.z-endpt.z)^2<1) then return end
    return {native=h,normal=n,point=pt}
end
local function dispatch(self,hit,speed,enabled,time,res,shot)
    local original=hit
    if shot then
        hit=closeHit(self,hit,res.range)
        if not hit then res.state="filtered";return end
    elseif not hit or not hit.native or not hit.normal or hit.overlap or (hit.depth or 0)>0 or
        not (speed>=120 and speed<2000) then res.state="filtered";return end
    local a,c=identify(self,hit,res)
    if not a then return end
    if shot and (original.object and a~=original.object or original.collider and c~=original.collider) then
        res.state="stale";return
    end
    local p,lib=self.probe,self.lib
    local key=allowed[res.class] or breakableMesh(p,c,res.class,res)
    local pane=panes[key]
    if not key or shot and not pane then res.state="surface";return end
    res.prop=key
    local root=p.live(p.field(a,"RootComponent"))
    if not root or p.flag(a,"bHidden")~=false or p.flag(a,"bCanBeDamaged")~=true
        or a:GetOwner()~=nil or root.AttachParent~=nil or p.flag(a,"bActorIsBeingDestroyed")==true
        or p.live(p.field(a,"Controller")) then res.state="protected";return end
    if not enabled then res.state="preview";return end
    if pane then
        res.glass=true
        local intact,hp=paneState(p,a,c)
        if not intact then res.state="inactive";return end
        res.health_before=hp
        if shot and original.paneHP and hp~=original.paneHP then res.state="changed";return end
        -- No point-event fallback here. Even a failed reflected call can
        -- already have entered the game's own damage hook.
        if not lib.ApplyDamage then res.state="unavailable";return end
    end
    local controller=p.live(p.field(self.pawn,"Controller"))
    if not controller then res.state="no controller";return end
    for target,deadline in pairs(self.seen) do
        if time>=deadline then self.seen[target]=nil end
    end
    if self.seen[a] then res.state="cooldown";return end
    local n=hit.normal
    local length=math.sqrt(n.x*n.x+n.y*n.y+n.z*n.z)
    if not (length>.99 and length<1.01) then res.state="filtered";return end
    local special=damageType(self,time)
    local kind=special or assert(uevr.api:find_uobject("Class /Script/Engine.DamageType"))
    -- Abstract game damage units. A nonzero response is not proof of fracture.
    local amount=pane and 1000 or math.min(1000,(speed-70)*4)
    res.amount,res.kind=amount,special and "heavy" or "default"
    self.seen[a]=time+.3
    local value
    -- .33 logged a lock in ApplyPointDamage even for BP_DSTR_Bucket
    -- without an exposed HealthComponent. Never replay a failed request.
    if lib.ApplyDamage then
        res.path="generic"
        value=lib:ApplyDamage(a,amount,controller,self.pawn,kind)
    else
        res.path="point"
        local dir=self.point(-n.x,-n.y,-n.z)
        value=lib:ApplyPointDamage(a,amount,dir,hit.native,controller,self.pawn,kind)
    end
    res.sent,res.state=true,"requested"
    if type(value)=="number" and value>=0 and value<1e9 then res.value=value end
    if res.path=="generic" and (res.value or 0)>0 and amount>=800 and
        (pane or key:sub(1,3)=="SK_" or key:sub(1,8)=="BP_DSTR_") then
        local ok,err=pcall(segment,self,a,c,hit,res)
        if not ok then res.segment=tostring(err):sub(1,140) end
    end
    self.pending[#self.pending+1]={actor=a,key=key,deadline=time+.6,row=res,pane=pane and c or nil}
end
-- Rigs are rebuilt on every camera transition. Preserve the last accepted
-- or rejected breakable requests separately from ordinary wall contacts.
-- Only diagnostic scalars cross this boundary, never object references.
local attempts={}
local function request(self,hit,speed,enabled,time,shot,distance)
    local res={sent=false,range=distance,source=shot and "glass shot" or nil}
    if self.dispatching then res.state="busy";return res end
    if self.error and time<(self.retry or 0) then res.state="unavailable";return res end
    self.dispatching=true
    local ok,err=pcall(dispatch,self,hit,speed,enabled,time,res,shot)
    self.dispatching=nil
    if not ok then
        self.error,self.retry=tostring(err),time+.5
        res.state,res.detail="unavailable",self.error
    end
    -- The equipment history is frequently replaced on mode changes.
    -- Keep only scalar outcomes for recent real contact attempts.
    if enabled and (not shot or res.prop) and res.state~="filtered" and res.state~="cooldown" then
        local events=self.recent or {}
        self.recent=events
        if #events==16 then table.remove(events,1) end
        events[#events+1]=res
        res.at,res.speed=time,speed
        if res.prop then
            if #attempts==12 then table.remove(attempts,1) end
            attempts[#attempts+1]=res
        end
        self.dirty=true
    end
    return res
end
function Impact:apply(hit,speed,enabled,time)
    return request(self,hit,speed,enabled,time,false)
end
-- Called once by Encounter after confirmed ammo consumption and trigger
-- intent. Shares the per-actor cooldown with hands and thrown items.
function Impact:glassShot(hit,distance,time)
    return request(self,hit,nil,true,time,true,distance)
end
-- Observe the last request without assuming what the game did with it.
function Impact:observe(time)
    if self.dirty and time>=(self.nextReport or 0) then
        self.dirty,self.nextReport=false,time+.5
        if json then pcall(json.dump_file,"rcvr_impacts.json",{version="0.0.49",events=self.recent,attempts=attempts},2) end
    end
    local watch=self.pending[1]
    if not watch or time<watch.deadline then return end
    table.remove(self.pending,1)
    local p=self.probe
    local live=p.live(watch.actor)
    local state=not live and "gone" or p.flag(live,"bHidden")==true and "hidden" or "present"
    if watch.pane and state=="present" then
        if not p.live(watch.pane) then state="component gone"
        else
            local ok,intact,hp=pcall(paneState,p,live,watch.pane)
            if ok and not intact then state="inactive" end
            watch.row.health_after=hp
        end
    end
    watch.row.observed=state
    self.dirty=true
    return {prop=watch.key,state=state}
end
return Impact
