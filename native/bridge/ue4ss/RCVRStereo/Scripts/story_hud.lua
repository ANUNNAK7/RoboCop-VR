-- Translate the game's current localized notification into a binocular caption.
-- Never edit the FText, visibility, alignment or input state of a game widget.
local M={}
local classes={"WB_QuickInfo_C","WB_ScanningInfo_C","WB_EvidenceData_C",
    "WB_QuickInfo_C","WB_ScanningInfo_C","WB_DataDownloadInteraction_C","WB_CSI_Overlay_C"}
-- WB_CutsceneText carries L01_TV_StationExplosion / L01_TV_StationFinale
-- and the later story directives. Poll one exact class per interval.
local director={"WB_ScanningInfo_C","WB_CutsceneText_C","WB_Directive_C","WB_FilmAnalysis_C",
    "WB_CSI_Overlay_C","WB_SoundAnalysis_C","WB_EvidenceData_C","WB_DataDownloadInteraction_C","WB_QuickInfo_C"}
local priority={"WB_ScanningInfo_C","WB_CSI_Overlay_C","WB_ScanningInfo_C","WB_EvidenceData_C",
    "WB_ScanningInfo_C","WB_DataDownloadInteraction_C"}
local nextLookup,index,deadline=0,0,0
local pawn,token,last,active,labels,rows,detail
local companion,companionDue=nil,0
local wasScanning,priorityDue,logDue,urgent=false,0,0,0
local notices={}
local hidden={}
local function valid(o)
    local k=type(o)
    return (k=="table" or k=="userdata") and o.IsValid and o:IsValid()
end
local function property(o,k) return o[k] end
local function field(o,k)
    if not o then return end
    local ok,v=pcall(property,o,k)
    if ok then return v end
end
local function diagnostic(class,why)
    if not last or last<(notices[class] or 0) then return end
    notices[class]=last+6000000000
    print(("[RCVR2] STORY source=%s %s\n"):format(class,tostring(why):sub(1,140)))
end
local function visible(o)
    return valid(o) and o:IsVisible() and (hidden[o:GetAddress()] or o:GetRenderOpacity()>.04)
end
local function paired(item,iconReady,barReady)
    return (not item.icon or iconReady) and (not item.bar or barReady)
end
local function displayed(w,pc)
    for _=1,6 do
        if not visible(w) then return false end
        if w:IsInViewport() then
            local player=w:GetOwningPlayer()
            return not valid(player) or player:GetAddress()==pc:GetAddress()
        end
        local parent=w:GetParent()
        if not visible(parent) then return false end
        w=parent:GetOuter():GetOuter()
    end
    return false
end

local function restore(id,item)
    local obj=item.obj
    if valid(obj) and obj:GetAddress()==id and obj:GetRenderOpacity()==0 then
        obj:SetRenderOpacity(item.alpha)
    end
end
function M.presented(ok,iconReady,barReady)
    for id,item in pairs(hidden) do
        if not ok or not labels or not labels[id] or not paired(labels[id],iconReady,barReady) then
            pcall(restore,id,item)
            hidden[id]=nil
        elseif item~=labels[id] then
            -- UE can start another scan on the same retained widget.
            -- Sample its animation only on the next 85 ms content refresh.
            if valid(item.obj) and item.obj:GetRenderOpacity()==0 then
                labels[id].alpha=item.alpha
                hidden[id]=labels[id]
            else hidden[id]=nil end
        end
    end
    if not ok or not labels then return end
    for id,item in pairs(labels) do
        if not hidden[id] and paired(item,iconReady,barReady) then
            local obj=item.obj
            if valid(obj) and obj:GetAddress()==id then
                local a=obj:GetRenderOpacity()
                -- Do not overwrite an animation that is fading this widget.
                if a>=.99 then
                    item.alpha=a
                    hidden[id]=item
                    obj:SetRenderOpacity(0)
                end
            end
        end
    end
end
function M.reset()
    M.presented(false)
    active,labels,rows,pawn,token,last,detail=nil,nil,nil,nil,nil,nil,nil
    wasScanning,priorityDue,logDue,urgent,notices=false,0,0,0,{}
    nextLookup,index,deadline=0,0,0
    companion,companionDue=nil,0
end

