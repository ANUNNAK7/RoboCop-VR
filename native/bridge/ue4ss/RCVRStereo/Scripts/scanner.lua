-- Quest X toggles the same hold/release path in game as the detective input.
-- Enemy selection follows 0.0.49 scanner.lua. HUD owns the two eye surfaces.
local M={}
local held,down,active
local blank={R=0,G=0,B=0,A=0}
local function log(s) print("[RCVR2] SCAN "..s.."\n") end
local function valid(o) return o:IsValid()==true end
local function live(o)
    if o then local ok,v=pcall(valid,o);return ok and v end
end
local function same(a,b) return a==b or (live(a) and live(b) and a:GetAddress()==b:GetAddress()) end
local function value(o,k) return o[k] end
local function field(o,k)
    if o then
        local ok,v=pcall(value,o,k)
        if ok then return v end
    end
end
local function status(pawn)
    local detector=field(pawn,"DetectiveModeComponent")
    local aiming=field(pawn,"AimingComponent")
    local targets=field(pawn,"PlayerTargetingModeComponent")
    local widget=live(targets) and field(targets,"TargetingWidget")
    local detect,aim,visible
    if live(detector) then
        detect=field(detector,"bDetectiveModeActive")
        if type(detect)~="boolean" then detect=field(detector,"bIsDetectiveModeActive") end
    end
    if live(aiming) then aim=field(aiming,"bAimActive") end
    if live(widget) then visible=widget:GetVisibility() end
    return detect==true or aim==true,("detect=%s aim=%s widget=%s"):format(
        type(detect)=="boolean" and tostring(detect) or "unknown",
        type(aim)=="boolean" and tostring(aim) or "unknown",
        type(visible)=="number" and tostring(visible) or "unknown")
end
local function describe(pawn)
    local ok,_,detail=pcall(status,pawn)
    return ok and detail or "unknown"
end
local function start(s)
    local pawn=s.pawn
    if not (pawn.OnDetectiveModeInputPressed and pawn.OnDetectiveModeInputReleased) then
        log("overlay only, no input API")
        return
    end
    local busy,before=status(pawn)
    if busy then log("external "..before);return end
    -- Record ownership before the call, including an exception after dispatch.
    s.ours=true
    pawn:OnDetectiveModeInputPressed()
    log("pressed "..before)
end
local function finish(s)
    if s.ours and live(s.pawn) and s.pawn.bActorIsBeingDestroyed~=true then
        s.pawn:OnDetectiveModeInputReleased()
        log("released "..describe(s.pawn))
    end
end
local function close()
    local s=active
    active=nil
    if s then
        local ok,err=pcall(finish,s)
        if not ok then log("release failed "..tostring(err)) end
        log(("off locks=%d traces=%d"):format(s.locks,s.traces))
    end
end
function M.reset()
    close()
    held,down=nil,nil
end

-- UE4SS can return a truthy TrivialObject for an absent flag. Only reject
-- explicit flags. A valid health component and positive HP are mandatory.
local function rejection(a)
    if not live(a) or a.bActorIsBeingDestroyed==true then return "invalid" end
    if a.bHidden==true then return "hidden" end
    if a.bCanBeDamaged==false then return "immune" end
    if a.bArrested==true or a.CanBeArrested==true then return "arrested" end
    local hp=a.HealthComponent
    if not live(hp) then return "health" end
    if hp.bCanHealthBeDecreased==false then return "immune" end
    local n=hp.Health
    if type(n)~="number" or not (n<1e6) then return "health" end
    if n<=0 then return "dead" end
end
local function worldOf(a) return a:GetWorld() end
local function inWorld(s,a)
    local ok,w=pcall(worldOf,a)
    if ok and same(w,s.world) then return true,false end
    -- A streamed level can have its own package outer. Its local player
    -- must still be our exact controller. Never inspect a weak candidate.
    if not live(s.pc) then return false end
    if not live(s.library) then s.library=StaticFindObject("/Script/Engine.Default__GameplayStatics") end
    if not live(s.library) then return false end
    return same(s.library:GetPlayerController(a,0),s.pc),true
end

