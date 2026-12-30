-- Private captures own their masks. In Family use the same reversible
-- main-view routing as the VR avatar, never actor visibility or collision.
local M={}
local function live(v) return v and v:IsValid() end
local function same(a,b) return live(a) and live(b) and a:GetAddress()==b:GetAddress() end
local function restore(tx)
    local m=tx.m
    if not live(m) or not live(tx.a) or m.bIsBeingDestroyed==true or m:GetAddress()~=tx.id
        or tx.a:GetAddress()~=tx.owner or not same(m:GetOwner(),tx.a) then return true end
    if m.bVisibleInSceneCaptureOnly==true then m:SetVisibleInSceneCaptureOnly(false) end
    return m.bVisibleInSceneCaptureOnly==false
end
local function release(tx)
    local ok,done=pcall(restore,tx)
    if ok and done then return end
    M.pending=M.pending or {}
    M.pending[tx.id]=tx
end
function M.retry()
    if not M.pending or M.after and os.clock()<M.after then return end
    M.after=os.clock()+.1
    local list=M.pending
    M.pending=nil
    for _,tx in pairs(list) do release(tx) end
    if not M.pending then M.after=nil end
end
local function count(c)
    local list=c.HiddenComponents
    return list.GetArrayNum and list:GetArrayNum() or #list
end
local function clear(s)
    if s.family then
        for _,tx in pairs(s.routed) do release(tx) end
        s.routed={}
        return
    end
    for i=1,2 do
        local c=s.eyes[i]
        pcall(function()
            if s.n[i]>0 and live(c) and count(c)==s.n[i] then c:ClearHiddenComponents() end
        end)
        s.n[i]=0
    end
    s.key=""
end
function M.reset(a)
    if a and a.stageCast then
        local s=a.stageCast
        clear(s);a.stageCast=nil
        if s.checked then
            print(("[RCVR2] CAST end path=%s checks=%d peak=%d pending=%d samples=%d valid=%d "..
                "skip=%d noBones=%d errors=%d scans=%d scanErrors=%d T=%d A=%d masked=%d lens=%d\n")
                :format(s.family and "family" or "pair",s.checked,s.peak or 0,M.pending and 1 or 0,
                    s.samples,s.valid,s.skip,s.noBones,s.errors,s.scans,s.scanErrors,s.t,s.a,s.masked,s.nearTotal))
        end
    end
end
local function dist2(a,b)
    local x,y,z=a.X-b.X,a.Y-b.Y,a.Z-b.Z
    return x*x+y*y+z*z
end
local function shape(m,b,head)
    local p={head}
    for i=2,#b do
        local k=b[i]
        -- Reflected UE calls may reuse one scratch FVector for every return.
        local v=m:GetSocketLocation(k)
        p[i]={X=v.X,Y=v.Y,Z=v.Z}
        if i==3 then
            local w=dist2(p[2],p[3])
            if w<102^2 or w>252^2 or math.abs(p[2].Z-p[3].Z)>9
                or p[1].Z<math.max(p[2].Z,p[3].Z)+9 then return nil,p[1] end
        end
    end
    local h,l,r,u,v,e,f=table.unpack(p)
    local width=math.sqrt(dist2(l,r))
    local function straight(base,elbow,wrist)
        local d=math.sqrt(dist2(base,wrist))
        if d<33 or d>103 or d/math.max(.1,math.sqrt(dist2(base,elbow))+math.sqrt(dist2(elbow,wrist)))<.983 then return end
        local dz=base.Z-wrist.Z
        return dz/d
    end
    local a,c=straight(u,e,l),straight(v,f,r)
    if not a or not c or math.abs(a-c)>.095 or a<-.11 or a>.7 or c<-.11 or c>.7 then return nil,h end
    -- Crossed or forward-reaching arms cannot be a reference pose.
    if width<math.sqrt(dist2(u,v))+.71*(math.sqrt(dist2(u,l))+math.sqrt(dist2(v,r))) then return nil,h end
    return math.max(math.abs(a),math.abs(c))<.095 and "T" or "A",h,l,r
end
local function inWorld(s,shot,a)
    local ok,w=pcall(function() return a:GetWorld() end)
    if ok and same(w,shot.world) then return true end
    if not live(shot.pc) then return false end
    if not live(s.library) then s.library=StaticFindObject("/Script/Engine.Default__GameplayStatics") end
    return live(s.library) and same(s.library:GetPlayerController(a,0),shot.pc)
