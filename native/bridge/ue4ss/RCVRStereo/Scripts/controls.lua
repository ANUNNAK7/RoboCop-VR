-- Quest Touch gameplay only. One transient UE movement request per fresh
-- game tick. Never latch a key, force a movement, or write a pawn transform.
local M={}
local MOVE_DEAD,TURN_DEAD,DEG_PER_SEC=.18,.24,105
local token,ns,sequence,armed,failed
local loggedMove,loggedTurn
local probed
local motion={}
local walking={}
local function halt()
    motion.pc,motion.pawn,motion.world,motion.v=nil,nil,nil,nil
end

-- A single line per affected interval, never per frame. Missing grip
-- transforms and missing stick actions have very different consequences.
local stats
local function account(p)
    if not stats or stats.token~=p.token or p.ns>=stats.finish then
        local t=stats
        if t and t.token==p.token and (t.hands+t.axes+t.gap+t.breaks+t.lock+t.slow>0 or t.wait>10) then
            print(string.format("[RCVR2] INPUT samples=%d walk=%d refill=%d noHands=%d noAxes=%d "..
                "gap=%d breaks=%d lock=%d neutralWait=%d slowOK=%d maxMs=%.1f\n",
                t.n,t.walk,t.refill,t.hands,t.axes,t.gap,t.breaks,t.lock,t.wait,t.slow,t.max*1000))
        end
        stats={token=p.token,finish=p.ns+5000000000,n=0,walk=0,refill=0,hands=0,axes=0,
               gap=0,breaks=0,lock=0,wait=0,slow=0,max=0}
    end
    stats.n=stats.n+1
    if not (p.pose[4] and p.pose[5]) then stats.hands=stats.hands+1 end
    if not p.lx then stats.axes=stats.axes+1 end
end

-- Only the two stock popup classes and the pawn's own retained loot
-- window can suspend gameplay here. Never infer a modal from a mission
-- marker, an ordinary interaction prompt or a hidden, cached widget.
local modals={"WB_Tutorial_C","WB_Confirm_Popup_C"}
local modalState={}
local function valid(o)
    return o and o:IsValid()==true
end
local function visible(o)
    return valid(o) and o:IsVisible()==true and o:GetRenderOpacity()>.04
end
local function displayed(o,pc)
    -- Same parent traversal as 0.0.49 front.displayed. A WB_WindowOuter
    -- can be the only top-level user widget in the viewport.
    for _=1,4 do
        if not visible(o) then return false end
        if o:IsInViewport()==true then
            local player=o:GetOwningPlayer()
            return not valid(player) or player:GetAddress()==pc:GetAddress()
        end
        local parent=o:GetParent()
        if not visible(parent) then return false end
        local tree=parent:GetOuter()
        if not valid(tree) then return false end
        o=tree:GetOuter()
    end
    return false
end
local function shown(o,pc)
    if not o then return false end
    local ok,result=pcall(displayed,o,pc)
    return ok and result==true
end
-- Movie players can own the viewport without an FPP pawn. Keep this
-- bounded to menus/films and check real viewport ancestry. A TV texture
-- in a gameplay level is never a reason to remap the A button.
local films={"WB_MoviePlayer_C","WB_ComicsScreen_C"}
-- Actual choices outrank skip prompts. A subtitle window can stay
-- visible under a skippable sequence, so it has lower priority.
local shots={"WB_DialogueOption_C","WB_CustomSkip_C","WB_SkipBox_C","WB_DialogueWindow_C","WB_CutscenePlayer_C"}
local probeNames={"WB_CustomSkip_C","WB_SkipBox_C","WB_CutscenePlayer_C"}
local function ownerVisible(w,pc)
    if not pc then
        local ok,player=pcall(function() return w:GetOwningPlayer() end)
        if ok then pc=player end
    end
    return shown(w,pc)
