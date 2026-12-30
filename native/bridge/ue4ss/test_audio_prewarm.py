"""Cold menu, direct start and reconnect with the real audio code, no game."""
from pathlib import Path
from lupa.lua54 import LuaRuntime

scripts = Path(__file__).parent / "RCVRStereo" / "Scripts"
LuaRuntime().execute(r"""
local src,main=...
local audio=assert(load(src,"@audio_vr.lua"))()
local env=setmetatable({EngineTickAvailable=false,print=function() end,
    require=function(id)
        if id=="audio_vr" then return audio end
        if id=="stream" then return {reader=function() end} end
        return {root=""}
    end},{__index=_G})
local warm=assert(load(main.."\nreturn warmAudio","@main.lua","t",env))()
local function obj(id)
    return {IsValid=function(t) return not t.dead end, GetAddress=function() return id end}
end
local cls,pawn,actor,reg,lib=obj(1),obj(2),obj(3),obj(4),obj(5)
local p={token=1,flags=0,ns=0,menu={bits=0}}
local scene={worldId=1,pawnId=2,pawn=pawn}
local w={held=true,class="WP_BerettaAuto9_C",sim={mode="held"}}
local ctx={p=p,dt=.014,s=scene,body={actor=actor}}
local assets,loads,lookups,components,played={},0,0,0,{}
local attempts,misses,clock,diagnostics=0,0,0,{}
function os.clock() return clock end
function print(msg) diagnostics[#diagnostics+1]=msg end
local function clip(path)
    local o=obj(path)
    local id=path:match("%.([^%.]+)$")
    local class=(id:sub(-4)=="_Cue" or id:sub(1,3)=="SC_") and "SoundCue" or "SoundWave"
    o.name,o.Duration=id,2
    function o:GetFullName() return class.." "..path end
    assets[path]=o
    return o
end
EFindName={FNAME_Add=1}
function FName(s,add) assert(add==1);return s end
function reg:IsAssetLoaded(data)
    local o=assets[data.PackageName.."."..data.AssetName]
    return o and o:IsValid() or false
end
function reg:GetAsset(data)
    attempts=attempts+1
    local path=data.PackageName.."."..data.AssetName
    if self:IsAssetLoaded(data) then return assets[path] end
    loads=loads+1
    clock=clock+.001
    return clip(path)
end
function StaticFindObject(path)
    lookups=lookups+1
    if path=="/Script/Engine.AudioComponent" then return cls end
    if path=="/Script/Engine.Default__GameplayStatics" then return lib end
    if path=="/Script/AssetRegistry.Default__AssetRegistryHelpers" then return reg end
    local o=assets[path]
    if not o or not o:IsValid() then misses=misses+1;clock=clock+.022 end
    return o
end
function actor:AddComponentByClass(c)
    assert(c==cls)
    components=components+1
    local pin=obj(10+components)
    function pin:GetOwner() return actor end
    function pin:SetSound(sound) assert(sound:IsValid());self.Sound=sound end
    function pin:SetAutoActivate(on) assert(on==false) end
    function pin:Stop() self.stopped=true end
    function pin:SetVolumeMultiplier(g) assert(g>0) end
    function pin:SetPitchMultiplier(v) assert(v>0) end
    function pin:Play(at)
        assert(self.Sound:IsValid() and self.Sound==assets[self.Sound:GetAddress()])
        played[#played+1]=self.Sound.name
    end
    return pin
end
local function warming(n,menu)
    for i=1,n do
        p.ns=p.ns+13888889
        local before,calls=loads,attempts
        warm(scene,p,menu)
        local a,b=loads,lookups
        warm(scene,p,menu)
        assert(attempts-calls<=1 and loads-before<=1 and loads==a and lookups==b,"multiple loads per sample")
    end
end
local function live(n,stats)
    for i=1,n do
        p.ns=p.ns+13888889
        local before,calls=loads,attempts
        audio.step(ctx,w,stats or {})
        assert(attempts-calls<=1 and loads-before<=1)
    end
end
p.preview=true;warming(2,true);p.preview=false
p.flags=2;warming(2,true);p.flags=8;warming(2,true);p.flags=0
p.menu.bits=1;warming(2,true);p.menu.bits=0
p.menu.tab=1;warming(2,true);p.menu.tab=0
p.a=true;warming(2,true);p.a=false
warming(2,false)
assert(lookups==0)
warming(80,true)
assert(loads==18 and components==0 and #played==0)
assert(diagnostics[1]:find("max_ms=1.00 op=GetAsset",1,true))
local saved=lookups
warming(10,true)
assert(lookups==saved,"completed menu kept polling")

-- Menu travel unloaded eight clips. An idle startup can replace those
-- before the existing 18-frame avatar delay expires, without playing any.
local expired=0
for _,v in pairs(assets) do
    if v.name:find("Robo_") or v.name:find("DataSpike") or v.name=="S_Grunt02" then
        v.dead=true
        expired=expired+1
    end
end
assert(expired==8)
scene.worldId=2
p.armInput=true;p.menu=nil
p.rightTrigger=1;warming(3,false);p.rightTrigger=0
p.lx=.7;warming(3,false);p.lx=0
assert(loads==18)
warming(18,false)
assert(loads==26 and components==0)
-- The first live pose needs a cue which idle pinning has not reached.
live(1,{cue="pumpBack",busy=true})
assert(#played==1 and played[1]:find("Pomp_slide") and components==1 and loads==26)
live(22)
assert(ctx.body.soundBank.count==18 and loads==26 and components==18)
local idle=lookups
live(200)
assert(lookups==idle)

-- Reconnecting with lower pose timestamps and a new avatar must bind
-- fresh owned components, never reload resident assets or play old audio.
audio.reset()
p.token,p.ns=2,0
ctx.body={actor=actor}
warming(18,false)
live(1,{cue="rack",busy=true})
assert(#played==2 and played[2]=="S_Auto9_Reload_Cock")
live(20)
assert(ctx.body.soundBank.count==18 and components==36 and loads==26)
-- A missed warmup must not force package I/O on the action path.
audio.reset()
p.token,p.ns=3,0
ctx.body={actor=actor}
assets={}
live(4,{shots=1})
live(2,{cue="rack"})
live(2,{busy=true})
ctx.hitCue={power=.6};live(1)
p.rightTrigger=1;live(10);p.rightTrigger=0
p.ly=.9;live(10);p.ly=0
assert(loads==26)
live(80)
assert(loads==44 and components==54 and ctx.body.soundBank.count==18)
live(1,{cue="magIn"})
assert(#played==3 and played[3]=="S_Auto9_Reload_MagIn")
-- An unloaded optional variant cannot cause a lookup miss or a package load.
w.class="WP_AKM_C"
local previous=attempts
live(2)
assert(attempts==previous and misses==0)
-- The same token and map can survive a long pause while the GC removes
-- audio. The menu and subsequent pre-avatar window independently recheck.
audio.reset()
ctx.body={actor=actor}
warming(18,false)
assets={}
warming(18,true)
assert(loads==62)
assets={}
warming(18,false)
assert(loads==80)
live(1,{cue="rack",busy=true})
assert(#played==4 and played[4]=="S_Auto9_Reload_Cock" and misses==0)
-- A genuinely slow package is identified by name and operation. Its
-- backoff does not postpone control and only gates the next warmup query.
audio.reset()
p.token=4
local original,initial=reg.GetAsset,attempts
function reg:GetAsset(d)
    if attempts==initial then clock=clock+.007 end
    return original(self,d)
end
warming(3,false)
assert(attempts==initial+1)
assert(diagnostics[#diagnostics]:find("slow op=GetAsset clip=magOut ms=7.00",1,true))
warming(1,false)
assert(attempts==initial+2)
-- A missing registry at startup leaves the existing LoadAsset fallback
-- available only in the idle path. It must not be used by a trigger edge.
reg.dead=true
local calls=0
function LoadAsset(path) calls=calls+1;return assets[path] end
p.token=5
ctx.body={actor=actor}
live(2,{shots=1})
assert(calls==0)
live(22)
assert(calls==18 and ctx.body.soundBank.count==18)
""", (scripts / "audio_vr.lua").read_text(encoding="utf-8"),
    (scripts / "main.lua").read_text(encoding="utf-8"))
print("PASS audio warmup, stale menu assets, first pose, reconnect and busy fallback")
