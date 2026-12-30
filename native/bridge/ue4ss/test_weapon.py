"""Exercise the real grip, contact, flight and scene lifecycle without a game."""
from pathlib import Path
import unittest

from lupa.lua54 import LuaRuntime

SCRIPTS = Path(__file__).parent / "RCVRStereo/Scripts"
OLD = SCRIPTS.parents[4] / "src/rcvr"


MOCK = r"""
local G=require("grasp")
local function yes() return true end
local function obj()
    return {IsValid=yes,GetAddress=function(self)return self end}
end
local id={x=0,y=0,z=0,w=1}
local function v(x,y,z)return {x=x,y=y,z=z} end
local function j(x,y,z)return {p=v(x,y,z),q=id}end
local function key(s)return {ToString=function()return s end}end
local function arm()return {palmInverse=id,hand=j(0,0,0),digits={{name="index",curl=0}}}end
local pawn,world,asset,mesh,item,slot=obj(),obj(),obj(),obj(),obj(),obj()
local p={preview=true,ns=1000000000,leftGrip=0,rightGrip=1,leftTrigger=0,rightTrigger=0}
local pose={origin=v(200,100,10),yaw=0,left={hand=j(30,-32,122)},right={hand=j(30,8,122)}}
local digits={l=arm(),r=arm()}
local ctx={s={pawn=pawn,world=world,x=200,y=100,z=180},p=p,dt=.01,
    pose=pose,body={bind={left=digits.l,right=digits.r}},digits=digits}
local calls={spawns=0,hidden=0,removed=0,sourceWrites=0,draws=0,names=0,queries=0}
local function readonly(t)
    return setmetatable({},{__index=t,__newindex=function()
        calls.sourceWrites=calls.sourceWrites+1
        error("native model modified")
    end})
end
local keyMuzzle=key("Muzzle")
function mesh:DoesSocketExist(k)return not missing and k==keyMuzzle end
function mesh:GetSocketTransform(k,space)
    assert(space==2)
    if k==keyMuzzle then
        local c=math.sqrt(.5)
        return {Translation=muzzlePoint or {X=0,Y=model=="WP_BerettaAuto9_C" and 24 or muzzleLength or 76.5,Z=0},Rotation={X=0,Y=0,Z=c,W=c}}
    end
    return {Translation={X=0,Y=3,Z=1},Rotation={X=0,Y=0,Z=0,W=1}}
end
function mesh:GetNumBones()return 3 end
function mesh:GetBoneName(i)
    calls.names=calls.names+1
    return key(({"Root","Triger","Magazine"})[i+1])
end
function item:GetClass()return {GetFName=function()return key(model)end}end
function slot:IsNoWeaponModeEnabled()return noWeapon end
function slot:HasWeaponEquipped()return true end
mesh.SkinnedAsset=asset
item.WeaponMesh,item.MuzzleAttachPoint=readonly(mesh),keyMuzzle
pawn.Weapon,pawn.WeaponComponent=readonly(item),slot
local lib=obj()
function lib:SphereTraceSingle(owner,a,b,radius,chan,complex,ignore,debug,out)
    assert(owner==pawn and chan==0 and not complex and ignore[3]==(pawn.Weapon or slot.current) and debug==0)
    calls.queries=calls.queries+1
    if not wall or b.X+radius<wall then return false end
    out.Normal={X=-1,Y=0,Z=0}
    out.ImpactNormal=out.Normal
    out.ImpactPoint={X=wall,Y=b.Y,Z=b.Z}
    out.bStartPenetrating=a.X+radius>wall
    out.Time=out.bStartPenetrating and 0 or (wall-a.X-radius)/(b.X-a.X)
    out.PenetrationDepth=math.max(0,a.X+radius-wall)
    return true
end
function StaticFindObject(name)
    if name:find("BoxTraceSingle") then return end
    if name:find("Default__KismetSystemLibrary") then return lib end
    return obj()
end
function world:SpawnActor(cls)
    local owner,copy=obj(),obj()
    calls.spawns=calls.spawns+1
    calls.visual=copy
    function owner:SetActorEnableCollision(value)assert(value==false)end
    function owner:AddComponentByClass(c,manual,t,defer)
        assert(manual==false and defer==false)
        return copy
    end
    function owner:K2_DestroyActor()
        assert(not copy.visible)
        calls.removed=calls.removed+1
    end
    function owner:K2_SetActorLocationAndRotation(pos,rot,sweep,hit,teleport)
        assert(not sweep and teleport)
        assert(rot.pitch~=nil and rot.pitch==rot.Pitch)
        calls.pos,calls.rot=pos,rot
        calls.draws=calls.draws+1
        return not (broken or stationary)
    end
    function owner:K2_GetActorLocation()
        if stationary then return calls.pos end
        return {X=0,Y=0,Z=0}
    end
    function owner:K2_GetActorRotation()
        if stationary then return {pitch=calls.rot.pitch,Yaw=calls.rot.Yaw+360,Roll=calls.rot.Roll} end
        return {Pitch=calls.rot.Pitch,Yaw=calls.rot.Yaw+360,Roll=calls.rot.Roll}
    end
    function copy:SetVisibility(value)
        if value then assert(self.captureOnly==(not ctx.body.family)) end
        self.visible=value
    end
    function copy:SetVisibleInSceneCaptureOnly(value) self.captureOnly=value end
    function copy:SetSkinnedAssetAndUpdate(a,reinit) assert(a==asset and reinit) end
    function copy:GetNumBones()return 3 end
    if copyOffset then
        if copyHinge then copy.GetBoneName=mesh.GetBoneName end
        function copy:DoesSocketExist(k)return k==keyMuzzle end
        function copy:GetSocketTransform(k,space)
            calls.copySockets=(calls.copySockets or 0)+1
            local t=mesh:GetSocketTransform(k,space)
            if copyHinge and k:ToString()=="Triger" then t.Translation.Y=copyHinge end
            t.Translation.Y=t.Translation.Y+copyOffset
            return t
        end
    end
    for _,k in ipairs({"SetGenerateOverlapEvents","SetCastShadow","SetHiddenInGame","SetSimulatePhysics"}) do
        copy[k]=function(_,value)assert(value==false)end
    end
    function copy:SetMobility(v)assert(v==2)end
    function copy:SetCollisionEnabled(v)assert(v==0)end
    return owner
end
ctx.hide=function(m)
    assert(m==item.WeaponMesh and calls.visual.visible)
    calls.hidden=calls.hidden+1
end
function tick(count)
    local w
    for _=1,count or 1 do
        p.ns=p.ns+math.floor(ctx.dt*1e9)
        w=W.step(ctx)
    end
    return w
end
function near(x,y)assert(math.abs(x-y)<1e-4,tostring(x).." vs "..tostring(y))end
model="WP_BerettaAuto9_C"
P,H,C,CTX,MESH,PAWN=p,pose,calls,ctx,mesh,pawn
print=function(s)log=s end
"""


