-- UE4SS 4.x. The only task is a callback on the game thread. The channel
-- stays inactive during ordinary launches without the companion host.
local config=require("rcvr_paths")
local stream=require("stream")
local rig=require("rig")
local display=require("display")
local familyCamera,pendingFamily
local function releaseFamily(a)
    if not a then return end
    local ok,done=pcall(familyCamera.destroy,a)
    if ok and done then pendingFamily=nil else pendingFamily=a end
end
local function createLayer(sample,a,p,protect)
    if a.family then return display.openFamily(sample,protect) end
    return display.create(sample,a.targets,p.trim,protect)
end
local controls=require("controls")
local read,close=stream.reader(config.root.."/frame.rcvr")
local active,layer,owner,lastId,lastTime,exported,worldName,pawnName
local probePair=false
local paused,frames,skip,blocked,missed,lastStatus=nil,0,0,false,0,nil
local tornTicks,receivedAt,expired=0,0,false
local avatar,body,generation,bodyFailed,bodyFrames,bodyMissed
local lastBodyNs,bodyRetries=nil,0
local equipment,noEquipment,storyHud,cast
local returnGrip,gunGuard
local function releaseGun()
    if gunGuard and avatar and avatar.endSceneGun then
        local ok,done=pcall(avatar.endSceneGun)
        gunGuard=not ok or done==false
    end
end
local function sceneGun(s,p,rig,stage,action)
    if not returnGrip or returnGrip.token~=p.token or returnGrip.world~=s.worldId
        or returnGrip.rebindBy and p.ns>returnGrip.rebindBy
        or returnGrip.pawn~=s.pawnId or p.preview or p.flags&2~=0 then
        returnGrip=nil
        releaseGun()
        return
    end
    if avatar and avatar.sceneGun then
        gunGuard=true
        pcall(avatar.sceneGun,s,rig,returnGrip.side,stage,action and returnGrip)
    end
end
local function saveGrip(s,p)
    if not returnGrip and equipment and equipment.sceneGrip then
        returnGrip=equipment.sceneGrip(s,p)
        if returnGrip then
            print(("[RCVR2] SCENE hand=%s class=%s\n"):format(returnGrip.side or "empty",returnGrip.class or "none"))
        end
    end
    if returnGrip then returnGrip.untilNs=nil end
end
-- The game's director owns the viewport while the tracked rig is released.
-- Its actor mask therefore cannot live on 'active'.
local directorCast
local function releaseCast()
    if not directorCast then return end
    if directorCast.layout and controls.filmLayout then pcall(controls.filmLayout,nil,nil,false) end
    if directorCast.marker then pcall(display.destroy,directorCast.marker) end
    if cast then pcall(cast.reset,directorCast) end
    directorCast=nil
end
local function castStep(handle,s,p,cut,director)
    if cast==nil then
        local loaded,m=pcall(require,"cast_vr")
        cast=loaded and m or false
    end
    if cast then
        local ok=pcall(cast.step,handle,s,p.ns,cut,director)
        if not ok then pcall(cast.reset,handle) end
    end
end
local origin,lastShot,gameFrames,actionHint=nil,nil,0,nil
local tried,muted,restorePending=false,false,false
local skippedPairs,cycles=0,0
local motionUntil,lastMain,pairSkips=0,0,0
local rawRepeat,rawFire,rawThrough=false,0,0
local fxRepeat,fxDuplicates=false,0
local activeFX,fxMain,lastBudget=0,0,nil
local watchIdle=0
local function log(s)
    if s~=lastStatus then print("[RCVR2] "..s.."\n");lastStatus=s end
end
local sent
local function status(state)
    if not owner or sent==state then return end
    local file=io.open(config.root.."/QA/state.txt","wb")
    if file then
        file:write(tostring(owner)," ",state,"\n")
        file:close()
        sent=state
    end
end
local function releaseBody()
    if equipment then equipment.reset() end
    if body then pcall(avatar.destroy,body) end
    body,generation,bodyFrames,bodyMissed=nil,nil,0,0
end
local function restore(periodic)
    if muted or restorePending then
        local ok,done=pcall(rig.restoreMain)
        muted,restorePending=false,not (ok and done)
        if restorePending or not periodic or cycles==1 then
            log(restorePending and "VIEWPORT restore pending" or "VIEWPORT restored")
        end
    end
    skippedPairs=0
end
local function releaseOverlay(handle)
    local hud=storyHud or (package and package.loaded and package.loaded.hud)
    if hud and hud.releaseLayer then pcall(hud.releaseLayer,handle) end
