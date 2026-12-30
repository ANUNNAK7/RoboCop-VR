"""Local UE 5.2 capture profiles and stereo history, without any renderer."""
from pathlib import Path
import unittest

from lupa.lua54 import LuaRuntime


SOURCE = (Path(__file__).parent / "RCVRStereo/Scripts/rig.lua").read_text(encoding="utf-8")
CHECK = r"""
return function(source, width, case, profile, height, stablePawn)
    height=height or width
    local function object()
        return {IsValid=function() return true end, GetFullName=tostring}
    end
    local world,pc,lib=object(),object(),object()
    local vsm=case:match("^vsm_")
    local detail=case:match("^vsm_rays_")
    local stable=case:match("^vsm_stable_")
    local biasTest=case:match("^vsm_bias_")
    local bias,floatReads,biasWrites="r.Shadow.Virtual.ResolutionLodBiasLocal",0,0
    local enable,enableWrites="r.Shadow.Virtual.Enable",{}
    local rays,cache="r.Shadow.Virtual.SMRT.RayCountLocal","r.Shadow.Virtual.Cache"
    local reads,rayWrites=0,0
    local instance,values,commands,messages=object(),{}, {},{}
    if vsm then
        values["r.Shadow.Virtual.Enable"]=(case=="vsm_disabled" or case=="vsm_rays_disabled") and 0 or 1
        values[cache]=(case=="vsm_off" or case=="vsm_rays_cache_off") and 0 or 1
        if detail then values[rays]=tonumber(case:match("_(%d+)$")) or 8 end
        if stable then values[enable],values[rays]=case=="vsm_stable_off" and 0 or 1,8 end
        if biasTest or stable then
            values[bias]=case=="vsm_bias_half" and -.5 or case=="vsm_bias_positive" and .01 or 0
            values[rays]=8
            if case~="vsm_bias_missing" then
                function lib:GetConsoleVariableFloatValue(key)
                    assert(key==bias)
                    floatReads=floatReads+1
                    return values[key]
                end
            end
        end
        function lib:GetGameInstance(w) assert(w==world);return instance end
        function lib:GetConsoleVariableIntValue(key)
            reads=reads+1
            if key==bias then return 0 end -- would lose any fractional override
            if key==rays and case=="vsm_rays_missing" then error("unavailable") end
            if key==enable and case=="vsm_stable_readback" and #enableWrites==1 then
                case="vsm_stable_readback_done"
                error("unconfirmed readback")
            end
            return assert(values[key])
        end
        function lib:ExecuteConsoleCommand(w,cmd,player)
            assert((w==world and player==pc) or (w==instance and player==nil))
            if cmd:sub(1,#bias)==bias then
                local n=assert(tonumber(cmd:sub(#bias+2)))
                assert(n==0 or n==-1)
                biasWrites=biasWrites+1
                values[bias]=n
                if case=="vsm_bias_exception" and n==-1 then error("post-set") end
                return
            end
            if cmd:sub(1,#enable)==enable then
                local digit=assert(cmd:match("^r%.Shadow%.Virtual%.Enable ([01])$"))
                enableWrites[#enableWrites+1]=digit
                if case=="vsm_stable_ignore" then return end
                if case=="vsm_stable_retry" and #enableWrites==2 then error("restore interrupted") end
                values[enable]=tonumber(digit)
                if case=="vsm_stable_exception" and digit=="0" then error("post-set") end
                return
            end
            if cmd:sub(1,#rays)==rays then
                local n=assert(tonumber(cmd:sub(#rays+2)))
                assert(n==4 or n==8 or n==5)
                rayWrites=rayWrites+1
                if case=="vsm_rays_ignore" then return end
                if case=="vsm_rays_retry" and rayWrites==2 then error("restore interrupted") end
                values[rays]=n
                if case=="vsm_rays_exception" and n==4 then error("post-set") end
                return
            end
            local digit=assert(cmd:match("^r%.Shadow%.Virtual%.Cache ([01])$"))
            commands[#commands+1]=digit
            if case=="vsm_ignore" then return end
            if case=="vsm_retry" and #commands==2 then error("restore interrupted") end
            values["r.Shadow.Virtual.Cache"]=tonumber(digit)
            if case=="vsm_exception" and digit=="0" then error("post-set") end
        end
    end
    function pc:GetWorld() return world end
    function pc:IsLocalPlayerController() return true end
    function lib:SpawnObject() return object() end
    function lib:ResizeRenderTarget2D(t,w,h) t.SizeX,t.SizeY=w,h end
    function lib:ReleaseRenderTarget2D(t) t.released=true end
    local cells,fields,writes,cuts,actors={}, {},0,{},{}
    local flagReads,lookups,failRight=0,0,false
    local baseline={
        LumenSurfaceCacheResolution=.5,LumenFinalGatherQuality=1,LumenDiffuseColorBoost=1,
        ReflectionMethod=0,ScreenSpaceReflectionQuality=50,ScreenSpaceReflectionMaxRoughness=.6,
        BloomIntensity=.675,LumenFinalGatherLightingUpdateSpeed=1,ScreenSpaceReflectionIntensity=100,
        LumenSceneLightingUpdateSpeed=1,LumenSceneLightingQuality=1,LensFlareIntensity=1,
        LocalExposureShadowContrastScale=1,LocalExposureHighlightContrastScale=1,AutoExposureBias=1,AmbientOcclusionIntensity=.8,
    }
    function world:SpawnActor()
        local i=#cells+1
        local data={}
        for key,value in pairs(baseline) do
            data[key]=value
            data["bOverride_"..key]=false
        end
        if case=="lumen" then data.bOverride_ReflectionMethod,data.ReflectionMethod=true,1 end
        fields[i]=data
        local a,c=object(),object()
        actors[i]=a
        cells[i]=c
        cuts[i]={}
        c.bCameraCutThisFrame=false
        if case=="unpaired" and i==2 then
            setmetatable(c,{__newindex=function(obj,k,v)
                if k~="bAlwaysPersistRenderingState" then rawset(obj,k,v) end
            end})
        end
        if case=="history" or case=="no_cut" or case=="refuse_cut" then
            if case=="no_cut" or case=="refuse_cut" and i==2 then c.bCameraCutThisFrame=nil end
            local flags={
                {ShowFlagName="Particles",Enabled=false},
                {ShowFlagName={ToString=function() return "TemporalAA" end},Enabled=true}
            }
            setmetatable(c,{
                __index=function(_,k)
                    if k=="ShowFlagSettings" then
                        flagReads=flagReads+1
                        if case=="no_cut" then error("missing field") end
                        return flags
                    end
                    if k=="bCameraCutThisFrame" and case=="refuse_cut" then return false end
                end,
                __newindex=function(obj,k,v)
                    assert(k~="ShowFlagSettings")
                    if k~="bCameraCutThisFrame" then rawset(obj,k,v) end
                end
            })
        end
        if case:match("^lens") or case:match("^bg") or vsm then
            local function matrix()
                local function row() return {X=0,Y=0,Z=0,W=0} end
                return {XPlane=row(),YPlane=row(),ZPlane=row(),WPlane=row()}
            end
            local enabled=false
            c.CustomProjectionMatrix=matrix()
            if i==2 and (case=="lens_partial" or case=="vsm_fail") then c.CustomProjectionMatrix.YPlane.Z=nil end
            if i==2 and (case=="lens_copy" or case=="lens_direct_copy") then c.CustomProjectionMatrix=nil end
            setmetatable(c,{
                __index=function(_,k)
                    if k=="bUseCustomProjectionMatrix" then return enabled end
                    if k=="CustomProjectionMatrix" then return matrix() end
                end,
                __newindex=function(obj,k,v)
                    if k~="bUseCustomProjectionMatrix" then rawset(obj,k,v);return end
                    if i==2 and (case=="lens_failure" or case=="lens_direct_fail") and v then error("rejected") end
                    enabled=v
                    if case:match("^lens_retry") and (i==2 or i==4 and case=="lens_retry_direct_fail") then
                        error("could not confirm")
                    end
                end})
        end
        c.PostProcessSettings=setmetatable({},{
            __index=function(_,k)
                if i==2 and case=="missing" and k=="LumenSurfaceCacheResolution" then
                    error("unsupported field")
                end
                if i==2 and case=="no_exposure" and (k=="AutoExposureBias" or
                    k=="LocalExposureShadowContrastScale") then return nil end
                if i==2 and case=="no_local" and k=="LocalExposureShadowContrastScale" then return nil end
                return data[k]
            end,
            __newindex=function(_,k,v)
                writes=writes+1
                if i==2 and case=="reject" and k=="LumenFinalGatherQuality" and v>1 then
                    error("unsupported setting")
                end
                if i==2 and case=="ignore" and k=="bOverride_BloomIntensity" and v then return end
                if i==2 and (case=="no_gi" or case=="vsm_stable_gi") and k=="DynamicGlobalIlluminationMethod" and v==0 then
                    error("unsupported GI method")
                end
                data[k]=v
            end})
        a.CaptureComponent2D=c
        function a:K2_SetActorLocationAndRotation() return true end
        function a:K2_DestroyActor() self.destroyed=true end
        function c:CaptureScene()
            if failRight and i==2 then failRight=false;error("abort right") end
            cuts[i][#cuts[i]+1]=self.bCameraCutThisFrame
            self.bCameraCutThisFrame=false
        end
        return a
    end
    local env={pcall=pcall, type=type, math=math, string=string, ipairs=ipairs,
        print=function(s) messages[#messages+1]=s end,
        StaticFindObject=function(k)
            lookups=lookups+1
            if k:match(":SetShowFlagSettings$") then return nil end
            if k:match("Default__Engine$") then lib.NearClipPlane=3 end
            if k:match("Default__") then return lib end
            return object()
        end}
    local mod=assert(load(source,"rig","t",env))()
    local shot={pc=pc,world=world,pawn=object(),camera=object(),x=10,y=0,z=180,
        pitch=0,yaw=0,roll=0,fov=90}
    if vsm then
        function shot.pawn:GetClass() return self end
        function shot.pawn:GetFName() return self end
        function shot.pawn:ToString()
            if stablePawn then return stablePawn end
            if case=="vsm_bias_dlc" then return "CH_FPPCharacter_DLC_C" end
            return case=="vsm_rays_other" and "OtherPawn_C" or "CH_FPPCharacter_C"
        end
    end
    if case=="history" then shot.camera.bGameCameraCutThisFrame=false end
    local trim
    local bg=case:match("^bg")~=nil
    local probe=case:match("^lens_retry_direct")~=nil
    local direct=case:match("^lens_direct")~=nil
    if bg or case:match("^lens") or vsm then
        trim={{x=.05,y=.04,w=.8,h=.9},{x=.15,y=.08,w=.8,h=.9}}
        if case=="lens_bounds" then trim[2].x=.3 end
        if case=="lens_direct_missing" then trim=nil end
    end
    local initial=values[rays]
    local rig,why=mod.create(shot,width,height,1,trim,113.1,profile,probe or direct or bg and case~="bg_umg"
        or vsm and case~="vsm_umg" and case~="vsm_rays_window" and case~="vsm_stable_window" and case~="vsm_bias_window")
    if biasTest then
        assert(rig,why)
        if case=="vsm_bias_dlc" or case=="vsm_bias_window" or not profile then
            return mod.destroy(rig) and floatReads==0 and biasWrites==0
        end
        if case=="vsm_bias_missing" or case=="vsm_bias_half" or case=="vsm_bias_positive" then
            local old=case=="vsm_bias_half" and -.5 or case=="vsm_bias_positive" and .01 or 0
            return mod.destroy(rig) and values[bias]==old and biasWrites==0 and values[cache]==1
        end
        if case=="vsm_bias_exception" then
            assert(values[bias]==0 and values[cache]==0 and biasWrites==2)
            return mod.destroy(rig) and values[cache]==1
        end
        assert(values[bias]==-1 and biasWrites==1 and rig.light:find("vsm-local-bias=-1",1,true))
        local before=floatReads
        for i=1,10 do assert(mod.render(rig,shot,shot) and mod.restoreMain()) end
        assert(floatReads==before)
        if case=="vsm_bias_external" then
            values[bias]=-1.25
            return mod.destroy(rig) and values[bias]==-1.25 and biasWrites==1 and values[cache]==1
        elseif case=="vsm_bias_nested" then
            local second=assert(mod.create(shot,width,height,1,trim,113.1,"fast",true))
            assert(mod.destroy(rig) and values[bias]==-1 and biasWrites==1)
            assert(mod.destroy(second))
        end
        return mod.destroy(rig) and values[bias]==0 and biasWrites==2 and values[cache]==1 and values[rays]==8
    end
    if stable then
        assert(rig,why)
        assert(floatReads==0 and biasWrites==0)
        local lite=profile=="lite-stable" and case~="vsm_stable_gi"
        local opts=fields[#fields]
        assert(rig.light:find(lite and "profile=lite" or "profile=fast",1,true))
        assert(opts.DynamicGlobalIlluminationMethod==(lite and 0 or 1))
        assert(opts.ReflectionMethod==(lite and 0 or 2))
        if case=="vsm_stable_other" then
            return mod.destroy(rig) and reads==0 and #enableWrites==0 and #commands==0 and rayWrites==0
        end
        if case=="vsm_stable_off" or case=="vsm_stable_window" then
            assert(mod.destroy(rig))
            return values[enable]==(case=="vsm_stable_off" and 0 or 1) and #enableWrites==0 and #commands==0 and rayWrites==0
        end
        if case=="vsm_stable_ignore" or case=="vsm_stable_exception" or case=="vsm_stable_readback_done" then
            assert(values[enable]==1 and values[cache]==0 and values[rays]==(lite and 4 or 8))
            assert(rig.light:find("vsm-cache=off",1,true))
            assert(mod.destroy(rig))
            local expect=case=="vsm_stable_ignore" and "0" or "01"
            return table.concat(enableWrites)==expect and values[cache]==1 and values[rays]==8
        end
        assert(rig.light:find("vsm-enable=off",1,true))
        assert(values[enable]==0 and values[cache]==1 and values[rays]==8)
        local before=reads
        for i=1,10 do assert(mod.render(rig,shot,shot) and mod.restoreMain()) end
        assert(before==reads and table.concat(enableWrites)=="0")
        if case=="vsm_stable_nested" then
            local other=assert(mod.create(shot,width,height,1,trim,113.1,lite and "fast-stable" or "lite-stable",true))
            assert(mod.destroy(rig) and values[enable]==0 and table.concat(enableWrites)=="0")
            assert(mod.destroy(other))
        elseif case=="vsm_stable_external" then
            values[enable]=1
            return mod.destroy(rig) and values[enable]==1 and #enableWrites==1
        elseif case=="vsm_stable_travel" then
            function world:IsValid() return false end
            function pc:IsValid() return false end
        end
        assert(mod.destroy(rig) and mod.destroy(rig))
        return values[enable]==1 and #commands==0 and rayWrites==0
            and table.concat(enableWrites)==(case=="vsm_stable_retry" and "011" or "01")
    end
    if detail then
        assert(rig,why)
        local skip=case=="vsm_rays_other" or case=="vsm_rays_window" or case=="vsm_rays_disabled"
        local changed=profile=="lite" and initial>4 and not skip and case~="vsm_rays_missing"
            and case~="vsm_rays_ignore" and case~="vsm_rays_exception"
        assert(values[rays]==(changed and 4 or initial))
        assert((rig.light:find("vsm-local-rays=4",1,true)~=nil)==changed)
        if case=="vsm_rays_other" or case=="vsm_rays_window" then assert(reads==0) end
        if skip then assert(#commands==0) end
        local calls=reads
        for i=1,10 do assert(mod.render(rig,shot,shot) and mod.restoreMain()) end
        assert(calls==reads)
        if case=="vsm_rays_external" then
            values[rays]=2
            return mod.destroy(rig) and values[rays]==2 and values[cache]==1 and rayWrites==1
        elseif case=="vsm_rays_nested" then
            local second=assert(mod.create(shot,width,height,1,trim,113.1,"fast",true))
            assert(mod.destroy(rig) and values[rays]==8 and values[cache]==0)
            assert(mod.destroy(second) and values[cache]==1)
        elseif case=="vsm_rays_cache_off" then
            return mod.destroy(rig) and values[rays]==8 and #commands==0 and values[cache]==0
        elseif case=="vsm_rays_travel" then
            function world:IsValid() return false end
            function pc:IsValid() return false end
        end
        local expect=case=="vsm_rays_exception" and 2 or case=="vsm_rays_ignore" and 1
            or case=="vsm_rays_retry" and 3 or changed and 2 or 0
        return mod.destroy(rig) and mod.destroy(rig) and rayWrites==expect and values[rays]==initial and values[cache]==1
    end
    if vsm then
        local key="r.Shadow.Virtual.Cache"
        if case=="vsm_fail" then return not rig and #commands==0 end
        assert(rig,why)
        if case=="vsm_disabled" or case=="vsm_off" or case=="vsm_umg" or case=="vsm_ignore" or case=="vsm_exception" then
            assert(not rig.light:find("vsm-cache=off",1,true))
            assert(mod.destroy(rig))
            assert(values[key]==(case=="vsm_off" and 0 or 1))
            return table.concat(commands)==(case=="vsm_ignore" and "0" or case=="vsm_exception" and "01" or "")
        end
        assert(rig.light:find("vsm-cache=off",1,true) and values[key]==0)
        local start=lookups
        for i=1,10 do assert(mod.render(rig,shot,shot) and mod.restoreMain()) end
        assert(lookups==start and #commands==1 and values[key]==0)
        if case=="vsm_external" then
            values[key]=2
            return mod.destroy(rig) and values[key]==2 and #commands==1
        elseif case=="vsm_nested" then
            local other=assert(mod.create(shot,width,height,1,trim,113.1,profile,true))
            assert(mod.destroy(other) and values[key]==0 and #commands==1)
        elseif case=="vsm_retry" then
            return mod.destroy(rig) and values[key]==1 and table.concat(commands)=="011"
        elseif case=="vsm_wrapper" then
            function pc:GetWorld()
                local alias=object()
                function alias:GetFullName() return world:GetFullName() end
                return alias
            end
            function instance:IsValid() return false end
        elseif case=="vsm_travel" or case=="vsm_pending" then
            function world:IsValid() return false end
            function pc:IsValid() return false end
            if case=="vsm_pending" then
                function instance:IsValid() return false end
                local ok,msg=mod.destroy(rig)
                assert(not ok and msg=="shadow_cache_restore_pending" and values[key]==0)
                function instance:IsValid() return true end
                assert(mod.restoreMain())
            end
        end
        assert(mod.destroy(rig) and mod.destroy(rig))
        return values[key]==1 and table.concat(commands)=="01" and messages[#messages]:find("restored")~=nil
    end
    if direct and case~="lens_direct" then
        assert(not rig and why=="projection_unavailable")
        for i,actor in ipairs(actors) do assert(actor.destroyed and #cuts[i]==0) end
        return true
    end
    if probe then
        assert(#actors==4 and actors[1].destroyed and actors[2].destroyed)
        if case=="lens_retry_direct_fail" then
            assert(not rig and why=="projection_reset")
            assert(actors[3].destroyed and actors[4].destroyed)
        else
            assert(rig and rig.targets.packed and rig.light:find("probe=left/right+2",1,true))
            assert(rig.targets[1].SizeX==width and rig.targets[2].SizeX==width+2)
            assert(cells[3].bUseCustomProjectionMatrix and cells[4].bUseCustomProjectionMatrix)
            assert(mod.render(rig,shot,shot))
            assert(mod.destroy(rig))
        end
        return true
    end
    if case=="unpaired" then
        assert(not rig and why=="asymmetric_history")
        for i=1,2 do assert(actors[i].destroyed and #cuts[i]==0 and not cells[i].TextureTarget) end
        return true
    end
    assert(rig,why)
    assert(rig.width==width and rig.height==height)
    if bg then
        local cam=object()
        shot.pawn.Camera=cam
        function shot.pawn:GetClass() return self end
        function shot.pawn:GetFName() return self end
        function shot.pawn:ToString()
            return case=="bg_npc" and "NPC_C" or case=="bg_destroy" and "CH_FPPCharacter_DLC_C" or "CH_FPPCharacter_C"
        end
        function cam:GetOwner() return case=="bg_owner" and object() or shot.pawn end
        function cam:GetFullName() return case=="bg_actor" and "CineCameraComponent World" or "MyCameraComponent World" end
        function pc:GetViewTarget() return case=="bg_view" and object() or shot.pawn end
        cam.bIsActive=case~="bg_inactive"
        pc.bCinematicMode=case=="bg_cinema"
        cam.PostProcessBlendWeight=case=="bg_blend" and .5 or 1
        local base={DynamicGlobalIlluminationMethod=1,bOverride_DynamicGlobalIlluminationMethod=false,
            ReflectionMethod=1,bOverride_ReflectionMethod=true,BloomIntensity=.67,bOverride_BloomIntensity=false,
            AutoExposureBias=1,bOverride_AutoExposureBias=true,AmbientOcclusionIntensity=.4,
            bOverride_AmbientOcclusionIntensity=false,MotionBlurAmount=0,bOverride_MotionBlurAmount=true}
        if case=="bg_missing" then base.ReflectionMethod=nil end
        local original={}
        for k,v in pairs(base) do original[k]=v end
        local changes,failRestore=0,case=="bg_rollback"
        local function settings()
            local data=base
            if case=="bg_copy" then data={}; for k,v in pairs(base) do data[k]=v end end
            return setmetatable({},{
                __index=function(_,k) return data[k] end,
                __newindex=function(_,k,v)
                    changes=changes+1
                    assert(k~="AutoExposureBias" and k~="bOverride_AutoExposureBias")
                    if failRestore and k=="BloomIntensity" and v==original.BloomIntensity then
                        failRestore=false
                        error("one failed restore")
                    end
                    data[k]=v
                    if case=="bg_partial" and k=="BloomIntensity" and v==0 then error("partial") end
                end})
        end
        setmetatable(cam,{__index=function(_,k) if k=="PostProcessSettings" then return settings() end end})
        local eyeWrites=writes
        assert(not mod.background(rig,shot,true) and changes==0)
        assert(mod.render(rig,shot,shot))
        local ok,reason=mod.background(rig,shot,true)
        local ready=case=="bg_on" or case=="bg_external" or case=="bg_destroy" or case=="bg_late" or case=="bg_rollback"
        assert(ok==ready,reason)
        local count=changes
        if ready then
            assert(base.DynamicGlobalIlluminationMethod==0 and base.bOverride_DynamicGlobalIlluminationMethod)
            assert(base.ReflectionMethod==0 and base.bOverride_ReflectionMethod)
            assert(base.BloomIntensity==0 and base.bOverride_BloomIntensity)
            assert(base.AmbientOcclusionIntensity==0 and base.bOverride_AmbientOcclusionIntensity)
        elseif case~="bg_copy" and case~="bg_partial" then assert(count==0) end
        if case=="bg_late" then
            for i=1,7 do assert(mod.background(rig,shot,true)) end
        end
        if case=="bg_external" or case=="bg_late" then
            base.ReflectionMethod=2
            original.ReflectionMethod=2
            for i=1,24 do ok,reason=mod.background(rig,shot,true) end
            assert(not ok and reason=="overridden")
            count=changes
            ready=false
        end
        for i=1,60 do assert(mod.background(rig,shot,true)==ready and changes==count) end
        assert(mod.render(rig,shot,shot))
        if case=="bg_rollback" then
            ok,reason=mod.background(rig,nil,false)
            assert(not ok and reason=="rollback")
            ok,reason=mod.background(rig,shot,true)
            assert(not ok and reason=="rollback")
        elseif case~="bg_destroy" then assert(not mod.background(rig,nil,false)) end
        assert(mod.destroy(rig))
        assert(writes==eyeWrites)
        for i=1,2 do
            local p=fields[i]
            assert(p.DynamicGlobalIlluminationMethod==1 and p.ReflectionMethod==2)
            assert(p.AutoExposureBias==1 and not p.bOverride_AutoExposureBias)
            assert(p.BloomIntensity==.30 and p.bOverride_BloomIntensity)
        end
        for k,v in pairs(original) do assert(base[k]==v,k) end
        return true
    end
    for i=1,2 do
        assert(rig.targets[i].SizeX==width+(direct and i==2 and 2 or 0) and rig.targets[i].SizeY==height)
        assert(rig.components[i].LODDistanceFactor==(width>2560 and .50 or width>=2048 and .55 or width>=1792 and .72 or width>=1536 and .88 or nil))
    end
    if case=="no_exposure" or case=="no_gi" then
        assert(#cells==4 and rig.light:find("fallback=lite_unavailable"))
        assert(rig.light:find("profile=fast"))
        for i=1,2 do
            assert(actors[i].destroyed and #cuts[i]==0)
            assert(rig.components[i]==cells[i+2] and fields[i+2].DynamicGlobalIlluminationMethod==1)
            assert(fields[i+2].AutoExposureBias==1 and not fields[i+2].bOverride_AutoExposureBias)
        end
        assert(mod.destroy(rig))
        return true
    end
    if case=="lens_retry" then
        assert(#cells==4 and not rig.targets.packed)
        if profile then assert(rig.light:find("profile="..profile)) end
        assert(not cells[3].bUseCustomProjectionMatrix and not cells[4].bUseCustomProjectionMatrix)
        assert(mod.destroy(rig))
        return true
    end
    assert(rig.targets.packed==(case=="lens" or direct))
    local enhanced=width>=1536
    local detail=width>=1792
    for i=1,2 do
        local p=fields[i]
        if trim then assert(cells[i].bUseCustomProjectionMatrix==(case=="lens" or direct)) end
        assert(cells[i].bAlwaysPersistRenderingState and not cells[i].bCaptureEveryFrame)
        assert(p.FilmGrainIntensity==0 and p.bOverride_FilmGrainIntensity)
        assert(p.MotionBlurAmount==0 and p.bOverride_MotionBlurAmount)
        assert(p.bOverride_DynamicGlobalIlluminationMethod and p.DynamicGlobalIlluminationMethod==(profile=="lite" and 0 or 1))
        if profile=="lite" then
            assert(rig.light:find("profile=lite") and p.bOverride_ReflectionMethod and p.ReflectionMethod==0)
            assert(p.AutoExposureBias==-1.5 and p.bOverride_AutoExposureBias)
            assert(p.LocalExposureShadowContrastScale==1)
            assert(p.LocalExposureHighlightContrastScale==1)
            assert(p.bOverride_AmbientOcclusionIntensity and p.AmbientOcclusionIntensity==0)
            assert(not p.bOverride_LumenFinalGatherQuality and not p.bOverride_ScreenSpaceReflectionQuality)
            assert(p.LensFlareIntensity==0 and p.BloomIntensity==.12)
        elseif profile=="fast" then
            assert(rig.light:find("profile=fast") and p.ReflectionMethod==2 and p.bOverride_ReflectionMethod)
            assert(not p.bOverride_AutoExposureBias and not p.bOverride_LocalExposureShadowContrastScale)
            assert(p.LumenSurfaceCacheResolution==.5 and p.LumenFinalGatherQuality==1)
            assert(p.LumenSceneLightingUpdateSpeed==.5 and p.LumenFinalGatherLightingUpdateSpeed==.5)
            assert(p.LumenSceneLightingQuality==.6875 and p.LumenDiffuseColorBoost==1.06)
            assert(p.ScreenSpaceReflectionQuality==32 and p.ScreenSpaceReflectionMaxRoughness==.205)
            assert(p.ScreenSpaceReflectionIntensity==58 and p.LensFlareIntensity==0 and p.BloomIntensity==.30)
        elseif not enhanced then
            for name,value in pairs(baseline) do
                assert(p[name]==value and not p["bOverride_"..name],name)
            end
        else
            assert(p.LumenSurfaceCacheResolution==(case=="missing" and .5 or detail and .625 or .5625))
            assert(p.bOverride_LumenSurfaceCacheResolution==(case~="missing"))
            assert(p.LumenFinalGatherQuality==(detail and case~="reject" and 1.125 or 1))
            assert(p.bOverride_LumenFinalGatherQuality==(case~="reject"))
            assert(p.BloomIntensity==(case=="ignore" and .675 or .45))
            assert(p.bOverride_BloomIntensity==(case~="ignore"))
            assert(p.ReflectionMethod==(case=="lumen" and 1 or 2))
            assert(p.bOverride_ReflectionMethod)
            assert(p.bOverride_ScreenSpaceReflectionQuality==(case~="lumen"))
            assert(p.LumenFinalGatherLightingUpdateSpeed==.75 and p.bOverride_LumenFinalGatherLightingUpdateSpeed)
            assert(p.ScreenSpaceReflectionIntensity==(case=="lumen" and 100 or 72))
            assert(p.ScreenSpaceReflectionMaxRoughness==(case=="lumen" and .6 or .32))
        end
    end
    local count=writes
    local left={x=10,y=-3.2,z=180,pitch=0,yaw=179,roll=0,fov=90}
    local right={x=10,y=3.2,z=180,pitch=0,yaw=179,roll=0,fov=90}
    if case=="history" then
        assert(rig.light:find("persist=1 cut_pair=1 cut_game=1 taa_override=on/on taa_setter=0"))
        local setup=lookups
        local ns=2500000000000000
        local function pair(wanted,dt,force)
            ns=ns+(dt or 13000000)
            local ok,err,reset=mod.render(rig,left,right,force,ns)
            assert(ok and not err and reset==wanted)
            for _,list in ipairs(cuts) do assert(list[#list]==wanted) end
            assert(lookups==setup and flagReads==2 and writes==count)
        end
        pair(false)
        -- Game-directed camera cut without any measurable camera travel.
        shot.camera.bGameCameraCutThisFrame=true
        pair(true); pair(false)
        shot.camera.bGameCameraCutThisFrame=false
        pair(false)
        shot.camera.bGameCameraCutThisFrame=true
        pair(true)
        shot.camera.bGameCameraCutThisFrame=false
        pair(false,90000000); pair(true,90000001); pair(false)
        pair(true,-1); pair(false)
        left.roll=60
        pair(true); pair(false)
        left.roll=179
        pair(true)
        left.roll=-179
        pair(false)
        left.pitch,left.yaw,left.roll=89,0,0
        pair(true)
        left.yaw,left.roll=180,180
        pair(false)
        right.pitch,right.roll=30,30
        pair(true); pair(false)
        right.fov=110
        pair(true); pair(false)
        failRight=true
        local ok,why=mod.render(rig,left,right,false,ns+10000000)
        assert(not ok and why=="capture_right")
        pair(true); pair(false)
        pair(true,13000000,true); pair(false)
        assert(mod.destroy(rig))
        return true
    elseif case=="no_cut" then
        assert(rig.light:find("cut_pair=0 cut_game=0 taa_override=unknown/unknown"))
        local ok,err,reset=mod.render(rig,left,right,true)
        assert(ok and not err and reset)
        assert(mod.destroy(rig))
        return true
    elseif case=="refuse_cut" then
        assert(rig.light:find("cut_pair=1"))
        local ok,err=mod.render(rig,left,right,true)
        assert(not ok and err=="cut_rejected" and #cuts[1]==0 and #cuts[2]==0)
        assert(mod.destroy(rig))
        return true
    end
    local function frame(expect,cut)
        assert(mod.render(rig,left,right,cut))
        for _,list in ipairs(cuts) do assert(list[#list]==expect) end
        assert(writes==count)
    end
    if case=="lens" or direct then
        local function rays()
            for i,eye in ipairs({left,right}) do
                local m,t=cells[i].CustomProjectionMatrix,trim[i]
                local half=math.tan(math.rad(eye.fov*.5))
                -- Cover the original optical axis, four corners and interior.
                for _,x in ipairs({0,.3,.5,.75,1,t.x,t.x+t.w,t.x+.5*t.w/width,t.x+t.w*(width-.5)/width}) do
                    for _,y in ipairs({0,.5,1}) do
                        local rx,ry=(2*x-1)*half,(1-2*y)*half*height/width
                        local u=(1+rx*m.XPlane.X+m.ZPlane.X)*.5
                        local v=(1-ry*m.YPlane.Y-m.ZPlane.Y)*.5
                        -- The compositor's unscaled Texture2D.Load removes
                        -- exactly one guard column on each right RT edge.
                        local pixel=u*rig.targets[i].SizeX-(direct and i==2 and 1 or 0)
                        assert(math.abs(pixel-width*(x-t.x)/t.w)<1e-8)
                        assert(math.abs(v*height-height*(y-t.y)/t.h)<1e-8)
                    end
                end
                assert(m.ZPlane.W==1 and m.WPlane.Z==3 and m.WPlane.W==0 and m.ZPlane.Z==0)
            end
        end
        left.fov,right.fov=113.1,113.1
        rays()
        frame(false)
        left.fov,right.fov=111,115
        frame(false)
        rays()
        right.fov=111
        frame(false)
        rays()
    end
    frame(false)
    left.yaw,right.yaw=-179,-179
    frame(false)
    for _=1,80 do left.x,right.x=left.x+2,right.x+2;frame(false) end
    left.x,right.x=left.x+250,right.x+250
    frame(true)
    frame(false)
    right.yaw=12
    frame(true)
    frame(false)
    frame(true,true)
    frame(false)
    assert(mod.destroy(rig))
    return true
end
"""


