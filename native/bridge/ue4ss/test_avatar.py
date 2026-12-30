"""Poseable mesh lifecycle and BND2 layout. No game, headset, UE4SS or file exports."""
from pathlib import Path
import unittest

from lupa.lua54 import LuaRuntime

SCRIPTS = Path(__file__).parent / "RCVRStereo/Scripts"
AVATAR = (SCRIPTS / "avatar.lua").read_text(encoding="utf-8")
STREAM = (SCRIPTS / "stream.lua").read_text(encoding="utf-8")
COMMON = SCRIPTS.parents[4] / "src/rcvr"
GRASP = (COMMON / "grasp.lua").read_text(encoding="utf-8")
GAIT = (COMMON / "gait.lua").read_text(encoding="utf-8")
POSE = (COMMON / "pose.lua").read_text(encoding="utf-8")

MOCK = r"""
return function(source, wire, case, grasp, gait, mathPose)
    local stream=assert(load(wire,"stream","t",{string=string,table=table,ipairs=ipairs}))()
    local calls={lookup=0, spawn=0, destroy=0, moved=0, written=0, hide=0, restore=0, illegal=0}
    local function forbidden()
        calls.illegal=calls.illegal+1
        error("native actor or global changed")
    end
    local function readonly(fields)
        return setmetatable({}, {__newindex=forbidden, __index=fields})
    end
    local function live() return true end
    local function object() return {IsValid=live,GetAddress=function(self)return self end} end
    local murphy=case:match("^murphy")~=nil
    local family=case:find("family",1,true)~=nil
    local handoff=case:find("handoff",1,true)~=nil
    local walk=case=="walk" or case=="walk_error" or murphy
    local curls=case=="digits" or murphy
    local ankle=murphy and 13.5 or 8
    local asset, playerMesh = readonly({IsValid=live}), readonly({IsValid=live})
    local lowerAsset,lower=readonly({IsValid=live}),object()
    local root={X=1,Y=2,Z=92}
    local function getRoot() calls.sampled=(calls.sampled or 0)+1;return root end
    local native={Mesh=case~="no_source" and playerMesh or nil, IsValid=live,K2_GetActorLocation=getRoot}
    function native:GetAddress()return self end
    local pawn=readonly(native)
    local pc=object()
    pc.Pawn=pawn
    function pc:IsLocalPlayerController()return case~="family_remote" end
    local function stock(owner,already)
        local m={bVisibleInSceneCaptureOnly=already,IsValid=live,changes=0}
        function m:GetOwner()return owner end
        function m:GetAddress()return self end
        function m:SetVisibleInSceneCaptureOnly(v)
            assert(v~=self.bVisibleInSceneCaptureOnly)
            if not v and self.busy then self.busy=false;error("retry") end
            self.bVisibleInSceneCaptureOnly=v
            self.changes=self.changes+1
            if self.fail then self.fail=false;error("after mutation") end
        end
        return setmetatable(m,{__newindex=forbidden})
    end
    local original=case=="family_existing"
    if family or handoff then
        playerMesh=stock(pawn,original)
        native.Mesh=playerMesh
        if case=="family_failure" then rawset(playerMesh,"fail",true) end
    end
    local world, actor, mesh=object(), object(), object()
    local names, points, writes={},{},{}
    local function add(name,x,y,z)
        if case=="missing_head" and name=="head" then return end
        names[#names+1]=name
        points[name]={X=x,Y=y,Z=z}
    end
    local cacheTest=case=="family_cache" or case=="murphy_family_cache"
    if case=="lean" or cacheTest then
        for i=1,3 do add("spine_0"..i,0,0,100+i*10) end
    end
    if murphy then add("root",0,0,0) end
    add("head",0,0,180)
    add("pelvis",0,0,95)
    add("foot_l",0,-9,ankle)
    add("foot_r",0,9,ankle)
    for _,side in ipairs({"l","r"}) do
        local sign=side=="l" and -1 or 1
        if walk then
            add("thigh_"..side,0,sign*10,95)
            add("calf_"..side,7,sign*9,53)
        end
        add("upperarm_"..side,0,case=="narrow" and 0 or sign*23,150)
        add("lowerarm_"..side,0,sign*55,150)
        add("hand_"..side,0,sign*88,150)
        add("elbow_"..side,0,sign*54,150)
        if case~="optional" then
            add("lowerarm_twist_01_"..side,0,sign*78,150)
            add("middle_01_"..side,0,sign*97,150)
            add("pinky_01_"..side,-4,sign*97,150)
            add("index_01_"..side,4,sign*97,150)
            if curls then
                add("ring_01_"..side,-2,sign*97,150)
                add("thumb_01_"..side,5,sign*93,150)
                for _,name in ipairs({"index","middle","ring","pinky","thumb"}) do
                    local root=points[name.."_01_"..side]
                    add(name.."_02_"..side,root.X,root.Y+sign*3,root.Z)
                    add(name.."_03_"..side,root.X,root.Y+sign*5,root.Z)
                end
            end
            if case=="murphy_grip" then
                -- Rounded ALS knuckle offsets and lengths in a neutral
                -- synthetic palm. Inward is +X on the two mirrored hands.
                local function finger(name,x,y,z,a,b)
                    for i,dx in ipairs({0,a,a+b}) do
                        points[name.."_0"..i.."_"..side]={X=y,Y=sign*(92+x+dx),Z=150+z}
                    end
                end
                finger("index",5.17,.77,2.24,4.24,2.27)
                finger("middle",5.1,0,0,4.87,2.71)
                finger("ring",4.2,.39,-2.23,4.37,2.71)
                finger("pinky",3.56,.77,-4.31,2.99,2)
                finger("thumb",-1.66,1.28,1.62,4.95,side=="l" and 3.54 or 3.25)
            end
        end
    end
    function world:SpawnActor(cls,p,r)
        assert(cls.name=="Actor" and p.Z==180 and r.Roll==0)
        calls.spawn=calls.spawn+1
        if case=="invalid_actor" then return nil end
        return actor
    end
    function actor:SetActorEnableCollision(enable) assert(not enable) end
    local light=object()
    function light:SetVisibility(on) self.on=on end
    function light:SetMobility(v) assert(v==2) end
    function light:SetCastShadows(v) assert(v==false) end
    function light:SetIntensity(v) assert(v==12) end
    function light:SetAttenuationRadius(v)
        assert(v==115 or case=="lean" and v>=180 and v<=200)
        self.range,self.changes=v,(self.changes or 0)+1
    end
    function light:SetSourceRadius(v) assert(v==9) end
    function light:SetLightingChannels(a,b,c)
        self.LightingChannels={bChannel0=case=="unsafe" or a,bChannel2=c}
    end
    function mesh:SetLightingChannels(a,b,c) self.LightingChannels={bChannel0=a,bChannel2=c} end
    function actor:AddComponentByClass(cls,manual,t,defer)
        if cls.name=="PointLightComponent" then assert(not manual and not defer) return light end
        assert(cls.name=="PoseableMeshComponent" and manual==false and defer==false)
        assert(t.Translation.X==0 and t.Scale3D.Z==1 and t.Rotation.W==1)
        if case=="component" then return nil end
        if case=="shared_mesh" then return playerMesh end
        if murphy and mesh.ready then
            assert(not lower.ready)
            if case=="murphy_duplicate" then return mesh end
            if case=="murphy_partial" then return nil end
            return lower
        end
        return mesh
    end
    function actor:K2_SetActorLocationAndRotation(p,r,sweep,hit,teleport)
        assert(p.X==1 and p.Y==2 and p.Z==3 and r.Yaw==-32 and r.Roll==0 and r.Pitch==0)
        assert(sweep==false and teleport==true and type(hit)=="table")
        calls.moved=calls.moved+1
        return case~="move"
    end
    function actor:K2_DestroyActor()
        calls.destroy=calls.destroy+1
        assert(not mesh.visible and not lower.visible)
    end
    function mesh:SetVisibility(on,children)
        assert(not children)
        if on then assert(calls.written>=6 and self.captureOnly==(not family) and mesh.shrunk) end
        self.visible=on
    end
    function mesh:SetHiddenInGame(on,children) assert(not on and not children) end
    function mesh:SetMobility(mode) assert(mode==2) end
    function mesh:SetCollisionEnabled(mode) assert(mode==0) end
    function mesh:SetGenerateOverlapEvents(on) assert(not on) end
    function mesh:SetSimulatePhysics(on) assert(not on) end
    function mesh:SetCastShadow(on) assert(not on) end
    function mesh:SetVisibleInSceneCaptureOnly(on) self.captureOnly=on end
    function mesh:SetSkinnedAssetAndUpdate(a,reinit)
        assert(a==(self==lower and lowerAsset or asset) and reinit and self.visible==false and self.captureOnly==(not family))
        self.ready=true
    end
    mesh.SetSkeletalMesh=mesh.SetSkinnedAssetAndUpdate
    function mesh:GetNumBones() assert(self.ready) return #names end
    function mesh:GetBoneName(i) return {ToString=function() return names[i+1] end} end
    function mesh:GetBoneTransformByName(key,space)
        assert(space==1 and points[key] and not self.shrunk)
        local t={Translation=points[key],Rotation={X=0,Y=0,Z=0,W=1},Scale3D={X=1,Y=1,Z=1}}
        if self==lower and case=="murphy_mismatch" and key=="pelvis" then
            t.Translation={X=0,Y=0,Z=106}
        end
        if case=="stretch" then
            local h=math.sqrt(.5)
            if key=="upperarm_l" then
                -- Component -Y corresponds to negative bone-local X.
                t.Rotation.Z,t.Rotation.W=h,h
                t.Scale3D.X=1.08
            elseif key=="lowerarm_r" or key=="lowerarm_twist_01_r" then
                t.Rotation.X,t.Rotation.W=h,h
            end
        end
        return t
    end
    function mesh:SetBoneScaleByName(key,p,space)
        assert(key=="head" and space==1 and p.X==.001 and p.Y==.001 and p.Z==.001)
        self.shrunk=true
    end
    local digits,legs={},{}
    function mesh:SetBoneTransformByName(key,t,space)
        if case=="murphy_grip" then writes[key]=t end
        if key:match("^thigh_") or key:match("^calf_") or key:match("^foot_") then
            assert(self==(murphy and lower or mesh))
            local q=t.Rotation
            assert(space==1 and math.abs(q.X^2+q.Y^2+q.Z^2+q.W^2-1)<.00001)
            assert(t.Scale3D.X==1 and t.Scale3D.Y==1 and t.Scale3D.Z==1)
            if case=="walk_error" and key=="calf_l" then error("leg unavailable") end
            calls.leg=(calls.leg or 0)+1
            legs[key]=t.Translation
            return
        end
        assert(self==mesh)
        if key:match("^spine") then
            local idx=tonumber(key:sub(-1))
            local offset=({.20,.60,1})[idx]*(calls.lean or 0)
            assert(math.abs(t.Translation.X+offset)<.00001 and t.Translation.Y==0 and t.Translation.Z==100+10*idx)
            calls.spine=(calls.spine or 0)+1
            return
        end
        if curls and key:match("_0%d_") and not key:match("twist") then
            local q=t.Rotation
            assert(math.abs(q.X^2+q.Y^2+q.Z^2+q.W^2-1)<.00001)
            digits[key]=(digits[key] or 0)+1
            return
        end
        if case=="stretch" or cacheTest then
            assert(space==1 and points[key])
            writes[key]=t
            calls.written=calls.written+1
            return
        end
        assert(space==1 and points[key] and t.Scale3D.Z==1 and t.Translation.X==0)
        assert(t.Translation.Y==points[key].Y and t.Translation.Z==points[key].Z)
        if key=="hand_l" and case~="murphy_grip" then assert(t.Rotation.X==.6 and t.Rotation.W==.8) end
        if case=="bone_write" and key=="upperarm_r" then error("write failed") end
        calls.written=calls.written+1
    end
    for k,v in pairs(mesh) do lower[k]=v end
    local function eye(i)
        local c=object()
        c.HiddenComponents={}
        if case=="busy" and i==2 then c.HiddenComponents[1]="existing" end
        function c:HideComponent(src)
            if handoff then
                assert(src==playerMesh or src==native.Weapon.WeaponMesh)
                if self.fail then error("second capture") end
                self.HiddenComponents[#self.HiddenComponents+1]=src
                return
            end
            assert(src==playerMesh and #self.HiddenComponents==0)
            if i==2 and case=="hide_failure" then error("hide failed") end
            calls.hide=calls.hide+1
            self.HiddenComponents[1]=src
        end
        function c:ClearHiddenComponents()
            if handoff then self.HiddenComponents={};return end
            assert(#self.HiddenComponents==1 and self.HiddenComponents[1]==playerMesh)
            calls.restore=calls.restore+1
            self.HiddenComponents={}
        end
        return c
    end
    local rig={world=world,components={eye(1),eye(2)}}
    if family then rig={world=world,pc=pc,pawn=pawn,family=true} end
    local function find(path)
        calls.lookup=calls.lookup+1
        if path:match("^/Game/") then
            if murphy then
                local prefix="/Game/Meshes/Characters/Clothes/"
                local function is(folder,name) return path==prefix..folder.."/"..name.."."..name end
                if is("UpperBody/Police_Normal_Upper_Body","SK_Police_Normal_Upper_Muprhy") then
                    if case=="murphy_assault" then return nil end
                    return asset
                end
                if is("LowerBody/Police_normal_lower_body","SK_Police_Normal_lower") then
                    if case=="murphy_missing" then return nil end
                    return lowerAsset
                end
                if is("UpperBody/Police_Assault_Upper_Body","SK_Police_Assault_Upper_Body") then
                    if case=="murphy_assault" then return asset end
                    if case=="murphy_missing" then return nil end
                end
                if is("LowerBody/Police_Assault_Lower_Body","SK_Police_Assault_Lower_Body") and
                    case=="murphy_assault" then return lowerAsset end
                forbidden()
            end
            local name=assert(path:match("^/Game/Meshes/Characters/Robocop/(%w[%w_]*)%.%1$"))
            if case=="no_asset" or case=="fallback" and name=="SK_Robocop_Body" then return nil end
            return asset
        end
        local name=assert(path:match("^/Script/Engine%.(.+)$"))
        if case=="unreflected" and name=="Actor:AddComponentByClass" then return nil end
        if case=="no_isolation" and name=="PrimitiveComponent:SetVisibleInSceneCaptureOnly" then return nil end
        if case=="fallback" and name=="SkinnedMeshComponent:SetSkinnedAssetAndUpdate" then return nil end
        return {IsValid=live,name=name}
    end
    local files={grasp=grasp,gait=gait,pose=mathPose}
    local env={print=function()end,tostring=tostring,type=type,assert=assert,pcall=pcall,ipairs=ipairs,math=math,string=string,
               require=function(name) return assert(load(assert(files[name])))() end,
               StaticFindObject=find,FName=function(k) return k end}
    setmetatable(env,{__index=forbidden,__newindex=forbidden})
    local mod=assert(load(source,"avatar","t",env))()
    assert(calls.lookup==0 and calls.spawn==0)
    local s={world=world,pawn=pawn,x=0,y=0,z=180,murphy=murphy,pc=pc}
    if handoff then
        local item=object()
        local gun=stock(item,false)
        item.WeaponMesh=gun
        native.Weapon=item
        local owner,parent=pawn,pawn
        function item:GetOwner()return owner end
        function item:GetAttachParentActor()return parent end
        local trigger={X=15,Y=9,Z=155}
        rawset(gun,"DoesSocketExist",function(_,key)return key=="weapon_trigger"end)
        rawset(gun,"GetSocketLocation",function(_,key)assert(key=="weapon_trigger");return trigger end)
        rawset(playerMesh,"bVisible",true)
        rawset(playerMesh,"DoesSocketExist",function(_,key)return key=="hand_l" or key=="hand_r"end)
        rawset(playerMesh,"GetSocketLocation",function(_,key)return {X=7,Y=key=="hand_r" and 9 or -25,Z=155}end)
        local function state(v)assert(gun.bVisibleInSceneCaptureOnly==v)end
        assert(mod.sceneGun(s,nil,false,"scene"));state(true)
        assert(mod.sceneGun(s,nil,false,"scene") and gun.changes==1)
        assert(mod.sceneGun(s,nil,"r","scene"));state(false)
        assert(mod.sceneGun(s,nil,"l","scene"));state(false) -- authored right-hand spin
        trigger.Y=-25
        assert(mod.sceneGun(s,nil,"l","scene"));state(false)
        assert(mod.sceneGun(s,nil,"r","scene"));state(true)
        rawset(playerMesh,"bHiddenInGame",true)
        assert(mod.sceneGun(s,nil,"l","scene"));state(true)
        rawset(playerMesh,"bHiddenInGame",false)
        trigger.X=120
        assert(mod.sceneGun(s,nil,"l","scene"));state(true)
        trigger.X=15
        assert(mod.sceneGun(s,nil,"l","scene"));state(false)
        assert(mod.sceneGun(s,nil,"l","warmup"));state(true)
        owner=object()
        assert(mod.sceneGun(s,nil,false,"scene"));state(false)
        owner,parent=pawn,object()
        assert(mod.sceneGun(s,nil,false,"scene"));state(false)
        parent=pawn
        assert(mod.sceneGun(s,nil,false,"scene"));state(true)
        pc.Pawn=object()
        assert(mod.sceneGun(s,nil,false,"scene"));state(false)
        pc.Pawn=pawn
        local foreign=object()
        native.Weapon={IsValid=live,WeaponMesh=stock(foreign,false),GetAddress=function(self)return self end}
        assert(mod.sceneGun(s,nil,false,"scene") and native.Weapon.WeaponMesh.changes==0)
        native.Weapon=item
        rawset(gun,"fail",true)
        assert(not mod.sceneGun(s,nil,false,"scene"));state(false)
        assert(mod.sceneGun(s,nil,false,"scene"));state(true)
        if not family then
            local a,b=rig.components[1],rig.components[2]
            assert(mod.sceneGun(s,rig,false,"scene"));state(false)
            assert(a.HiddenComponents[1]==gun and b.HiddenComponents[1]==gun)
            assert(mod.sceneGun(s,rig,"l","scene"))
            assert(#a.HiddenComponents==0 and #b.HiddenComponents==0)
            b.HiddenComponents[1]="foreign"
            assert(not mod.sceneGun(s,rig,false,"warmup"))
            assert(#a.HiddenComponents==0 and b.HiddenComponents[1]=="foreign")
            b.HiddenComponents={}
            b.fail=true
            assert(not mod.sceneGun(s,rig,false,"warmup") and #a.HiddenComponents==0)
            b.fail=false
        end
        assert(mod.sceneGun(s,rig,"l","warmup"))
        assert(mod.endSceneGun() and mod.endSceneGun());state(false)
        if family then
            -- L11: the local gun is already visible but pawn.Weapon is
            -- still the placeholder. Releasing it must restore both masks.
            local fake,slot=object(),object()
            function fake:GetClass()return self end
            function fake:GetFName()return self end
            function fake:ToString()return "WP_NoWeapon_C" end
            fake.WeaponMesh=stock(fake,false)
            function slot:GetCurrentWeapon(noWeapon)assert(noWeapon==false);return item end
            native.Weapon,native.WeaponComponent=fake,slot
            owner,parent=nil,pawn
            for i=1,18 do assert(mod.sceneGun(s,rig,false,"warmup"));state(true) end
            assert(playerMesh.bVisibleInSceneCaptureOnly and fake.WeaponMesh.changes==0)
            parent=object()
            assert(mod.sceneGun(s,rig,false,"warmup"));state(false)
            parent=pawn
            assert(mod.sceneGun(s,rig,false,"warmup"));state(true)
            native.Weapon=item
            assert(mod.sceneGun(s,rig,false,"warmup"));state(true)
            assert(mod.endSceneGun() and not playerMesh.bVisibleInSceneCaptureOnly);state(false)
            native.WeaponComponent=nil
        end
    end
    local handle,why=mod.create(s,rig,89)
    if not handle then
        assert(calls.destroy==(case=="invalid_actor" and 0 or calls.spawn))
        assert(calls.illegal==0 and not mesh.visible and not lower.visible and calls.hide==0)
        if case=="murphy_missing" then assert(calls.spawn==0) end
        return why
    end
    assert(handle.actor==actor and handle.mesh==mesh and not mesh.visible and calls.hide==0)
    assert(handle.murphy==murphy)
    if murphy then
        assert(handle.legs==lower and not lower.visible and lower.LightingChannels.bChannel2)
        assert(handle.gait and handle.gait.mesh==lower and handle.gait.l.foot.p.z==ankle)
    else assert(not handle.legs) end
    assert(handle.fill==(case~="unsafe") and light.on==handle.fill)
    local bind=handle.bind
    assert(bind.head.z==180 and bind.footL.y==-9 and bind.footR.y==9)
    assert(bind.footL.z==8 and bind.footR.z==8)
    assert(bind.left.upper.p.y==-23 and bind.right.hand.p.y==88)
    if case=="optional" then
        assert(not bind.left.finger and not bind.left.edge and not bind.right.cuff)
    elseif case=="murphy_grip" then
        local g=assert(load(grasp))()
        for _,side in ipairs({"r","l"}) do
            local arm=handle.digits[side]
            local sign=side=="r" and -1 or 1
            for _,chain in ipairs(arm.digits) do
                for i=1,3 do assert(chain[i].murphyBrace) end
            end
            local function pads(plan)
                local tail={}
                for _,node in ipairs(g.shape(arm,side,plan)) do
                    if node.name~="palm" then
                        tail[node.name]=g.place(g.topGrip(side,"over"),{p=node,q={x=0,y=0,z=0,w=1}}).p
                    end
                end
                return tail
            end
            local held=g.plan(arm,1,{index=1},.1,true)
            local slide=pads(g.support(held,{grasp="top",weight=1,free=side},side))
            for _,name in ipairs({"index","middle","ring","pinky","thumb"}) do
                local p=slide[name]
                local lateral=p.y*sign*(name=="thumb" and -1 or 1)
                assert(lateral>1.8 and lateral<2.6 and p.z<.5 and p.z> -5.5,name)
            end
        end
    else
        assert(bind.left.finger.y==-97 and bind.right.edge.x==8 and bind.left.cuff.p.y==-78)
    end
    local payload=assert(stream.skeleton(bind,{token=56,id=31},180))
    assert(#payload==328 and payload:sub(1,4)=="BND2" and string.unpack("<I4",payload,325)==31)
    local pose={origin={x=1,y=2,z=3},yaw=-32,left=bind.left,right=bind.right}
    if case~="murphy_grip" then pose.left.hand.q={x=.6,y=0,z=0,w=.8} end
    if case=="bad_pose" then pose.right.upper.q.w=0/0 end
    if case=="lost" then world.IsValid=function() return false end end
    local ok,reason=mod.apply(handle,pose)
    if handoff then
        local gun=native.Weapon.WeaponMesh
        assert(ok and mod.maskStock(handle) and mod.maskStock(handle))
        if family then
            assert(gun.bVisibleInSceneCaptureOnly)
        else
            for _,eye in ipairs(rig.components) do
                assert(#eye.HiddenComponents==2 and eye.HiddenComponents[1]==playerMesh and eye.HiddenComponents[2]==gun)
            end
        end
        native.Weapon=nil
        assert(mod.maskStock(handle) and not gun.bVisibleInSceneCaptureOnly)
        assert(mod.destroy(handle) and not mod.maskStock(handle))
        assert(not playerMesh.bVisibleInSceneCaptureOnly and calls.illegal==0)
        if not family then
            for _,eye in ipairs(rig.components) do assert(#eye.HiddenComponents==0) end
        end
        return "ok"
    end
    if family then
        assert(handle.family and calls.hide==0 and calls.restore==0)
        if case=="murphy_family_cache" then
            local p={ns=0,family=true}
            for i=1,72 do
                rig.shot={pawn=pawn,capsuleX=i,capsuleY=0,capsuleZ=92}
                p.ns=p.ns+13888889
                mod.walk(handle,pawn,pose,p)
            end
            assert(not calls.sampled and handle.gait.moving)
            rig.shot=nil
            p.ns=p.ns+13888889
            mod.walk(handle,pawn,pose,p)
            assert(calls.sampled==1)
            rig.shot={pawn=object(),capsuleX=72,capsuleY=0,capsuleZ=92}
            p.ns=p.ns+13888889
            mod.walk(handle,pawn,pose,p)
            assert(calls.sampled==2)
        end
        if case=="family_failure" then
            assert(not ok and reason=="avatar_family_mask" and not mesh.visible)
            assert(not playerMesh.bVisibleInSceneCaptureOnly and playerMesh.changes==2)
            assert(mod.destroy(handle))
            return reason
        end
        assert(ok and playerMesh.bVisibleInSceneCaptureOnly and mesh.visible)
        assert(mesh.captureOnly==false and (not murphy or lower.visible and lower.captureOnly==false))
        if cacheTest then
            -- The solver normally sends new tables even for a still wrist.
            -- Check per-arm invalidation and an extension that only changes
            -- the lowerarm scale, not its rotation or position.
            local function apply(writesExpected)
                local before=calls.written
                assert(mod.apply(handle,pose,{ns=before*14000000,lean=calls.lean or 0,
                    armInput=true,leftGrip=0,rightGrip=0,leftTrigger=0,rightTrigger=0}))
                assert(calls.written-before==writesExpected,calls.written-before)
            end
            assert(calls.written==8)
            for i=1,72 do
                pose.left.hand.q={x=.6,y=0,z=0,w=.8}
                apply(0)
            end
            pose.right.hand.q={x=.0000001,y=0,z=0,w=1}
            apply(2)
            pose.right.hand.p.y=98
            apply(3)
            assert(writes.lowerarm_r.Scale3D.Y>1 and writes.hand_r.Scale3D.Y==1)
            apply(0)
            pose.right.hand.p.y=88
            apply(3)
            assert(writes.lowerarm_r.Scale3D.Y==1)
            pose.left.upper.q={x=.6,y=0,z=0,w=.8}
            apply(4)
            local old=pose.right.cuff
            pose.right.cuff=nil
            apply(0)
            pose.right.cuff=old
            apply(1)
            calls.lean=1
            apply(8)
            apply(0)
            calls.lean=0
            apply(8)
            assert(calls.spine==6)
        end
        local first,nextGun,foreign=object(),object(),object()
        first.WeaponMesh,nextGun.WeaponMesh,foreign.WeaponMesh=stock(first,false),stock(nextGun,true),stock(foreign,false)
        native.Weapon=first
        assert(not mod.mask(handle,foreign.WeaponMesh))
        assert(foreign.WeaponMesh.changes==0)
        for i=1,20 do assert(mod.mask(handle,first.WeaponMesh)) end
        assert(first.WeaponMesh.changes==1 and first.WeaponMesh.bVisibleInSceneCaptureOnly)
        native.Weapon=nextGun
        rawset(first.WeaponMesh,"busy",true)
        assert(not mod.mask(handle,first.WeaponMesh))
        assert(not first.WeaponMesh.bVisibleInSceneCaptureOnly)
        assert(mod.mask(handle,nextGun.WeaponMesh))
        assert(first.WeaponMesh.changes==2 and not first.WeaponMesh.bVisibleInSceneCaptureOnly)
        assert(mod.mask(handle,nil))
        assert(nextGun.WeaponMesh.changes==0 and nextGun.WeaponMesh.bVisibleInSceneCaptureOnly)
        native.Weapon=first
        rawset(first.WeaponMesh,"fail",true)
        assert(not mod.mask(handle,first.WeaponMesh))
        assert(not first.WeaponMesh.bVisibleInSceneCaptureOnly)
        assert(mod.mask(handle,first.WeaponMesh))
        if case=="family_stale" then
            pc.Pawn=object()
            assert(not mod.apply(handle,pose))
            assert(not first.WeaponMesh.bVisibleInSceneCaptureOnly and not playerMesh.bVisibleInSceneCaptureOnly)
        end
        assert(mod.destroy(handle) and mod.destroy(handle))
        assert(not first.WeaponMesh.bVisibleInSceneCaptureOnly and playerMesh.bVisibleInSceneCaptureOnly==original)
        assert(playerMesh.changes==(original and 0 or 2))
        assert(calls.illegal==0 and calls.hide==0 and calls.restore==0 and calls.destroy==1)
        return "ok"
    end
    if ok then
        local count=case=="optional" and 6 or 8
        assert(mesh.visible and calls.written==count)
        if murphy then assert(lower.visible) end
        local first=calls.lookup
        assert(mod.apply(handle,pose) and calls.lookup==first and calls.written==2*count and calls.moved==1)
        if case=="murphy_grip" then
            local g=assert(load(grasp))()
            local packet={ns=0,leftGrip=0,rightGrip=0,leftTrigger=0,rightTrigger=0}
            for _,side in ipairs({"r","l"}) do
                local arm=handle.digits[side]
                local sign=side=="r" and -1 or 1
                local w={held=true,side=side,class="WP_SigSauer_C",l={index=0},r={index=0}}
                w[side=="r" and "rightPlan" or "leftPlan"]=function()
                    -- Existing armoured profile would keep the finger on
                    -- the trigger at rest. Test Murphy after this override.
                    return g.plan(arm,1,{index=.85},.02,true)
                end
                local pivot=assert(g.triggerPivot(arm,side))
                local function bone(name)
                    local t=writes[name.."_"..side].Translation
                    return {x=t.Y*(-sign)-92-pivot.x+6.94,
                        y=t.X-sign*(pivot.y-.01),z=t.Z-150-pivot.z+3.70}
                end
                local function advance()
                    for i=1,6 do
                        packet.ns=packet.ns+20000000
                        assert(mod.apply(handle,pose,packet,w))
                    end
                end
                advance()
                local wrist=bone("hand")
                assert(math.abs(wrist.x+10.89)<.6 and math.abs(wrist.y-.19)<.2 and math.abs(wrist.z+2)<.4)
                local a,b=bone("thumb_02"),bone("thumb_03")
                assert(b.x-a.x>2.8 and b.y>2.6 and b.z>3 and b.z<4)
                local tip=bone("index_03")
                assert(tip.y< -2.4 and tip.x>3.7)
                for _,name in ipairs({"middle","ring","pinky"}) do
                    local start,front=bone(name.."_01"),bone(name.."_02")
                    assert(start.y< -2.2 and start.x< -1.9 and front.x>.1,name)
                end
                w[side].index=1
                advance()
                assert(bone("index_03").y>tip.y+.5)
                assert(bone("thumb_03").x==b.x)
                assert(pose.right.hand.q.w==1 and pose.left.hand.q.w==1)
                w=nil
                advance()
                assert(writes.hand_l.Rotation.W==1 and writes.hand_r.Rotation.W==1)
            end
            assert(mod.destroy(handle) and calls.destroy==1 and calls.restore==2)
            return "ok"
        end
        if case=="stretch" then
            local function joint(x,y,z,q)
                return {p={x=x,y=y,z=z},q=q or {x=0,y=0,z=0,w=1}}
            end
            local function scale(key,x,y,z)
                local a=writes[key].Scale3D
                assert(math.abs(a.X-x)+math.abs(a.Y-y)+math.abs(a.Z-z)<1e-6,key)
            end
            local function arms(u,l,r)
                -- Rotating the gun changes the solved direction, never
                -- the local stretch axis. Left cuff is partway through
                -- its brace. Right cuff already has the full offset.
                local x=32*u
                local right=23+x
                local q=bind.right.lower.q
                return {origin=pose.origin,yaw=pose.yaw,left={
                    upper=joint(0,-23,150,{x=0,y=0,z=1,w=0}),lower=joint(x,-23,150),
                    hand=joint(x,-23-33*l,150),cuff=joint(x+.4,-23-23*(1+(l-1)*.4),150)},
                    right={upper=joint(0,23,150),lower=joint(0,right,150,q),
                    hand=joint(0,right+33*r,150),cuff=joint(0,right+23*r,150,q)}}
            end
            for i=0,120 do
                local f=1-math.abs(i-60)/60
                local u,l,r=1+.25*f,1+.48*f,1+.30*f
                local p=arms(u,l,r)
                local offset=p.left.cuff.p.y
                assert(mod.apply(handle,p))
                scale("upperarm_l",1.08*u,1,1)
                scale("upperarm_r",1,u,1)
                scale("lowerarm_l",1,l,1)
                scale("lowerarm_r",1,1,r)
                scale("lowerarm_twist_01_l",1,l,1)
                scale("lowerarm_twist_01_r",1,1,r)
                scale("hand_l",1,1,1)
                scale("hand_r",1,1,1)
                local cuff=writes.lowerarm_twist_01_l.Translation
                assert(math.abs(cuff.Y+23+23*l)<1e-6 and math.abs(cuff.X-32*u-.4)<1e-6)
                assert(math.abs(writes.lowerarm_twist_01_r.Translation.Y-23-32*u-23*r)<1e-6)
                assert(writes.hand_l.Translation.Y==p.left.hand.p.y and p.left.cuff.p.y==offset)
            end
            assert(calls.written==123*count and calls.lookup==first)
            assert(mod.apply(handle,arms(2,2,2)))
            scale("upperarm_l",1.08*1.48,1,1)
            scale("lowerarm_r",1,1,1.48)
            assert(mod.apply(handle,pose))
            scale("upperarm_l",1.08,1,1)
            scale("lowerarm_r",1,1,1)
        end
        if curls then
            local packet={ns=0,leftGrip=0,rightGrip=1,leftTrigger=1,rightTrigger=0}
            local function cycle()
                packet.ns=packet.ns+100000000
                assert(mod.apply(handle,pose,packet))
            end
            for i=1,5 do cycle() end
            assert(digits.index_03_l and digits.thumb_02_r and digits.ring_03_r)
            digits={}
            cycle()
            assert(not next(digits),"stationary fingers were rewritten")
            packet.leftTrigger=.6
            cycle()
            assert(digits.index_01_l and digits.index_03_l and not digits.index_01_r and not digits.middle_01_l)
            digits={}
            packet.rightGrip=.6
            cycle()
            assert(digits.middle_02_r and digits.thumb_01_r and not digits.index_01_r and not digits.middle_01_l)
            assert(calls.lookup==first)
        end
        if case=="no_source" then assert(calls.hide==0)
        elseif case=="busy" then
            assert(calls.hide==0 and rig.components[2].HiddenComponents[1]=="existing")
        elseif case=="hide_failure" then
            assert(calls.hide==1 and calls.restore==1)
        else assert(calls.hide==2 and calls.restore==0) end
        if case=="revoke" then
            pose.origin.x=math.huge
            assert(not mod.apply(handle,pose) and not mesh.visible and calls.restore==2)
        end
    else
        if case=="bad_pose" or case=="lost" then assert(calls.moved==0) end
        assert(not mesh.visible and calls.hide==0)
    end
    if case=="lean" then
        calls.lean=11
        assert(mod.apply(handle,pose,{lean=11}) and calls.spine==3)
        assert(mod.apply(handle,pose,{lean=11}) and calls.spine==3)
        assert(light.range>=180 and light.changes==2)
        calls.lean=3
        assert(mod.apply(handle,pose,{lean=3}) and light.changes==2)
        calls.lean=0
        assert(mod.apply(handle,pose,{lean=0}) and calls.spine==9)
        assert(light.range==115 and light.changes==3)
    end
    if walk then
        local g=assert(handle.gait)
        local ns=1000000000
        local function move(dx,dy,dt)
            ns=ns+(dt or 10000000)
            root.X,root.Y=root.X+dx,root.Y+dy
            mod.walk(handle,pawn,pose,{ns=ns})
        end
        pose.yaw=0
        move(0,0)
        pose.origin.x=pose.origin.x+21
        move(0,0)
        assert(not calls.leg,"camera motion must not drive the feet")
        move(2,0)
        if case=="walk_error" then
            local writes=calls.leg
            move(2,0)
            assert(calls.leg==writes and not g.moving and mesh.visible)
        else
            assert(calls.leg==6 and g.moving)
            local last=0
            local raised={l=0,r=0}
            local sampled=calls.sampled
            for i=1,120 do
                move(2.7,0)
                assert(calls.leg==6*(i+1) and g.delta and g.shift and g.forward>0 and g.side==0)
                for _,side in ipairs({"l","r"}) do
                    local foot=legs["foot_"..side]
                    local knee=legs["calf_"..side]
                    assert(knee.X>foot.X-18 and knee.Z>foot.Z and foot.Z>=ankle)
                    raised[side]=math.max(raised[side],foot.Z-ankle)
                    last=math.max(last,math.abs(foot.X))
                end
            end
            assert(calls.sampled==sampled+120 and raised.l>8 and raised.r>8 and last>15)
            for i=1,45 do move(0,1.3) end
            assert(g.side>0 and g.forward<.1)
            for i=1,45 do move(-1.3,0) end
            assert(g.forward<0 and g.side<.1)
            for i=1,40 do move(0,0) end
            assert(not g.moving and not g.delta and not g.shift and legs.foot_r.Z==ankle)
            local writes=calls.leg
            move(0,0)
            assert(calls.leg==writes)
            move(1,0);move(100,0)
            assert(not g.moving and not g.delta)
            move(1,0);move(1,0,120000000)
            assert(not g.moving and not g.delta)
            -- The arm packet normally comes from stream.body, separately from bind.
            local function arm()return {lower={p={z=130}},hand={p={z=140}},cuff={p={z=139}}}end
            pose.left,pose.right=arm(),arm()
            root.Z=94
            move(0,0)
            assert(pose.origin.z==5 and pose.origin.z+pose.right.hand.p.z==143)
            assert(pose.origin.z+pose.left.hand.p.z==143 and bind.footR.z==8)
        end
    end
    handle.actor=pawn
    handle.mesh=playerMesh
    handle.legs=playerMesh
    assert(mod.destroy(handle) and mod.destroy(handle) and not mod.apply(handle,pose))
    assert(not light.on and calls.destroy==1 and not mesh.visible and calls.restore==calls.hide and calls.illegal==0)
    return reason or "ok"
end
"""