-- Cooked classes from src/rcvr/encounter.lua. Some UE4SS builds only
-- enumerate exact matches for the base query. In that case stagger exact
-- lookups, using StaticFindObject to skip classes absent from this level.
local classes={}
local function include(folder,group,list)
    for suffix in list:gmatch("%S+") do
        local id="CH_Enemy_"..group..suffix
        classes[#classes+1]={key=id.."_C",path="/Game/Blueprints/Enemies/"..folder..id.."."..id.."_C"}
    end
end
include("","GangA_","Pistol Rifle Uzi Minigun Suicide")
include("","GangB_","Pistol Rifle Shotgun Uzi Biker Deagle GrenadeLauncher Hammer Minigun Rocket SniperCobra_New Sniper_New")
include("","GangC_","IntraTec Minigun Rifle Rifle_Helmet Rocket Shotgun SniperCobra_New")
include("","Prisoner_","Axe Pistol Shotgun")
include("NewEnemyTypes/","Backup_Caller_","GangB_New GangC_New")
include("NewEnemyTypes/","Commander_","GangB GangC")
include("NewEnemyTypes/","GangB_","Fast_Mover Grenadier_New Sniper2_New")
include("DLC/","Commander_","GangC_DLC")
include("DLC/","GangC_","Deagle_DLC Spas12_DLC SuperHeavy_GatlingGun_DLC Uzi_DLC Uzi_Shield Vest_HKG11_DLC Vest_Intratec_DLC Vest_Spas12_DLC")
include("DLC/","GangC_Light_","Deagle_DLC HK21_DLC SniperRifle_DLC")
include("DLC/","GangC_Medium_","ATGM_DLC Cryo_DLC HKG11_DLC Jetpack_HKG11_DLC_ MM1GL_DLC SniperCobra_DLC Spas12_DLC")
include("DLC/","Katana_","2H_DLC")
include("DLC/","Thug_","AKM_DLC AKM_DLC_L04 Axe_DLC Baseball_DLC Knife_L06_DLC Mossberg_DLC Mossberg_DLC_L04 Pistol_DLC Pistol_DLC_L04 Uzi_DLC Uzi_DLC_L04")
local function inspect(s,a,d)
    if not live(a) or a.bActorIsBeingDestroyed==true then return "invalid" end
    local id=a:GetAddress()
    if s.seen[id] then return "duplicate" end
    s.seen[id]=true
    local class=a:GetClass():GetFName():ToString()
    if not class:find("^CH_Enemy_") or class:find("Base",1,true)
        or class:find("Turret",1,true) or class:find("Deprecated",1,true) then return "class" end
    d.derived=d.derived+1
    local ok,stream=inWorld(s,a)
    if not ok then return "world" end
    if stream then d.stream=d.stream+1 end
    local reason=rejection(a)
    if reason then return reason end
    s.classes[id]=class
    s.actors[#s.actors+1]=a
    return "kept"
end
local function collect(s,key)
    local ok,list=pcall(FindAllOf,key)
    if not ok then log("find failed "..key);return end
    local raw=list and #list or 0
    local d={derived=0,stream=0,kept=0}
    local checked=0
    for i=1,math.min(raw,128) do
        if #s.actors>=64 then break end
        local good,why=pcall(inspect,s,list[i],d)
        local reason=good and why or "error"
        d[reason]=(d[reason] or 0)+1
        checked=i
    end
    if key=="CH_Enemy_Base_C" or raw>0 then
        local fields={}
        for _,k in ipairs({"world","invalid","class","immune","arrested","health","dead","hidden","error","duplicate"}) do
            if d[k] then fields[#fields+1]=k.."="..d[k] end
        end
        log(("find %s raw=%d derived=%d stream=%d kept=%d skipped=%d %s"):format(
            key,raw,d.derived,d.stream,d.kept,raw-checked,table.concat(fields," ")))
    end
    return d.derived
end
local function refresh(s,now)
    if not s.exact then
        s.actors,s.seen,s.classes={},{},{}
        s.refresh=now+2200000000
        if not live(s.world) then return end
        if (collect(s,"CH_Enemy_Base_C") or 0)==0 then
            s.exact=1
            log("fallback exact classes")
        end
        return
    end
    -- One UE4SS class enumeration per selection pass at most. Keep any
    -- matches until a complete fallback cycle has run.
    for _=1,6 do
        local c=classes[s.exact]
        if not c or #s.actors>=64 then
            s.exact=nil
            s.refresh=math.max(s.refresh,now+700000000)
            break
        end
        s.exact=s.exact+1
        if live(StaticFindObject(c.path)) then collect(s,c.key);break end
    end
end
local function clear(s,eye,r)
    if not live(s.sys) then s.sys=StaticFindObject("/Script/Engine.Default__KismetSystemLibrary") end
    local a,b=s.a,s.b
    a.X,a.Y,a.Z=eye.x,eye.y,eye.z
    b.X,b.Y,b.Z=r.p.x,r.p.y,r.p.z
    -- The endpoint is inside the enemy. Ignore just that enemy and our pawn.
    -- Any remaining blocking hit between camera and chest occludes the lock.
    s.ignore[1]=r.actor
    s.traces=s.traces+1
    return s.sys:LineTraceSingle(s.pawn,a,b,0,true,s.ignore,0,{},true,blank,blank,0)==false
end
local function position(a)
    local p=a:K2_GetActorLocation()
    return {x=p.X,y=p.Y,z=p.Z+16}
end
-- Cooked roles, not guesses about a character's identity or armour.
local roles={
    {"sniper","СНАЙПЕР"},{"commander","КОМАНДИР"},{"grenad","ГРАНАТОМЁТ"},
    {"rocket","РАКЕТЧИК"},{"minigun","ПУЛЕМЁТ"},{"gatling","ПУЛЕМЁТ"},
    {"hammer","МОЛОТ"},{"shield","ЩИТ"},{"shotgun","ДРОБОВИК"},
    {"mossberg","ДРОБОВИК"},{"spas12","ДРОБОВИК"},{"pistol","ПИСТОЛЕТ"},
    {"deagle","ПИСТОЛЕТ"},{"uzi","ПП"},{"rifle","ВИНТОВКА"},
    {"akm","АВТОМАТ"},{"axe","ТОПОР"},{"knife","НОЖ"},{"katana","КАТАНА"}
}
local function describeTarget(s,a)
    local class=s.classes[a:GetAddress()] or ""
    if s.roleKey~=class then
        local low=class:lower()
        s.roleKey,s.role=class,"ПРОТИВНИК"
        for _,v in ipairs(roles) do
            if low:find(v[1],1,true) then s.role=v[2];break end
        end
    end
    local hp=field(a,"HealthComponent")
    local h,m=field(hp,"Health"),field(hp,"MaxHealth")
    s.vitals=type(h)=="number" and type(m)=="number" and m>0 and h>0 and h<=m
        and math.min(100,math.ceil(h*100/m)) or nil
end
local function choose(s,eye,now)
    local fresh=now>=s.refresh or s.exact~=nil
    if fresh then refresh(s,now) end
    local yaw,pitch=math.rad(eye.yaw),math.rad(eye.pitch)
    local fx,fy,fz=math.cos(yaw)*math.cos(pitch),math.sin(yaw)*math.cos(pitch),math.sin(pitch)
    local options={}
    for _,a in ipairs(s.actors) do
        if live(a) and a.bActorIsBeingDestroyed~=true then
            local p=position(a)
            local x,y,z=p.x-eye.x,p.y-eye.y,p.z-eye.z
            local d=x*fx+y*fy+z*fz
            local length=math.sqrt(x*x+y*y+z*z)
            if d>=64 and length<10000 and d>.61*length then
                options[#options+1]={actor=a,p=p,score=d/length-length*.000025}
            end
        end
    end
    table.sort(options,function(a,b)return a.score>b.score end)
    local hits,checks,prior={},0,nil
    for _,r in ipairs(options) do
        if not rejection(r.actor) then
            checks=checks+1
            if clear(s,eye,r) then
                hits[#hits+1]=r
                if s.actor and same(s.actor,r.actor) then prior=#hits end
            end
            if #hits==4 or checks==7 then break end
        end
    end
    local index=prior or 1
    if prior and #hits>1 and now-s.since>=910000000 then index=prior%#hits+1 end
    if (s.count~=#hits or s.pool~=#s.actors or s.cone~=#options) and now>=s.logAt then
        log(("enemies=%d visible=%d checks=%d cone=%d occluded=%d"):format(
            #s.actors,#hits,checks,#options,checks-#hits))
        s.pool,s.cone=#s.actors,#options
        s.logAt=now+350000000
    end
    s.count=#hits
    local target=hits[index]
    s.visible=hits
    if not target then s.actor,s.point,s.index,s.vitals=nil,nil,nil,nil;return end
    s.index=index
    describeTarget(s,target.actor)
    if prior~=index then
        s.since=now
        s.locks=s.locks+1
    end
    s.actor,s.point=target.actor,target.p
end
-- The stock HUD already resolves the player's tracked objective and map
-- pin. Read only its own widgets. Level B_ObjectiveTarget instances also
-- include future and completed stages, so never select one by proximity.
local function widget(o)
    if live(o) then return o:GetClass():GetFName():ToString():gsub("%z+$","") end
end
local function asText(t) return t:ToString() end
local function stringValue(t)
    if type(t)=="string" then return t end
    if t then
        local ok,value=pcall(asText,t)
        if ok and type(value)=="string" then return value end
    end
end
local function title(o)
    local w=field(o,"WB_LetteredText")
    local block=live(w) and field(w,"TextBlock")
    local t=live(block) and stringValue(block:GetText())
    if not t or t=="" then t=stringValue(field(o,"Text")) end
    if type(t)=="string" and #t<1024 then
        t=t:gsub("<[^>]+>",""):gsub("\u{00A0}"," "):gsub("[ \r\n\t]+"," "):match("^ *(.-) *$")
        t=t:gsub("▇",""):gsub("█",""):gsub(" +$","")
        if t~="" and t~="None" and utf8.len(t) then return t end
    end
end
local function children(box,limit,visit)
    if not live(box) then return end
    for i=0,math.min(limit,box:GetChildrenCount())-1 do
        local child=box:GetChildAt(i)
        if live(child) then visit(child) end
    end
end
local function key(o)
    local value=field(o,"Objective")
    local text=stringValue(field(o,"ObjectiveName")) or stringValue(field(value,"ObjectiveName"))
    if text and text~="" and text~="None" then return text end
    if live(value) then return value:GetAddress() end
    text=stringValue(value)
    if text and text~="" and text~="None" then return text end
end
local function readGoal(s,eye)
    local hud=field(s.pc,"HUDObject")
    if widget(hud)~="WB_HUD_C" then
        local fpp=field(s.pawn,"FPPHudWidget")
        hud=live(fpp) and field(fpp,"WB HUD")
    end
    if widget(hud)~="WB_HUD_C" then return nil,"no-hud" end
    local owner=hud:GetOwningPlayer()
    if live(owner) and not same(owner,s.pc) then return nil,"foreign" end
    local info=field(hud,"CurrentObjectiveInfo")
    local main,tracked
    local function task(w)
        if widget(w)~="WB_SingleObjectiveInfo_C" then return end
        local b=field(w,"bTracked")
        local icon=field(w,"Icon_Tracked")
        if b==true or b~=false and live(icon) and icon:IsVisible() then tracked=w end
    end
    if widget(info)=="WB_CurrentObjectiveInfo_C" then
        main=field(info,"MainObjectiveWidget")
        task(main)
        if not tracked then children(field(info,"PrimaryObjectiveBox"),4,function(w)
            task(w)
            if not live(main) and widget(w)=="WB_SingleObjectiveInfo_C" then main=w end
        end) end
        if not tracked then children(field(info,"SecondaryObjectivesBox"),10,task) end
    end
    local goal={lines={}}
    local function append(t)
        if not t then return end
        while #goal.lines<4 do
            if utf8.len(t)<=22 then goal.lines[#goal.lines+1]=t;return end
            local chunk=t:sub(1,utf8.offset(t,23)-1)
            local space=chunk:match("^.*() ")
            if space and space>8 then chunk=chunk:sub(1,space-1) end
            if #goal.lines==3 then chunk=chunk.."…" end
            goal.lines[#goal.lines+1]=chunk
            t=t:sub(#chunk+1):gsub("^ +","")
        end
    end
    local current=tracked or main
    local objective
    if widget(current)=="WB_SingleObjectiveInfo_C" then
        objective=key(current)
        local heading=title(current)
        append(heading)
        children(field(current,"VerticalBox_Stages"),6,function(stage)
            if #goal.lines<4 and widget(stage)=="WB_SingleObjectiveInfoStage_C" and stage:IsVisible() then
                local sub=title(stage)
                if sub~=heading then append(sub) end
            end
        end)
    end
    local best=-1
    local function inspect(actor,target)
        local name=widget(actor)
        local custom=name=="B_3DCustomMarkerActor_C"
        if not (custom or name=="B_3dObjectiveTargetActor_C") or actor.bActorIsBeingDestroyed==true
           or actor.bHidden==true or not inWorld(s,actor) then return end
        local id=not custom and key(actor)
        local rank=actor.bIsTracked==true and 3 or objective and id==objective and 2 or
            not tracked and actor.bIsMainQuest==true and 1 or 0
        if not custom and (rank==0 or rank<best) then return end
        -- The tracked 3D indicator can sit beside the camera. The UMG target
        -- holds the distant objective location even when its icon is off screen.
        if target and (not live(target) or widget(target)~="B_ObjectiveTarget_C" or
            target.bActorIsBeingDestroyed==true or not inWorld(s,target)) then return end
        local a=(target or actor):K2_GetActorLocation()
        local d=(a.X-eye.x)^2+(a.Y-eye.y)^2+(a.Z-eye.z)^2
        if d<25 or not (d<1e14) then return end
        if custom then goal.customPoint={x=a.X,y=a.Y,z=a.Z};return end
        if rank==best and d>=goal.dist then return end
        best,goal.dist=rank,d
        goal.point={x=a.X,y=a.Y,z=a.Z}
    end
    local unresolved
    local function marker(w)
        if widget(w)=="WB_Marker_C" and field(w,"bIsExplosionIndicator")~=true then
            local actor=field(w,"TargetActor")
            if live(actor) and widget(actor)=="B_ObjectiveTarget_C" then
                unresolved=unresolved or {}
                unresolved[w:GetAddress()]=actor
            elseif live(actor) then pcall(inspect,actor)
            elseif not actor or not field(actor,"GetClass") then
                -- In some cooked graphs TargetActor is an event argument,
                -- not a retained field. Resolve the inverse MarkerWidget
                -- link, but only to this player's current marker canvas.
                unresolved=unresolved or {}
                unresolved[w:GetAddress()]=true
            end
        end
    end
    local custom=field(hud,"CustomMarker")
    if widget(custom)=="WB_Marker_C" then marker(custom) else pcall(inspect,custom) end
    children(field(hud,"CanvasPanel_ObjectiveMarkers"),32,marker)
    if unresolved and not goal.point then
        if not s.goalActors then
            s.goalActors={}
            local ok,list=pcall(FindAllOf,"B_3dObjectiveTargetActor_C")
            if ok and list then
                for i=1,math.min(48,#list) do s.goalActors[i]=list[i] end
            end
        end
        for _,actor in ipairs(s.goalActors) do
            if live(actor) then
                local w=field(actor,"MarkerWidget")
                local target=live(w) and unresolved[w:GetAddress()]
                if target==true then pcall(inspect,actor)
                elseif target then pcall(inspect,actor,target) end
            end
        end
    end
    local status=("lines=%d marker=%d tracked=%s custom=%s"):format(#goal.lines,best,tostring(tracked~=nil),tostring(goal.customPoint~=nil))
    if #goal.lines>0 or goal.point or goal.customPoint then return goal,status end
    return nil,status
end
local function update(s,eye,now)
    if now>=s.due then
        s.due=now+100000000
        choose(s,eye,now)
    elseif s.actor then
        if live(s.actor) and s.actor.bActorIsBeingDestroyed~=true then s.point=position(s.actor)
        else s.actor,s.point,s.visible,s.index=nil,nil,nil,nil end
    end
end
function M.step(ctx)
    local p,pawn=ctx.p,ctx.s.pawn
    if not p.armInput or p.preview or pawn.bInputEnabled==false or pawn.bIsLocalViewTarget==false
        or (active and (active.token~=p.token or not same(active.pawn,pawn) or
            not live(active.world) or not same(active.world,ctx.s.world))) then
        M.reset()
        return
    end
    local now=p.ns
    if p.a or p.b or p.y then held=nil
    elseif p.x and not down then held=now
    elseif not p.x and held then
        if now>=held and now-held<400000000 then
            if active then close()
            else
                active={pawn=pawn,world=ctx.s.world,pc=ctx.s.pc,token=p.token,started=now,readAt=now+420000000,
                    due=now,refresh=now,logAt=now,locks=0,traces=0,actors={},a={},b={},ignore={}}
                log("on")
                local ok,err=pcall(start,active)
                if not ok then log("native input failed "..tostring(err)) end
            end
        end
        held=nil
    end
    down=p.x
    local s=active
    if not s then return end
    if s.readAt and now>=s.readAt then
        log("readback "..describe(s.pawn))
        s.readAt=nil
    end
    if not p.questWheel and now>=(s.goalAt or 0) then
        local ok,goal,status=pcall(readGoal,s,ctx.eyes[1])
        s.goalAt=now+(ok and 220000000 or 1000000000)
        s.goal=ok and goal or nil
        status=ok and status or ("unavailable "..tostring(goal):sub(1,120))
        if status~=s.goalStatus then
            local range=ok and goal and goal.dist and (" range=%.1fm"):format(math.sqrt(goal.dist)*.01) or ""
            log("objective "..status..range)
            s.goalStatus=status
        end
    end
    local ok,err=pcall(update,s,ctx.eyes[1],now)
    if not ok then
        s.actor,s.point,s.count,s.due=nil,nil,0,now+1000000000
        s.visible,s.index=nil,nil
        if not s.warned then log("selection unavailable "..tostring(err));s.warned=true end
    end
    return s
end
return M
