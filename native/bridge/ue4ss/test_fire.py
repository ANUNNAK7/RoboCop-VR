"""Run game-loop weapon gestures against a strict, in-memory FPP rifle."""
from pathlib import Path
from lupa.lua54 import LuaRuntime

BASE = Path(__file__).resolve().parent
SRC = BASE.parents[2] / "src" / "rcvr"
lua = LuaRuntime(unpack_returned_tuples=True)
for mod in ("grasp", "support", "reload", "inventory", "view_aim", "motion", "reload_visual", "holster", "shoulder"):
    lua.globals().package.loaded[mod] = lua.execute((SRC / (mod + ".lua")).read_bytes())
for mod in ("surface_grip", "rack_vr", "cartridge_vr", "holster_vr"):
    lua.globals().package.loaded[mod] = lua.execute((BASE / "RCVRStereo/Scripts" / (mod + ".lua")).read_bytes())
lua.globals().fire = lua.execute((BASE / "RCVRStereo" / "Scripts" / "fire.lua").read_bytes())
FIXTURE = """
local F=fire
local G=require("grasp")
local function v(x,y,z) return {x=x,y=y,z=z} end
local function pose(x,y,z)
    return {p=v(x,y,z),q={x=0,y=0,z=0,w=1},index=0}
end
local function live(t)
    t=t or {}
    function t:IsValid()return not self.stale end
    return t
end
local clip=live({CurrentAmmoInClip=5,bCanAutoReload=true})
local inserts,reloads,starts,stops=0,0,0,0
local function insert(o)
    inserts=inserts+1
    if not o.refuse then o.CurrentAmmoInClip=12 end
end
function clip:GetFullName()return "WP_BerettaAuto9_C /Map.Level.gun" end
function clip:GetAmmoPerClip()return 12 end
function clip:OnMagazineInsert()insert(self) end
function clip:OnShellInsert()
    inserts=inserts+1
    if not self.refuse then self.CurrentAmmoInClip=self.CurrentAmmoInClip+1 end
end
local slot=live()
local cam=live()
local pc=live({PlayerCameraManager=cam})
local pawn=live({Controller=pc,Weapon=clip,WeaponComponent=slot,bUseControllerRotationYaw=true})
local rot={Yaw=0,Roll=0,Pitch=0}
local body={Yaw=0,Roll=0,Pitch=0}
function cam:GetCameraLocation()return {X=0,Y=0,Z=170} end
function pc:IsLocalPlayerController()return true end
function pc:IsLookInputIgnored()return false end
function pc:GetViewTarget()return pawn end
local function reflected(r)
    if pc.dlc then return {pitch=r.Pitch,Yaw=r.Yaw,Roll=r.Roll} end
    return r
end
function pc:GetControlRotation()return reflected(rot) end
function pc:SetControlRotation(r)assert(r.pitch==r.Pitch);rot=r end
function pawn:K2_GetActorRotation()return reflected(body) end
function pawn:K2_SetActorRotation(r,tp)assert(tp and r.pitch==r.Pitch);body=r;return true end
function slot:IsNoWeaponModeEnabled()return self.noWeapon==true end
function slot:HasWeaponEquipped()return true end
function slot:IsReloading()return false end
function slot:IsShooting()return self.active end
function slot:StartShooting()
    assert(math.abs(rot.Yaw-45)<.001 and body.Yaw==rot.Yaw and rot.Pitch>4)
    assert(not self.active)
    self.active=true
    starts=starts+1
    clip.CurrentAmmoInClip=clip.CurrentAmmoInClip-1
end
function slot:StopShooting(immediate)
    assert(self.active and type(immediate)=="boolean")
    self.active=false
    stops=stops+1
end
function slot:Reload()reloads=reloads+1;clip.CurrentAmmoInClip=12 end
local p={token=1,ns=0,pose={{},{},{},{},{}},armInput=true,simpleReload=true}
local s={pc=pc,pawn=pawn,camera=cam,x=0,y=0,z=170,yaw=0,world={}}
local ctx={p=p,s=s,dt=.01,eyes={v(0,0,170)},pose={yaw=0,origin=v(0,0,0)}}
local q=math.sqrt(.5)
local w={held=true,side="r",actor=clip,class="WP_BerettaAuto9_C",auto9=true,
         pose={p=v(45,15,150),q={x=0,y=0,z=-q,w=q}},palm=pose(45,15,150),
         l=pose(42,-30,143),r=pose(45,15,150),dir=v(.7,.7,.1)}
local endpoint=v(500,500,230)
package.loaded.hud={trace=function()return endpoint end}
local cues={}
local function tick()
    s.yaw=rot.Yaw
    F.finish()
    F.heading(s)
    assert(math.abs(s.yaw)<.001 and rot.Yaw==0 and body.Yaw==0,"camera drift")
    p.ns=p.ns+math.floor(ctx.dt*1e9)
    local stats=F.step(ctx,w)
    if stats and stats.cue then
        assert(not p.preview and p.armInput and not p.simpleReload)
        cues[#cues+1]=stats.cue
    end
    return stats
end
local function loop(n)
    local a
    for _=1,n do a=assert(tick()) end
    return a
end
local function right(t,n)w.r.index=t;return loop(n or 1)end
local function eject()
    p.b=true
    local stats=assert(tick())
    p.b=false
    return stats
end
"""

