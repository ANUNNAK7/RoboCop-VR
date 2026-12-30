"""The active actor and camera component masks survive staging cleanup."""
from pathlib import Path
from lupa.lua54 import LuaRuntime

LuaRuntime().execute("""
local M=assert(load(...))()
function FName(s) return s end
local function obj(n)
    return {IsValid=function() return true end, GetAddress=function() return n end}
end
local function capture(n)
    local v=obj(n)
    v.HiddenComponents={}
    function v:ClearHiddenComponents() self.HiddenComponents={} end
    function v:HideComponent(c)
        assert(not self.broken)
        table.insert(self.HiddenComponents,c)
    end
    return v
end
local world,other,pc=obj(101),obj(102),obj(103)
local function actor(n,offset,stream)
    local a=obj(n)
    a.GetWorld=function() return stream and other or world end
    a.stream=stream
    local m=obj(n+500)
    a.Mesh=m
    m.GetOwner=function() return a end
    m.IsSimulatingPhysics=function() return m.sim end
    m.GetBoneIndex=function() return 1 end
    m.bHiddenInSceneCapture={}
    m.K2_GetComponentLocation=function() return {X=300,Y=offset,Z=0} end
    m.GetSocketLocation=function(_,k)
        local pos=({head=0,hand_l=-74,hand_r=74,upperarm_l=-20,upperarm_r=20,lowerarm_l=-47,lowerarm_r=47})[k]
        local z=140+(k=="head" and 32 or 0)
        if k=="hand_l" and m.acted then z=z-39 end
        return {X=300,Y=offset+pos,Z=z}
    end
    return a
end
local lib=obj(104)
function StaticFindObject(k) if k:find('GameplayStatics') or whole then return lib end end
function lib:GetPlayerController(a) return a.stream==true and pc or other end
local a,b,c,d,pawn=actor(1,0),actor(2,2,true),actor(3,3),actor(4,5,"different"),actor(5,9)
a.Head=obj(73);a.Head.GetOwner=function() return a end;a.Head.GetBoneIndex=a.Mesh.GetBoneIndex
c.Mesh.acted=true
local pool={a,b,c,d,pawn}
function FindAllOf(k) return k=="Character" and pool or {} end
local r={components={capture(6),capture(7)}}
local s={pc=pc,world=world,pawn=pawn,yaw=0,pitch=0,x=0,y=0,z=100}
local function step(ns,n)
    M.step(r,s,ns)
    for _,v in ipairs(r.components) do assert(#v.HiddenComponents==n) end
end
step(0,3)
for _,v in ipairs(r.components) do
    assert(v.HiddenComponents[1]==a.Mesh and v.HiddenComponents[2]==b.Mesh and v.HiddenComponents[3]==a.Head)
end
a.Mesh.acted=true;b.Mesh.sim=true
step(100000000,0)
a.Mesh.acted=false
step(200000000,0)
step(300000000,2)
M.reset(r)
assert(#r.components[1].HiddenComponents==0)
a.Mesh.acted=false;b.Mesh.sim=false
r.components[2].broken=true
step(500000000,0)
M.reset(r)
r.components[2].broken=false
r.components[1].HiddenComponents={pawn}
M.step(r,s,700000000)
M.reset(r)
assert(r.components[1].HiddenComponents[1]==pawn and #r.components[2].HiddenComponents==0)
whole=true
for _,v in ipairs(r.components) do
    v.HiddenComponents={}
    function v:HideActorComponents(a,children)
        assert(children==false); self:HideComponent(a.Mesh)
        if a.Head then self:HideComponent(a.Head) end
    end
end
step(800000000,3)
M.reset(r)
assert(#r.components[1].HiddenComponents==0 and #r.components[2].HiddenComponents==0)

-- Family has no capture components. Emulate the reflected visibility flag and
-- a setter that may throw *after* Unreal has already changed it.
local function routeable(m,initial)
    m.bVisibleInSceneCaptureOnly=initial or false
    m.writes=0
    function m:SetVisibleInSceneCaptureOnly(value)
        self.writes=self.writes+1
        if not value and self.blockReturn then error("restore blocked") end
        self.bVisibleInSceneCaptureOnly=value
        if value and self.failAfter then error("failed after write") end
    end
end
local existing=actor(12,-100)
routeable(existing.Mesh,true)
routeable(pawn.Mesh)
routeable(a.Mesh)
routeable(a.Head)
local scratch,locate={},a.Mesh.GetSocketLocation
function a.Mesh:GetSocketLocation(k)
    local v=locate(self,k)
    scratch.X,scratch.Y,scratch.Z=v.X,v.Y,v.Z
    return scratch
end
local function visible(m) return m.bVisibleInSceneCaptureOnly==false end
local function exempt()
    assert(visible(pawn.Mesh) and pawn.Mesh.writes==0,"player was touched")
    assert(not visible(existing.Mesh) and existing.Mesh.writes==0,"existing mask was touched")
end
local ns=1000000000
local function sample(cut)
    ns=ns+125000000
    M.step(r,s,ns,cut,s)
    exempt()
end
r={family=true,mode="CINEMA"}
s.fov,s.roll=80,0
pool={a,existing,pawn}
sample(true)
assert(visible(a.Mesh) and visible(a.Head),"a single T sample is ambiguous")
sample()
assert(not visible(a.Mesh) and not visible(a.Head),"shared FVector lost the pose")
a.Mesh.acted=true
sample()
assert(visible(a.Mesh) and visible(a.Head),"animated actor stayed hidden")
a.Mesh.acted=false
sample()
sample()
assert(not visible(a.Mesh) and not visible(a.Head))
M.reset(r)
assert(not r.stageCast and visible(a.Mesh) and visible(a.Head))
exempt()

-- The failing child must also participate in rollback. If restoring its
-- property fails temporarily, retry must work after the shot is gone.
local before=a.Head.writes
a.Head.failAfter=true
sample(true)
sample()
assert(a.Head.writes>=before+2,"failed child setter was not rolled back")
assert(visible(a.Mesh) and visible(a.Head) and not M.pending,"partial Family mask")
M.reset(r)
a.Head.blockReturn=true
sample(true)
sample()
assert(visible(a.Mesh) and not visible(a.Head) and M.pending,"lost deferred restore")
M.reset(r)
a.Head.failAfter,a.Head.blockReturn=false,false
M.retry()
assert(visible(a.Mesh) and visible(a.Head) and not M.pending,"deferred restore failed")

-- At x=300, the original 80-degree lens ends at y=252. Preserve a
-- performer near that line and mask only the fully off-camera actor.
local edge,side=actor(13,250),actor(14,-650)
for _,v in ipairs({edge,side}) do
    routeable(v.Mesh)
    v.Mesh.acted=true
end
pool={edge,side,pawn}
sample(true)
sample()
assert(visible(edge.Mesh) and not visible(side.Mesh),"bad director frame boundary")
M.reset(r)
assert(visible(side.Mesh))
r={family=true,mode="ACTION"}
sample(true)
sample()
assert(r.stageCast and not r.stageCast.failed and visible(edge.Mesh) and visible(side.Mesh),
    "action scene was cropped or cast filter stopped")
M.reset(r)
-- A-pose is ambiguous on a lone performer. Even when a speaking actor
-- overlaps, never hide the animated speaker, camera target or ragdoll.
local standin,speaker,body=actor(20,0),actor(21,3),actor(22,0)
local coords=standin.Mesh.GetSocketLocation
function standin.Mesh:GetSocketLocation(k)
    local v=coords(self,k)
    if k:match("^hand") then v.Z=v.Z-30
    elseif k:match("^lowerarm") then v.Z=v.Z-15 end
    return v
end
for _,v in ipairs({standin,speaker,body}) do routeable(v.Mesh) end
speaker.Mesh.acted=true
body.Mesh.sim=true
r={family=true,mode="CINEMA"}
pool={standin,body}
sample(true)
sample()
assert(visible(standin.Mesh) and visible(body.Mesh),"isolated A or physics actor")
pool={speaker,standin,body}
sample(true)
sample()
assert(visible(speaker.Mesh) and not visible(standin.Mesh) and visible(body.Mesh),"stacked A")
r.target=standin:GetAddress()
sample(true)
sample()
assert(visible(standin.Mesh),"camera target")
M.reset(r)

-- A camera turn should restore an actor previously outside the frame
-- before any subsequent sample. A steep lens must not apply side masking.
r={family=true,mode="CINEMA"}
pool={side}
sample(true)
assert(not visible(side.Mesh))
s.yaw=-65
sample(true)
assert(visible(side.Mesh),"stale side mask after edit")
s.yaw,s.pitch=0,40
sample(true)
assert(visible(side.Mesh),"unexpected side mask on steep shot")
s.pitch=0
M.reset(r)

-- A Blueprint extra found only near the end of the search pass must stay
-- hidden when the next Character refresh starts. Repeated edits must not
-- starve the later classes either.
local late,active,nonhuman=actor(30,0),actor(31,130),actor(32,160)
for _,v in ipairs({late,active,nonhuman}) do routeable(v.Mesh) end
active.Mesh.acted=true
local cls={GetFName=function() return {ToString=function() return "CH_Enemy_DLC_C" end} end}
late.GetClass=function() return cls end
nonhuman.Mesh.GetBoneIndex=function(_,k) return k=="lowerarm_r" and -1 or 1 end
local latePool={late,active}
local passes=0
function FindAllOf(k)
    if k=="CH_Enemy_DLC_C" then passes=passes+1;return latePool end
    if k=="Character" then return {active,nonhuman,pawn,existing} end
    return {}
end
r={family=true,mode="CINEMA"}
for i=1,8 do sample(true) end
assert(passes==1,"rapid cuts starved fallback classes")
sample()
local state=r.stageCast
assert(not visible(late.Mesh) and late.Mesh.writes==1,"late extra not masked")
for i=1,24 do
    sample()
    assert(not visible(late.Mesh) and late.Mesh.writes==1,"extra flickered on refresh")
    assert(visible(active.Mesh) and visible(nonhuman.Mesh),"speaker or non-human hidden")
end
assert(passes>=4 and state.peak==1 and state.masked==25,"mask counts")
assert(#state.pool==4 and state.pool[4].name=="CH_Enemy_DLC_C","class deduplication")
assert(state.noBones==state.checked and state.skip==state.checked,"skeleton counters")
-- The modular cast now joins the first pass, so the DLC class is reached on tick 7.
assert(state.samples==state.valid+state.noBones+state.skip+state.errors and state.valid==state.checked+27,
    "sample totals")
latePool={}
for i=1,10 do sample() end
assert(visible(late.Mesh) and late.Mesh.writes==2,"absent fallback actor held")
assert(state.errors==0 and state.scanErrors==0 and not state.failed)
M.reset(r)

-- Actual Metro West rigs put the arm skeleton on MainMesh. The component
-- transforms can coincide even when the actor's animated body is in frame.
local modular,copy=actor(40,0),actor(41,1)
for _,v in ipairs({modular,copy}) do
    v.MainMesh,v.Mesh=v.Mesh,nil
    routeable(v.MainMesh)
    v.MainMesh.K2_GetComponentLocation=function() return {X=300,Y=1800,Z=0} end
end
modular.MainMesh.acted=true
copy.Bottom=obj(732)
copy.Bottom.GetOwner=function() return copy end
copy.Bottom.GetAttachParent=function() return copy.MainMesh end
routeable(copy.Bottom)
copy.Head,copy.Hair,copy.Addon,copy.Hat=obj(733),obj(734),obj(735),obj(736)
for _,item in ipairs({copy.Head,copy.Hair,copy.Addon,copy.Hat}) do
    routeable(item)
    item.GetOwner=function() return copy end
    item.GetAttachParent=function() return copy.Head end
end
copy.Hat.GetOwner=function() return modular end
copy.Head.GetAttachParent=function() return copy.MainMesh end
function FindAllOf(k)
    return k=="BP_CustomizableCharacter_C" and {modular,copy} or {}
end
sample(true)
sample()
assert(visible(modular.MainMesh) and not visible(copy.MainMesh) and not visible(copy.Bottom))
assert(not visible(copy.Hair) and not visible(copy.Addon) and not visible(copy.Head) and visible(copy.Hat))
copy.MainMesh.acted=true
sample()
assert(visible(copy.Bottom) and visible(copy.MainMesh) and visible(modular.MainMesh))
assert(visible(copy.Head) and visible(copy.Hair) and visible(copy.Addon) and copy.Hat.writes==0)
M.reset(r)
function FindAllOf(k)
    return k=="BP_CustomizableCharacter_C" and {modular} or {}
end
s.x,s.z=280,172
sample(true)
assert(not visible(modular.MainMesh),"head clipping camera")
s.x=276
sample()
assert(not visible(modular.MainMesh),"intermittent near-camera mask")
s.x=264
sample()
assert(visible(modular.MainMesh),"actor did not return after close-up")
s.x=282
r.mode="ACTION"
sample(true)
assert(visible(modular.MainMesh),"action camera incorrectly clipped")
r.mode="CINEMA"
s.x,s.z=0,100
M.reset(r)

-- Errors during reflection must be counted separately from invalid bones,
-- without hiding the actor or stopping subsequent valid samples.
function FindAllOf(k)
    if k=="Character" then return {active} end
    if k=="SkeletalMeshActor" then error("test scan failure") end
    return {}
end
local locateActive=active.Mesh.GetSocketLocation
active.Mesh.GetSocketLocation=function() error("test socket failure") end
sample(true)
active.Mesh.GetSocketLocation=locateActive
sample()
state=r.stageCast
assert(visible(active.Mesh) and state.errors==1 and state.scanErrors==1 and state.valid==1)
assert(state.samples==2 and not state.failed)
M.reset(r)
exempt()
""",(Path(__file__).parent/'RCVRStereo/Scripts/cast_vr.lua').read_text(encoding="utf-8"))
print('PASS cinematic masks, stream ownership, player exemption, pair and Family rollback, shared vectors, framing')