class Weapon(unittest.TestCase):
    def setUp(self):
        lua = LuaRuntime()
        for name in ("grasp", "support", "prop", "motion", "sweep", "holster", "shoulder", "reload_visual"):
            lua.globals().package.loaded[name] = lua.execute((OLD / (name + ".lua")).read_text(encoding="utf-8"))
        lua.globals().package.loaded.holster_vr = lua.execute((SCRIPTS / "holster_vr.lua").read_bytes())
        for name in ("surface_grip", "grip_fingers"):
            lua.globals().package.loaded[name] = lua.execute((SCRIPTS / (name + ".lua")).read_bytes())
        lua.execute(MOCK)
        lua.globals().W = lua.execute((SCRIPTS / "weapon.lua").read_text(encoding="utf-8"))
        self.run_lua = lua.execute

    def tearDown(self):
        self.run_lua("W.reset();W.reset();assert(C.sourceWrites==0 and C.spawns==C.removed)")

    def test_detached_montage_tracks_the_animated_wrist_only(self):
        self.run_lua(r"""
            local w=assert(tick(2),log)
            local grip={class=model,fit=assert(W.sceneFit("r"))}
            local tx={source=PAWN.Weapon.WeaponMesh}
            W.reset()
            local body={x=230,y=108,z=132}
            function body:DoesSocketExist(name)return name=="hand_r" end
            function body:GetSocketTransform(name,space)
                assert(name=="hand_r" and space==0)
                return {Translation={X=self.x,Y=self.y,Z=self.z},Rotation={X=0,Y=0,Z=0,W=1}}
            end
            local function render()return W.montage(tx,CTX.s,body,"hand_r",grip)end
            assert(render() and C.visual.visible and C.visual.captureOnly)
            local x,y,z=C.pos.X,C.pos.Y,C.pos.Z
            body.x,body.z=body.x+19,body.z-8
            assert(render() and C.spawns==2)
            near(C.pos.X,x+19);near(C.pos.Y,y);near(C.pos.Z,z-8)
            body.x=1200
            assert(not render())
            W.endMontage(tx)
            assert(not tx.model and not C.visual.visible)
            body.x=230
            model="WP_Unrelated_C"
            assert(not render() and C.spawns==2)
        """)

    def test_family_uses_main_pass_and_preserves_equipped_weapon(self):
        self.run_lua(r"""
            P.family=true;CTX.body.family=true
            assert(not tick())
            local w=assert(tick(),log)
            assert(w.held and C.visual.visible and C.visual.captureOnly==false and C.sourceWrites==0)
            assert(tick(25)==w and C.spawns==1)
        """)

    def test_family_moving_weapon_allocation_budget(self):
        self.run_lua(r"""
            local G=require("grasp")
            H.yaw=90
            P.family=true;CTX.body.family=true
            local k=math.sqrt(.5)
            local root={p=H.origin,q={x=0,y=0,z=k,w=k}}
            local function step(i)
                H.right.hand.p.y=9+math.sin(i*.025)
                CTX.tracked={root=root,l=G.place(root,H.left.hand),r=G.place(root,H.right.hand)}
                return tick()
            end
            for i=1,8 do step(i) end
            -- Measure live heap growth across one animated weapon step in
            -- stock Lua 5.4. Leave GC running. Discard sweeps, use the median
            -- to tolerate partial collections and cache growth. Scalar wrist
            -- transforms cost ~10 KiB here vs ~22 KiB with vector temporaries.
            local samples,draws={},C.draws
            for i=1,128 do
                local start=collectgarbage("count")
                local w=step(i)
                local delta=collectgarbage("count")-start
                assert(w.held and w.auto9 and w.side=="r")
                if delta>0 then samples[#samples+1]=delta end
            end
            assert(C.draws-draws>64 and #samples>64,"insufficient moving samples")
            table.sort(samples)
            local median=samples[(#samples+1)//2]
            assert(median<16,("moving Auto-9 median %.2f KiB exceeds budget"):format(median))
        """)

    def test_family_weapon_reuses_world_wrists_without_moving_the_bore(self):
        self.run_lua(r"""
            local G=require("grasp")
            H.yaw=90
            P.family=true;CTX.body.family=true
            local k=math.sqrt(.5)
            local root={p=H.origin,q={x=0,y=0,z=k,w=k}}
            CTX.tracked={root=root,l=G.place(root,H.left.hand),r=G.place(root,H.right.hand)}
            local place=G.place
            G.place=function(parent,target)
                assert(target~=H.left.hand and target~=H.right.hand)
                return place(parent,target)
            end
            assert(not tick())
            local w=assert(tick(),log)
            near(w.palm.p.x,192);near(w.palm.p.y,134);near(w.palm.p.z,132)
            near(w.muzzle.x,192+3.88);near(w.muzzle.y,134+8.33+24)
            near(w.dir.x,0);near(w.dir.y,1)
            assert(tick(25)==w and C.spawns==1 and C.draws==1)
        """)

    def test_primary_uses_world_wrist_and_socket(self):
        self.run_lua(r"""
            H.yaw=90
            assert(not tick())
            local w=assert(tick(),log)
            assert(w.auto9 and w.kind=="pistol" and w.held and w.side=="r" and not w.supported)
            near(w.palm.p.x,192);near(w.palm.p.y,134);near(w.palm.p.z,132)
            near(w.muzzle.x,192+3.88);near(w.muzzle.y,134+8.33+24)
            near(w.dir.x,0);near(w.dir.y,1);near(C.rot.Yaw,0)
            local target=w.target("r",w.palm)
            near(target.p.x,192);near(target.p.y,130)
            assert(w.rightPlan({}).wrap>0)
            assert(tick(100)==w and C.spawns==1 and C.hidden==101 and C.draws==1)
            noWeapon=true
            assert(not tick(12) and C.removed==1)
        """)

    def test_stock_muzzle_correction_does_not_move_grip_or_mirror_the_bore(self):
        self.run_lua(r"""
            local G=require("grasp")
            for _,row in ipairs({
                    {"BerettaAuto9",1.22,32.12,7.41,.01,31.55,7.03},
                    {"SmgUzi",-.02,32.42,7.31,0,34.65,6.96},
                    {"AKM",.08,76.13,7.48,0,71.16,4.66},
                    {"BarrettM82_Sniper",.05,23.18,9.33,.34,126.08,10.08},
                    {"SterlingMk6",0,63.87,6.99,0,43.47,8.43}}) do
                model="WP_"..row[1].."_C"
                muzzlePoint={X=row[2],Y=row[3],Z=row[4]}
                for _,left in ipairs({false,true}) do
                    W.reset()
                    H.yaw=left and -77 or 110
                    P.leftGrip,P.rightGrip=left and 1 or 0,left and 0 or 1
                    local w=assert(tick(4),log)
                    assert(w.side==(left and "l" or "r"))
                    near(w.alt.socket.p.y,row[3])
                    local p=G.relative(w.pose,w.emitter).p
                    near(p.x,row[5]);near(p.y,row[6]);near(p.z,row[7])
                    assert(w.muzzle==w.emitter.p)
                    local original=G.axes(G.place(w.pose,w.alt.socket).q)
                    near(w.dir.x,original.x);near(w.dir.y,original.y);near(w.dir.z,original.z)
                end
            end
            local alternate={p={x=.05,y=119.63,z=9.33}}
            assert(W.bore("WP_BarrettM82_Sniper_C",alternate)==alternate)
        """)

    def test_visible_muzzle_wins_over_equip_animation(self):
        self.run_lua(r"""
            copyOffset=1.5
            H.yaw=90
            local w=assert(tick(2),log)
            near(w.socket.p.y,24);near(w.barrel.p.y,25.5)
            near(w.muzzle.y,134+8.33+25.5)
            assert(w.muzzle==w.emitter.p and tick(60)==w and C.copySockets==1)
            W.reset()
            copyOffset=-24
            w=assert(tick(2),log)
            assert(w.barrel==w.socket)
        """)

    def test_stationary_and_blocked_transform(self):
        self.run_lua(r"""
            stationary=true
            local w=assert(tick(2),log)
            assert(tick(100)==w and C.draws==1 and C.removed==0)
            H.origin.x=202
            assert(tick()==w and C.draws==2)
            stationary,broken=false,true
            H.origin.x=204
            assert(not tick() and C.draws==3 and C.removed==1)
        """)

    def test_sidearm_grip_and_muzzle_bound_on_visible_copy_once(self):
        self.run_lua(r"""
            model,muzzleLength="WP_SigSauer_C",17.89
            copyOffset,copyHinge=0,4.515
            local w=assert(tick(2),log)
            assert(w.alt.pistol and w.alt.gripKey=="triger")
            near(w.alt.landmark.y,copyHinge)
            local n=C.copySockets
            copyHinge=10
            assert(tick(30)==w and C.copySockets==n and C.names==3)
            near(w.alt.landmark.y,4.515)
        """)

    def test_murphy_sig_uses_the_live_dlc_actor_and_measured_police_sig_fit(self):
        self.run_lua(r"""
            local holster=require("holster_vr")
            -- Isolate the weapon fit from the belt draw. The stock mesh
            -- and bone names are those of L04_RetroSnake's MainMesh.
            holster.update=function() end
            local keys={"weapon_root","weapon_body","Weapon_cyngiel","Weapon_zamek",
                "Weapon_magazine","weapon_trigger","Weapon_SheelLock","Weapon_bullet"}
            function MESH:GetNumBones()return #keys end
            function MESH:GetBoneName(i)return {ToString=function()return keys[i+1] end} end
            muzzlePoint={X=-.07,Y=17.89,Z=7.77}
            model="WP_SigSauer_MetaHuman_C"
            assert(not tick(2) and C.spawns==0)
            W.reset()
            CTX.s.murphy=true
            local w=assert(tick(2),log)
            assert(w.murphy and w.nativeClass==model and w.actor==PAWN.Weapon)
            assert(w.class=="WP_SigSauer_C" and not w.auto9 and w.alt.detachable)
            assert(w.kind=="pistol" and w.held and w.side=="r" and w.magazine)
            assert(w.alt.gripKey=="weapon_trigger" and w.alt.bones[4]=="weapon_zamek")
            assert(w.alt.magKey:ToString()=="Weapon_magazine")
            near(w.alt.landmark.y,6.94)
            near(w.barrel.p.y,17.62)
            near(w.barrel.p.z,7.71)
            assert(tick(25)==w and C.spawns==1)
            CTX.s.murphy=false
            assert(not tick(2) and C.removed==1)
        """)

    def test_officer_both_hands_match_stock_sig_wrist_and_pass(self):
        self.run_lua(r"""
            local G=require("grasp")
            model="WP_SigSauer_MetaHuman_C"
            CTX.s.murphy=true
            muzzlePoint={X=-.07,Y=17.89,Z=7.77}
            local function v(x,y,z)return {x=x,y=y,z=z} end
            for _,side in ipairs({"r","l"}) do
                local arm=CTX.digits[side]
                local sign=side=="r" and -1 or 1
                arm.gripPoints={side=side,sign=sign,x=5.1,z=-1.04,
                    handle=v(2.1,sign*3.1,0),trigger=v(13.29,sign*.03,6)}
                arm.digits[1][1]={murphyBrace=true}
            end
            local w=assert(tick(8),log)
            for _,side in ipairs({"r","l"}) do
                local left=side=="r"
                local support=left and "l" or "r"
                local s=left and 1 or -1
                local main=(left and H.right or H.left).hand
                local off=(left and H.left or H.right).hand
                local function move(x,y,z,grip)
                    local p=main.p
                    off.p=v(p.x+x,p.y-s*y,p.z+z)
                    if left then P.leftGrip=grip else P.rightGrip=grip end
                end
                for _,start in ipairs({{4.3,2.5,-10.8},{17.2,2.5,9.9},{3.5,5,-2}}) do
                    local dir=w.dir
                    move(start[1],start[2],start[3],1)
                    assert(tick(18)==w and w.supported and w.contact.brace,log)
                    assert(w.mode=="two magazine "..side and w.side==side)
                    local target=left and w.leftTarget or w.rightTarget
                    local wrist=G.relative(w.pose,target)
                    near(wrist.p.x,s*3.347);near(wrist.p.y,-7.442);near(wrist.p.z,-4.133)
                    local axes=G.axes(wrist.q)
                    assert(axes.y>.99 and axes.up.z>.95 and s*axes.up.x>.27)
                    local plan=(left and w.leftPlan or w.rightPlan)({})
                    assert(plan.gesture=="murphyBrace" and plan.assist==1)
                    local c=w.contact
                    local plate=G.place(w.magazine[side],{p=v(0,0,-w.magazine.spec.tip),q=main.q}).p
                    near(c.center.x,plate.x);near(c.center.y,plate.y);near(c.center.z,plate.z)
                    move(-12,19,-20,1)
                    assert(tick(5)==w and w.contact==c)
                    near(w.dir.x,dir.x);near(w.dir.y,dir.y);near(w.dir.z,dir.z)
                    move(-12,19,-20,0)
                    assert(tick(4)==w and not w.supported)
                end
                -- A deliberate reach over the rear leaves the slide free.
                move(5,2,10,1)
                assert(tick(8)==w and not w.supported and w.side==side)
                move(5,2,10,0);tick(3)
                move(3,3,-11,1);tick(18)
                assert(w.supported and w.contact.brace)
                move(0,4.6,0,1)
                if left then P.rightGrip=0 else P.leftGrip=0 end
                assert(tick(18)==w and w.side==support and not w.carry and not w.supported,log)
            end
            assert(C.spawns==1)
        """)

    def test_murphy_pass_from_wrap_without_reaching_through_the_other_controller(self):
        self.run_lua(r"""
            local G=require("grasp")
            model="WP_SigSauer_MetaHuman_C"
            CTX.s.murphy=true
            muzzlePoint={X=-.07,Y=17.89,Z=7.77}
            local w=assert(tick(8),log)
            for _,rate in ipairs({45,72,120}) do
                CTX.dt=1/rate
                for _,start in ipairs({{-1.5,7,0},{3,6,-11},{17,4,8}}) do
                    for _,primary in ipairs({"r","l"}) do
                        local r=primary=="r"
                        local second=r and "l" or "r"
                        local lead=(r and H.right or H.left).hand.p
                        local receiving=(r and H.left or H.right).hand
                        receiving.p={x=lead.x+start[1],y=lead.y+(r and -1 or 1)*start[2],z=lead.z+start[3]}
                        P.leftGrip,P.rightGrip=1,1
                        assert(tick(math.ceil(rate*.2))==w and w.side==primary and w.contact.brace)
                        local prior=w.pose
                        local wrist=r and w.leftTarget or w.rightTarget
                        if r then P.rightGrip=0 else P.leftGrip=0 end
                        assert(tick()==w and w.held and w.side==second and w.alt.receiving)
                        local delta=G.relative(prior,w.pose).p
                        assert(delta.x^2+delta.y^2+delta.z^2<3^2)
                        local jump=G.relative(wrist,r and w.leftTarget or w.rightTarget).p
                        assert(jump.x^2+jump.y^2+jump.z^2<3.5^2)
                        local plan=(r and w.leftPlan or w.rightPlan)({})
                        assert(plan.gesture=="murphyBrace" and plan.assist>.85)
                        assert(not w.carry and not w.contact and not w.supported)
                        assert(tick(math.ceil(rate*.2))==w and w.side==second and not w.alt.receiving)
                        assert(not (r and w.leftPlan or w.rightPlan)({}).gesture)
                        local pivot=G.place(w.pose,{p=w.alt.landmark,q=w.pose.q})
                        local pad=G.relative(w.palm,pivot).p
                        local target=r and w.alt.leftPad or w.alt.pad
                        near(pad.x,target.x);near(pad.y,target.y);near(pad.z,target.z)
                    end
                end
            end
            assert(C.spawns==1)
        """)

    def test_murphy_blocked_or_remote_hand_does_not_take_trigger(self):
        for wall in (False, True):
            self.run_lua("block=" + str(wall).lower() + r"""
                model="WP_SigSauer_MetaHuman_C"
                CTX.s.murphy=true
                muzzlePoint={X=-.07,Y=17.89,Z=7.77}
                local w=assert(tick(8),log)
                H.left.hand.p={x=33,y=2,z=111}
                P.leftGrip=1
                assert(tick(20)==w and w.contact.brace)
                if block then w.clear=function()return false end
                else H.left.hand.p.y=-24 end
                P.rightGrip=0
                assert(tick()==w and w.carry and not w.alt.receiving)
                W.reset()
                P.leftGrip,P.rightGrip=0,1
            """)

    def test_small_tremor_is_filtered_but_direction_changes_and_tracking_resets_are_immediate(self):
        self.run_lua(r"""
            local G=require("grasp")
            model,muzzleLength="WP_SigSauer_C",17.89
            for _,rate in ipairs({72,120}) do
                for _,id in ipairs({"r","l"}) do
                    W.reset()
                    CTX.dt=1/rate
                    P.rightGrip,P.leftGrip=id=="r" and 1 or 0,id=="l" and 1 or 0
                    local hand=(id=="r" and H.right or H.left).hand
                    hand.p.x=30
                    hand.q={x=0,y=0,z=0,w=1}
                    local w=assert(tick(4),log)
                    assert(w.side==id)
                    for i=1,36 do
                        -- Smooth only the tremor, leaving walking velocity intact.
                        H.origin.x=H.origin.x+3
                        local sign=i%2==0 and 1 or -1
                        local angle=math.rad(.2*sign)*.5
                        hand.p.x=30+.1*sign
                        hand.q={x=0,y=0,z=math.sin(angle),w=math.cos(angle)}
                        assert(tick()==w and w.steady)
                        near(w[id].p.x,H.origin.x+hand.p.x+4*math.cos(2*angle))
                        assert(math.abs(w.palm.p.x-H.origin.x-34)<.043)
                        assert(math.abs(w.dir.y)<math.rad(.085))
                        local t=id=="r" and w.rightTarget or w.leftTarget
                        local goal=w.target(id,w.palm)
                        near(t.p.x,goal.p.x);near(t.q.z,goal.q.z)
                        local front=G.place(w.pose,w.barrel)
                        near(front.p.x,w.muzzle.x);near(G.axes(front.q).y,w.dir.y)
                    end
                    hand.p.x=37
                    hand.q={x=0,y=0,z=.6,w=.8}
                    assert(tick()==w and not w.steady)
                    near(w.palm.p.x,w[id].p.x);near(w.palm.q.z,.6)
                    W.suspend()
                    hand.p.x=37.12
                    assert(tick()==w and not w.steady)
                    near(w.palm.p.x,w[id].p.x)
                end
            end
        """)

    def test_chest_lean_does_not_drag_still_grips_or_muzzle(self):
        self.run_lua(r"""
            local G=require("grasp")
            local function yaw(a)
                return {x=0,y=0,z=math.sin(math.rad(a)*.5),w=math.cos(math.rad(a)*.5)}
            end
            local function same(a,b)
                near(a.x,b.x);near(a.y,b.y);near(a.z,b.z)
            end
            local s=CTX.s
            s.yaw=0
            local w=assert(tick(4),log)
            H.left.hand.p={x=30,y=5,z=112}
            local localL,localR=H.left.hand,H.right.hand
            for _,both in ipairs({false,true}) do
                P.leftGrip=both and 1 or 0
                assert(tick(22)==w and w.supported==both)
                local muzzle=w.muzzle
                local dir=w.dir
                for i=1,36 do
                    local shift=i%2==1 and 1 or -1
                    local turn=.35*shift
                    -- Walking while the headset and chest oscillate
                    -- independently of two stationary tracked grips.
                    s.x=s.x+2
                    local player={p={x=s.x,y=s.y,z=10},q=yaw(s.yaw)}
                    H.origin={x=s.x+.15*shift,y=s.y,z=10+.1*shift}
                    H.yaw=turn
                    local chest={p=H.origin,q=yaw(turn)}
                    H.left.hand=G.relative(chest,G.place(player,localL))
                    H.right.hand=G.relative(chest,G.place(player,localR))
                    assert(tick()==w and w.supported==both)
                    near(w.muzzle.x,muzzle.x+i*2)
                    near(w.muzzle.y,muzzle.y);near(w.muzzle.z,muzzle.z)
                    same(w.dir,dir)
                    local shot=G.place(w.pose,w.barrel)
                    same(shot.p,w.emitter.p);same(G.axes(shot.q),w.dir)
                    if both then
                        local c=w.contact
                        local brace=G.place(w.leftTarget,w.forward.l)
                        same(G.place(brace,{p=c.pad,q=c.q}).p,G.place(w.palm,{p=c.center,q=c.q}).p)
                        same(w.rightTarget.p,G.place(player,localR).p)
                    end
                end
            end
            w.shots=1
            assert(tick()==w and w.dir.z>0 and w.rightTarget and w.leftTarget)
        """)

    def test_fist_or_occupied_grip_cannot_claim_pending_or_distant_weapon(self):
        self.run_lua(r"""
            model="WP_AKM_C"
            for _,block in ipairs({"r",true,"fist"}) do
                W.reset()
                CTX.blockDraw=block
                P.rightTrigger=block=="fist" and .85 or 0
                P.rightGrip=1
                assert(not tick(4))
                CTX.blockDraw=nil
                P.rightTrigger=0
                assert(not tick(6))
                P.rightGrip=0;tick()
                P.rightGrip=1
                local w=assert(tick(),log)
                assert(w.held and w.side=="r")
                P.rightGrip=0;tick(200)
                assert(w.sim.rest>0 and w.sim.age>1.2)
                P.rightGrip=1;tick(5)
                assert(w.sim.mode=="free" and not w.held)
            end
            W.reset()
            P.rightGrip=0;tick(204)
            P.rightGrip=1
            assert(not tick(5))
        """)

    def test_regrip_after_pump_only_braces(self):
        self.run_lua(r"""
            model="WP_Mossberg_C"
            local w=assert(tick(3),log)
            H.left.hand.p={x=67,y=4,z=123}
            w.reloadHand="l"
            P.leftGrip=1;tick(20)
            assert(not w.supported and w.side=="r")
            w.reloadHand=nil
            assert(tick()==w and not w.supported)
            w.regrip="l"
            assert(tick()==w and w.supported and w.side=="r")
            w.regrip=nil
            assert(tick(3)==w and w.supported)
        """)

    def test_akm_fore_end_and_handoff(self):
        self.run_lua(r"""
            model="WP_AKM_C"
            local w=assert(tick(3),log)
            assert(w.kind=="rifle" and w.alt.gripKey=="triger" and C.names==3)
            assert(w.alt.anchor=="mesh" and w.alt.magKey:ToString()=="Magazine")
            P.leftGrip=1
            H.left.hand.p={x=65,y=4,z=123}
            assert(tick(10)==w)
            assert(w.supported and w.leftTarget and w.rightTarget and w.side=="r",log)
            local plan=w.leftPlan({})
            assert(plan.gesture==w.alt.forePose and plan.assist==1)
            w.reloadHand="l"
            assert(tick()==w and not w.supported and not w.leftTarget)
            w.reloadHand=nil
            P.leftGrip=0
            tick()
            H.left.hand.p={x=32,y=4,z=122}
            P.leftGrip=1
            assert(tick()==w and w.side=="l" and w.alt.receiving and w.leftTarget)
            assert(C.names==3)
        """)

    def test_lost_left_pose_releases_brace_until_both_buttons_return_to_neutral(self):
        self.run_lua(r"""
            model="WP_AKM_C"
            local w=assert(tick(3),log)
            H.left.hand.p={x=65,y=4,z=123}
            P.leftGrip=1
            assert(tick(10)==w and w.supported and w.leftTarget)
            P.leftLost,P.leftTrigger=true,1
            H.left.hand.p={x=32,y=4,z=122}
            assert(tick(4)==w and w.held and w.side=="r" and not w.supported)
            assert(w.l.reserved and not w.l.grip and w.l.index==0 and not w.leftTarget and not w.leftPlan)
            P.leftLost=nil
            assert(tick()==w and w.leftBlocked and w.side=="r")
            H.left.hand.p={x=65,y=4,z=123}
            P.leftGrip=0
            assert(tick()==w and w.leftBlocked)
            P.leftTrigger=0
            assert(tick()==w and not w.leftBlocked)
            P.leftGrip=1
            assert(tick(10)==w and w.supported and w.leftTarget and w.side=="r")
        """)

    def test_tap_tracks_hand_without_rotating_muzzle_or_persisting_on_release(self):
        self.run_lua(r"""
            local w=assert(tick(6),log)
            local p,dir=w.palm.p,w.dir
            w.tap={x=0,y=.8,z=0,side="r"}
            assert(tick()==w and w.rightTarget and w.held)
            near(w.palm.p.y,p.y+.8)
            near(w.dir.x,dir.x);near(w.dir.y,dir.y);near(w.dir.z,dir.z)
            assert(tick(20)==w and not w.tap)
            near(w.palm.p.y,p.y)
            w.tap={x=0,y=.8,z=0,side="r"}
            P.rightTrigger=1
            assert(tick()==w and not w.tap)
            near(w.palm.p.y,p.y)
            P.rightTrigger=0
            w.tap={x=0,y=.8,z=0,side="r"}
            P.rightGrip=0
            assert(tick()==w and not w.tap and not w.held)
        """)

    def test_brace_throw_and_recapture(self):
        self.run_lua(r"""
            local w=assert(tick(2),log)
            H.left.hand.p={x=30,y=5,z=112}
            P.leftGrip=1
            assert(tick(12)==w and w.supported and w.leftTarget and w.leftPlan({}).gesture=="cup")
            P.leftGrip=0
            tick(2)
            for i=1,8 do H.right.hand.p.x=H.right.hand.p.x+2;tick() end
            P.rightGrip=0
            assert(tick()==w and not w.held and w.sim.mode=="free" and w.sim.v.x>100)
            local start=w.palm.p.z
            assert(tick()==w and w.palm.p.z<start)
            H.left.hand.p={x=w.palm.p.x-204,y=w.palm.p.y-100,z=w.palm.p.z-10}
            P.leftGrip=1
            assert(tick()==w and w.held and w.side=="l")
            P.preview=false
            assert(not tick() and C.removed==1)
        """)

    def test_auto9_queue_and_trigger_pivot(self):
        self.run_lua(r"""
            P.preview,P.armInput=false,true
            local w=assert(tick(3),log)
            P.turn=1
            assert(tick()==w and w.spinning,log)
            P.turn=nil
            tick(10)
            assert(w.dir.z<-.5 and not w.rightTarget and w.rightPlan({}).gesture=="twirl",log)
            for i=1,10 do P.turn=-1;tick() end
            P.turn=nil
            assert(#w.rotation.turns==6)
            tick(38)
            assert(w.dir.z>.5)
            tick(290)
            assert(not w.spinning and not w.rotation)
            near(w.dir.z,0)
            P.turn=-1
            assert(tick()==w and w.spinning)
            P.rightGrip,P.turn=0,nil
            assert(tick()==w and not w.spinning and w.sim.mode=="free")
        """)

    def test_wall_and_stall(self):
        self.run_lua(r"""
            local w=assert(tick(2),log)
            wall=w.muzzle.x+6
            H.right.hand.p.x=H.right.hand.p.x+10
            assert(tick()==w and w.blocked and C.queries>0 and w.rightTarget,log)
            assert(w.muzzle.x<wall and w.rightTarget.p.x<240)
            CTX.dt=.1
            assert(tick()==w and w.held and w.side=="r" and w.muzzle.x<wall)
            wall=nil
            CTX.dt=.01
            assert(tick(18)==w and w.held and not w.blocked)
        """)

    def test_empty_slot_getter_does_not_delay_a_new_weapon(self):
        self.run_lua(r"""
            local slot,gun=PAWN.WeaponComponent,PAWN.Weapon
            PAWN.Weapon=nil
            function slot:GetCurrentWeapon(placeholder)
                assert(placeholder==false)
                return self.current
            end
            assert(not tick(5) and not log)
            slot.current=gun
            local w=assert(tick(2),log)
            assert(w.actor==gun and w.held and w.cast and C.spawns==1)
            PAWN.Weapon=gun
            assert(tick()==w and C.removed==0)
        """)

    def test_late_packet_uses_current_wrist_without_inventing_a_throw(self):
        self.run_lua(r"""
            local w=assert(tick(4),log)
            local first=w.palm.p.x
            CTX.dt=.1
            H.right.hand.p.x=H.right.hand.p.x+12
            assert(tick()==w and w.held and w.side=="r",log)
            near(w.palm.p.x,first+12)
            H.right.hand.p.x=H.right.hand.p.x+20
            P.rightGrip=0
            assert(tick()==w and w.sim.mode=="free" and not w.held)
            near(w.sim.v.x,0)
            local z=w.palm.p.z
            assert(tick()==w and w.sim.mode=="free" and w.palm.p.z<z)
            CTX.dt=.18
            assert(not tick() and C.removed==1)
        """)

    def test_confirmed_shot_recoil(self):
        self.run_lua(r"""
            local w=assert(tick(2),log)
            P.rightTrigger=1
            tick(6)
            near(w.dir.z,0)
            local hand=H.right.hand.p
            w.shots=1
            tick(2)
            local solo=w.dir.z
            assert(w.shots==0 and solo>.012 and solo<.018 and w.rightTarget)
            assert(w.palm.p.x<w.r.p.x and w.rightTarget.p.x<200+hand.x)
            near(H.right.hand.p.x,30)
            near(w.dir.y,0)
            near(w.muzzle.z,w.pose.p.z+24*w.dir.z)
            tick(26)
            near(w.dir.z,0)
            near(w.palm.p.x,w.r.p.x)
            H.left.hand.p={x=30,y=5,z=112}
            P.leftGrip=1
            tick(14)
            assert(w.supported)
            w.shots=1
            tick(2)
            assert(w.dir.z>0 and w.dir.z<.6*solo)
            for i=1,20 do
                w.shots=3
                tick()
                assert(w.dir.z<=math.sin(math.rad(2.25))+.00001)
                near(w.dir.y,0)
            end
            tick(32)
            near(w.dir.z,0)
            near(w.palm.p.x,w.r.p.x)
        """)

    def test_asset_change_and_failsafe(self):
        self.run_lua(r"""
            assert(tick(2),log)
            MESH.bHiddenInGame=true
            assert(not tick() and C.removed==1)
            MESH.bHiddenInGame=false
            missing=true
            assert(not tick(3) and C.spawns==1)
            missing,broken=false,true
            assert(not tick(110) and C.removed==2 and C.hidden==1)
        """)

    def test_unarmed_and_no_grip(self):
        self.run_lua(r"""
            P.preview=false
            assert(not tick(2))
            P.armInput,P.rightGrip=true,0
            assert(not tick(3))
            model="WP_NoWeapon_C"
            P.rightGrip=1
            assert(not tick(4) and C.spawns==0)
        """)

    def test_inserted_magazine_support_and_button_release(self):
        self.run_lua(r"""
            local G,S=require("grasp"),require("support")
            local models={"WP_BerettaAuto9_C"}
            local detachable={spare=true,short=true,long=true,curved=true,box=true}
            for name,profile in pairs(S.profiles) do
                if detachable[profile.token] then models[#models+1]=name end
            end
            assert(#models>=19)
            for _,name in ipairs(models) do
                for _,side in ipairs({"r","l"}) do
                    W.reset()
                    model=name
                    local profile=S.profiles[name]
                    muzzleLength=profile and profile.mount and profile.mount.muzzle
                    local left=side=="l"
                    local main,off=left and H.left or H.right,left and H.right or H.left
                    main.hand.p={x=30,y=left and -8 or 8,z=122}
                    off.hand.p={x=0,y=0,z=100}
                    P.leftGrip,P.rightGrip=left and 1 or 0,left and 0 or 1
                    local w=assert(tick(3),name..tostring(log))
                    local m=assert(w.magazine,name)
                    local finger=left and "r" or "l"
                    local pt=G.place(m[side],{p={x=0,y=0,z=-m.spec.tip*.84},q=w.palm.q})
                    if w.alt.cup then
                        local plate=G.relative(w.alt.fit,{p=w.alt.cup.p,q=w.alt.cup[finger]})
                        pt=S.world(w.alt,G,{p={x=0,y=0,z=0},q=w.palm.q},side)
                        pt=G.place(pt,plate)
                    end
                    local offPalm=G.place(w.palm,pt)
                    off.hand.p=G.relative({p=H.origin,q=w.palm.q},w.target(finger,offPalm)).p
                    local c=assert(w:probeMagazine(w.palm,finger,offPalm,side),name..side)
                    assert(c.magazine and (c.magPose or c.face=="cup"))
                    P.leftGrip,P.rightGrip=1,1
                    assert(tick(12)==w and w.supported and w.contact and w.contact.magazine,name..side..tostring(log))
                    assert(w.mode=="two magazine "..side)
                    c=w.contact
                    local palm=G.place(left and w.rightTarget or w.leftTarget,w.forward[finger])
                    local actual=G.place(palm,{p=c.pad,q=c.q}).p
                    local expected=G.place(w.palm,{p=c.center,q=c.q}).p
                    near(actual.x,expected.x);near(actual.y,expected.y);near(actual.z,expected.z)
                    P.b=true
                    assert(tick()==w and not w.contact and not w.supported and not w.probeMagazine)
                    P.b=false
                    w.noMagazine=true
                    assert(tick(4)==w and not w.probeMagazine and not w.contact and not w.supported)
                    w.noMagazine=false
                    assert(tick()==w and w.probeMagazine)
                end
            end
        """)

    def test_surface_contacts_all_profiles_both_hands(self):
        self.run_lua(r"""
            local G,S=require("grasp"),require("support")
            local n=0
            for name,profile in pairs(S.profiles) do
                for _,side in ipairs({"r","l"}) do
                    W.reset()
                    model=name
                    muzzleLength=profile.mount and profile.mount.muzzle
                    local left=side=="l"
                    local main,off=left and H.left or H.right,left and H.right or H.left
                    main.hand.p={x=30,y=left and -8 or 8,z=122}
                    off.hand.p={x=0,y=0,z=100}
                    P.leftGrip,P.rightGrip=left and 1 or 0,left and 0 or 1
                    local w=assert(tick(3),name..tostring(log))
                    assert(w.side==side and not w.supported,name)
                    if profile.mount and profile.mount.axis then assert(w.alt.axis==profile.mount.axis,name) end
                    local a=w.alt
                    local y=a.hull[1].y
                    if left then y=y+((a.leftFit and a.leftFit.p.y or -a.fit.p.y)-a.fit.p.y) end
                    local sign=left and 1 or -1
                    off.hand.p={x=30+math.min(a.span-4,38),y=main.hand.p.y+y+sign*7,z=122+a.hull[1].z}
                    P.leftGrip,P.rightGrip=1,1
                    assert(tick(12)==w and w.supported and w.contact,name..tostring(log))
                    local c=w.contact
                    local target=left and w.rightTarget or w.leftTarget
                    local palm=G.place(target,w.forward[c.side])
                    local actual=G.place(palm,{p=c.pad,q=c.q}).p
                    local expected=G.place(w.palm,{p=c.center,q=c.q}).p
                    near(actual.x,expected.x);near(actual.y,expected.y);near(actual.z,expected.z)
                    assert(c.side~=side and w.side==side and not w.carry,name)
                    n=n+1
                end
            end
            assert(n>=56,n)
        """)

    def test_opening_support_palm_follows_controller_without_steering(self):
        self.run_lua(r"""
            local S,G=require("support"),require("grasp")
            local models={"WP_BerettaAuto9_C","WP_SigSauer_MetaHuman_C"}
            for name in pairs(S.profiles) do models[#models+1]=name end
            for _,name in ipairs(models) do
                for _,side in ipairs({"r","l"}) do
                    W.reset()
                    model=name
                    CTX.s.murphy=name=="WP_SigSauer_MetaHuman_C"
                    muzzlePoint=CTX.s.murphy and {X=-.07,Y=17.89,Z=7.77} or nil
                    local profile=S.profiles[name]
                    muzzleLength=profile and profile.mount and profile.mount.muzzle
                    local left=side=="l"
                    local main,off=left and H.left or H.right,left and H.right or H.left
                    main.hand.p={x=30,y=left and -8 or 8,z=122}
                    off.hand.p={x=0,y=0,z=100}
                    P.leftGrip,P.rightGrip=left and 1 or 0,left and 0 or 1
                    local w=assert(tick(4),name..tostring(log))
                    local a=w.alt
                    local y=a.hull[1].y
                    if left then y=y+((a.leftFit and a.leftFit.p.y or -a.fit.p.y)-a.fit.p.y) end
                    local sign=left and 1 or -1
                    off.hand.p={x=30+math.min(a.span-4,38),y=main.hand.p.y+y+sign*7,z=122+a.hull[1].z}
                    if CTX.s.murphy then off.hand.p={x=34,y=main.hand.p.y+sign*4,z=112} end
                    P.leftGrip,P.rightGrip=1,1
                    assert(tick(18)==w and w.supported and w.contact,name..tostring(log))
                    local id=w.contact.side
                    local previous=G.relative(w[id],w.contact.solved)
                    local arm=CTX.digits[id]
                    arm.gesture,arm.assist="oldBrace",.92
                    if left then P.rightGrip=0 else P.leftGrip=0 end
                    local previousWeight=1
                    for i=1,7 do
                        off.hand.p.x=off.hand.p.x-1
                        assert(tick()==w and w.held and w.side==side and not w.supported and not w.contact)
                        local out=assert(w.outgoing,name)
                        assert(out.side==id and out.weight<previousWeight)
                        local pt=G.relative(w[id],G.place(out.target,w.forward[id]))
                        near(pt.p.x,previous.p.x*out.weight)
                        near(pt.p.y,previous.p.y*out.weight)
                        near(pt.p.z,previous.p.z*out.weight)
                        local plan={}
                        local result=(left and w.rightPlan or w.leftPlan)(plan)
                        assert(not plan.gesture and result.gesture=="oldBrace")
                        near(result.assist,.92*out.weight)
                        previousWeight=out.weight
                    end
                    assert(tick()==w and not w.outgoing)
                end
            end
        """)

    def test_steering_eases_around_crossed_wrists(self):
        self.run_lua(r"""
            model="WP_AKM_C"
            local w=assert(tick(3),log)
            H.left.hand.p={x=70,y=4,z=123}
            P.leftGrip=1
            tick(12)
            local c=w.contact
            local last
            for deg=0,150,2 do
                local a=math.rad(deg)
                H.left.hand.p.x=30+40*math.cos(a)+4*math.sin(a)
                H.left.hand.p.y=8+40*math.sin(a)-4*math.cos(a)
                assert(tick()==w and w.supported and w.contact==c)
                local dir=w.dir
                if last then assert(dir.x*last.x+dir.y*last.y+dir.z*last.z>math.cos(math.rad(10)),deg) end
                last=dir
            end
            P.leftGrip=0
            tick(2)
            P.leftLost=true
            assert(tick()==w and not w.outgoing and not w.leftTarget)
        """)

    def test_two_thumb_directions_locked_to_one_pump_contact(self):
        self.run_lua(r"""
            local S,G,F=require("support"),require("grasp"),require("surface_grip")
            model="WP_Mossberg_C"
            muzzleLength=S.profiles[model].mount.muzzle
            local w=assert(tick(3),log)
            local p=w.alt.contact
            local function grasp(q)
                local hand=G.place(w.palm,{p=p,q=q})
                local c=assert(F.pump(w,hand,"l"))
                local a=c.q
                assert(math.abs(a.x*q.x+a.y*q.y+a.z*q.z+a.w*q.w)>.998)
                return c
            end
            local c=grasp({x=.5,y=.5,z=.5,w=.5})
            local d=grasp({x=-.5,y=-.5,z=.5,w=.5})
            local f=grasp({x=.5,y=.5,z=-.5,w=-.5})
            near(c.center.x,d.center.x);near(c.center.y,d.center.y);near(c.center.z,d.center.z)
            near(d.q.x,f.q.x);near(d.q.y,f.q.y);near(d.q.z,f.q.z)
            w.contact=c
            local hand=G.place(w.palm,{p=p,q=d.q})
            w.l=hand
            local target=F.target(w,w.palm,.125)
            local localPalm=G.relative(w.palm,target)
            near(localPalm.q.x,c.q.x)
            local pad=G.place(localPalm,{p=c.pad,q=c.q}).p
            near(pad.x,c.center.x);near(pad.y,c.center.y);near(pad.z,c.center.z)
        """)

    def test_mount_orientations_and_pump_motion(self):
        self.run_lua(r"""
            local S=require("support")
            for _,name in ipairs({"WP_SteyrAUG_C","WP_MossbergBullpup_C","WP_Minigun_C","WP_Cryo_C","WP_Mossberg_C"}) do
                W.reset()
                model=name
                muzzleLength=S.profiles[name].mount.muzzle
                P.leftGrip=0
                local w=assert(tick(3),log)
                local a=w.alt
                local p=a.contact
                H.left.hand.p={x=30+p.x,y=8+p.y-3,z=122+p.z+(a.axis=="upper" and 7 or -4)}
                P.leftGrip=1
                assert(tick(10)==w and w.supported and w.contact,name..log)
                local c=w.contact
                if a.axis=="vertical" or a.axis=="angled" then
                    assert(c.face=="vertical" and c.q.w>.97,name)
                elseif a.axis=="upper" then
                    assert(c.face=="upper",name)
                else
                    assert(a.shotgun and c.face=="under",name)
                    local before=w.leftTarget.p.x
                    a.shift=7
                    tick()
                    near(w.leftTarget.p.x,before-7)
                end
            end
        """)

    def test_barrel_stock_roll_and_regrip(self):
        self.run_lua(r"""
            model="WP_AKM_C"
            local w=assert(tick(3),log)
            local a=w.alt
            local function reach(x,y,z,face)
                P.leftGrip=0;tick(2)
                H.left.hand.p={x=30+x,y=8+a.hull[1].y+y,z=122+a.hull[1].z+z}
                P.leftGrip=1
                assert(tick(12)==w and w.supported and w.contact,log)
                assert(w.contact.face==face,w.contact.face.." vs "..face)
                near(w.contact.center.x,x)
                return w.contact
            end
            reach(-18,1,6,"upper")
            reach(a.span-5,-8,0,"side")
            reach(a.span-5,8,0,"side")
            reach(36,0,-8,"under") -- clear of the AK magazine at x=18
            local c=reach(48,1,7,"upper")
            near(w.dir.y,0)
            H.left.hand.p.y=H.left.hand.p.y+9
            tick()
            assert(w.dir.y>.13 and w.contact==c)
            H.left.hand.p.y=H.left.hand.p.y-9
            tick()
            near(w.dir.y,0)
            local axis={x=math.sqrt(.5),y=0,z=0,w=math.sqrt(.5)}
            H.right.hand.q=axis
            tick()
            assert(w.contact==c and w.supported)
            H.left.hand.p.x=H.left.hand.p.x+70
            tick()
            assert(w.supported and w.contact==c)
            H.left.hand.p.x=H.left.hand.p.x-70
            tick(10)
            assert(w.supported and w.contact==c)
            P.leftGrip=0;tick()
            assert(not w.supported and not w.contact)
        """)

    def test_carry_and_retake_handle_without_snap(self):
        self.run_lua(r"""
            model="WP_AKM_C"
            local w=assert(tick(3),log)
            H.left.hand.p={x=70,y=4,z=123}
            P.leftGrip=1
            tick(10)
            local p,c=w.pose.p,w.contact
            P.rightGrip=0
            assert(tick()==w and w.held and w.side=="l" and not w.supported and w.carry)
            near(w.pose.p.x,p.x);near(w.pose.p.y,p.y);near(w.pose.p.z,p.z)
            assert(w.leftTarget and not w.rightTarget and w.contact==c)
            H.left.hand.p.y=H.left.hand.p.y-12
            tick()
            near(w.pose.p.y,p.y-12)
            H.right.hand.p.y=H.right.hand.p.y-12
            P.rightGrip=1
            tick()
            assert(w.side=="r" and not w.carry and w.alt.receiving)
            near(w.pose.p.x,p.x);near(w.pose.p.y,p.y-12)
            tick(14)
            assert(w.side=="r" and w.held and not w.alt.receiving)
            assert(w.supported and w.contact and w.contact.side=="l")
        """)

    def test_steering_release_keeps_live_primary(self):
        self.run_lua(r"""
            model="WP_AKM_C"
            local w=assert(tick(3),log)
            H.left.hand.p={x=70,y=4,z=123}
            P.leftGrip=1
            tick(10)
            H.left.hand.p.y=19
            tick(3)
            local turn=w.dir.y
            assert(turn>.3)
            P.leftGrip=0
            H.right.hand.p.x=36
            assert(tick()==w and w.relax and w.rightTarget and not w.supported)
            assert(w.dir.y<turn and w.dir.y>.9*turn)
            near(w.palm.p.x,w.r.p.x)
            tick(8)
            near(w.dir.y,0)
            assert(not w.relax)
        """)

    def test_catch_then_swap_firing_side(self):
        self.run_lua(r"""
            local G=require("grasp")
            model="WP_AKM_C"
            local w=assert(tick(4),log)
            P.rightGrip=0;tick(3)
            assert(w.sim.mode=="free")
            H.right.hand.p={x=w.palm.p.x-204+49,y=w.palm.p.y-96,z=w.palm.p.z-5}
            P.rightGrip=1;tick(12)
            assert(w.carry and w.side=="r")
            local contact=G.relative(w.pose,w.rightTarget).p
            H.left.hand.p={x=w.palm.p.x-204,y=w.palm.p.y-96,z=w.palm.p.z-10}
            P.leftGrip=1
            for i=1,16 do
                tick()
                assert(w.side=="l" and w.supported and w.rightTarget,log)
                local p=G.relative(w.pose,w.rightTarget).p
                near(p.x,contact.x);near(p.y,contact.y);near(p.z,contact.z)
            end
        """)

    def test_catch_at_far_end_and_throw(self):
        self.run_lua(r"""
            model="WP_AKM_C"
            local w=assert(tick(4),log)
            P.rightGrip=0;tick(3)
            assert(w.sim.mode=="free")
            H.left.hand.p={x=w.palm.p.x-204+49,y=w.palm.p.y-106,z=w.palm.p.z-5}
            P.leftGrip=1
            local p=w.pose.p
            tick()
            assert(w.carry and w.side=="l" and w.held and not w.supported)
            near(w.pose.p.x,p.x)
            tick(9)
            for i=1,7 do H.left.hand.p.x=H.left.hand.p.x+2;tick() end
            P.leftGrip=0
            tick()
            assert(not w.held and not w.contact and not w.carry and w.sim.v.x>100)
        """)

    def test_no_contact_through_wall_or_during_reload(self):
        self.run_lua(r"""
            model="WP_AKM_C"
            local w=assert(tick(4),log)
            H.left.hand.p={x=69,y=2,z=127}
            local checks=0
            w.clear=function(a,b) checks=checks+1;return false end
            P.leftGrip=1;tick(24)
            assert(not w.supported and checks>0)
            w.clear=nil;tick(3)
            assert(not w.supported)
            P.leftGrip=0;tick()
            w.reloadHand="l"
            P.leftGrip=1;tick(3)
            assert(not w.supported)
        """)


if __name__ == "__main__":
    unittest.main()