lua.execute(FIXTURE + """
-- Empty gun to first shot, via the actual port and rail markers. The
-- mock weapon above supports both native insertion notifies.
local log=print
print=function() end -- avoid thousands of per-frame trace lines on a passing run
local S=require("support")
local classes={"WP_BerettaAuto9_C"}
for class in pairs(S.profiles) do classes[#classes+1]=class end
table.sort(classes)
function clip:GetFullName()return w.class.." /Map.Level.gun" end
p.simpleReload=false
local rates={45,72,90,120}
for _,hz in ipairs(rates) do
    ctx.dt=1/hz
    for _,class in ipairs(classes) do
        for _,side in ipairs({"r","l"}) do
            local other=side=="r" and "l" or "r"
            local profile=S.profiles[class]
            local auto=class=="WP_BerettaAuto9_C"
            local token=profile and profile.token
            local shell=token=="shell"
            local detachable=auto or ({spare=true,short=true,long=true,curved=true,box=true})[token]
            local label=class.." / "..side.." "..hz.." Hz"
            w={held=true,side=side,class=class,actor=clip,auto9=auto,palm=pose(45,15,150),
                pose=pose(45,15,150),l=pose(45,15,150),r=pose(45,15,150),dir=v(.7,.7,.1)}
            if auto then w.pose.q={x=0,y=0,z=-q,w=q}
            else
                w.alt={class=class,profile=profile,shotgun=shell,detachable=detachable,
                    pistol=profile.group=="pistol",fit=pose(0,0,0),port=profile.port,span=42,forward=29,
                    volume={centre=0,{z1=7},{},{z0=-4}},contact=v(29,0,4),
                    socket=pose(profile.mount and profile.mount.muzzle or 30,0,0)}
            end
            clip.CurrentAmmoInClip=0
            local before,shot=inserts,starts
            local function reach(pt,index,grip,n)
                w[other]={p=pt.p,q=pt.q,index=index or 0,grip=grip==true}
                return loop(n or 1)
            end
            local shoulder=pose(-15,other=="l" and -21 or 21,160)
            reach(shoulder,0,false,2)
            if detachable then assert(eject().reload=="empty",label) end
            reach(shoulder,0)
            local take=reach(shoulder,1)
            assert(take.spare and take.portFrame,label.." pickup "..take.reload)
            local port=take.portFrame
            if auto then
                local V=require('reload_visual')
                port=G.place(w.pose,V.frame(G,V.dimensions(class)))
            end
            local hand=G.relative(take.spare,w[other])
            reach(pose(15,0,147),1)
            for _,z in ipairs({-21,-16,-11,-7}) do
                reach(G.place(G.place(port,pose(0,0,z)),hand),1)
            end
            local finish=reach(G.place(port,hand),1,false,math.ceil(.48*hz))
            assert(inserts==before+1 and clip.CurrentAmmoInClip==(shell and 1 or 12),label.." insert "..finish.reload)
            if detachable or shell then
                local rail=assert(finish.slideFrame,label.." no marker "..finish.reload)
                local function stroke(x,held)
                    return reach(G.place(rail,pose(x,0,1)),0,held)
                end
                stroke(0,false)
                stroke(0,true)
                local rear=stroke(-6,true)
                assert(rear.cue==(shell and "pumpBack" or "rack"),label.." rear "..rear.reload)
                assert(stroke(-1,true).reload=="ready",label.." return")
            end
            w[side].index=.95
            loop(2) -- controller trace followed by StartShooting
            assert(starts==shot+1 and inserts==before+1 and reloads==0,label.." first shot")
            assert(clip.CurrentAmmoInClip==(shell and 0 or 11),label.." ammo")
            F.reset()
        end
    end
end
print=log
print("PASS "..(#classes*2*#rates).." reloads with one insert and immediate shot")
""")