end
local function add(s,shot,a,kind)
    if not live(a) or same(a,shot.pawn) or a.bHidden==true or a.bActorIsBeingDestroyed==true or not inWorld(s,shot,a) then return end
    -- Sequencer's modular performers have a separate head and a body
    -- named MainMesh. The head alone does not have any of the arm bones.
    local m
    if kind=="BP_CustomizableCharacter_C" then m=a.MainMesh
    elseif kind=="SkeletalMeshActor" then m=a.SkeletalMeshComponent
    else m=a.Mesh end
    if not live(m) or not same(m:GetOwner(),a) or m.bHiddenInGame==true or
        (not s.family and m.bHiddenInSceneCapture==true) then return end
    local id=m:GetAddress()
    local name=kind
    if a.GetClass then
        name=a:GetClass():GetFName():ToString():gsub("%z+$","")
        if name:match("^BP_PlayerInDialogue") or name:match("^BP_AvatarRealScaleMesh")
            or name:match("^CH_FPPCharacter") or name:match("^BP_RobocopModel") then return end
    end
    return {m=m,a=a,id=id,owner=a:GetAddress(),name=name,modular=kind=="BP_CustomizableCharacter_C"}
end
local function sample(row,s,shot)
    local a,m=row.a,row.m
    if not live(a) or not live(m) or a.bHidden==true or m.bHiddenInGame==true or m.bVisible==false
        or a.bActorIsBeingDestroyed==true or m.bIsBeingDestroyed==true or same(a,shot.pawn)
        or s.target==row.owner or a:GetAddress()~=row.owner or m:GetAddress()~=row.id or not same(m:GetOwner(),a)
        or (s.family and m.bVisibleInSceneCaptureOnly==true and not s.routed[row.id])
        then return end
    -- Require a human skeleton even on generic SkeletalMeshActors.
    -- Validate once per refresh. The pose can change every sample.
    if row.bones==nil then
        local found=true
        for i=1,7 do
            if m:GetBoneIndex(s.bones[i])<0 then found=false;break end
        end
        row.bones=found
    end
    if not row.bones then return "noBones" end
    -- In a sequence several actors can have the same component origin
    -- and their actual animated bodies can be metres apart.
    local at=m:GetSocketLocation(s.bones[1])
    local head={X=at.X,Y=at.Y,Z=at.Z}
    local x,y,z=head.X-shot.x,head.Y-shot.y,head.Z-shot.z
    local depth=x*s.fx+y*s.fy+z*s.fz
    if x*x+y*y+z*z>4500^2 or depth< -130 then return end
    if m:IsSimulatingPhysics(s.bones[1])==true then return end
    -- An authored over-the-shoulder cut can put the right camera inside
    -- the foreground extra. Never remove the player or an action performer.
    -- Require the head joint itself to intersect the stereo camera envelope.
    if not s.action and x*x+y*y+z*z<(s.near[row.id]==row.owner and 28 or 22)^2 then
        return "lens"
    end
    -- The whole actor must clear the side plane of the authored lens
    -- by a generous body radius. Never crop an action or a tilted shot.
    if s.lens and depth>0 and math.abs(x*s.rx+y*s.ry)>depth*s.lens+s.margin then
        return "side"
    end
    return shape(m,s.bones,head)
end
local function child(row,key)
    local m=row.a[key]
    if not live(m) or same(m,row.m) or not same(m:GetOwner(),row.a) or m.bHiddenInGame==true then return end
    -- Hair, glasses and beards are attached to Head on modular actors.
    -- A direct-parent check can otherwise leave floating hair in one eye.
    local part=row.modular or key=="Head"
    local parent=m
    for _=1,4 do
        if part then break end
        parent=parent:GetAttachParent()
        if not live(parent) then break end
        if same(parent,row.m) then part=true;break end
        if not same(parent:GetOwner(),row.a) then break end
        if same(parent,row.a.Head) then part=true;break end
    end
    if part then return {id=m:GetAddress(),m=m,a=row.a,owner=row.owner} end