end
local seenFilm={}
local function displayedFilm(name,pc)
    local ok,list=pcall(FindAllOf,name)
    if ok and list then
        for i=1,math.min(#list,12) do
            if ownerVisible(list[i],pc) then return list[i] end
        end
    end
end
function M.filmUI(s,p,flat,probe)
    if not p or not p.ns or p.preview or not FindAllOf then return end
    local pc=s and s.pc
    local group=flat and films or shots
    local m=seenFilm[group]
    if not m or m.token~=p.token or p.ns<m.last then
        m={token=p.token,next=0}
        seenFilm[group]=m
    end
    m.last=p.ns
    if m.widget and not ownerVisible(m.widget,pc) then
        m.widget,m.next=nil,0
    end
    if m.widget and (flat or m.choice or p.ns<m.next) then return m.kind end
    if probe and not m.widget then
        -- Some sequences leave the normal player camera and input flags
        -- active. Check one exact class per interval, never scan the world
        -- every frame. Dialogue text alone cannot turn gameplay into film.
        if p.ns<(m.probeAt or 0) then return end
        m.probeAt=p.ns+230000000
        m.index=(m.index or 0)%#probeNames+1
        if not displayedFilm(probeNames[m.index],pc) then return end
        m.next=0
    elseif p.ns<m.next then return end
    m.next=p.ns+(flat and 350000000 or 180000000)
    for _,name in ipairs(group) do
        if m.widget and m.name==name then return m.kind end
        local w=displayedFilm(name,pc)
        if w then
            m.widget,m.name,m.choice=w,name,name=="WB_DialogueOption_C"
            m.kind=flat and "MOVIE" or (m.choice or name=="WB_DialogueWindow_C") and "DIALOG" or "CUT"
            return m.kind
        end
    end
end

function M.dialogueChoice()
    local v=seenFilm[shots]
    return v and v.widget and v.choice==true
end
-- UE draws the dialogue UI *once* across the packed viewport. The flat
-- Family screen uses just its right view. The window owns the speaker,
-- subtitle and VerticalBox_Options in both titles, so never scale a nested
-- option again. Leave the HUD, movie player, letterbox and focus untouched.
local filmWidgets={"WB_DialogueWindow_C","WB_SkipBox_C","WB_CutsceneText_C"}
local filmState,filmError
local function filmNote(st,key,msg)
    if st.logged[key] then return end
    st.logged[key]=true
    print("[RCVR2] FILM layout "..msg.."\n")
end
local function filmField(w,name)
    if not w then return end
    local ok,value=pcall(function()
        local child=w[name]
        if valid(child) then return child end
    end)
    if ok then return value end
end
local function stockFilm(s,key)
    -- Both cooked HUDs keep the dialogue instance under DialogueOverlay.
    -- A nested UUserWidget can have no viewport parent of its own.
    local function named(hud)
        if not hud then return end
        local name=key:sub(1,-3)
        local w=filmField(hud,name:sub(4)) or filmField(hud,name)
        if w and w:GetClass():GetFName():ToString()==key and w:IsVisible() then
            local owner=w:GetOwningPlayer()
            if not valid(owner) or owner:GetAddress()==s.pc:GetAddress() then return w end
        end
    end
    local fpp=filmField(s.pawn,"FPPHudWidget")
    return named(filmField(s.pc,"HUDObject")) or named(filmField(fpp,"WB HUD")) or named(fpp)
end
local function filmCandidate(st,s,key)
    local ok,w=pcall(stockFilm,s,key)
    if ok and w then
        filmNote(st,key.."hud","HUD "..key)
        return w,true
    end
    local got,list=pcall(FindAllOf,key)
    local n=got and list and #list or 0
    for i=1,math.min(12,n) do
        if ownerVisible(list[i],s.pc) then return list[i],false end
    end
    filmNote(st,key.."absent","skip "..key.." candidates="..n.." local=0")
end
local function close(a,b) return math.abs(a-b)<.0001 end
local function restoreFilm(row)
    local w=row.widget
    if not valid(w) or w:GetAddress()~=row.id then return end
    -- Restore only channels still owned by us. A new game animation may
    -- have replaced the scale or translation since the last sample.
    local t=w.RenderTransform
    if close(t.Scale.X,row.ax) and close(t.Scale.Y,row.ay) then
        w:SetRenderScale({X=row.sx,Y=row.sy})
    end
    if close(t.Translation.X,row.tx) and close(t.Translation.Y,row.ty) then
        w:SetRenderTranslation({X=row.x,Y=row.y})
    end
end
local function clearFilm()
    if not filmState then return end
    for _,row in pairs(filmState.rows) do pcall(restoreFilm,row) end
    filmState=nil
end
local function filmAnchor(st,s,w)
    -- The right edge is fixed under horizontal compression. Anchor height
    -- on the subtitle baseline, leaving the middle of the scene unobscured.
    -- Obtain both coordinates in the widget's current local units, including
    -- viewport DPI and nested canvas offsets. Never retain a UE struct.
    local slate,layout=st.slate,st.layout
    local screen=layout:GetViewportWidgetGeometry(s.pc)
    local size=slate:GetLocalSize(screen)
    local width,height=size.X,size.Y
    if not (width>=300 and height>=150) then return nil,"viewport" end
    local absolute=slate:LocalToAbsolute(screen,{X=width,Y=.86*height})
    local x,y=absolute.X,absolute.Y
    local geometry=w:GetCachedGeometry()
    local dim=slate:GetLocalSize(geometry)
    local px,py=dim.X*w.RenderTransformPivot.X,dim.Y*w.RenderTransformPivot.Y
    if not (dim.X>1 and dim.Y>1) then return nil,"widget" end
    local fixed=slate:AbsoluteToLocal(geometry,{X=x,Y=y})
    return fixed.X-px,fixed.Y-py
end
local function placeFilm(st,s,key,w,direct)
    local row=st.rows[key]
    local t=w.RenderTransform
    local sx,sy,x,y=t.Scale.X,t.Scale.Y,t.Translation.X,t.Translation.Y
    local drawnX,drawnY,drawnSx,drawnSy=x,y,sx,sy
    if not (sx>0 and sy>0 and sx<=4 and sy<=4) then return "scale" end
    if row then
        -- Do not compound rounded transforms or wrestle a moving widget.
        if not (close(sx,row.ax) and close(sy,row.ay) and close(x,row.tx) and close(y,row.ty)) then return "animated" end
        sx,sy,x,y=row.sx,row.sy,row.x,row.y
    end
    local ok,dx,dy=pcall(filmAnchor,st,s,w)
    if not ok or not dx then
        filmNote(st,key.."anchor","geometry "..key.." "..tostring(ok and dy or dx):sub(1,135))
        -- Some shipping builds return empty FGeometry through reflection.
        -- The stock dialogue panel is centered, so the viewport width in
        -- UMG units gives a second way to anchor it, even on the first frame.
        if key~="WB_DialogueWindow_C" then return end
        local width=st.layout:GetViewportSize(s.pc).X
        local dpi=st.layout:GetViewportScale(s.pc)
        if not (width>300 and width<16384 and dpi>.1 and dpi<16) then return "viewport size" end
        local pivot=w.RenderTransformPivot.X
        local extra=0
        if not close(pivot,.5) then extra=(.5-pivot)*w:GetDesiredSize().X end
        dx,dy=(.5*width/dpi+extra-drawnX)/drawnSx,0
    end
    local ax,ay=sx*.5,sy*st.vertical
    -- Cached geometry already includes the previous adjustment. Invert it
    -- before mapping a resized viewport to the original parent space.
    local tx=x+.5*(drawnX-x+drawnSx*dx)
    local ty=y+(1-st.vertical)*(drawnY-y+drawnSy*dy)
    if not (math.abs(tx)<16384 and math.abs(ty)<16384) then return "bounds" end
    if row and math.abs(tx-row.tx)<.1 and math.abs(ty-row.ty)<.1 then return end
    row=row or {widget=w,id=w:GetAddress(),sx=sx,sy=sy,x=x,y=y,direct=direct}
    row.ax,row.ay,row.tx,row.ty=ax,ay,tx,ty
    st.rows[key]=row
    w:SetRenderScale({X=ax,Y=ay})
    w:SetRenderTranslation({X=tx,Y=ty})
    if not st.logged[key] then
        st.logged[key]=true
        print(("[RCVR2] FILM layout right %s scale=%.2f,%.2f move=%.1f,%.1f\n"):format(key,ax,ay,tx,ty))
    end
end
local function filmLayout(s,p,flatFamily)
    if not (flatFamily and s and p and p.family and p.ns and not p.preview and valid(s.pc)) then
        clearFilm();return
    end
    local st=filmState
    if not st or st.token~=p.token or st.owner~=s.pc:GetAddress() or p.ns<st.last then
        clearFilm()
        local ub=s.murphy or s.pawn:GetClass():GetFName():ToString()=="CH_FPPCharacter_DLC_C"
        st={token=p.token,owner=s.pc:GetAddress(),vertical=ub and .5 or .75,
            rows={},logged={},next=0,last=p.ns}
        filmState=st
        filmNote(st,"begin",ub and "begin UB" or "begin RC")
    end
    if p.ns<st.next then return end
    st.last,st.next=p.ns,p.ns+150000000
    if not valid(st.slate) then st.slate=StaticFindObject("/Script/UMG.Default__SlateBlueprintLibrary") end
    if not valid(st.layout) then st.layout=StaticFindObject("/Script/UMG.Default__WidgetLayoutLibrary") end
    if not (valid(st.slate) and valid(st.layout)) then
        filmNote(st,"library","libraries slate="..tostring(valid(st.slate)).." layout="..tostring(valid(st.layout)))
        if not valid(st.layout) then return end
    end
    for _,key in ipairs(filmWidgets) do
        local row=st.rows[key]
        local direct=row and row.direct
        local w=row and row.widget
        if row and (direct and (not valid(w) or not w:IsVisible()) or not direct and not shown(w,s.pc)) then
            pcall(restoreFilm,row)
            st.rows[key],w=nil,nil
        end
        if not w then w,direct=filmCandidate(st,s,key) end
        if w then
            local ok,err=pcall(placeFilm,st,s,key,w,direct)
            if not ok then
                if st.rows[key] then pcall(restoreFilm,st.rows[key]);st.rows[key]=nil end
                filmNote(st,key.."error","unavailable "..key.." "..tostring(err):sub(1,135))
            elseif err then
                filmNote(st,key..err,"skip "..key.." "..err)
            end
        end
    end
end
function M.filmLayout(s,p,flatFamily)
    local ok,err=pcall(filmLayout,s,p,flatFamily)
    if not ok and not filmError then
        filmError=true
        print("[RCVR2] FILM layout failed "..tostring(err):sub(1,150).."\n")
    end
end
local function loot(fpp)
    if valid(fpp) then return fpp.LootWindow end
end
local function popup(m,s,p)
    local pawn,pc=s.pawn,s.pc
    if pawn.HintShown==true then return "hint" end
    if shown(m.widget,pc) then return "popup" end
    m.widget=nil
    if shown(loot(pawn.FPPHudWidget),pc) or shown(loot(pc.HUDObject),pc) then return "loot" end
    if type(FindAllOf)~="function" then return end
    -- Limit normal scans to one exact class per 700 ms. On an A edge
    -- recheck both before allowing the world to consume the press.
    if not m.edge and p.ns<m.lookup then return end
    m.lookup=p.ns+700000000
    for _=1,m.edge and 2 or 1 do
        m.index=m.index%2+1
        local ok,list=pcall(FindAllOf,modals[m.index])
        if ok and list then
            for i=1,math.min(#list,16) do
                local w=list[i]
                if shown(w,pc) then m.widget=w;return "popup" end
            end
        end
    end
end
function M.modal(s,p)
    if p.flags&2~=0 or p.preview then return false end
    local m=modalState
    if m.token~=p.token or p.ns<m.last then
        m={token=p.token,index=0,lookup=p.ns+1100000000,next=0}
        modalState=m
    end
    m.edge=p.a and not m.down
    m.down=p.a
    m.last=p.ns
    if not m.edge and p.ns<m.next then return m.active end
    m.next=p.ns+110000000
    local ok,reason=pcall(popup,m,s,p)
    local active=ok and reason~=nil
    if active and not m.active then print("[RCVR2] INPUT modal "..reason.."\n") end
    m.active=active
    return active
end

-- Tap Y opens the game's inventory. A hold reserves the left hand for
-- four RoboCop abilities. The HUD hit-tests the visible palm after IK.
-- Use the playing pawn's existing GameplayAbility grants. Both games
-- ship these four Blueprints. Never grant a skill or change cooldowns.
local actions={"DASH","SHIELD","WAVE","TIME"}
local classes={"GA_Dash","GA_Shield","GA_ShockWave","GA_Slomo"}
local labels={"РЫВОК","ЩИТ","ВОЛНА","ВРЕМЯ"}
local holdNs=240000000
local buttons={}
local function issue(p,name)
    buttons.message=" "..name.." "..p.id
    buttons.deadline=p.ns+300000000
    print("[RCVR2] INPUT command "..name.." id="..p.id.."\n")
end
-- Resolve only on the release edge. Do not retain UObjects between levels.
local function abilityTarget(s,index)
    if type(StaticFindObject)~="function" then return nil,"lookup" end
    local asc=s.pawn.AbilitySystemComponent
    if not valid(asc) or not asc.TryActivateAbilityByClass then return nil,"component" end
    local name=classes[index]
    local cls=StaticFindObject("/Game/Blueprints/Abilities/Abilities/"..name.."."..name.."_C")
    if not valid(cls) then return nil,"class" end
    return asc,cls
end
local function activate(asc,cls)
    return asc:TryActivateAbilityByClass(cls,true)
end
local function usePower(t,s,p,index)
    local ok,asc,cls=pcall(abilityTarget,s,index)
    local state,notice
    if not ok or not asc then
        -- Only a missing API/class may use the old fixed host binding.
        -- A rejected, ambiguous or already submitted request is final.
        issue(p,actions[index])
        state="key-"..(ok and cls or "lookup-error")
        notice="ЗАПРОС"
    else
        local called,accepted=pcall(activate,asc,cls)
        if called and accepted==true then
            state,notice="accepted",nil
        elseif called and accepted==false then
            state,notice="rejected","НЕДОСТУПНО"
        else
            state,notice=called and "unknown" or "error","НЕТ ОТВЕТА"
        end
    end
    t.notice=labels[index]..(notice and "  ·  "..notice or "")
    t.noticeUntil=p.ns+(notice and 1150000000 or 650000000)
    print("[RCVR2] INPUT ability "..actions[index].." "..state.." id="..p.id.."\n")
end
function M.command(p)
    local t=buttons
    if t.message and p.token==token and p.ns<=t.deadline then return t.message end
    return ""
end
local function run(pawn,enabled)
    if valid(pawn) then pawn:OnVRSprint(enabled) end
end
local function sprint(pawn)
    if buttons.runner==pawn then return end
    if buttons.runner then pcall(run,buttons.runner,false) end
    buttons.runner=nil
    if pawn then
        local ok,err=pcall(run,pawn,true)
        if ok then buttons.runner=pawn
        elseif not buttons.warned then
            buttons.warned=true
            print("[RCVR2] INPUT sprint unavailable "..tostring(err).."\n")
            return
        end
    end
    print("[RCVR2] INPUT sprint "..(pawn and "on" or "off").."\n")
end
local function disarm()
    if buttons.runner then sprint(nil) end
    if buttons.ready or buttons.message or buttons.stick or buttons.leftLost then buttons={} end
end
local function wheel(t,s,p,cancel)
    if cancel or p.leftLost or not p.pose[4] then
        if t.wheel then print("[RCVR2] INPUT ability cancel input id="..p.id.."\n") end
        t.pressY,t.wheel=nil,nil
    elseif p.y then
        if not t.y then
            t.pressY=p.ns
            t.block=true
        end
        if t.pressY and p.ns-t.pressY>=holdNs and not s.murphy then
            t.wheel=t.wheel or {selected=0,pawn=s.pawnId,world=s.worldId}
        end
    elseif t.pressY then
        local w=t.wheel
        if p.ns-t.pressY<holdNs then
            issue(p,"INVENTORY")
        elseif w and not s.murphy and w.pawn==s.pawnId and w.world==s.worldId
                and actions[w.selected] and w.drawn and
                p.ns>=w.drawn and p.ns-w.drawn<=100000000 then
            -- Commit only what was highlighted in both eyes. If the
            -- controller jumped between that frame and release, cancel.
            local a,b=w.grip,p.pose[4]
            if a and (a.x-b.x)^2+(a.y-b.y)^2+(a.z-b.z)^2<=9^2 then
                usePower(t,s,p,w.selected)
            end
        elseif w and w.selected==0 and not s.murphy then
            print("[RCVR2] INPUT ability cancel "..(w.drawn and "center" or "no-panel").." id="..p.id.."\n")
        end
        t.pressY,t.wheel=nil,nil
    end
    p.questWheel=t.wheel
    if t.notice and p.ns<t.noticeUntil and not p.y and not s.murphy then
        p.questNotice=t.notice
    else
        t.notice=nil
    end
end
local function buttonsStep(s,p)
    if not p.armInput or p.preview then disarm();return end
    -- Losing a hand while holding Y or a stick must not count as a
    -- release. Reset just the command edge detector across that boundary.
    if (p.leftLost==true)~=(buttons.leftLost==true) then
        disarm()
        buttons.leftLost=p.leftLost
    end
    local t=buttons
    local l,r=p.l3==true,p.r3==true
    local trigger=p.leftTrigger>=.15 or p.rightTrigger>=.15
    local click=p.a or p.b
    if not t.ready then
        if not (l or r or click or p.x or p.y or trigger) then t.ready=true end
        return
    end
    local neutral=p.rx*p.rx+p.ry*p.ry<.335^2
    -- Resting a finger lightly on the trigger while reaching must not
    -- discard a visible selection. Keep the stricter tap/inventory guard.
    local threshold=t.wheel and .32 or .15
    wheel(t,s,p,click or p.leftTrigger>=threshold or p.rightTrigger>=threshold or p.x or l or r)
    local y=p.ry
    local dir=y>.645 and 1 or y<-.645 and -1 or nil
    if math.abs(y)<.335 then t.vertical=nil
    elseif dir and t.vertical~=dir then
        t.vertical=dir
        if not (click or trigger or p.x or p.y or t.block or l or r)
            and p.rightGrip>=.34 and math.abs(p.rx)<math.abs(y)*.78 then p.turn=dir end
    end
    if t.block then
        p.rx,p.ry=0,0
        if not t.pressY and neutral then t.block=nil end
    end
    if click or trigger or p.y or l or r then t.heal=nil
    elseif p.x and not t.x then t.heal=p.ns
    elseif not p.x then t.heal=nil end
    if t.heal and p.ns-t.heal>=400000000 then
        issue(p,"HEAL")
        t.heal=nil
    end
    t.y,t.x=p.y,p.x

    -- Commit a single click on release. Once both click surfaces have
    -- overlapped, neither command may fire until both are released.
    if click or p.x or p.y or t.wheel or l and r then
        t.stick="blocked"
        t.intent=nil
    elseif not l and not r then
        if t.stick=="left" then
            if t.runner then sprint(nil)
            else t.intent=p.ns+900000000 end
        elseif t.stick=="right" then issue(p,"NIGHT") end
        t.stick=nil
    elseif not t.stick then t.stick=l and "left" or "right" end
    if t.intent and p.ns>t.intent then t.intent=nil end
    if t.runner and p.ly<.2 then sprint(nil) end
    if t.intent and p.ly>.48 and s.pawn:IsMoveInputIgnored()==false then
        t.intent=nil
        sprint(s.pawn)
    end
end

local function probe()
    -- Check the real reflected API once, even during monitor preview.
    -- Resolve only, without invoking any movement or rotation function.
    local missing={}
    for _,id in ipairs({"Pawn:AddMovementInput","Pawn:IsMoveInputIgnored",
            "Controller:IsLookInputIgnored","Controller:GetControlRotation","Controller:SetControlRotation"}) do
        local fn=StaticFindObject("/Script/Engine."..id)
        if not fn or not fn:IsValid() then missing[#missing+1]=id end
    end
    return #missing==0 and "ready 5/5" or "missing "..table.concat(missing,",")
end

function M.reset()
    clearFilm()
    halt()
    walking={}
    disarm()
    token,ns,sequence,armed,failed,stats=nil,nil,nil,false,false,nil
    loggedMove,loggedTurn=false,false
end

local function blocked(pc,pawn)
    return pc.bShowMouseCursor==true or pc.bIsPaused==true or pc.bCinematicMode==true
        or pc.bInCinematicMode==true or pawn.bInCinematicMode==true
        or pawn.bIsLocalViewTarget==false or pawn.bInputEnabled==false
end
local function apply(s,p,dt)
    local pc,pawn=s.pc,s.pawn
    if blocked(pc,pawn) then
        stats.lock=stats.lock+1
        armed=false
        disarm()
        return
    end
    if armed then buttonsStep(s,p) end
    local x,y,r=p.lx,p.ly,math.abs(p.rx)
    local mag2=x*x+y*y
    if mag2<=MOVE_DEAD^2 and r<=TURN_DEAD and math.abs(p.ry)<=TURN_DEAD then
        if not armed then buttonsStep(s,p) end
        armed=true
        return
    end
    if not armed then stats.wait=stats.wait+1;return end
    -- Up and down remain available for the gun spin and spike. Diagonal
    -- travel is limited to the same full-scale speed as forward movement.
    local turn=r>TURN_DEAD and r>=math.abs(p.ry)
    local walk=mag2>MOVE_DEAD^2
    if not (turn or walk) then return end
    if (walk and pawn:IsMoveInputIgnored()~=false) or (turn and pc:IsLookInputIgnored()~=false) then
        stats.lock=stats.lock+1
        armed=false
        disarm()
        return
    end
    if turn then
        local v=(r-TURN_DEAD)/(1-TURN_DEAD)
        local delta=DEG_PER_SEC*dt*v*(.4+.6*v)*(p.rx<0 and -1 or 1)
        local rot=pc:GetControlRotation()
        -- UE4SS exposes the same FRotator as Pitch in RC and pitch in UB.
        local pitch=rot.Pitch or rot.pitch
        local yaw=((rot.Yaw or rot.yaw)+delta+180)%360-180
        pc:SetControlRotation({Pitch=pitch,pitch=pitch,Yaw=yaw,Roll=rot.Roll or rot.roll})
        -- camera() was sampled before the turn. Use the same change for the
        -- current pair, arm IK and walk vector, with no accumulated offset.
        s.yaw=(s.yaw+delta+180)%360-180
        if not loggedTurn then loggedTurn=true;print("[RCVR2] INPUT turn requested\n") end
    end
    if walk then
        local mag=math.sqrt(mag2)
        local scale=math.min(1,(mag-MOVE_DEAD)/(1-MOVE_DEAD))
        local heading=math.rad(s.yaw+p.pose[1].yaw)
        local c,d=math.cos(heading)/mag,math.sin(heading)/mag
        local v={X=y*c-x*d,Y=y*d+x*c,Z=0}
        pawn:AddMovementInput(v,scale,false)
        stats.walk=stats.walk+1
        if (p.stickRun or 0)>0 and p.rx*p.rx+p.ry*p.ry<TURN_DEAD^2 and not p.questWheel then
            walking.pc,walking.pawn,walking.world=pc,pawn,s.world
            walking.x,walking.y=x,y
        end
        motion.pc,motion.pawn,motion.world,motion.v,motion.gain=pc,pawn,s.world,v,scale
        motion.limit=(p.stickRun or 0)>1 and .042 or .026
        if not loggedMove then loggedMove=true;print("[RCVR2] INPUT walk requested\n") end
    end
end

-- The primary viewport can tick considerably faster than OpenXR. UE
-- consumes movement each game frame. Refill only a consumed vector for
-- a short, valid sample. Never replay turns, triggers, grabs or actions.
local function coast(isPaused)
    local pc,pawn=motion.pc,motion.pawn
    if not pawn:IsValid() or not pc:IsValid() or blocked(pc,pawn)
        or (isPaused and (not valid(motion.world) or isPaused(motion)))
        or pawn:IsMoveInputIgnored()~=false then
        stats.lock=stats.lock+1
        armed=false
        disarm()
        halt()
        return
    end
    local v=pawn:GetPendingMovementInputVector()
    if v.X*v.X+v.Y*v.Y+v.Z*v.Z<.000001 then
        pawn:AddMovementInput(motion.v,motion.gain,false)
        stats.refill=stats.refill+1
        if not motion.reported then
            motion.reported=true
            print("[RCVR2] INPUT locomotion continuous\n")
        end
    end
end
function M.continueMove(age,isPaused)
    if not motion.v then return end
    if not (age>=0 and age<=motion.limit) then halt();return end
    local ok,err=pcall(coast,isPaused)
    if not ok then
        halt()
        if not motion.warned then
            motion.warned=true
            print("[RCVR2] INPUT continuation unavailable "..tostring(err).."\n")
        end
    end
end
-- The host saw a live left stick throughout a short video hitch. Keep
-- only authorization for the same walk, never a vector to replay. All
-- checks refer back to the last frame that actually requested movement.
local function same(a,b)
    return a==b or (valid(a) and valid(b) and a:GetAddress()==b:GetAddress())
end
local function continuous(s,p)
    local g=p.walkGap
    local run=g and g.run or p.stickRun
    if not (armed and walking.pawn and p.token==token and p.id and sequence and ns and run
        and p.flags&2==0 and p.pose[1] and not p.menu and not p.preview
        and not (modalState.token==token and modalState.active)) then return false end
    local span=(p.id-sequence)&0xffffffff
    local elapsed=p.ns-ns
    if span<=0 or span>=run or span<=(walking.span or 0) or elapsed<=(walking.elapsed or 0)
        or elapsed>160000000 or elapsed>span*55000000 then return false end
    local x,y=g and g.x or p.lx,g and g.y or p.ly
    if not x or not y or not g and (not p.rx or p.rx*p.rx+p.ry*p.ry>=TURN_DEAD^2) then return false end
    local mag=x*x+y*y
    local dot=walking.x*x+walking.y*y
    if mag<=MOVE_DEAD^2 or dot<=0 or dot*dot<.75*mag*(walking.x^2+walking.y^2) then return false end
    local pc,pawn=s.pc,s.pawn
    if not same(walking.pc,pc) or not same(walking.pawn,pawn) or not same(walking.world,s.world)
        or not valid(pc) or not valid(pawn) or blocked(pc,pawn) or pawn.bIsDead==true
        or pawn:IsMoveInputIgnored()~=false or pc:IsLookInputIgnored()~=false then return false end
    local hp=pawn.HealthComponent
    if not valid(hp) or not (hp.Health>0) then return false end
    walking.span,walking.elapsed=span,elapsed
    return true
end
function M.step(s,p)
    halt()
    p.questNotice,p.questWheel=nil,nil
    if not probed and type(StaticFindObject)=="function" then
        probed=true
        local ok,result=pcall(probe)
        print("[RCVR2] INPUT API "..(ok and result or "unavailable").."\n")
    end
    if failed then return end
    if p.flags&2==0 then account(p) end
    if p.walkGap or walking.span then
        local ok,keep=pcall(continuous,s,p)
        disarm()
        if not ok or not keep then
            armed,ns,sequence=false,nil,nil
            walking={}
        end
        if p.walkGap then return end
    end
    walking.pawn,walking.pc,walking.world,walking.span,walking.elapsed=nil,nil,nil,nil,nil
    local run=p.stickRun or 0
    if p.flags&2~=0 or not p.lx or not p.pose[1] or (run==0 and not (p.pose[4] and p.pose[5])) then
        armed,ns,sequence=false,nil,nil
        disarm()
        return
    end
    local elapsed=token==p.token and ns and p.ns-ns or 0
    local dt=elapsed*1e-9
    local span=token==p.token and sequence and p.id and ((p.id-sequence)&0xffffffff)
    -- XR may publish four or more samples per game tick. Never integrate
    -- missed inputs. Use only the newest stick value. A long UE frame need
    -- not force recenter if the host certified *every* sample since the last
    -- tick, including that tick. A reset between two reads must still lock.
    local broken=run>0 and span and (span==0 or span>=run)
    if dt>stats.max then stats.max=dt end
    if broken then stats.breaks=stats.breaks+1 end
    if elapsed<=0 or broken then
        armed=false
        disarm()
    elseif elapsed>120000000 then
        -- Match the 55 ms maximum inter-sample gap in StereoFeed::AxisRun.
        if run>0 and span and span>1 and elapsed<=350000000 and elapsed<=span*55000000 then
            stats.slow=stats.slow+1
        else
            stats.gap=stats.gap+1
            armed=false
        end
        disarm()
    end
    token,ns=p.token,p.ns
    sequence=run>0 and p.id or nil
    local ok,err=pcall(apply,s,p,math.min(.04,dt))
    if not ok then
        -- A missing game function should not cost the player stereo output.
        disarm()
        failed=true
        print("[RCVR2] INPUT suspended "..tostring(err).."\n")
    end
end
return M