lua.execute(FIXTURE + """
-- First packet held, preview, story lock and loss of tracking may not fire.
w.carry={side="r"}
w.r.index=.9
assert(not tick() and starts==0)
w.carry=nil
right(.8,6)
assert(starts==0 and clip.bCanAutoReload)
right(0)
ctx.dt=.09
function slot:GetCurrentWeapon(placeholder)assert(placeholder==false);return clip end
pawn.Weapon=nil
p.leftLost,p.pose[4]=true,nil
right(.9,5)
assert(starts==1 and clip.CurrentAmmoInClip==4 and stops==0)
ctx.dt=.01
pawn.Weapon=clip
p.leftLost,p.pose[4]=nil,{}
right(.9,2)
assert(starts==1 and stops==0)
right(.1,19)
assert(stops==1 and rot.Yaw==0)
pc.dlc=true
assert(eject().reload=="pending" and reloads==1)
assert(loop(1).reload=="ready" and clip.CurrentAmmoInClip==12)
right(.8,4)
assert(starts==2)
p.pose[5]=nil
assert(not tick() and stops==2)
assert(rot.pitch==0 and body.pitch==0)
pc.dlc=false
p.pose[5]={}
right(.8,4)
assert(starts==2)
F.reset()
right(.8,4)
assert(starts==2 and stops==2)
p.leftLost,p.pose[4],w.side=true,nil,"l"
assert(not tick())
p.leftLost,p.pose[4],w.side=nil,{},"r"
pc.bCinematicMode=true
assert(not tick())
pc.bCinematicMode=false
slot.noWeapon=true
assert(not tick())
slot.noWeapon=false
p.preview=true
p.simpleReload=false
right(0)
eject()
right(.8,5)
assert(starts==2 and reloads==1 and inserts==0 and clip.bCanAutoReload)
p.preview=false
right(0)
assert(not clip.bCanAutoReload)
-- Closing the hand over a loaded Auto-9 braces it. The same place is
-- available for racking with an explicit trigger press during reload.
w.supported,w.contact=true,{face="upper",side="l"}
w.l=pose(61,15,159)
w.l.grip=true
assert(loop(6).reload=="ready" and not w.reloadHand)
w.l.grip,w.supported,w.contact=false,false,nil
loop(3)
-- Physical extraction uses the same item as the trigger, with no shot
-- counter, aim correction or reload request. Do not spend a cartridge at
-- an oscillating stop. An empty chamber still accepts a complete stroke.
local C=require("cartridge_vr")
local normal=C.step
local extracted=0
C.step=function(_,_,_,evt)if evt then extracted=extracted+1 end end
w.alt={pistol=true,fit=pose(0,0,0)}
local function stroke(x,held)
    w.l=pose(52-x,15,159)
    w.l.grip=held~=false
    local stats=assert(tick())
    assert(stats.shots==0 and w.shots==0 and starts==2 and reloads==1 and inserts==0)
    return stats
end
clip.CurrentAmmoInClip=2
w.supported,w.contact=true,{side="l",magazine=true,face="cup"}
stroke(0)
assert(not stroke(7).locked and not w.reloadHand and extracted==0 and not w.noMagazine)
w.supported,w.contact=false,nil
stroke(0,false)
p.leftLost,p.pose[4]=true,nil
stroke(0,false)
stroke(0)
assert(not stroke(7).locked and not w.reloadHand and extracted==0)
p.leftLost,p.pose[4]=nil,{}
stroke(0,false)
stroke(0)
assert(stroke(3).locked and stroke(2).slide>0)
assert(not stroke(0).locked and extracted==0)
assert(stroke(6.7).ammo==1 and extracted==1)
for i=1,10 do stroke(6-i%2) end
assert(extracted==1 and stroke(0).ammo==1)
assert(stroke(7).ammo==0 and extracted==2)
stroke(0);stroke(7);stroke(0)
assert(extracted==2 and clip.CurrentAmmoInClip==0)
assert(not w.noMagazine) -- empty but physically present
stroke(0,false)
loop(14)
clip.CurrentAmmoInClip=10
w.alt=nil
C.step=normal
cues={}
loop(3)
print("PASS short stroke, two real clip decrements, empty chamber, no shots or reloads")
-- Auto-9 measured frame in local coordinates. Eject, carry, guide, seat
-- once, pull the slide, return and shoot without a second montage.
local load=eject()
assert(load.reload=="empty" and load.drop and load.cue=="magOut" and load.noMagazine and w.noMagazine)
do
    local V=require("reload_visual")
    local center=G.place(w.pose,V.frame(G,V.dimensions(w.class)))
    local start=G.relative(center,load.drop)
    assert(math.abs(start.p.z)<.00001)
    for i=1,5 do
        w.pose.p.y=w.pose.p.y+1
        local relative=G.relative(G.place(w.pose,V.frame(G,V.dimensions(w.class))),assert(tick().drop))
        assert(math.abs(relative.p.x)+math.abs(relative.p.y)<.00001 and relative.p.z<start.p.z)
        assert(math.abs(relative.q.w)> .99999,"mag spins inside weapon")
        start=relative
    end
    w.pose.p.y=w.pose.p.y-5
    local loose=loop(10).drop
    assert(loose and math.abs(G.relative(center,loose).q.w)<.999)
end
local function hand(x,y,z,index,grip,n)
    w.l=pose(x,y,z)
    w.l.index=index or 0
    w.l.grip=grip
    return loop(n or 1)
end
p.leftLost,p.pose[4]=true,nil
assert(hand(-15,-21,160,1,true,3).reload=="empty" and not w.reloadHand)
p.leftLost,p.pose[4]=nil,{}
hand(-15,-21,160)
local carried=hand(-15,-21,160,1)
assert(carried.reload=="carrying" and carried.spare and carried.portHint and carried.noMagazine)
assert(carried.portFrame.q and carried.portFrame.p==carried.portHint)
local function place(target)
    local f=G.relative(w.l,carried.spare)
    local center=G.place(w.pose,require("reload_visual").frame(G,require("reload_visual").dimensions(w.class)))
    local function move(z)
        local goal=G.place(G.place(center,pose(0,0,z)),G.relative(f,pose(0,0,0)))
        w.l=goal
        w.l.index=1
        return assert(tick())
    end
    move(-24)
    move(-17)
    move(-14)
    move(-11)
    move(-6)
    return move(target)
end
local seated=place(-.1)
assert(seated.reload=="seated" and not seated.noMagazine and not w.noMagazine)
assert(inserts==1 and clip.CurrentAmmoInClip==12)
hand(53,15,159,0)
assert(hand(53,15,159,1).reload=="pulling")
assert(hand(52.6,15,159,1).cue==nil)
assert(hand(52.4,15,159,1).cue=="rack")
assert(hand(45,15,159,1).slide==1)
assert(hand(45,15,159,0).reload=="ready")
right(.9,4)
assert(starts==3 and inserts==1 and reloads==1)
assert(table.concat(cues,",")=="magOut,magIn,rack")
F.reset()
assert(stops==3 and clip.bCanAutoReload and rot.Yaw==0 and body.Yaw==0)
-- AKM magazine requires a distinct off-hand stroke on the charged receiver.
w.r.index=0
w.class,w.auto9="WP_AKM_C",false
local fit=pose(0,0,0)
w.alt={class=w.class,fit=fit,detachable=true,profile={token="curved"},port=9,volume={centre=0,{z1=7}}}
w.pose=pose(45,15,150)
loop(2)
assert(eject().reload=="empty")
hand(-15,-21,160,0)
assert(hand(-15,-21,160,1).spare)
hand(18,0,147,1)
local seated=hand(48,12,140,1,false,38)
assert(seated.reload=="seated" and seated.slideHint and inserts==2)
assert(seated.slideFrame.q and seated.slideFrame.p==seated.slideHint)
hand(55,15,157,0)
assert(hand(55,15,157,0,true).reload=="pulling")
hand(46,15,157,0,true)
assert(hand(46,15,157).reload=="ready")
assert(inserts==2 and reloads==1)
assert(table.concat(cues,",")=="magOut,magIn,rack,magOut,magIn,rack")
F.reset()
assert(clip.bCanAutoReload)
-- A shotgun earns one round per insert and chambering needs both strokes.
clip.CurrentAmmoInClip=1
w.class="WP_Mossberg_C"
w.alt={class=w.class,fit=fit,shotgun=true,profile={token="shell"},port=6,forward=30,
    volume={centre=0,{},{},{z0=-4}}}
hand(-15,-21,160,0)
assert(hand(-15,-21,160,1).spare)
hand(18,0,147,1)
local shell=hand(48,12,141,1,false,32)
assert(shell.reload=="seated" and shell.slideHint and inserts==3 and clip.CurrentAmmoInClip==2)
assert(shell.slideFrame.q and not shell.pumpReturn)
hand(75,15,144,0,true)
local back=hand(65,15,144,0,true)
assert(back.cue=="pumpBack" and back.pumpReturn and back.slideFrame.q)
assert(hand(65,15,144,0,true).cue==nil)
local home=hand(75,15,144,0,true)
assert(home.reload=="ready" and home.cue=="pumpHome")
assert(not home.slideFrame and not home.pumpReturn)
assert(inserts==3 and reloads==1)
right(.8,3)
assert(starts==4)
w.held=false
assert(not tick() and stops==4 and clip.bCanAutoReload)
-- Never issue a second insert when the game refuses a shell.
w.held=true
clip.refuse=true
w.r.index=0
hand(-15,-21,160,0)
assert(hand(-15,-21,160,1).spare)
hand(18,0,147,1)
assert(hand(48,12,141,1,false,38).reload=="ready")
assert(inserts==4 and clip.CurrentAmmoInClip==1 and reloads==1)
clip.refuse=nil
F.reset()

-- A private copy is initially hidden. The known branch alone may be
-- visible, its parent is read back, and the owner is destroyed on reset.
local actors={}
local function obj()
    local o=live()
    function o:GetAddress()return self end
    return o
end
function clip:GetAddress() return self end
function pawn:GetAddress() return self end
local cls=obj()
function StaticFindObject(name)return cls end
local function mesh(owner)
    local m=obj()
    local keys=w.alt and w.alt.modelKeys
    function m:GetOwner()return owner end
    function m:GetNumBones()return keys and #keys or 12 end
    function m:GetBoneName(i)
        if keys then return {ToString=function()return keys[i+1] end} end
        local names={[0]="weapon_root",[8]="weapon_magazine",[2]="weapon_zamek"}
        return {ToString=function()return names[i] or "other" end}
    end
    local transforms={}
    function m:GetBoneTransformByName(k,space)
        assert(space==1)
        return transforms[k:ToString()] or {Translation={X=1,Y=2,Z=3},
            Rotation={X=0,Y=0,Z=0,W=1},Scale3D={X=1,Y=1,Z=1}}
    end
    function m:SetBoneTransformByName(k,t,space)
        assert(space==1)
        transforms[k:ToString()]=t
    end
    function m:SetBoneScaleByName(k,v,space)
        assert(k:ToString()=="weapon_magazine" and space==1)
        self.mag=v.Z
    end
    function m:K2_SetWorldTransform(t,sweep,hit,teleport)
        assert(teleport and not sweep and t.Translation.X)
        self.t=t
    end
    function m:SetVisibility(shown)self.shown=shown end
    function m:SetCollisionEnabled(n)assert(n==0)end
    function m:SetMobility(n)assert(n==2)end
    function m:SetVisibleInSceneCaptureOnly(v)
        assert(v==(not p.family))
        self.captureOnly=v
    end
    function m:SetSkinnedAssetAndUpdate(asset)assert(asset==w.asset)end
    function m:SetForcedLOD(i)assert(i==1)end
    function m:SetCastShadow(v)assert(v==false)end
    m.SetGenerateOverlapEvents,m.SetSimulatePhysics,m.SetHiddenInGame=m.SetCastShadow,m.SetCastShadow,m.SetCastShadow
    return m
end
function s.world:SpawnActor(c)
    assert(c==cls)
    local actor=obj()
    actors[#actors+1]=actor
    function actor:SetActorEnableCollision(enable)assert(not enable)end
    function actor:AddComponentByClass(c)
        assert(c==cls)
        if self.mesh and w.murphy then
            assert(not self.round)
            self.round=mesh(self)
            function self.round:SetStaticMesh(m) assert(m:GetFullName():find("SM_BulletSingle")) end
            return self.round
        end
        assert(not self.mesh)
        self.mesh=mesh(self)
        return self.mesh
    end
    function actor:K2_DestroyActor()
        assert(not self.stale)
        self.stale=true
    end
    return actor
end
w.auto9,w.class,w.asset=true,"WP_BerettaAuto9_C",obj()
function w.asset:GetFullName()return "SkeletalMesh /Game/Meshes/Weapons/BerettaAuto9/Beretta_mesh.Beretta_mesh" end
w.visual=mesh()
p.armInput,p.preview=false,true
for _,family in ipairs({false,true}) do
    p.family=family
    actors={}
    hand(-15,-21,160,0)
    assert(eject().drop and #actors==1 and w.visual.mag<.01 and actors[1].mesh.shown)
    assert(hand(-15,-21,160,1).tokenVisible and #actors==2)
    loop(15)
    assert(#actors==2 and actors[2].mesh.shown and actors[2].mesh.t)
    for _,a in ipairs(actors) do assert(a.mesh.captureOnly==(not family)) end
    F.reset()
    assert(actors[1].stale and actors[2].stale and w.visual.mag==1)
end
p.family=nil
assert(starts==4 and inserts==4 and reloads==1 and clip.bCanAutoReload)
assert(table.concat(cues,",")=="magOut,magIn,rack,magOut,magIn,rack,shellIn,pumpBack,pumpHome")
print("PASS manual reload audio edges and silent refusal, preview and simple mode")
print("PASS native manual reload refusal, capture and family magazine pools and preview isolation")
print("PASS native fire, heading, release guards, Auto-9, AKM, shotgun and simple reload")

-- Real game shots use WeaponMesh. Both eyes see a different mesh. Verify
-- that the socket is already correct *inside* StartShooting, including the
-- first left-handed shot after a handoff, and that restoring is reversible.
local mount=live()
local native=live({bAbsoluteLocation=false,bAbsoluteRotation=false,bAbsoluteScale=true})
local worldWrites,restores=0,0
local function transform(a)
    local r=a.q
    return {Translation={X=a.p.x,Y=a.p.y,Z=a.p.z},Rotation={X=r.x,Y=r.y,Z=r.z,W=r.w},
        Scale3D={X=.9,Y=.9,Z=.9}}
end
function native:GetAttachParent()return mount end
function native:GetAttachSocketName()return {ToString=function()return "Grip_R" end}end
function native:DoesSocketExist(k)return k=="MuzzleSocket" end
function native:K2_GetComponentToWorld()return transform(pose(9,8,7))end
function native:GetRelativeTransform()return transform(pose(6,5,4))end
function native:SetAbsolute(a,b,c)
    self.bAbsoluteLocation,self.bAbsoluteRotation,self.bAbsoluteScale=a,b,c
end
function native:K2_SetWorldTransform(t,sweep,hit,tp)
    assert(self.bAbsoluteLocation and self.bAbsoluteRotation and self.bAbsoluteScale)
    assert(not sweep and tp and t.Scale3D.X==.9)
    local a,r=t.Translation,t.Rotation
    self.current={p=v(a.X,a.Y,a.Z),q={x=r.X,y=r.Y,z=r.Z,w=r.W}}
    worldWrites=worldWrites+1
end
function native:K2_SetRelativeTransform(t,sweep,hit,tp)
    assert(not self.bAbsoluteLocation and not self.bAbsoluteRotation and self.bAbsoluteScale)
    assert(not sweep and tp and t.Translation.X==6 and t.Translation.Y==5 and t.Translation.Z==4)
    self.current=nil
    restores=restores+1
end
function native:GetSocketTransform(k,space)
    assert(self:DoesSocketExist(k) and (space==0 or space==2))
    assert(not self.unavailable,"simulate unavailable socket")
    local scale=space==0 and .9 or 1
    local offset={p=v((self.recoil or 0)*scale,24*scale,3*scale),q={x=0,y=0,z=q,w=q}}
    return transform(space==2 and offset or G.place(self.current,offset))
end
local function aligned()
    local a=native:GetSocketTransform(w.key,0)
    local x,r=a.Translation,a.Rotation
    assert(math.abs(x.X-w.muzzle.x)+math.abs(x.Y-w.muzzle.y)+math.abs(x.Z-w.muzzle.z)<.001)
    local f=G.axes({x=r.X,y=r.Y,z=r.Z,w=r.W})
    assert(math.abs(f.x-w.dir.x)+math.abs(f.y-w.dir.y)+math.abs(f.z-w.dir.z)<.001)
    assert(clip.VelocityImpactOnProjectileSpawningLocation==0)
    assert(clip.bUseMuzzleAsAimDir and not clip.bUseMuzzleAttachPointFromWeaponComponent)
    assert(pc.WeaponTraceEnd.X==endpoint.x and pc.WeaponTraceEnd.Y==endpoint.y and pc.WeaponTraceEnd.Z==endpoint.z)
end
local flash=live()
function flash:GetOwner()return self.other or clip end
function flash:IsActive()return not self.delayed end
function flash:GetAttachParent()return self.parent end
function flash:K2_GetComponentToWorld()return transform(pose(9,8,7))end
function flash:K2_SetWorldTransform(t,sweep,hit,tp)
    local p=t.Translation
    assert(tp and not sweep and p.X==w.muzzle.x and p.Y==w.muzzle.y and p.Z==w.muzzle.z)
    self.side,self.last=w.side,w.emitter
end
clip.MuzzleNSC,clip.MuzzleAttachPoint=flash,"MuzzleSocket"
clip.bUseMuzzleAsAimDir,clip.bUseMuzzleAttachPointFromWeaponComponent=false,true
pc.WeaponTraceEnd={X=300,Y=4,Z=170}
local stock=slot.StartShooting
function slot:StartShooting()
    if not native.unavailable then aligned() end
    stock(self)
end
local function moveTo(side,y,z)
    w.side=side
    local axes=v(endpoint.x-75,endpoint.y-y,endpoint.z-z)
    axes.up=side=="l" and v(-.2,.25,1) or v(0,-1,.3)
    w.emitter=G.hand({palm_world=v(75,y,z),axes=axes},false)
    w.muzzle,w.dir=w.emitter.p,G.axes(w.emitter.q)
end
w.visual,w.alt,w.mesh,w.key=nil,nil,native,"MuzzleSocket"
w.r,w.l=pose(45,15,150),pose(45,-15,150)
clip.WeaponMesh,clip.CurrentAmmoInClip,clip.VelocityImpactOnProjectileSpawningLocation=native,10,.05
p.simpleReload=true
moveTo("r",24,145)
loop(2);right(1,3)
assert(worldWrites==0 and starts==4 and not native.current)
assert(not clip.bUseMuzzleAsAimDir and clip.bUseMuzzleAttachPointFromWeaponComponent and pc.WeaponTraceEnd.X==300)
p.armInput,p.preview=true,false
right(0,2)
assert(worldWrites==0)
right(1,2)
assert(starts==5 and worldWrites==2)
assert(flash.side=="r")
native.recoil=1.5
moveTo("r",21,149)
flash.delayed=true
tick();aligned()
assert(flash.last~=w.emitter)
flash.delayed=false
tick();aligned()
assert(flash.last==w.emitter)
flash.parent=native
moveTo("r",20,151)
tick();aligned()
assert(flash.last~=w.emitter)
flash.parent,flash.other=nil,mount
tick();assert(flash.last~=w.emitter)
flash.other=nil
loop(6);assert(flash.last~=w.emitter)
moveTo("l",-34,151)
w.r.index=0
loop(2)
assert(stops==5 and restores==1 and clip.VelocityImpactOnProjectileSpawningLocation==.05)
assert(not clip.bUseMuzzleAsAimDir and clip.bUseMuzzleAttachPointFromWeaponComponent and pc.WeaponTraceEnd.X==300)
-- Simulate UE4SS exposing a writable borrowed vector but not accepting
-- a table assignment to the whole property on the second transaction.
local borrowedPoint=pc.WeaponTraceEnd
pc.WeaponTraceEnd=nil
setmetatable(pc,{__index=function(_,k)if k=="WeaponTraceEnd" then return borrowedPoint end end,
    __newindex=function(o,k,v)assert(k~="WeaponTraceEnd");rawset(o,k,v)end})
w.l.index=1
loop(3)
assert(starts==6 and native.current)
aligned()
assert(flash.side=="l")
borrowedPoint={X=987,Y=56,Z=190}
w.l.index=0
loop(20)
assert(stops==6 and restores==2 and not native.current)
assert(pc.WeaponTraceEnd.X==987 and pc.WeaponTraceEnd.Y==56)
w.l.index=1
loop(2)
assert(starts==7 and native.current)
F.reset();F.reset()
assert(stops==7 and restores==3 and not native.current and clip.VelocityImpactOnProjectileSpawningLocation==.05)
assert(not clip.bUseMuzzleAsAimDir and clip.bUseMuzzleAttachPointFromWeaponComponent and pc.WeaponTraceEnd.X==987)
setmetatable(pc,nil)
pc.WeaponTraceEnd=borrowedPoint
native.unavailable=true
w.l.index=0
loop(2)
w.l.index=1
loop(3)
assert(starts==8 and restores==4 and not native.current and clip.VelocityImpactOnProjectileSpawningLocation==.05)
F.reset()
print("PASS native muzzle right/left handoff, recoil, preview, fallback and transform rollback")

-- A closed fore-end stays a support grip until another accepted shell.
-- Repeating short strokes must neither debit rounds nor delay a shot.
slot.StartShooting=stock
w.visual,w.asset,w.mesh,w.key,w.emitter,w.muzzle=nil,nil,nil,nil,nil,nil
w.r,w.l,w.dir=pose(45,15,150),pose(45,-15,150),v(.7,.7,.1)
w.side,w.class,w.auto9="r","WP_Mossberg_C",false
w.pose=pose(45,15,150)
w.alt={class=w.class,fit=fit,shotgun=true,profile={token="shell"},port=6,forward=30,
    volume={centre=0,{},{},{z0=-4}}}
p.simpleReload=false
clip.CurrentAmmoInClip=0
do
    local shots,requests,received=starts,reloads,inserts
    local function brace(n)
        for _,x in ipairs({75,66,74,63,75}) do
            local f=hand(x,15,144,0,true)
            assert(not f.locked and not f.cue and f.reload=="ready" and f.ammo==n)
        end
    end
    local function shell(n)
        hand(-15,-21,160,0)
        local take=hand(-15,-21,160,1)
        assert(take.spare and take.reload=="carrying")
        hand(18,0,147,1)
        local put=hand(48,12,141,1,false,32)
        assert(put.ammo==n and put.reload=="seated" and put.slideHint)
    end
    brace(0)
    shell(1)
    shell(2)
    w.alt.contact,w.alt.span=v(30,0,-6),64
    w.alt.hull={{y=0,z=-6},{y=0,z=-6},{y=0,z=-6}}
    w.alt.profile.radius=4
    w.target=function(_,h)return h end
    hand(75,15,144,0,true)
    assert(hand(69.25,15,144,0,true).cue=="pumpBack")
    local mount=assert(w.supported and w.contact)
    assert(w.alt.blend==1 and w.reloadHand=="l")
    local rear=w.leftTarget.p.x
    local home=hand(73,15,144,0,true)
    assert(home.reload=="ready" and home.cue=="pumpHome" and w.regrip=="l" and not w.reloadHand)
    assert(w.contact==mount and w.supported and math.abs(w.leftTarget.p.x-rear-12.5)<.001)
    local carry=require("surface_grip").target(w,w.palm,.01)
    assert(math.abs(carry.p.x-w.leftTarget.p.x)+math.abs(carry.p.y-w.leftTarget.p.y)
        +math.abs(carry.p.z-w.leftTarget.p.z)<.001)
    w.target,w.contact,w.supported=nil,nil,false
    brace(2)
    right(.30)
    assert(starts==shots)
    right(.50)
    assert(starts==shots+1 and clip.CurrentAmmoInClip==1)
    right(0)
    brace(1)
    shell(2)
    hand(75,15,144,0,true)
    local fast=hand(69,15,144,0,false)
    assert(fast.reload=="ready" and fast.cue=="pumpBack" and fast.returnCue=="pumpHome")
    assert(clip.CurrentAmmoInClip==2 and inserts==received+3 and reloads==requests)
    right(.9,2)
    assert(starts==shots+2 and clip.CurrentAmmoInClip==1)
    right(0)
    F.reset()
end
print("PASS multiple shell receipts, latched pump and immediate fire on held return or rear release")

-- A new trigger pull during the tail of a previous burst is not lost.
-- Input release cancels it, and there is no repeat while held.
do
    local shots=starts
    clip.CurrentAmmoInClip=8
    w.class="WP_AKM_C"
    w.alt={class=w.class,fit=fit,detachable=true,profile={token="curved"},port=9,volume={centre=0,{z1=7}}}
    right(0)
    assert(eject().reload=="empty")
    hand(-15,-21,160,0)
    assert(hand(-15,-21,160,1).spare)
    hand(18,0,147,1)
    assert(hand(48,12,140,1,false,38).reload=="seated")
    hand(55,15,157,0,true)
    assert(hand(50.7,15,157,0,true).reload=="pulling")
    assert(w.leftPlan({supportStep=.15}).assist==1)
    assert(hand(54,15,157,0,true).reload=="ready")
    assert(w.leftPlan({supportStep=.15}).assist==1)
    right(.9,2)
    assert(starts==shots+1 and clip.CurrentAmmoInClip==11)
    right(0)
    slot.active=true
    right(.9,3)
    assert(starts==shots+1)
    slot.active=false
    right(.9)
    assert(starts==shots+2 and clip.CurrentAmmoInClip==10)
    right(.9,5)
    right(0)
    slot.active=true
    right(.9,3)
    right(0)
    slot.active=false
    right(0,3)
    assert(starts==shots+2 and clip.CurrentAmmoInClip==10)
    F.reset()
end
print("PASS short held rifle charge, rapid follow-up, cancellation on release, no duplicate debits")
-- gap17: the AKM magazine remains in the off hand. The first recovered
-- sample can teleport into the well but cannot advance a stale gesture.
do
    local shots,requests,received=starts,reloads,inserts
    local function take()
        clip.CurrentAmmoInClip=8
        right(0,2)
        assert(eject().reload=="empty")
        hand(-15,-21,160,0)
        assert(hand(-15,-21,160,1).spare)
    end
    local function gap(ms)
        assert(F.suspend(p.ns+10000000))
        p.ns=p.ns+(ms-10)*1000000
    end
    take()
    gap(100)
    assert(not clip.bCanAutoReload)
    assert(hand(48,12,140,1,false,38).reload=="carrying")
    assert(inserts==received and clip.CurrentAmmoInClip==8)
    hand(18,0,147,1)
    hand(48,12,140,1,false,9)
    gap(150)
    assert(hand(48,12,140,1,false,18).reload=="carrying" and inserts==received)
    assert(hand(48,12,141,1,false,27).reload=="seated")
    assert(inserts==received+1 and clip.CurrentAmmoInClip==12)
    hand(55,15,157,0)
    hand(55,15,157,0,true)
    assert(hand(49,15,157,0,true).reload=="pulling")
    gap(100)
    w.r.index=.9
    assert(hand(55,15,157,0,true,4).reload=="seated")
    assert(hand(46,15,157,0,true,4).reload=="seated")
    hand(55,15,157,0)
    hand(55,15,157,0,true)
    hand(50,15,157,0,true)
    assert(hand(54,15,157,0,true,3).reload=="ready")
    assert(inserts==received+1 and starts==shots and reloads==requests)
    right(0)
    right(.9,3)
    assert(starts==shots+1 and slot.active)
    gap(30)
    assert(not slot.active and clip.bCanAutoReload)
    right(.9,4)
    assert(starts==shots+1)
    F.reset()
    take()
    gap(151)
    assert(not tick() and clip.bCanAutoReload)
    take()
    gap(100)
    clip.CurrentAmmoInClip=7
    assert(not tick() and clip.bCanAutoReload)
    take()
    gap(100)
    w.side="l"
    assert(tick().reload=="ready")
    assert(inserts==received+1 and starts==shots+1 and reloads==requests)
    F.reset()
    w.side,w.auto9,w.class,w.alt="r",true,"WP_BerettaAuto9_C",nil
    w.pose={p=v(45,15,150),q={x=0,y=0,z=-q,w=q}}
    take()
    gap(116)
    assert(hand(-15,-21,160,1,false,4).reload=="carrying")
    carried=hand(-13,-21,160,1)
    assert(carried.spare and place(-.1).reload=="seated")
    assert(inserts==received+2 and reloads==requests)
    gap(80)
    assert(hand(53,15,159,0,false,3).reload=="seated")
    hand(53,15,159,1)
    hand(45,15,159,1)
    assert(hand(45,15,159,0).reload=="ready")
    F.reset()
    w.auto9,w.class=false,"WP_Mossberg_C"
    w.pose=pose(45,15,150)
    w.alt={class=w.class,fit=fit,shotgun=true,profile={token="shell"},port=6,forward=30,
        volume={centre=0,{},{},{z0=-4}}}
    clip.CurrentAmmoInClip=0
    hand(-15,-21,160,0)
    assert(hand(-15,-21,160,1).spare)
    hand(18,0,147,1)
    hand(48,12,141,1,false,8)
    gap(100)
    assert(hand(48,12,141,1,false,12).reload=="carrying")
    assert(clip.CurrentAmmoInClip==0 and inserts==received+2)
    assert(hand(48,12,142,1,false,24).reload=="seated")
    assert(clip.CurrentAmmoInClip==1 and inserts==received+3)
    gap(105)
    assert(hand(75,15,144,0,false,3).reload=="seated")
    hand(75,15,144,0,true)
    hand(67,15,144,0,true)
    assert(hand(75,15,144,0,true).reload=="ready")
    assert(inserts==received+3 and starts==shots+1 and reloads==requests)
    F.reset()
end
print("PASS gap17: preserved carry and partial seat, no stale charge, extraction, shot or handoff")
-- L04_RetroSnake can hand control to Murphy with zero rounds. The
-- normal SIG geometry must still debit the MetaHuman weapon and use
-- its own ammunition class. There is no second reload montage on rack.
do
    local shots,requests,received=starts,reloads,inserts
    local typ,bag=live(),live()
    function bag:GetItemsOfClassAmount(k)assert(k==typ);return 24 end
    s.world.GameState=live({Backpack=bag})
    s.murphy,pc.dlc,w.murphy=true,true,true
    w.nativeClass,w.class,w.auto9="WP_SigSauer_MetaHuman_C","WP_SigSauer_C",false
    -- Actual state observed during play in L04_RetroSnake.
    slot.noWeapon,slot.equipped,slot.current=true,false,clip
    function slot:HasWeaponEquipped()return self.equipped end
    function slot:GetCurrentWeapon(placeholder)assert(placeholder==false);return self.current end
    function slot:IsEquipingWeapon()return self.switching==true end
    function pc:IsLookInputIgnored()return self.ignore==true end
    w.pawn,w.mesh,pawn.bInputEnabled=pawn,obj(),true
    clip.bHidden,clip.WeaponMesh=false,w.mesh
    w.mesh.bVisible,w.mesh.bHiddenInGame=true,false
    function clip:GetFullName()return "WP_SigSauer_MetaHuman_C /Game/Maps/DLC/DLC_L04_RetroSnake_ALL.sig" end
    clip.CurrentAmmoInClip,clip.AmmoItem=0,typ
    w.pose,w.palm,w.r,w.l=pose(45,15,150),pose(45,15,150),pose(45,15,150),pose(22,-30,135)
    -- Stock SIG points down local +Y. Match the wrist and slide axes from chapter 4.
    w.pose.q={x=0,y=0,z=-q,w=q}
    local fit={p=v(0,0,0),q=w.pose.q}
    local names={"weapon_root","weapon_body","Weapon_cyngiel","Weapon_zamek",
        "Weapon_magazine","weapon_trigger","Weapon_SheelLock","Weapon_bullet"}
    local mesh=obj()
    function mesh:GetNumBones() return #names end
    function mesh:GetBoneName(i)return {ToString=function()return names[i+1] end} end
    function mesh:GetSocketTransform(k,space)
        assert(space==2 and k:ToString()=="Weapon_zamek")
        return {Translation={X=0,Y=7.3481,Z=7.6581}}
    end
    function mesh:GetBoneTransformByName(k,space)
        assert(space==1)
        return {Translation={X=0,Y=7.3481,Z=7.6581},Rotation={X=0,Y=0,Z=0,W=1},Scale3D={X=1,Y=1,Z=1}}
    end
    function mesh:SetBoneScaleByName(k,scale,space)
        assert(space==1 and k:ToString()=="Weapon_magazine")
        self.mag=scale.X
    end
    function mesh:SetBoneTransformByName(k,b,space)
        assert(space==1 and k:ToString()=="Weapon_zamek")
        self.slide=b.Translation.Y
    end
    w.visual,w.sockets,w.asset=mesh,mesh,obj()
    function w.asset:GetFullName()return "SkeletalMesh /Game/Meshes/Weapons/SigSauer/SK_SigSauer.SK_SigSauer" end
    local round=obj()
    function round:GetFullName()return "StaticMesh /Game/Enviro/EXPO/Props/Meshes/SM_BulletSingle.SM_BulletSingle" end
    function round:GetBounds()return {Origin={X=0,Y=0,Z=0},BoxExtent={X=.5,Y=1.5,Z=.5}} end
    function StaticFindObject(name)
        if name:find("SM_BulletSingle",1,true) then return round end
        return cls
    end
    w.alt={class=w.class,fit=fit,detachable=true,pistol=true,profile={token="spare",group="pistol"},
        port=3,span=19,bones={},modelKeys=names,magKey=mesh:GetBoneName(4),volume={centre=0,{z1=7}}}
    for i,name in ipairs(names) do w.alt.bones[i]=name:lower() end
    local function blocked(obj,k,bad)
        local old=obj[k]
        obj[k]=bad
        assert(not tick() and clip.bCanAutoReload,k)
        obj[k]=old
    end
    blocked(s,"murphy",false)
    blocked(w,"murphy",false)
    blocked(w,"nativeClass","WP_SigSauer_C")
    blocked(w,"pawn",obj())
    blocked(slot,"switching",true)
    blocked(slot,"current",obj())
    blocked(pawn,"Weapon",nil)
    blocked(pawn,"bInputEnabled",false)
    blocked(pc,"ignore",true)
    blocked(pc,"bCinematicMode",true)
    blocked(clip,"bHidden",true)
    blocked(clip,"WeaponMesh",obj())
    blocked(w.mesh,"bVisible",false)
    blocked(w.mesh,"bHiddenInGame",true)
    -- Autosave 29: the visible SIG has rounds, but the scene is protected.
    clip.CurrentAmmoInClip=12
    right(0,2)
    local safe=right(.92,5)
    assert(safe.storySafe and not safe.hit and safe.showSafety)
    assert(starts==shots and clip.CurrentAmmoInClip==12)
    slot.noWeapon,slot.equipped=false,true
    local open=right(.92,4)
    assert(not open.storySafe and not open.showSafety and starts==shots)
    right(0)
    F.reset()
    clip.CurrentAmmoInClip=0
    local empty=right(0,2)
    assert(empty.ammo==0 and empty.reserve==24 and not clip.bCanAutoReload)
    assert(empty.portHint and empty.portFrame and not empty.noMagazine and mesh.mag==1)
    right(.9,4)
    assert(starts==shots and reloads==requests)
    right(0)
    assert(eject().reload=="empty" and mesh.mag<.01)
    assert(actors[#actors].mesh.shown and not actors[#actors].round)
    hand(-15,-21,160,0)
    assert(hand(-15,-21,160,1).tokenVisible)
    assert(actors[#actors].round.shown)
    hand(18,0,147,1)
    local ready=hand(48,15,141,1,false,38)
    assert(ready.reload=="seated" and ready.ammo==12 and ready.slideHint and mesh.mag==1)
    local guide=G.relative(w.pose,ready.slideFrame).p
    assert(math.abs(guide.x)+math.abs(guide.y-7.348)+math.abs(guide.z-7.658)<.0001)
    assert(not ready.portHint and not actors[#actors].round.shown)
    assert(inserts==received+1 and reloads==requests)
    hand(52,15,157,0)
    hand(52,15,157,0,true)
    assert(hand(45,15,157,0,true).reload=="pulling" and mesh.slide<6)
    assert(hand(52,15,157,0,true).reload=="ready")
    right(.9,2)
    assert(starts==shots+1 and clip.CurrentAmmoInClip==11)
    assert(inserts==received+1 and reloads==requests)
    right(0)
    F.reset()
    assert(clip.bCanAutoReload and mesh.mag==1 and mesh.slide==7.3481)
    -- The simple B path must request exactly one reload, then fire normally.
    p.simpleReload=true
    right(0,3)
    eject()
    assert(right(0,2).reload=="ready" and clip.CurrentAmmoInClip==12 and reloads==requests+1)
    right(.9,3)
    assert(clip.CurrentAmmoInClip==11 and starts==shots+2)
    right(0)
    F.reset()
    p.simpleReload=false
    shots,requests=shots+1,requests+1
    -- A rejected native shot is never synthesized using the clip.
    local attempts=0
    function slot:StartShooting()attempts=attempts+1;return false end
    function slot:StopShooting(immediate)assert(immediate)end
    right(0)
    right(.9,5)
    assert(attempts==1 and clip.CurrentAmmoInClip==11)
    right(0)
    hand(52,15,157,0)
    hand(52,15,157,0,true)
    hand(44,15,157,0,true)
    hand(52,15,157,0)
    assert(clip.CurrentAmmoInClip==11 and starts==shots+1 and reloads==requests)
    F.reset()
end
print("PASS Murphy: empty MetaHuman SIG, native magazine, slide, immediate shot and restoration")
""")