class RigOptics(unittest.TestCase):
    def run_case(self, width, case="normal", profile=None, height=None, stable_pawn=None):
        lua = LuaRuntime(unpack_returned_tuples=True, register_eval=False, register_builtins=False)
        self.assertTrue(lua.execute(CHECK)(SOURCE, width, case, profile, height, stable_pawn))

    def test_virtual_shadow_cache_direct_only_and_rollback(self):
        for case in ("active","disabled","off","umg","ignore","exception","external",
                     "nested","travel","pending","fail","retry","wrapper"):
            with self.subTest(case=case):
                self.run_case(2337,"vsm_"+case,"lite",2559)

    def test_scoped_virtual_shadow_parameters(self):
        for case in ("0","1","2","3","4","5","8","disabled","nested","travel","retry","missing",
                     "window","other","cache_off","external","ignore","exception"):
            with self.subTest(case=case):
                self.run_case(2337,"vsm_rays_"+case,"lite",2559)
        for profile in (None, "fast"):
            with self.subTest(profile=profile):
                self.run_case(2337,"vsm_rays_8",profile,2559)

    def test_scoped_conventional_shadow_maps(self):
        for profile in ("lite-stable","fast-stable"):
            for pawn in ("CH_FPPCharacter_C","CH_FPPCharacter_DLC_C","CH_FPPCharacter_DLC_Murphy_C"):
                for case in ("active","off","window","nested","ignore","exception",
                             "readback","travel","external","retry"):
                    with self.subTest(case=case,profile=profile,pawn=pawn):
                        self.run_case(2337,"vsm_stable_"+case,profile,2559,pawn)
            self.run_case(2337,"vsm_stable_other",profile,2559,"CH_FPPCharacter_DLC_NPC_C")
        self.run_case(2337,"vsm_stable_gi","lite-stable",2559)

    def test_scoped_shadow_page_bias(self):
        for profile in ("lite","fast"):
            for case in ("active","half","positive","external","nested","missing","exception","dlc","window"):
                with self.subTest(case=case,profile=profile):
                    self.run_case(2337,"vsm_bias_"+case,profile,2559)
        self.run_case(2337,"vsm_bias_active",None,2559)

    def test_direct_gameplay_only_main_view_budget_and_rollback(self):
        for case in ("on","destroy","external","late","partial","rollback","copy","missing",
                     "view","owner","actor","npc","cinema","inactive","blend","umg"):
            with self.subTest(case=case):
                self.run_case(2113, "bg_"+case, "fast", 2305)

    def test_direct_projection_retry_keeps_width_tags_and_both_lenses(self):
        for case in ("lens_retry_direct","lens_retry_direct_fail"):
            with self.subTest(case=case):
                self.run_case(2113, case, "fast", 2305)

    def test_direct_one_to_one_asymmetric_projection_and_no_umg_fallback(self):
        for case in ("lens_direct","lens_direct_copy","lens_direct_fail","lens_direct_missing"):
            for w,h in ((1153,1153),(1825,2001),(2113,2305),(2557,2559)):
                with self.subTest(case=case, size=(w,h)):
                    self.run_case(w, case, "fast", h)

    def test_fixed_pixel_count_and_projection_in_all_light_profiles(self):
        for profile in (None, "fast", "lite"):
            for w,h in ((1280,1280),(1824,2000),(1856,1984),(2048,2048),(2112,2304),(2560,2560),(2640,2880),(2800,3056)):
                with self.subTest(profile=profile, size=(w,h)):
                    self.run_case(w, "lens", profile, h)

    def test_lite_incomplete_pair_discards_both_cameras(self):
        for case in ("no_exposure", "no_gi", "no_local", "lens_retry"):
            with self.subTest(case=case):
                self.run_case(1856, case, "lite", 1984)

    def test_low_cost_reflections_override_explicit_ray_tracing_only_in_fast_mode(self):
        self.run_case(2048, "lumen", "fast")

    def test_quality_tiers_and_discontinuities(self):
        for width in (1280, 1536, 1792, 2048):
            with self.subTest(width=width):
                self.run_case(width)

    def test_keep_explicit_lumen_reflections(self):
        self.run_case(1792, "lumen")

    def test_missing_and_rejected_fields_are_symmetric(self):
        for failure in ("missing", "reject", "ignore"):
            with self.subTest(failure=failure):
                self.run_case(2048, failure)

    def test_packed_projection_and_paired_fallback(self):
        for case in ("lens", "lens_bounds", "lens_partial", "lens_copy", "lens_failure", "lens_retry"):
            with self.subTest(case=case):
                self.run_case(2048, case)

    def test_paired_temporal_history(self):
        for case in ("history", "no_cut", "refuse_cut", "unpaired"):
            for profile in ("fast", "lite"):
                with self.subTest(case=case, profile=profile):
                    self.run_case(1824, case, profile, 2000)


if __name__ == "__main__":
    unittest.main()
