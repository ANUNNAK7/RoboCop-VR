"""Owned UE4SS voices, measured seeks and event isolation without an audio device."""
from pathlib import Path
from lupa.lua54 import LuaRuntime

lua=LuaRuntime(unpack_returned_tuples=True)
scripts=Path(__file__).resolve().parent / "RCVRStereo" / "Scripts"
lua.globals().audio=lua.execute((scripts / "audio_vr.lua").read_bytes())
lua.execute(r"""
local function obj(addr)
    local v={addr=addr}
    function v:IsValid() return not self.stale end
    function v:GetAddress() return self.addr end
    return v
end
local cls,pawn,body,reg,lib=obj(1),obj(2),obj(3),obj(4),obj(5)
local lookups,loads,components=0,0,0
local played,last={},nil
local function cue(path)
    local clip=obj(path)
    clip.id=path:match("%.([^%.]+)$")
    clip.Duration=2
    function clip:GetFullName()
        return ((self.id:sub(-4)=="_Cue" or self.id=="SC_BodyMeleeImpact") and "SoundCue " or "SoundWave ")..path
    end
    return clip
end
local function record(c,g,p,t)
    assert(c:IsValid() and g>0 and p>0 and t>=0 and t<c.Duration)
    last={name=c.id,g=g,p=p,t=t}
    played[#played+1]=last
end
function lib:PlaySound2D(context,c,g,p,t,concurrency,owner,ui)
    assert(context==pawn and owner==pawn and not ui and not concurrency)
    record(c,g,p,t)
end
function body:AddComponentByClass(c,manual,transform,defer)
    assert(c==cls and not manual and not defer and transform.Rotation.W==1)
    components=components+1
    local pin=obj(20+components)
    function pin:GetOwner()return body end
    function pin:SetAutoActivate(on) assert(on==false);self.auto=on end
    function pin:SetSound(sound) assert(self.stopped and self.auto==false);self.Sound=sound end
    function pin:SetVolumeMultiplier(g) self.g=g end
    function pin:SetPitchMultiplier(p) self.p=p end
    function pin:Stop() self.stopped=true end
    function pin:Play(t) record(self.Sound,self.g,self.p,t);self.stopped=false end
    return pin
end
EFindName={FNAME_Add=1}
function FName(s,add)assert(add==1);return s end
function reg:GetAsset(data)
    loads=loads+1
    local name=data.AssetName
    assert(data.PackageName:sub(-#name)==name)
    return cue(data.PackageName.."."..name)
end
function StaticFindObject(path)
    lookups=lookups+1
    if path=="/Script/Engine.AudioComponent" then return cls end
    if path=="/Script/Engine.Default__GameplayStatics" then return lib end
    if path=="/Script/AssetRegistry.Default__AssetRegistryHelpers" then return reg end
    if path:find("/Weapons/AKM_AK74/") then return cue(path) end
    assert(path:match("^/Game/Sound/Robocop/") or path=="/Game/Sound/SC_BodyMeleeImpact.SC_BodyMeleeImpact"
        or path=="/Game/Sound/DLC1/SoldiersShouts/S_Grunt01.S_Grunt01"
        or path=="/Game/Sound/DLC1/SoldiersShouts/S_Grunt02.S_Grunt02")
end
local function point(x,y) return {x=x,y=0,z=0,pitch=0,yaw=y or 0} end
local p={token=1,ns=0,armInput=true,preview=true}
local w={held=true,class="WP_BerettaAuto9_C",sim={mode="held"}}
local stats={}
local hip={amount=0,open=false}
local ctx={p=p,dt=.01,body={actor=body},s={pawn=pawn},hip={hip=hip}}
local function run(n,event,spike,move)
    for i=1,n do
        p.ns=p.ns+10000000
        p.pose={point(0),nil,nil,point(move and i or 0),point(0)}
        stats.cue,ctx.spikeCue=event,spike
        local before=loads
        audio.step(ctx,w,stats)
        assert(loads-before<=1)
    end
end
run(5,"magOut")
assert(#played==0 and lookups==0)
p.preview=false
run(1)
run(1,"magOut")
stats.locked,stats.reload=true,"empty"
run(76)
assert(#played==1)
played={}
stats.locked,stats.reload=false,"ready"
local bank=ctx.body.soundBank
assert(bank.count==18 and loads==18 and components==18)
local idle=lookups
run(1000)
assert(#played==0 and lookups==idle and loads==18)
local hp=obj(911)
hp.Health=155
function hp:IsAlive()return self.Health>0 end
function hp:IsFainted()return false end
ctx.hitCue={hp=hp,power=.8}
run(1)
assert(#played==2 and played[1].name=="SC_BodyMeleeImpact" and last.name=="S_Grunt01")
assert(not bank.clips.pain.pin.stopped and not ctx.hitCue)
hp.Health=0
run(1)
assert(bank.clips.pain.pin.stopped)
ctx.hitCue={hp=hp,power=1}
run(1)
ctx.hitCue={power=.65}
run(3)
assert(#played==4 and last.name=="SC_BodyMeleeImpact" and bank.clips.pain.pin.stopped)
ctx.hitCue={final=true,power=1}
run(1)
assert(#played==6 and last.name=="S_Grunt01")
ctx.hitCue={power=.65}
run(1)
assert(#played==7 and last.name=="SC_BodyMeleeImpact" and bank.clips.pain.pin.stopped)
played={}
hp.Health=70
audio.stab(true,p.ns,hp)
assert(#played==3 and played[1].name=="Hit_EnemyBody_BloodSplatter_03"
    and played[2].name=="Hit_Click_Sweetener_02" and last.name=="S_Grunt02")
audio.stab(true,p.ns,hp)
assert(#played==3)
hp.Health=0
run(2)
assert(bank.clips.cry.pin.stopped and not bank.clips.puncture.pin.stopped)
audio.stab(false,p.ns,hp)
run(3)
audio.stab(false,p.ns,hp)
assert(#played==7 and played[6].name=="Hit_EnemyBody_BloodSplatter_03" and last.name=="Hit_Click_Sweetener_02")
assert(lookups==idle)
played={}
local function expect(key,at)
    local n=#played
    run(1,key)
    assert(#played==n+1 and last.t==at)
    audio.step(ctx,w,stats)
    assert(#played==n+1 and idle==lookups)
end
expect("magOut",0)
expect("magIn",.555)
expect("rack",.185)
expect("shellIn",.20)
expect("pumpBack",.205)
expect("pumpHome",.105)
ctx.dt=.078
expect("rack",.185)
run(1)
assert(not bank.clips.rack.pin.stopped)
ctx.dt=.01
stats.returnCue="pumpHome"
expect("pumpBack",.205)
stats.returnCue=nil
local beforeReturn=#played
run(3)
assert(#played==beforeReturn)
run(18)
assert(#played==beforeReturn+1 and last.t==.105)
stats.returnCue="pumpHome"
expect("pumpBack",.205)
stats.returnCue=nil
p.leftLost=true
run(1)
p.leftLost=nil
run(12)
assert(#played==beforeReturn+2)
bank.clips.rack.cue.Duration=.2
expect("rack",0)
w.class="WP_AKM_C"
run(2)
idle=lookups
expect("rack",.06)
assert(last.name=="S_AKM_AK74_reloading_cocking")
bank.byClass[w.class].rack.cue.stale=true
expect("rack",0)
assert(last.name=="S_Auto9_Reload_Cock")
local n=#played
hip.amount,hip.open=.1,true
run(10)
assert(#played==n+1 and last.p==1.24 and not last.name:find("Gun_Show"))
hip.amount=1;run(1)
hip.open,hip.amount=false,.87
run(5)
assert(#played==n+2 and last.p==.88)
w.spinning,w.rotation=true,{turnSerial=1}
run(20)
assert(#played==n+3 and last.p==1.12 and last.name=="S_Robo_Gun_Show_Cue")
w.rotation.turnSerial=2
run(3)
assert(#played==n+4)
w.spinning=false
run(1)
assert(bank.clips.spin.pin.stopped)
run(1,nil,"spikeExtend")
assert(#played==n+5 and last.name:find("_IN_Cue"))
run(1,nil,"spikeRetract")
assert(#played==n+6 and last.name:find("_OUT_Cue") and bank.clips.spikeExtend.pin.stopped)
run(5)
w.sim.mode,w.held="free",false
run(4)
assert(#played==n+7 and last.name:find("Gun_drop"))
w.sim.mode,w.held="held",true
run(4)
assert(#played==n+8 and last.name:find("PickUp_Gun"))
run(65,nil,nil,true)
assert(#played==n+9 and last.name:find("arm_movement"))
local foreign=bank.clips.magOut.pin
foreign.Sound=cue("/Game/Other.Other")
n=#played
run(1,"magOut")
assert(n==#played)
p.armInput=false
run(2,"rack")
assert(n==#played and not foreign.stopped and bank.clips.spikeRetract.pin.stopped)
p.armInput=true
run(15)
assert(components==18 and loads==18 and lookups==idle)
audio.reset()
ctx.body={actor=pawn}
run(10,"magIn")
assert(components==18 and n==#played)
""")
print("PASS native audio: 18 voices, melee, seeks, weapon variants, spike, spin, tray, servo, no idle lookups")