end
local function ownedParts(row)
    if row.parts then return row.parts end
    local parts={}
    row.parts=parts
    pcall(function()
        if not row.a.K2_GetComponentsByClass then return end
        local cls=StaticFindObject("/Script/Engine.MeshComponent")
        if not live(cls) then return end
        local list=row.a:K2_GetComponentsByClass(cls)
        for i=1,math.min(32,#list) do
            local m=list[i]
            if live(m) and not same(m,row.m) and same(m:GetOwner(),row.a) and m.bHiddenInGame~=true then
                local id=m:GetAddress()
                parts[id]={id=id,m=m,a=row.a,owner=row.owner}
            end
        end
    end)
    for _,k in ipairs({"Head","Hair","Beard","Helmet","Armor","Hat","FaceWear","Body","Bottom","Top","Addon"}) do
        local ok,item=pcall(child,row,k)
        if ok and item then parts[item.id]=item end
    end
    return parts
end
local function route(s,items)
    local want={}
    for _,row in ipairs(items) do
        if live(row.m) and row.m:GetAddress()==row.id and same(row.m:GetOwner(),row.a)
            and row.m.bIsBeingDestroyed~=true then want[row.id]=row end
    end
    for id,tx in pairs(s.routed) do
        local row=want[id]
        if not row or tx.owner~=row.owner or not live(tx.m) then
            release(tx);s.routed[id]=nil
        end
    end
    for id,row in pairs(want) do
        local m=row.m
        -- Never assume ownership of a component the level already masked.
        if m.bVisibleInSceneCaptureOnly==false and not (M.pending and M.pending[id]) then
            s.routed[id]=row
            m:SetVisibleInSceneCaptureOnly(true)
            assert(m.bVisibleInSceneCaptureOnly==true,"main view mask rejected")
        end
    end
end
local function mask(s,items)
    if #items>36 then clear(s);return end
    local extra={}
    for _,row in ipairs(s.whole and {} or items) do
        for id,item in pairs(ownedParts(row)) do extra[id]=item end
    end
    for _,item in pairs(extra) do items[#items+1]=item end
    if s.family then return route(s,items) end
    local key=""
    for _,row in ipairs(items) do key=key.."/"..row.id end
    if key==s.key then return end
    clear(s)
    if #items==0 or #items>36 then return end
    for i=1,2 do if not live(s.eyes[i]) or count(s.eyes[i])~=0 then return end end
    for _,row in ipairs(items) do
        for i=1,2 do
            local c=s.eyes[i]
            if s.whole then c:HideActorComponents(row.a,false) else c:HideComponent(row.m) end
            local n=count(c)
            local prior=s.n[i]
            s.n[i]=n
            assert(n>prior,"mask count")
        end
    end
    s.key=key
end
local candidates={"Character","SkeletalMeshActor","BP_CustomizableCharacter_C","CH_Enemy_Base_C","CH_NPCDialogueCharacter_C",
    "CH_FriendlyTalking_C","CH_SimpleInteractiveNPC_C","BP_SimpleNPC_C","CH_Enemy_DLC_C"}
local function fault(s,key,where,message)
    if s[key]==0 then
        print(("[RCVR2] CAST %s at=%s detail=%s\n"):format(key,where,tostring(message):sub(1,180)))
    end
    s[key]=s[key]+1
end
local function scan(s,shot,index)
    local kind=candidates[index]
    s.scans=s.scans+1
    local ok,list=pcall(FindAllOf,kind)
    if not ok then fault(s,"scanErrors",kind,list);return end
    local rows={}
    if list then
        for i=1,math.min(320,#list) do
            local added,row=pcall(add,s,shot,list[i],kind)
            if not added then fault(s,"scanErrors",kind,row)
            elseif row then rows[#rows+1]=row end
        end
    end
    -- Replace only this class. Discarding all classes while refreshing
    -- the bases briefly exposed actors found through later Blueprint scans.
    s.groups[index]=rows
end
local function refresh(s,shot,ns,cut)
    local bases=ns>=s.refresh or cut and ns-s.scanned>180000000
    if bases then
        scan(s,shot,1);scan(s,shot,2);scan(s,shot,3)
        s.scanned=ns
        -- During rapid edits keep advancing the fallback pass. Otherwise
        -- an Actor-derived extra can be starved indefinitely.
        if ns>=s.refresh then
            s.refresh=ns+950000000
            if s.cursor>#candidates then s.cursor=4 end
        end
    end
    if s.cursor<=#candidates and (not bases or s.checked>1) then
        scan(s,shot,s.cursor)
        s.cursor=s.cursor+1
    elseif not bases then return end
    local pool,seen={},{}
    for i=1,#candidates do
        for _,row in ipairs(s.groups[i] or {}) do
            if not seen[row.id] then
                pool[#pool+1]=row
                seen[row.id]=true
            end
        end
    end
    s.pool=pool
end
local function update(s,shot,ns,cut)
    if cut then
        s.next=0;s.last={};s.near={}
    end
    if ns<s.next then return end
    s.next=ns+83000000
    s.checked=(s.checked or 0)+1
    refresh(s,shot,ns,cut)
    local yaw,pitch=math.rad(shot.yaw),math.rad(shot.pitch)
    s.fx,s.fy,s.fz=math.cos(yaw)*math.cos(pitch),math.sin(yaw)*math.cos(pitch),math.sin(pitch)
    s.lens=nil
    if not s.action and type(shot.fov)=="number" and shot.fov>=35 and shot.fov<=110
        and math.abs(shot.roll or 0)<=5 and math.abs(shot.pitch)<=20 then
        s.rx,s.ry=-math.sin(yaw),math.cos(yaw)
        s.lens=math.tan(math.rad((math.max(65,shot.fov)+4)*.5))
        s.margin=160*math.sqrt(1+s.lens^2)
    end
    local poses,now,hide,heads={},{},{},{}
    local side,valid,t,ap,lens=0,0,0,0,0
    local near={}
    for _,row in ipairs(s.pool) do
        local ok,k,h,l,r=pcall(sample,row,s,shot)
        s.samples=s.samples+1
        row.reason=nil
        row.valid=ok and (h~=nil or k=="side" or k=="lens")
        if row.valid then valid=valid+1 end
        if ok and h then heads[row.id]=h end
        if not ok then fault(s,"errors",row.name,k)
        elseif k=="noBones" then s.noBones=s.noBones+1
        elseif k=="lens" then
            row.reason="lens";near[row.id]=row.owner
            hide[#hide+1]=row;lens=lens+1
        elseif k=="side" then
            row.reason="side"
            hide[#hide+1]=row;side=side+1
        elseif k then
            if k=="T" then t=t+1 else ap=ap+1 end
            local last=s.last[row.id]
            local still=last and last.row.owner==row.owner and last.k==k and ns-last.ns<360000000 and dist2(last.h,h)<.64 and
                dist2(last.l,l)<.64 and dist2(last.r,r)<.64
            local q={row=row,k=k,h=h,l=l,r=r,ns=ns,still=still}
            now[row.id]=q;poses[#poses+1]=q
        elseif not h then s.skip=s.skip+1 end
    end
    s.valid,s.t,s.a=s.valid+valid,s.t+t,s.a+ap
    for _,q in ipairs(poses) do
        local stack=false
        for id,h in pairs(heads) do
            if id~=q.row.id and (now[id] or q.still) and dist2(q.h,h)<22^2 then stack=true;break end
        end
        if q.k=="T" and (stack or q.still) or stack and q.still then
            q.row.reason=q.k;hide[#hide+1]=q.row
        end
    end
    s.last,s.near=now,near
    s.nearTotal=s.nearTotal+lens
    local n=#hide
    mask(s,hide)
    local actual=0
    for i=1,n do
        if s.family and s.routed[hide[i].id] or not s.family and s.key~="" then actual=actual+1 end
    end
    s.masked=s.masked+actual
    local changed=n~=s.hidden or side~=s.side or lens~=s.lensCount or valid~=s.currentValid or actual~=s.actual
    if not s.report or ns-s.report>=2500000000 or changed and ns-s.report>=250000000 then
        local active,masked,names={},{},{}
        for _,row in ipairs(s.pool) do
            if row.valid and not names[row.name] and #active<12 then
                active[#active+1]=row.name;names[row.name]=true
            end
            if row.reason and #masked<10 then masked[#masked+1]=row.name.."/"..row.reason end
        end
        print(("[RCVR2] CAST path=%s candidates=%d pose=%d side=%d valid=%d T=%d A=%d masked=%d lens=%d classes=%s select=%s\n")
            :format(s.family and "family" or "pair",#s.pool,n-side-lens,side,valid,t,ap,actual,lens,
                table.concat(active,","),table.concat(masked,",")))
        s.lensCount=lens
        s.report,s.hidden,s.side,s.currentValid,s.actual=ns,n,side,valid,actual
    end
    s.peak=math.max(s.peak or 0,actual)
end
function M.step(a,shot,ns,cut,director)
    if not (a.family or a.components) or not shot.world or not ns then return end
    if not a.stageCast then
        local s={family=a.family==true,routed={},eyes=a.components,n={0,0},key="",next=0,refresh=0,last={},bones={},
            groups={},cursor=4,samples=0,valid=0,skip=0,noBones=0,errors=0,scans=0,scanErrors=0,t=0,a=0,masked=0,
            near={},nearTotal=0}
        local ok,found=pcall(function() return live(StaticFindObject('/Script/Engine.SceneCaptureComponent:HideActorComponents')) end)
        s.whole=not s.family and ok and found==true
        for i,k in ipairs({"head","hand_l","hand_r","upperarm_l","upperarm_r","lowerarm_l","lowerarm_r"}) do s.bones[i]=FName(k) end
        a.stageCast=s
    end
    local s=a.stageCast
    if s.failed then return end
    if ns<s.next and not cut then return end
    s.target=a.family and a.target or a.castTarget
    s.action=(a.castMode or a.mode)=="ACTION"
    if director and director~=shot then
        shot={pawn=shot.pawn,world=shot.world,pc=shot.pc,x=director.x,y=director.y,z=director.z,
            yaw=director.yaw,pitch=director.pitch,fov=director.fov,roll=director.roll}
    end
    local ok,err=pcall(update,s,shot,ns,cut)
    if not ok then
        clear(s);s.failed=true
        print("[RCVR2] CAST unavailable "..tostring(err).."\n")
    end
end
return M