local function push(state,value)
    if not value then return end
    local lines=state.lines
    local text=type(value)=="string" and value or value:ToString()
    -- On Windows %s can match byte A0 inside UTF-8 Cyrillic Р (D0 A0).
    -- Normalize complete Unicode spaces and ASCII whitespace explicitly.
    text=text:gsub("<[^>]+>",""):gsub("\u{00A0}"," "):gsub("\u{202F}"," ")
        :gsub("[ \t\r\n\v\f]+"," "):match("^ *(.-) *$")
    if text=="" then return end
    if state.seen[text] then return text end
    state.seen[text]=true
    if #text>420 then return false end
    local width=state.limit>3 and 36 or 32
    while #lines<state.limit do
        local count=utf8.len(text)
        if not count then return false end
        if count<=width then lines[#lines+1]=text;return text end
        local prefix=text:sub(1,utf8.offset(text,width+1)-1)
        local split=prefix:match("^.*() ")
        if split and split>1 then prefix=prefix:sub(1,split-1) end
        lines[#lines+1]=prefix
        text=text:sub(#prefix+1):gsub("^ +","")
    end
    return false
end
local function getText(o) return o:GetText() end
local function label(o,state)
    local ok,value=pcall(getText,o)
    if not ok or not value then value=field(o,"Text") end
    if value then
        local t=push(state,value)
        if t==false then return false end
        if t then state.labels[o:GetAddress()]={obj=o,text=t};return true end
    end
end
-- Both games use a separate TextBlock_Shadow for every animated letter.
-- Read the foreground once and mute its wrapper, including that shadow,
-- only after both eye captions have been committed.
local function wrapped(o,state)
    for _,key in ipairs({"TextBlock","TextBlock_NoWrap"}) do
        local child=field(o,key)
        if visible(child) then
            local copied=label(child,state)
            if copied==false then return false end
            if copied then
                local id=child:GetAddress()
                state.labels[id]=nil
                state.labels[o:GetAddress()]={obj=o}
                return true
            end
        end
    end
end
local function icon(o,state)
    local image=field(o,"Image")
    if not visible(image) then return end
    local resource=field(field(image,"Brush"),"ResourceObject")
    if not valid(resource) then return end
    local class=resource:GetClass():GetFName():ToString()
    if class~="Texture2D" then return end
    state.icon=resource
    state.labels[o:GetAddress()]={obj=o,icon=true}
end
local function visit(o,state,depth)
    if not visible(o) then return true end
    state.count=state.count+1
    if state.count>56 or depth>10 then return false end
    local class=o:GetClass():GetFName():ToString()
    if class=="TextBlock" or class=="RichTextBlock" or class=="AnalysisText" then return label(o,state)~=false end
    if class=="WB_StaticText_C" or class=="WB_LetteredText_C" then
        local done=wrapped(o,state)
        if done~=nil then return done end
        if class=="WB_StaticText_C" then
            done=label(o,state)
            if done~=nil then return done end
        end
    end
    if class=="WB_ImageShadowed_C" then
        if (state.source=="WB_ScanningInfo_C" or state.source=="WB_EvidenceData_C"
            or state.source=="WB_QuickInfo_C" or state.source=="WB_FilmAnalysis_C")
            and not state.icon then pcall(icon,o,state) end
        return true
    end
    if class:sub(1,3)=="WB_" then
        local tree=o.WidgetTree
        return valid(tree) and visit(tree.RootWidget,state,depth+1)
    end
    if class=="Image" or class=="Spacer" or class=="ProgressBar" then return true end
    local count=o.GetChildrenCount and o:GetChildrenCount() or 0
    if count>56 then return false end
    for i=0,count-1 do
        if not visit(o:GetChildAt(i),state,depth+1) then return false end
    end
    return true
end
-- Exact UMG member names from WB_ScanningInfo and the two investigation
-- screens. The CSI tree also has clocks, rulers, dates and many ornaments.
-- Do not flatten those into the text or hide the entire interactive HUD.
local named={
    WB_CutsceneText_C={},
    WB_Directive_C={"LetteredText_Title","LetteredText_Content"},
    WB_FilmAnalysis_C={"TextBlock","WB_ImageShadowed"},
    WB_SoundAnalysis_C={"AnalysisText"},
    WB_ScanningInfo_C={"WB_LetteredText_Title","WB_LetteredText_Desc","WB_ImageShadowed"},
    WB_CSI_Overlay_C={"Scanner_status","Hold_to_scan","WB_StaticText_CluesCounter","Details","ProgressPercent"},
    WB_EvidenceData_C={"Details","WB_ImageShadowed"},
    WB_DataDownloadInteraction_C={"WB_StaticText_Completed","WB_StaticText_percentage"}
}
local function progress(w,state)
    local bar=field(w,state.source=="WB_CSI_Overlay_C" and "ProgressBar_Scanning" or "ProgressBar")
    if not visible(bar) then return end
    local percent=field(bar,"Percent")
    if type(percent)~="number" or not (percent>=0 and percent<=1) then return end
    state.progress=math.floor(percent*100+.5)
    state.labels[bar:GetAddress()]={obj=bar,bar=true}
    for _,line in ipairs(state.lines) do if line:find("%",1,true) then return end end
    if #state.lines<state.limit then
        local title=state.source=="WB_CSI_Overlay_C" and "СКАНИРОВАНИЕ" or "ЗАГРУЗКА"
        push(state,title.."  "..state.progress.."%")
    end
end
local function part(w,key,state)
    local o=field(w,key)
    if not valid(o) or not o.IsVisible then return true end
    return visit(o,state,0)
end
local function read(w,pc,class)
    if not displayed(w,pc) then return end
    local state={lines={},labels={},seen={},count=0,source=class,limit=named[class] and 6 or 3}
    for _,key in ipairs(named[class] or {}) do
        local ok,done=pcall(part,w,key,state)
        if not ok then diagnostic(class,key.." unavailable")
        elseif not done then return nil,"panel-overflow "..key end
    end
    if #state.lines==0 and class=="WB_CSI_Overlay_C" then
        local ok,done=pcall(part,w,"VerticalBox_ScannerStatus",state)
        if ok and not done then return nil,"status-overflow" end
    end
    if class=="WB_CSI_Overlay_C" or class=="WB_DataDownloadInteraction_C" then
        pcall(progress,w,state)
    end
    if #state.lines==0 and class~="WB_CSI_Overlay_C" and not visit(w,state,0) then return nil,"tree-limit" end
    if #state.lines>0 or state.progress then
        if #state.lines==0 then push(state,"СКАНИРОВАНИЕ  "..state.progress.."%") end
        return state
    end
    return nil,"no-visible-text"
end
-- The scan result often lives in a separate viewport child while CSI
-- retains the counter and progress bar. Mirror both, with one shared plane.
local function addProgress(pc)
    local class="WB_CSI_Overlay_C"
    if not detail or (detail.source~="WB_EvidenceData_C" and detail.source~="WB_ScanningInfo_C") then
        companion=nil
        return
    end
    local ok,progressData=false,nil
    if companion then
        ok,progressData=pcall(read,companion,pc,class)
        if not ok or not progressData then companion=nil;progressData=nil end
    end
    if not companion and last>=companionDue then
        companionDue=last+340000000
        local found,list=pcall(FindAllOf,class)
        if found and list then
            for i=1,math.min(8,#list) do
                local good,data=pcall(read,list[i],pc,class)
                if good and data then companion,progressData=list[i],data;break end
            end
        end
    end
    if not progressData then return end
    detail.progress=progressData.progress
    local complete=true
    for _,text in ipairs(progressData.lines) do
        if not detail.seen[text] then
            if #rows>=detail.limit then complete=false;break end
            detail.seen[text]=true
            rows[#rows+1]=text
        end
    end
    for id,item in pairs(progressData.labels) do
        if complete or item.bar then labels[id]=item end
    end
end
local function sample(w,pc,class)
    local ok,state,reason=pcall(read,w,pc,class)
    if ok and state then
        active,rows,labels,detail=w,state.lines,state.labels,state
        return true
    end
    if not ok or reason then diagnostic(class,reason or state) end
end
local function lookup(class,pc)
    local ok,list=pcall(FindAllOf,class)
    if ok and list then
        for i=1,math.min(12,#list) do
            if sample(list[i],pc,class) then return true end
        end
        if #list>0 then diagnostic(class,"local=0 candidates="..#list) end
    end
end
function M.step(ctx,only)
    local s,p=ctx.s,ctx.p
    local id=s.pawn:GetAddress()
    if pawn~=id or token~=p.token or (last and last>p.ns) then M.reset() end
    pawn,token,last=id,p.token,p.ns
    local scanning=ctx.scan~=nil
    local begin=scanning and not wasScanning
    wasScanning=scanning
    if last>=deadline or begin then
        deadline=last+85000000
        local prior=detail and detail.source
        rows,labels,detail=nil,nil,nil
        if active and not sample(active,s.pc,prior) then active=nil end
        if type(FindAllOf)=="function" then
            -- A persistent inventory notification must not starve a scan.
            if begin or (active and (prior=="WB_QuickInfo_C" or prior=="WB_CSI_Overlay_C") and last>=priorityDue) then
                local urgentClasses=prior=="WB_CSI_Overlay_C" and {"WB_ScanningInfo_C","WB_EvidenceData_C"} or (only and director or priority)
                urgent=begin and 1 or urgent%#urgentClasses+1
                local class=urgentClasses[urgent]
                if class~=prior and class~="WB_QuickInfo_C" then lookup(class,s.pc) end
                priorityDue=last+170000000
            elseif not active and last>=nextLookup then
                nextLookup=deadline
                local candidates=only and director or classes
                index=index%#candidates+1
                if lookup(candidates[index],s.pc) then priorityDue=last+250000000 end
            end
        end
        addProgress(s.pc)
        if scanning and not active and last>=logDue then
            logDue=last+6000000000
            print("[RCVR2] STORY scan active, no local notification yet\n")
        end
    end
    if rows then return rows[1],rows[2],rows[3],detail end
end
return M