end
-- Lost viewport roots can recur each time UE collects widgets. Limit a
-- burst of broken mounts without spending a lifetime budget on normal GC.
-- This runs only on a failed mark. p.ns is the advancing XR display clock.
local function recoverable(rig,ns)
    local attempts=rig.layerLosses
    if not attempts then attempts={};rig.layerLosses=attempts end
    while attempts[1] and ns-attempts[1]>=2000000000 do table.remove(attempts,1) end
    if #attempts>=3 then return false end
    attempts[#attempts+1]=ns
    return true
end
local vrPanel,menuFault
local function stop(reason,request,nextView)
    releaseGun()
    if nextView~="STEREO ACTION" then actionHint=nil end
    if not nextView then returnGrip=nil end
    releaseCast()
    restore()
    if activeFX>0 and frames%240~=0 then
        log(("COST final pairs=%d omitted=%d fx=%d fxMain=%d fxDupOmitted=%d"):format(frames,pairSkips,activeFX,fxMain,fxDuplicates))
    end
    activeFX,fxMain,lastBudget=0,0,nil
    watchIdle=0
    cycles,motionUntil,lastMain,pairSkips=0,0,0,0
    rawRepeat,rawFire,rawThrough=false,0,0
    fxRepeat,fxDuplicates=false,0
    tried,origin,lastShot,gameFrames=false,nil,nil,0
    controls.reset()
    releaseBody()
    bodyFailed=false
    lastBodyNs,bodyRetries=nil,0
    noEquipment=false
    if storyHud then pcall(storyHud.resetStoryOnly) end
    if layer then releaseOverlay(layer);pcall(display.destroy,layer);layer=nil end
    if cast then pcall(cast.reset,active) end
    if active then
        if active.family then
            pcall(rig.familyShadows,active,false)
            releaseFamily(active)
        else pcall(rig.destroy,active) end
        active=nil
    end
    probePair=false
    worldName,pawnName,frames=nil,nil,0
    local embedded=false
    if request and not menuFault and not blocked then
        local ok,result=pcall(function()
            vrPanel=vrPanel or require("menu_vr")
            return vrPanel.show(request)
        end)
        if ok then embedded=result
        else
            menuFault=true
            print("[RCVR2] VR menu fallback "..tostring(result).."\n")
            if vrPanel then pcall(vrPanel.clear) end
        end
    elseif vrPanel then pcall(vrPanel.clear) end
    status(embedded=="tabs" and "MONO TABS" or embedded and (vrPanel.paused() and "MONO VRP" or "MONO VR") or blocked and "ERROR"
        or nextView
        or reason and reason:sub(1,6)=="MOVIE " and "MONO MOVIE"
        or reason and (reason:sub(1,5)=="MENU " or reason=="PAUSE") and "MONO MENU"
        or reason and reason:sub(1,6)=="POPUP " and "MONO POPUP" or "MONO")
    if reason then log(reason) end
end
local function fault(stage,why)
    blocked=true
    stop("STOP "..stage.." "..tostring(why))
end
local function suppress()
    tried=true
    local err
    muted,err=rig.suppressMain(active)
    if err=="rollback" then
        restorePending=true
        fault("viewport",err)
        return false
    end
    if muted then
        cycles=cycles+1
        if cycles==1 then log("VIEWPORT periodic, two captures") end
    else log("VIEWPORT unchanged "..tostring(err)) end
    return true
end
local function isPaused(s)
    if not paused or not paused:IsValid() then
        paused=StaticFindObject("/Script/Engine.Default__GameplayStatics")
    end
    return paused and paused:IsValid() and paused:IsGamePaused(s.world)
end
local actions={BP_AvatarRealScaleMesh_C=true,BP_AvatarRealScaleMesh_Murphy_C=true,BP_Lever_Opener_C=true,
               BP_Lever_OpenerDown_C=true,BP_Lever_Opener_Down_C=true,BP_Lever_Opener_Dlc_C=true}
local function viewTarget(s)
    local t=s.pc:GetViewTarget()
    if not (t and t:IsValid()) or t.bActorIsBeingDestroyed==true then return end
    local address=t.GetAddress and t:GetAddress()
    if t==s.pawn or (s.pawnId and address==s.pawnId) then return nil,address,true end
    return t:GetClass():GetFName():ToString(),address,false
end
-- As in the original RCVR pawn-action check, a scripted shot can still
-- belong to RoboCop's actual eye camera. Verify the manager's final pose,
-- not just the input lock. Sequencer can blend away while the view target
-- and the interaction flag still point at the local player.
local function pawnEyes(s,breach)
    local c=s.pawn.Camera
    if not c or not c:IsValid() then c=s.pawn.MyCameraComponent end
    if not c or not c:IsValid() or c.bIsActive~=true or c.bIsBeingDestroyed==true
        or c:GetClass():GetFName():ToString()~="MyCameraComponent" then return false end
    local owner=c:GetOwner()
    if not owner or not owner:IsValid() or not (owner==s.pawn or
        (s.pawnId and owner:GetAddress()==s.pawnId)) then return false end
    local at=c:K2_GetComponentLocation()
    if not breach and (at.X-s.x)^2+(at.Y-s.y)^2+(at.Z-s.z)^2>12^2 then return false end
    local rot=c:K2_GetComponentRotation()
    local pitch=rot.Pitch or rot.pitch
    if breach then
        -- A nearby reverse shot can still be well inside the distance
        -- guard. Use the player's own camera, including forward motion.
        local x,y,z,yaw=at.X,at.Y,at.Z,rot.Yaw
        if not ((x-breach.x)^2+(y-breach.y)^2<320^2 and math.abs(z-breach.z)<130
            and math.abs(pitch)<80 and math.abs(yaw)<1e6) then return false end
        s.x,s.y,s.z,s.pitch,s.yaw,s.roll,s.fov=x,y,z,pitch,yaw,0,breach.fov
        return true
    end
    return math.abs(pitch)<=80 and math.abs((pitch-s.pitch+180)%360-180)<=15
        and math.abs((rot.Yaw-s.yaw+180)%360-180)<=15
end
local function viewMode(s,name)
    local pc,pawn=s.pc,s.pawn
    if pc.bIsPaused==true or name:find("MAP_StartingMap",1,true)
        or name:lower():find("menu",1,true) then return "MENU" end
    -- Never infer a full-screen film from *any* playing media asset.
    -- RC plays MP4s on actual in-world TV sets and security monitors.
    if pc.bIsPlayingMovie==true or pc.bPlayingFullscreenVideo==true or
        name:find("MAP_Loading",1,true) or name:find("MAP_Movie",1,true) then return "MOVIE" end
    -- A loot window can also show the cursor. Only controls.modal may
    -- identify it as a popup, never the cursor alone.
    if pc.bShowMouseCursor==true then return "MENU",nil,true end
    local localTarget,disabled=pawn.bIsLocalViewTarget,pawn.bInputEnabled==false
    local cinematic=pc.bCinematicMode==true or pc.bInCinematicMode==true or
        pawn.bInCinematicMode==true or localTarget==false
    if cinematic or disabled or localTarget==nil then
        local own,actor
        if pc.GetViewTarget then
            local ok,id,target,isPawn=pcall(viewTarget,s)
            if ok then own,actor=isPawn,target end
            if ok and id then
                if id:find("FullscreenMovie",1,true) or id:find("FullScreenVideo",1,true) then return "MOVIE" end
                if actions[id] then return "ACTION",nil,nil,target end
                if id:match("^BP_PlayerInDialogue") then return "CINEMA",true,nil,target,true end
                if id:find("CameraActor",1,true) then return "CINEMA",true,nil,target end
            end
        end
        -- During L04 cuts the game briefly hands the camera back to
        -- the officer before it returns control. Keep the synthetic body
        -- and the weapon out of that interval, including full-FOV shots.
        if not (cinematic or disabled) then return end
        if s.murphy or s.fov<50 or own==false or localTarget==false then return "CINEMA" end
        if not cinematic then
            local c=pawn.PawnInteractionComponent
            if not (c and c:IsValid() and c.bIsInteracting==true) then return end
        end
        if own then
            local ok,eyes=pcall(pawnEyes,s)
            if ok and eyes then return "ACTION",nil,nil,actor end
        end
        return "CINEMA"
    end
end
-- L01 hands off to a generic Sequencer camera just after using the
-- double door. Correlate that handoff with the accepted interaction.
-- Never carry an actor handle or a camera override into the next shot.
local function routeAction(h,s,p,mode,film,dialogue)
    if not h or p.preview or s.murphy or h.token~=p.token or h.world~=s.worldId or h.pawn~=s.pawnId
        or p.ns<h.at or p.ns-h.at>(h.started and 6000000000 or 900000000)
        or dialogue or (mode and mode~="CINEMA" and mode~="ACTION") then return mode end
    local door=h.kind=="door"
    local explicit=door or h.kind=="lever" or h.kind=="use"
    -- The subtitle window also appears over a breach. Only a genuine
    -- dialogue target or choice takes priority over an accepted action.
    if film=="DIALOG" and (not explicit or controls and controls.dialogueChoice and controls.dialogueChoice()) then return mode end
    if explicit and not mode and s.pawn and s.pawn.bInputEnabled==false then mode="ACTION" end
    -- No extra frame of input latency on return, even after a short action.
    if not mode then
        return mode,not h.started and h or nil
    end
    local own=false
    if door and not p.family then
        local ok,eyes=pcall(pawnEyes,s,h)
        own=ok and eyes==true
    end
    local moved=(s.x-h.x)^2+(s.y-h.y)^2>320^2 or math.abs(s.z-h.z)>130 or math.abs(s.pitch)>82 or s.fov<48
    if moved and not explicit then return mode end
    if explicit then
        -- During the cut UE may place the cinematic camera below the map.
        -- Keep the most recent validated first-person transform in Direct.
        if moved and not p.family then
            local v=h.good or h
            s.x,s.y,s.z,s.pitch,s.yaw,s.roll,s.fov=v.x,v.y,v.z,v.pitch,v.yaw,v.roll,v.fov
        elseif not moved then
            local v=h.good or {}
            v.x,v.y,v.z,v.pitch,v.yaw,v.roll,v.fov=s.x,s.y,s.z,s.pitch,s.yaw,s.roll,s.fov
            h.good=v
        end
        if not h.started then
            if h.grip then returnGrip=h.grip end
            log("FIRST PERSON "..h.kind.." film="..tostring(film).." eyes="..tostring(own).." fallback="..tostring(moved))
        end
    end
    h.started=true
    return "ACTION",h
end
local function newAngle(old,s)
    return not old or (s.x-old.x)^2+(s.y-old.y)^2+(s.z-old.z)^2>150^2 or
        math.abs((s.yaw-old.yaw+180)%360-180)>35 or math.abs(s.pitch-old.pitch)>35 or
        math.abs((s.roll-old.roll+180)%360-180)>35 or math.abs(s.fov-old.fov)>20
end
local function changedShot(s)
    local old=lastShot
    lastShot=s
    return newAngle(old,s)
end
-- Leave staged shots on the original game viewport. The Classic path is
-- already mono here. Family still produces two views, of which the host
-- presents only the right one on a single shared screen.
local function scripted(s,p,world,mode,target,talk)
    local action=mode=="ACTION"
    local channel=action and "STEREO ACTION" or talk and "MONO DIALOG" or "MONO CUT"
    local h=directorCast
    if not h or active or h.worldId~=s.worldId or h.pawnId~=s.pawnId or h.world~=world
        or h.mode~=mode or h.family~=p.family then
        saveGrip(s,p)
        stop((p.family and "FAMILY " or "CLASSIC ")..(action and "eyes " or "screen ")..world,nil,channel)
        h={family=p.family,worldId=s.worldId,pawnId=s.pawnId,world=world,mode=mode,
            metroOpening=mode=="CINEMA" and not returnGrip and world:find("L02_PoliceStation_ALL",1,true)}
        directorCast=h
    end
    sceneGun(s,p,nil,"scene",action)
    if not p.family then status(channel);return end
    if not p.preview then
        local edit=target~=h.target or newAngle(h.last,s) or s.camera and s.camera.bGameCameraCutThisFrame==true
        h.target,h.last=target,s
        castStep(h,s,p,edit,s)
    end
    if action then
        -- The scripted head/lever owns the camera. Never mount the player's
        -- camera or generate a second body here. Tag the engine's live eyes
        -- every frame so the host can submit a projection instead of a quad.
        if not h.marker and (not h.retry or p.ns>=h.retry) then
            h.marker=display.openFamily(s,s.murphy or s.pawn:GetClass():GetFName():ToString()=="CH_FPPCharacter_DLC_C")
            h.retry=p.ns+250000000
        end
        if h.marker and not display.mark(h.marker,p.id,false) then
            pcall(display.destroy,h.marker)
            h.marker=nil
        end
        -- Rebuilding an invalidated HUD layer can take several ticks.
        -- Keep the first-person channel during a short gap so the host
        -- can hold the verified stereo pair. Never fabricate a marker.
        if h.marker then h.markerLost=nil
        else
            h.markerLost=h.markerLost or p.ns
            if p.ns-h.markerLost>=450000000 then channel="MONO CUT" end
        end
    end
    local layout=channel~="STEREO ACTION"
    if controls.filmLayout and (layout or h.layout) then
        h.layout=layout
        pcall(controls.filmLayout,s,p,layout)
    end
    status(channel)
end
-- Warm sound packages only with an active host. A missing optional audio
-- module must not block a menu action, body creation or the camera.
local warmingAudio
local function warmAudio(s,p,menu)
    if p.preview or (p.flags&10)~=0 or not (p.armInput or menu and p.menu) then return end
    if warmingAudio==nil then
        local ok,m=pcall(require,"audio_vr")
        warmingAudio=ok and m and m.prewarm or false
    end
    if warmingAudio then
        local ok,err=pcall(warmingAudio,s,p,menu)
        if not ok then
            warmingAudio=false
            log("AUDIO warm fallback "..tostring(err))
        end
    end
end
local function bodyStep(s,p,eyes)
    if bodyFailed then return end
    if p.flags&2~=0 or gameFrames<18 then
        if body then releaseBody() end
        warmAudio(s,p,false)
        return
    end
    if not body then
        avatar=avatar or require("avatar")
        local root=s.pawn:K2_GetActorLocation()
        local x,y,z=root.X,root.Y,root.Z
        local half=s.pawn.CapsuleComponent:GetScaledCapsuleHalfHeight()
        if half<20 or half>210 or (s.x-x)^2+(s.y-y)^2+(s.z-z)^2>240^2 then return end
        local err
        body,err=avatar.create(s,active,half)
        assert(body,tostring(err))
        local bytes=assert(stream.skeleton(body.bind,p,s.z-z+half),"invalid bind")
        local file=assert(io.open(config.root.."/QA/bind.rcvr","wb"))
        local ok=file:write(bytes)
        assert(file:close() and ok,"bind write")
        generation,bodyFrames,bodyMissed,lastBodyNs=p.id,0,0,p.ns
    end
    local pose=stream.body(p,s,generation)
    if not pose then
        bodyMissed=bodyMissed+1
        if equipment then equipment.suspend(p.ns,"ik") end
        -- Short gaps during a window resize used to disable all hand
        -- controls until the next level. Keep the last pose briefly,
        -- always disarm on loss and retry a stale generation only once.
        if p.ns-lastBodyNs>(bodyFrames==0 and 2500000000 or 190000000) then
            if bodyRetries>=1 then error("missing IK data") end
            bodyRetries=bodyRetries+1
            releaseBody()
            log("AVATAR waiting for new bind")
        end
        return
    end
    bodyMissed,lastBodyNs=0,p.ns
    if bodyFrames>90 then bodyRetries=0 end
    -- Release the temporary guard before the avatar takes its own mask.
    -- Both changes happen on this same game tick, before drawing a frame.
    releaseGun()
    if returnGrip then
        returnGrip.untilNs=returnGrip.untilNs or p.ns+2000000000
        if p.ns>returnGrip.untilNs then returnGrip=nil end
    end
    avatar.walk(body,s.pawn,pose,p)
    local weapon
    if not noEquipment and (equipment or p.preview or p.armInput) then
        local good,result=pcall(function()
            equipment=equipment or require("equipment_vr")
            return equipment.step(s,p,active,eyes,body,pose,returnGrip)
        end)
        if returnGrip and returnGrip.done then returnGrip=nil end
        if good then
            weapon=result
            if s.sceneIntent and s.worldId and s.pawnId and not p.preview then
                actionHint={at=p.ns,token=p.token,world=s.worldId,pawn=s.pawnId,x=s.x,y=s.y,z=s.z,
                    pitch=s.pitch,yaw=s.yaw,roll=s.roll,fov=s.fov,kind=s.sceneIntent,grip=s.actionGrip}
                log("INTENT "..s.sceneIntent.." hand="..tostring(s.actionGrip and s.actionGrip.side))
                s.sceneIntent=nil
            end
        else
            noEquipment=true
            if equipment then equipment.reset() end
            log("EQUIPMENT offline "..tostring(result))
        end
    end
    if not p.preview then
        if p.profile then
            -- Held is an attachment state, not evidence that a shot
            -- happened. Refresh the third view only for recent effects.
            if p.rawEyes and probePair and active.rgb==true and p.flags&32~=0 then
                -- Keep windup and StartShooting on consecutive main views,
                -- then refresh on ammo deltas, not on a held trigger.
                local side=weapon and weapon.side
                local fire=side=="r" and 1 or (side=="l" and 2 or 0)
                local trigger=side=="r" and p.rightTrigger or p.leftTrigger
                if trigger<(rawFire==fire and .30 or .58) then fire=0 end
                if p.rawShot or fire~=rawFire then rawThrough=frames+2 end
                rawFire=fire
                if p.rawAction then motionUntil=math.max(motionUntil,p.ns+120000000) end
            elseif p.keepMotion then motionUntil=p.ns+120000000 end
        elseif p.keepMotion or (weapon and weapon.held) then
            motionUntil=p.ns+850000000
        end
    end
    local ok,err,chains=avatar.apply(body,pose,p,weapon)
    assert(ok,tostring(err))
    -- A focus change can leave valid wrist poses with both actions
    -- disarmed. Keep the desktop pistol off both eye captures until the
    -- grip solver takes over. Never change stock component visibility.
    if not weapon and not p.preview and avatar.maskStock then
        if bodyFrames==0 or not p.armInput or noEquipment then avatar.maskStock(body) end
    elseif s.murphy and not p.armInput and not p.preview and not weapon then
        local stock=s.pawn.Weapon
        if stock and stock:IsValid() and stock.bActorIsBeingDestroyed~=true then
            local mesh=stock.WeaponMesh
            if mesh and mesh:IsValid() then avatar.mask(body,mesh) end
        end
    end
    bodyFrames=bodyFrames+1
    if bodyFrames==1 then log("AVATAR pose applied fingers="..tostring(chains)) end
end
local function noFreshPose(elapsed)
    missed=missed+1
    -- On Windows clock() measures wall time since CRT startup. When the main
    -- pass is suppressed UE may tick many times per pose. A tick count alone
    -- would destroy and spawn every weapon and widget several times a second.
    if missed<3 and not rawRepeat then return end
    elapsed=elapsed or os.clock()-receivedAt
    if muted and (elapsed>=.034 or elapsed<0 or (fxRepeat and elapsed>=.014) or
        (rawRepeat and lastTime-lastMain+elapsed*1e9>=80000000)) then
        restore(true);tried=false
    end
    if not expired and (elapsed>=.075 or elapsed<0) then
        expired=true
        if equipment then equipment.suspend(lastTime+math.floor(elapsed*1e9),"pose") end
    end
    if (active or directorCast) and (elapsed>=.15 or elapsed<0) then stop("waiting_for_pose") end
end
local function step()
    if cast and cast.pending then pcall(cast.retry) end
    if familyCamera and familyCamera.scalePending then familyCamera.retryScale() end
    if familyCamera and familyCamera.latencyPending then familyCamera.retryLatency() end
    if familyCamera and familyCamera.graphicsPending then familyCamera.retryGraphics() end
    if familyCamera and familyCamera.pacingPending then familyCamera.retryPacing() end
    if pendingFamily then
        releaseFamily(pendingFamily)
        if pendingFamily then return end
    end
    if skip>0 then skip=skip-1;return end
    if restorePending then
        restore()
        if restorePending then skip=5;return end
    end
    local familyStart=active and active.family and os.clock()
    local p,reason=read()
    -- One bounded retry only if the host was replacing the pose. Repeated
    -- valid IDs still count for the watchdog but never towards corruption.
    if reason=="torn" then p,reason=read() end
    tornTicks=reason=="torn" and tornTicks+1 or 0
    if not p then
        if tornTicks>0 and tornTicks<=2 then noFreshPose();return end
        stop(reason)
        close()
        skip=14
        tornTicks=0
        owner,lastId,lastTime,missed,blocked=nil,nil,nil,0,false
        return
    end
    if owner~=p.token then
        stop()
        owner,lastId,lastTime,exported,blocked,missed,sent=p.token,nil,nil,nil,false,0,nil
        menuFault=false
        log("OPEN session="..owner.." size="..p.w.."x"..p.h)
    end
    if blocked then skip=14;return end
    if p.id==lastId or (lastTime and p.ns<=lastTime) then
        local elapsed
        if p.id==lastId and p.ns==lastTime and active and not origin and not expired then
            elapsed=os.clock()-receivedAt
            controls.continueMove(elapsed,isPaused)
            -- A duplicate following a periodic refresh needs no second
            -- world pass. It must not count as another captured eye pair.
            if rawRepeat and missed==0 and not muted and not tried and
                elapsed>=0 and elapsed<(fxRepeat and .014 or .025) then
                if not suppress() then return end
            end
            if fxRepeat and muted and elapsed>=0 and elapsed<.014 then fxDuplicates=fxDuplicates+1 end
        end
        noFreshPose(elapsed)
        return
    end
    local fastPoll=lastTime and lastId and p.id>lastId and p.ns-lastTime<=12000000*(p.id-lastId)
    lastId,lastTime,missed=p.id,p.ns,0
    rawRepeat,fxRepeat=false,false
    receivedAt,expired=os.clock(),false
    if equipment then equipment.finish() end
    local s,err=rig.camera()
    if not s then
        if controls.filmUI and controls.filmUI(nil,p,true) then stop("MOVIE widget");skip=4;return end
        stop("WAIT "..tostring(err),p.menu);skip=p.menu and 2 or 12;return
    end
    -- Names are expensive to build through the reflected API. A replacement
    -- pawn/world may reuse a name during travel. Check identities every
    -- frame, re-read labels periodically, never carry them across a reset.
    local identified=active and active.worldId and active.pawnId and s.worldId and s.pawnId
    local replaced=identified and (s.worldId~=active.worldId or s.pawnId~=active.pawnId)
    local cached=identified and not replaced and frames%32~=0
    local class=cached and active.pawnClass or s.pawn:GetClass():GetFName():ToString()
    -- Select on the actual local pawn. Loading screens, cutscene actors and
    -- Robocop in other parts of the DLC must never acquire a human rig.
    s.murphy=class=="CH_FPPCharacter_DLC_Murphy_C"
    if class~="CH_FPPCharacter_C" and class~="CH_FPPCharacter_DLC_C" and not s.murphy then
        if controls.filmUI and controls.filmUI(s,p,true) then stop("MOVIE widget");skip=4;return end
        stop("WAIT pawn "..tostring(class),p.menu)
        if p.menu and not p.preview then
            local name=s.world:GetFullName():lower()
            if name:find("map_startingmap",1,true) or name:find("menu",1,true) then warmAudio(s,p,true) end
        end
        skip=p.menu and 2 or 15
        return
    end
    if isPaused(s) then
        stop("PAUSE",p.menu)
        warmAudio(s,p,true)
        skip=p.menu and 1 or 5
        return
    end
    if p.flags&8~=0 then
        if active or directorCast then stop() end
        log(string.format("CAMERA %s %.2f %.2f %.2f P%.2f Y%.2f R%.2f F%.2f",
            class,s.x,s.y,s.z,s.pitch,s.yaw,s.roll,s.fov))
        skip=29
        return
    end
    local world=cached and worldName or s.world:GetFullName()
    local mode,_,cursor,target,dialogue=viewMode(s,world)
    if mode=="MENU" and controls.filmUI and controls.filmUI(s,p,true) then
        mode,cursor="MOVIE",nil
    end
    if (not mode or mode=="CINEMA" or cursor) and p.flags&2==0 and controls.modal and controls.modal(s,p) then mode="POPUP" end
    local film
    if (not mode or mode=="CINEMA" or (mode=="MENU" and cursor)) and controls.filmUI and p.flags&2==0 then
        film=controls.filmUI(s,p,false,not mode and s.pawn.bInputEnabled~=false)
        if film and (mode or film=="CUT" or s.pawn.bInputEnabled==false) then mode="CINEMA" end
    end
    if actionHint then mode,actionHint=routeAction(actionHint,s,p,mode,film,dialogue) end
    -- Metro West briefly returns to the pawn (~375 ms) between the load
    -- and the first tracking shot. Keep that live image on the same screen.
    -- Never debounce an ACTION, menu, skip from gameplay or a later handoff.
    local h=directorCast
    if h and h.metroOpening and h.worldId==s.worldId and h.pawnId==s.pawnId then
        -- The load duration varies. Identify the spawn camera itself, then
        -- allow small motion before Sequencer takes over. Bound one gap.
        if not mode and (h.bridge or ((s.x+2013.08)^2+(s.y-1008.05)^2+(s.z-180.44)^2<24^2
            and math.abs((s.yaw-20+180)%360-180)<8 and math.abs(s.pitch)<8)) then
            h.bridge=h.bridge or p.ns
            if p.ns-h.bridge<600000000 then mode="CINEMA" end
        elseif h.bridge then h.metroOpening=nil end
    end
    if (mode=="MENU" or mode=="MOVIE" or mode=="POPUP") and p.flags&4==0 then
        stop(mode.." "..world,mode=="MENU" and p.menu)
        if mode=="MENU" then warmAudio(s,p,true) end
        skip=p.menu and 1 or 5
        return
    end
    if vrPanel then pcall(vrPanel.clear);vrPanel=nil end
    if mode=="CINEMA" or (p.family and mode=="ACTION") then
        scripted(s,p,world,mode,target,film=="DIALOG" or (not film and dialogue))
        return
    end
    if directorCast then releaseGun();releaseCast() end
    if active and (replaced or not active.world:IsValid() or active.width~=p.w or active.height~=p.h
        or (not not active.family)~=(not not p.family)
        or (p.eyeProbe and not probePair)
        or active.pawnClass~=class or worldName~=world or (not cached and pawnName~=s.pawn:GetFullName())) then stop("RESET scene") end
    if not active then
        worldName,pawnName=world,s.pawn:GetFullName()
        log(string.format("CAMERA %s %.2f %.2f %.2f P%.2f Y%.2f R%.2f F%.2f",
            class,s.x,s.y,s.z,s.pitch,s.yaw,s.roll,s.fov))
        local quality=p.profile~="cadence" and p.profile or nil
        if quality and p.stableShadows then quality=quality.."-stable" end
        -- The viewport mode is fixed at startup. Never attach a second
        -- camera rig to a viewport that is already rendering two views.
        local known,emulation=pcall(function()
            local lib=StaticFindObject("/Script/Engine.Default__KismetSystemLibrary")
            local line=" "..lib:GetCommandLine():ToString():lower().." "
            return line:find("%s%-emulatestereo%s")~=nil
        end)
        if known and emulation and not p.family then fault("family","restart_without_emulatestereo");return end
        if p.family then
            if not known or not emulation then fault("family","missing_stereo_device");return end
            familyCamera=familyCamera or require("family_camera")
            active,err=familyCamera.create(s,p.w,p.h)
            if active and p.latency and p.latency>0 and familyCamera.startLatency then
                familyCamera.startLatency(active,p.latency)
            end
            if active and (p.familyTextures or p.familyTaa) and familyCamera.startGraphics then
                familyCamera.startGraphics(active,p.familyTextures,p.familyTaa and p.familyScale==100)
            end
            if active and p.stableShadows then rig.familyShadows(active,true) end
        else
            active,err=rig.create(s,p.w,p.h,p.flags,p.trim,p.fov,quality,p.eyeProbe)
        end
        if not active then fault("create",err);return end
        active.worldId,active.pawnId,active.pawnClass=s.worldId,s.pawnId,class
        if not p.family and p.fullFX and rig.enableEffects then
            local ok,info=pcall(rig.enableEffects,active)
            log("FX scene "..tostring(ok and info or "unavailable"))
        end
        probePair=p.eyeProbe==true
        log((p.family and "FAMILY engine views captures=0 " or "RIG two capture components ")..tostring(active.light)..(active.rgb and " rgb " or " diagnostic ")..world)
    end
    local left,right,cut,head,bodyStart,bodyEnd
    if not mode and returnGrip and (not body or bodyFrames==0) then
        sceneGun(s,p,active,"warmup")
    end
    if p.family then
        local based,why=familyCamera.base(active,s)
        if not based then
            -- L11 can snap to a new camera during the first few frames
            -- after dialogue. Tear the rig down normally, but allow one
            -- bounded retry of the same hand receipt before IK takes over.
            local keep=why=="family_camera_diverged" and not mode and not body
                and returnGrip and not returnGrip.rebindBy and not returnGrip.done and returnGrip
            stop("FAMILY release "..tostring(why))
            if keep then
                keep.rebindBy=p.ns+1500000000
                keep.untilNs=math.min(keep.untilNs or keep.rebindBy,keep.rebindBy)
                returnGrip=keep
            end
            skip=4
            return
        end
    end
    if mode=="ACTION" then
        if not origin then
            saveGrip(s,p)
            releaseBody()
            gameFrames=0
            controls.reset()
            origin=p.pose[1]
            log(mode.." stereo "..world)
        end
        sceneGun(s,p,active,"scene",true)
        cut=changedShot(s)
        left,right=rig.director(s,p,origin)
        if active.components and not p.preview and cast~=false then
            active.castMode,active.castTarget=mode,target
            castStep(active,s,p,cut,s)
        end
    else
        if origin then
            origin,lastShot,cut=nil,nil,true
            if cast then pcall(cast.reset,active) end
            log("GAME stereo "..world)
        end
        if equipment then equipment.heading(s) end
        -- The officer has no OCP charge, power wheel or targeting visor.
        -- Apply only after movie/menu routing so prompts and skip stay usable.
        if s.murphy then p.x,p.questWheel=false,nil end
        controls.step(s,p)
        local eyes=stream.world(s,p)
        head=eyes[1]
        left,right=eyes[2],eyes[3]
        if p.family then bodyStart=os.clock() end
        local bodyOk,problem=pcall(bodyStep,s,p,eyes)
        if p.family then bodyEnd=os.clock() end
        if not bodyOk then
            releaseGun()
            returnGrip=nil
            releaseBody()
            bodyFailed=true
            log("NO AVATAR "..tostring(problem))
        end
        gameFrames=gameFrames+1
    end
    local ok,renderCut
    if p.testEyes then
        if not active.twinLogged then log("QA matched camera origins");active.twinLogged=true end
        right=left
    end
    if p.family then
        if (p.familyPacing or active.pacingRequested) and p.familyPacing~=active.pacingRequested then
            familyCamera.startPacing(active,p.familyPacing==true)
        end
        ok,err,renderCut=familyCamera.render(active,s,head,left,right,p.cinematicFX,p.familyScale)
        if ok and not active.cameraReady then return end
    else
        ok,err,renderCut=rig.render(active,left,right,cut,p.ns)
    end
    if not ok then fault("render",err);return end
    frames=frames+1
    if frames==1 then
        log(string.format("PAIR id=%d L=%.3f %.3f %.3f R=%.3f %.3f %.3f F=%.2f",
            p.id,left.x,left.y,left.z,right.x,right.y,right.z,p.fov))
    end
    if not active.rgb and p.flags&4~=0 and frames>=24 and not exported then
        exported=true
        ok,err=rig.export(active,config.root.."/QA","pair_"..p.token)
        log("EXPORT "..tostring(ok).." "..tostring(err or p.token))
    end
    if p.flags&16~=0 then
        restore()
        if layer then releaseOverlay(layer);pcall(display.destroy,layer);layer=nil end
        return
    end
    if not layer then
        layer,err=createLayer(s,active,p,class=="CH_FPPCharacter_DLC_C" or s.murphy)
        if not layer then fault("display",err);return end
        log("DISPLAY paired "..tostring(layer.route)..(layer.ownership and " owner="..layer.ownership or ""))
    end
    -- Check the layer before passing it to the HUD. A removed viewport
    -- tree can invalidate both the private marker and all HUD children
    -- while the two captures, held objects and tracking are still valid.
    local raw=p.rawEyes==true and probePair and active.rgb==true
    local repaired=false
    ok,err=display.mark(layer,p.id,raw)
    if not ok and err=="display_update" and recoverable(active,p.ns) then
        -- One replacement for this pair only. Neither input nor simulation
        -- should advance twice. A burst limit protects against runaway churn.
        log("DISPLAY lost "..tostring(layer.failure or "write").." id="..p.id)
        releaseOverlay(layer)
        restore()
        tried=false
        if not restorePending and active.world:IsValid() and s.world:IsValid()
            and s.pc:IsValid() and s.pawn:IsValid() and active.world:GetFullName()==world
            and display.destroy(layer) then
            layer,err=createLayer(s,active,p,class=="CH_FPPCharacter_DLC_C" or s.murphy)
            if not layer then fault("display",err);return end
            ok,err=display.mark(layer,p.id,raw)
            if ok then
                repaired=true
                log("DISPLAY restored "..tostring(layer.route).." id="..p.id..(layer.ownership and " owner="..layer.ownership or ""))
            end
        end
    end
    if not ok then fault("mark",err);return end
    if equipment and body and not origin and not noEquipment then
        equipment.display(layer)
    elseif p.flags&2==0 and not p.preview and storyHud~=false then
        if storyHud==nil then
            local loaded,h=pcall(require,"hud")
            storyHud=loaded and h.storyOnly and h or false
        end
        if storyHud then storyHud.storyOnly({s=s,p=p,layer=layer}) end
    end
    if p.family then
        if frames>=2 then status("STEREO"..(controls.command and controls.command(p) or "")) end
        -- Windows clock() has coarse resolution. Aggregate completed game
        -- ticks before reporting Lua elapsed time, excluding GPU presentation.
        if familyStart and bodyStart and bodyEnd and frames>30 then
            local elapsed=os.clock()-familyStart
            if elapsed>=0 and bodyEnd>=bodyStart then
                active.samples=(active.samples or 0)+1
                active.tickSum=(active.tickSum or 0)+elapsed
                active.bodySum=(active.bodySum or 0)+bodyEnd-bodyStart
                active.tickPeak=math.max(active.tickPeak or 0,elapsed)
                if active.samples==240 then
                    log(("FAMILY cost pairs=240 lua_ms=%.3f body_ms=%.3f peak_ms=%.1f"):format(
                        active.tickSum*1000/240,active.bodySum*1000/240,active.tickPeak*1000))
                    active.samples,active.tickSum,active.bodySum,active.tickPeak=0,0,0,0
                end
            end
        end
        if frames==30 or frames%600==0 then
            log(("FAMILY frames=%d id=%d captures=0"):format(frames,p.id))
        end
        return
    end
    -- Periodic main views keep Unreal's streaming and render history alive.
    -- Also count locally: Lua may miss a refresh packet on a slow frame.
    -- SceneCapture does not reliably update main-view visibility or FX.
    -- Count *rendered* pairs, not high-rate controller packets. Keep the
    -- main world running throughout combat, scripted action and dialogue.
    local live=p.flags&2==0
    local cheap,how=rig.background(active,s,raw and live and not origin)
    if how~=lastBudget and (raw or lastBudget) then
        log("BACKGROUND "..tostring(how))
        lastBudget=how
    end
    -- Debris, muzzle fire and wound FX outlive the firing edge. Give
    -- Niagara a main view on every captured pair through their decay.
    -- Do not keep refreshing just because the user holds a dry trigger.
    if raw and live and (p.rawShot or p.rawImpact) then
        motionUntil=p.ns+750000000
    end
    local fx=raw and live and not origin and motionUntil>p.ns
    local full=repaired or live and (origin or motionUntil>p.ns)
    if raw and live and p.profile and p.flags&32~=0 then
        full=full or cut or renderCut or frames<=rawThrough
        -- During combat each fresh pair still gets its own main view.
        -- Suppress just the hidden extra world pass on repeated poses
        -- inside one 72 Hz interval. Keep cuts, repairs and actions intact.
        fxRepeat=fx and cheap and not (repaired or cut or renderCut or p.rawAction or frames<=rawThrough)
        rawRepeat=(not full or fxRepeat) and frames>=3 and (layer.route=="viewport" or layer.route=="hud")
        fxRepeat=rawRepeat and fxRepeat
    else
        rawFire,rawThrough=0,0
    end
    local limit=live and 1 or 6
    if live and p.profile then
        -- Bound both the gap in engine time and the number of skipped
        -- main views. Preserve full visibility updates on cuts and shots.
        -- Refresh unattended FX more often too, especially when the
        -- extra viewport uses the verified lower-cost background settings.
        -- Separate idle presentation from weapons and scripted effects.
        -- Never reduce refresh on a cut, busy hands, a visible scan target,
        -- an impact or for the entire 750 ms after a round is consumed.
        local quiet=raw and cheap and not full and not p.rawAction and not p.rawShot
            and not p.rawImpact and rawFire==0 and p.leftTrigger<.25 and p.rightTrigger<.25
        if quiet then watchIdle=math.min(12,watchIdle+1) else watchIdle=0 end
        local calm=fastPoll and watchIdle>=10
        limit=raw and (calm and 4 or cheap and 2 or 3) or 5
        -- Off-camera gunfire and streaming lights have no local input edge.
        -- Refresh their main-view visibility at least every second real pair.
        if raw and p.fullFX then
            limit=1
            -- Two 72 Hz updates take 27.78 ms. Forcing the hidden view
            -- at 27 ms on a quiet GPU-bound scene can keep every pair
            -- paying for a third pass. Allow two ticks, never three.
            local deadline=quiet and cheap and watchIdle>=10 and 32000000 or 27000000
            full=full or p.ns-lastMain>=deadline
        end
        full=full or p.ns<lastMain or p.ns-lastMain>=(raw and (calm and 57000000 or cheap and 42000000 or 55000000) or 80000000)
    end
    if p.flags&32==0 or full or skippedPairs>=limit then
        if muted then restore(true) end
        tried=false
    elseif not tried and frames>=3 and (layer.route=="viewport" or layer.route=="hud") then
        if not suppress() then return end
    end
    if muted then
        skippedPairs,pairSkips=skippedPairs+1,pairSkips+1
    else lastMain=p.ns end
    if fx then
        activeFX=activeFX+1
        if not muted then fxMain=fxMain+1 end
    end
    if p.profile and frames%240==0 then
        log("COST policy="..p.profile.." pairs="..frames.." omitted="..pairSkips.." fx="..activeFX.." fxMain="..fxMain.." fxDupOmitted="..fxDuplicates)
    end
    if frames>=2 then
        local suffix=not mode and controls.command and controls.command(p) or ""
        if mode=="ACTION" then suffix=" ACTION" end
        status("STEREO"..suffix)
    end
    if frames==30 or frames%1800==0 then
        log("LIVE frames="..frames.." id="..p.id.." gestures="..p.gestures)
    end
end
local function tick()
    local ok,err=pcall(step)
    if not ok then
        fault("script",err)
        skip=20
    end
    return false
end
if EngineTickAvailable~=false and type(LoopInGameThreadAfterFrames)=="function" then
    local ok,err=pcall(LoopInGameThreadAfterFrames,1,tick)
    if ok then log("READY 0.9.22") else log("STOP engine tick "..tostring(err)) end
else log("STOP UE4SS 4.x game thread API required") end