class AvatarContract(unittest.TestCase):
    def cases(self, expected):
        for name, result in expected.items():
            with self.subTest(case=name):
                vm = LuaRuntime(unpack_returned_tuples=True, register_eval=False, register_builtins=False)
                self.assertEqual(vm.execute(MOCK)(AVATAR, STREAM, name, GRASP, GAIT, POSE), result)

    def test_pawn_steps_and_floor(self):
        self.cases({"walk":"ok", "walk_error":"ok"})

    def test_family_masks_only_current_local_components_and_restores_route(self):
        self.cases({"family":"ok","murphy_family":"ok","family_existing":"ok",
                    "family_failure":"avatar_family_mask","family_stale":"ok","family_remote":"avatar_family_owner"})

    def test_scene_to_ik_handoff_and_native_hand_pair(self):
        self.cases({"family_handoff":"ok","classic_handoff":"ok","murphy_family_handoff":"ok"})

    def test_family_component_space_dirty_bones_and_unchanged_poses(self):
        self.cases({"family_cache":"ok", "murphy_family_cache":"ok"})

    def test_murphy_resident_uniform_walk_boot_floor_and_both_hands(self):
        self.cases({"murphy":"ok", "murphy_assault":"ok"})

    def test_murphy_sig_wrap_trigger_and_slide_contacts_both_hands(self):
        self.cases({"murphy_grip":"ok"})

    def test_murphy_partial_or_mismatched_clothing_never_uses_armour(self):
        self.cases({"murphy_missing":"murphy_not_resident", "murphy_partial":"avatar_component",
                    "murphy_duplicate":"avatar_component", "murphy_mismatch":"murphy_uniform"})

    def test_chest_shift_and_restore(self):
        self.cases({"lean":"ok"})

    def test_controller_curls(self):
        self.cases({"digits":"ok"})

    def test_longitudinal_extension_without_hand_or_shoulder_width_changes(self):
        self.cases({"stretch":"ok"})

    def test_isolation_and_binding(self):
        self.cases({k: "ok" for k in ("normal", "unsafe", "optional", "fallback", "busy", "hide_failure", "revoke", "no_source")})

    def test_teardown_after_partial_creation(self):
        self.cases({"no_asset": "body_not_resident", "unreflected": "avatar_reflection",
                    "invalid_actor": "avatar_spawn", "component": "avatar_component",
                    "no_isolation": "avatar_capture_only", "narrow": "body_dimensions",
                    "missing_head": "bone_head", "shared_mesh": "avatar_component"})

    def test_unavailable_pose_and_failure(self):
        self.cases({"bad_pose": "avatar_pose", "lost": "avatar_stale",
                    "move": "avatar_move", "bone_write": "avatar_bones"})


if __name__ == "__main__":
    unittest.main()
