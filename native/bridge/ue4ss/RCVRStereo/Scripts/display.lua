-- UE4SS 4.0, game thread only. No hooks, input bindings or automatic startup.
-- Public handles intentionally do not expose mutable references to somebody else's HUD.
local M, owned = {}, {}
local HIT_TEST_INVISIBLE, COLLAPSED, Z = 3, 1, 16000
local BLACK, WHITE = {R=0,G=0,B=0,A=1}, {R=1,G=1,B=1,A=1}

local function live(o)
    return o ~= nil and o:IsValid()
end

local function layout(l,t,r,b)
    -- Normalized anchors and zero offsets survive DPI and viewport changes.
    return {
        Anchors={Minimum={X=l,Y=t},Maximum={X=r,Y=b}},
        Offsets={Left=0,Top=0,Right=0,Bottom=0}, Alignment={X=0,Y=0}
    }
end

local function spawn(d,class,outer)
    local widget = d.statics:SpawnObject(class,outer)
    assert(live(widget))
    widget:SetVisibility(HIT_TEST_INVISIBLE)
    return widget
end

local function place(parent,widget,bounds,z)
    local slot = parent:AddChildToCanvas(widget)
    assert(live(slot))
    slot:SetLayout(bounds)
    if z then slot:SetZOrder(z) end
    return slot
end

-- UB's viewport registration by itself does not keep a bare CanvasPanel
-- reachable. Only anchor our own root, for this world and this mount.
-- Never retain a TArray view across game ticks or replace the array.
local vacancy
local function address(o)
    if o and o:IsValid() then return o:GetAddress() end
end
local function retain(d,world)
    local refs=world.ExtraReferencedObjects
    if not refs then return false end
    local n,id=#refs,address(d.layer)
    if n<0 or n>=4096 or not id or id==0 then return false end
    local at=n+1
    -- Recycle only our verified previous slot in the same live world.
    -- Reading beyond Num would also grow a UE4SS TArray.
    if vacancy and address(vacancy.world)==address(world) and vacancy.at<=n then
        local old=refs[vacancy.at]
        if old==nil or (not old:IsValid() and old:GetAddress()==0) then at=vacancy.at end
    end
    vacancy=nil
    d.anchor={world=world,at=at,id=id}
    refs[at]=d.layer
    return at<=#refs and address(refs[at])==id
end
local function release(d)
    local pin=d.anchor
    if not pin or not live(pin.world) or address(d.layer)~=pin.id then return end
    local refs=pin.world.ExtraReferencedObjects
    local n,at=#refs,pin.at
    if at>n or address(refs[at])~=pin.id then
        -- A level can reorder this list. Don't clear another object's slot.
        at=nil
        for i=1,n do
            if address(refs[i])==pin.id then at=i;break end
        end
        if not at then return end
    end
    refs[at]=nil
    vacancy={world=pin.world,at=at}
    d.anchor=nil
end

local function detach(d)
    if not d.layer or not d.route then return true end
    local ok = pcall(function()
        if not live(d.layer) then return end
        if d.route == "viewport" and live(d.viewport) then
            d.viewport:RemoveWidget(d.layer)
            if d.viewport:IsWidgetAdded(d.layer) then error("still attached") end
        else
            d.layer:RemoveFromParent()
        end
    end)
    if not ok then
        ok = pcall(function()
            if not live(d.layer) then return end
            d.layer:RemoveFromParent()
            if d.route=="viewport" and live(d.viewport) and d.viewport:IsWidgetAdded(d.layer) then
                error("still attached")
            end
        end)
    end
    if ok then d.route = nil end
    return ok
end

local function add_viewport(d)
    local viewport = FindFirstOf("GameViewportSubsystem")
    if not live(viewport) then return false end
    local slot = layout(0,0,1,1)
    slot.ZOrder, slot.bAutoRemoveOnWorldRemoved = Z, true
    d.route, d.viewport = "viewport", viewport
    -- UE 5.2 returns void. Newer builds can return bool. Check the actual registration.
    local result = viewport:AddWidget(d.layer,slot)
    return result ~= false and viewport:IsWidgetAdded(d.layer) == true
end

local function field(o,key)
    local ok,value = pcall(function() if live(o) then return o[key] end end)
    if ok then return value end
end

local function hud_canvas(widget,canvas)
    if not live(widget) then return end
    local name = widget:GetClass():GetFName():ToString()
    if not name:match("^WB_HUD[%w_]*_C$") or not widget:IsVisible() then return end
    -- Same known full-screen panels as src/rcvr/prompt.lua. No reparenting, hiding
    -- or resizing of the game's widgets. Menus are deliberately not candidates.
    for _,key in ipairs({"CanvasPanel_AlwaysVisible","CanvasPanel_HUD","CanvasPanel_Overlays","RootWidget"}) do
        local panel = field(key == "RootWidget" and field(widget,"WidgetTree") or widget,key)
        if live(panel) and panel:IsA(canvas) and panel:IsVisible() then return panel end
    end
end

local function add_hud(d,pc)
    local fpp = field(field(pc,"Pawn"),"FPPHudWidget")
    local parent = hud_canvas(fpp,d.canvas) or hud_canvas(field(fpp,"WB HUD"),d.canvas)
        or hud_canvas(field(pc,"HUDObject"),d.canvas)
    if not parent then return false end
    d.route = "hud"
    place(parent,d.layer,layout(0,0,1,1),Z)
    if d.family then d.parent=parent end
    return true
end

local function add_images(d,targets,trim,image)
    d.images,d.ports={},{}
    for eye=1,2 do
        d.stage = "display_image"
        local widget = spawn(d,image,d.layer)
        d.images[eye]=widget
        -- TextureRenderTarget2D is not a Texture2D. SetBrushFromTexture is inapplicable.
        widget:SetBrushResourceObject(targets[eye])
        d.stage = "display_layout"
        local cell=layout((eye-1)*.5,0,eye*.5,1)
        -- A packed camera already projects this exact UV window across the
        -- whole image. A second crop here would change the eye axes and FOV.
        if trim and not targets.packed then
            -- Clip each panel even when the image needs negative anchors.
            -- Scaling only the visible UV range recovers detail independently
            -- of the desktop DPI, without changing the lens or head pose.
            local panel=spawn(d,d.canvas,d.layer)
            panel:SetClipping(3)
            d.ports[eye]=place(d.layer,panel,cell,-1)
            local t=trim[eye]
            place(panel,widget,layout(-t.x/t.w,-t.y/t.h,(1-t.x)/t.w,(1-t.y)/t.h))
        else
            d.ports[eye]=place(d.layer,widget,cell,-1)
        end
    end
end

local function build(d,sample,targets,trim)
    d.stage = "display_sample"
    assert(live(sample.pc) and live(sample.world) and sample.pc:IsLocalPlayerController())
    local image
    if not d.family then
        d.stage = "display_targets"
        local rt = StaticFindObject("/Script/Engine.TextureRenderTarget2D")
        assert(live(rt) and live(targets[1]) and live(targets[2]))
        assert(targets[1]:IsA(rt) and targets[2]:IsA(rt))
        assert(targets[1]:GetFullName() ~= targets[2]:GetFullName())
        d.stage = "display_classes"
        image=StaticFindObject("/Script/UMG.Image")
        assert(live(image))
    end
    d.stage = "display_classes"
    d.statics = StaticFindObject("/Script/Engine.Default__GameplayStatics")
    d.canvas = StaticFindObject("/Script/UMG.CanvasPanel")
    d.border = StaticFindObject("/Script/UMG.Border")
    assert(live(d.statics) and live(d.canvas) and live(d.border))
    d.stage = "display_panel"
    d.layer = spawn(d,d.canvas,sample.pc)
    d.raw=false
    if d.family then d.owner,d.pawn=address(sample.pc),address(sample.pawn) end
    if not d.family then add_images(d,targets,trim,image) end
    d.stage = "display_marker"
    d.bits,d.word = {},0
    for i=1,24 do
        local cell = spawn(d,d.border,d.layer)
        cell:SetBrushColor(BLACK)
        place(d.layer,cell,layout(.404+(i-1)*.008,.002,.404+i*.008,.018),d.family and 4 or 1)
        d.bits[1 << (24-i)] = cell
    end
    -- Everything is complete and the header is invalid (black) until the first mark.
    d.stage = "display_viewport"
    local ok,attached = pcall(add_viewport,d)
    if ok and attached then return end
    assert(detach(d))
    d.stage = "display_no_surface"
    assert(add_hud(d,sample.pc))
end

local function mount(sample,targets,trim,protectViewport,family)
    local d = {family=family}
    if not pcall(build,d,sample,targets,trim) then
        detach(d)
        return nil,d.stage or "display_init"
    end
    local handle = {route=d.route,family=family}
    if protectViewport and d.route=="viewport" then
        local ok,held=pcall(retain,d,sample.world)
        if ok and held then
            handle.ownership="world"
        else
            pcall(release,d)
            handle.ownership="viewport"
        end
    end
    owned[handle] = d
    return handle
end

function M.create(sample,targets,trim,protectViewport)
    return mount(sample,targets,trim,protectViewport)
end

-- Unreal already drew both halves of the viewport. Only the marker and
-- optional VR HUD belong to this canvas. The common HUD projects its two
-- copies into [0,.5] and [.5,1] on one full-width, hit-test-free layer.
function M.openFamily(sample,protectViewport)
    return mount(sample,nil,nil,protectViewport,true)
end

-- A separate, non-interactive canvas for the VR HUD. Only expose the new
-- canvas to callers. The HUD may remove it without touching the marker,
-- eye images or the game's own widget tree.
function M.overlay(handle)
    local d = owned[handle]
    if not d or not live(d.layer) then return nil end
    local child = spawn(d,d.canvas,d.layer)
    place(d.layer,child,layout(0,0,1,1),2)
    if d.family then d.overlay=child end
    return child
end

-- In the common main view, Slate paints stock combat widgets across the
-- seam. Only mute the known leaves from compact.lua and visor.lua, after
-- both projected eyes succeeded. Never touch the HUD canvas, popups,
-- subtitles, focus or Slate visibility. The HUD fallback can live under
-- the game's canvas, so leave that entire route alone.
local combat={"BorderWeaponsBar","WB_ReloadReminder","WB_HealingReminder","BorderHealthBar"}
local navigation={"WB_Compass","WB_Minimap","CurrentObjectiveInfo"}
local function restoreStock(row)
    local o=row.obj
    if address(o)==row.id and o:GetFullName()==row.name and o:GetRenderOpacity()==0 then
        o:SetRenderOpacity(row.alpha)
    end
end
local function unmask(d,key)
    local row=d.stock[key]
    if not row then return end
    if not pcall(restoreStock,row) and not pcall(restoreStock,row) then return end
    d.stock[key]=nil
end
local function clearStock(d)
    if not d.stock then return end
    for k in pairs(d.stock) do unmask(d,k) end
    d.stockAt,d.reticle,d.hp=nil,nil,nil
end
local function stockRoot(widget,expected,owner)
    if not live(widget) or not widget:IsVisible() then return end
    local path=widget:GetFullName():match("^"..expected.." (/Engine/Transient%..+%."..expected.."_%d+)$")
    if not path then return end
    local player=address(widget:GetOwningPlayer())
    if not player or player==owner then return path end
end
local function mute(d,key,o,path)
    local row=d.stock[key]
    local id=path and address(o)
    if row and row.id~=id then unmask(d,key);row=d.stock[key] end
    if not id or not o:IsVisible() then return end
    local alpha=o:GetRenderOpacity()
    if row and alpha==0 then return end
    if row then unmask(d,key) end
    if d.stock[key] or alpha<.99 or alpha>1 then return end
    local name=o:GetFullName()
    local class=name:match("^(%S+) ")
    if key=="CurrentReticle" then
        if not class or not class:match("^WB_Reticle[%w_]*_C$") then return end
        local owner=address(o:GetOwningPlayer())
        if owner and owner~=d.owner then return end
    elseif name:match("^%S+ (.+)%.WidgetTree_?%d*%."..key.."$")~=path then
        -- Some main HUD children are spawned directly by this game instance.
        local expected=key=="CurrentObjectiveInfo" and "WB_CurrentObjectiveInfo_C" or key.."_C"
        local prefix=path:match("^(.+)%.WB_HUD_C_%d+$")
        if not prefix or class~=expected or name:match("^%S+ (.+)%."..expected.."_%d+$")~=prefix then return end
    end
    d.stock[key]={obj=o,id=id,name=name,alpha=alpha}
    o:SetRenderOpacity(0)
end
local function updateStock(d,ctx,overlay,hp)
    local s,p=ctx.s,ctx.p
    if not p.family or p.menu or d.dark or not d.pawn or not live(overlay)
        or address(overlay)~=address(d.overlay) or address(overlay:GetParent())~=address(d.layer)
        or not overlay:IsVisible() or address(s.pc)~=d.owner or address(s.pawn)~=d.pawn
        or s.pc.bShowMouseCursor==true or s.pc.bIsPaused==true or s.pawn.HintShown==true
        or address(s.pc.Pawn)~=d.pawn then return end
    local fpp=field(s.pawn,"FPPHudWidget")
    local reticle=field(fpp,"CurrentReticle")
    local id=address(reticle)
    if d.stockAt and p.ns<d.stockAt and id==d.reticle and d.hp==hp then return true end
    d.stockAt,d.reticle,d.hp=p.ns+120000000,id,hp
    local fppPath=stockRoot(fpp,"WB_HUDFPP_C",d.owner)
    local main=field(s.pc,"HUDObject")
    local mainPath=stockRoot(main,"WB_HUD_C",d.owner)
    if not mainPath then
        main=field(fpp,"WB HUD")
        mainPath=stockRoot(main,"WB_HUD_C",d.owner)
    end
    d.stock=d.stock or {}
    mute(d,"CurrentReticle",reticle,fppPath)
    for _,k in ipairs(combat) do
        mute(d,k,field(fpp,k),(hp or k~="BorderHealthBar") and fppPath or nil)
    end
    for _,k in ipairs(navigation) do mute(d,k,field(main,k),mainPath) end
    if not d.stockLogged then
        local count=0
        for _ in pairs(d.stock) do count=count+1 end
        print(("[RCVR2] FAMILY hud flat=%d reticle=%d fpp=%d main=%d\n"):format(
            count,d.stock.CurrentReticle and 1 or 0,fppPath and 1 or 0,mainPath and 1 or 0))
        d.stockLogged=true
    end
    return true
end
function M.familyHUD(handle,ctx,overlay,hp)
    local d=owned[handle]
    if not d or not d.family or d.route~="viewport" then return end
    if ctx then
        local ok,ready=pcall(updateStock,d,ctx,overlay,hp)
        if ok and ready then return true end
        if not ok and not d.stockFailed then
            d.stockFailed=true
            print("[RCVR2] FAMILY hud restore "..tostring(ready).."\n")
        end
    end
    clearStock(d)
end

function M.destroy(handle)
    local d = owned[handle]
    if not d then return true end
    clearStock(d)
    -- If UE is already removing the world, the normal detach calls can
    -- fail. Hide our private layer first so a matte cannot cover a menu.
    pcall(function() if live(d.layer) then d.layer:SetVisibility(COLLAPSED) end end)
    local detached=detach(d)
    if d.anchor then pcall(release,d) end
    if not detached then return false,"display_detach" end
    owned[handle] = nil
    return true
end

local function background(d,raw)
    -- A collapsed Slate brush leaves the RT in render-target state on
    -- this UE build. A tiny draw beneath the opaque border makes UE finish
    -- both transitions to PIXEL_SHADER_RESOURCE. No eye pixels from this
    -- pass reach the XR layer. Never transition engine textures externally.
    if raw then
        if not d.matte then
            d.matte=spawn(d,d.border,d.layer)
            d.matte:SetBrushColor(BLACK)
            place(d.layer,d.matte,layout(0,0,1,1),0)
        else
            assert(live(d.matte))
            d.matte:SetVisibility(HIT_TEST_INVISIBLE)
        end
    else
        assert(live(d.matte))
        d.matte:SetVisibility(COLLAPSED)
    end
    for i=1,2 do
        local image=d.images[i]
        assert(live(image))
        image:SetVisibility(HIT_TEST_INVISIBLE)
        local port=d.ports[i]
        assert(live(port))
        local x=(i-1)*.5
        port:SetLayout(raw and layout(x+.24,.49,x+.25,.5) or layout(x,0,x+.5,1))
    end
    d.raw=raw
end

-- Direct uses the unoccupied strip next to the frame marker. The mark
-- travels in the same HUD image as the pair. Keep the 24 code cells intact.
local function shutter(d,raw,dark)
    if dark and not d.shutter then
        d.shutter=spawn(d,d.border,d.layer)
        -- A deliberate cut hides the family HUD too, but never its pose ID.
        d.shutterPort=place(d.layer,d.shutter,layout(0,0,1,1),d.family and 3 or 0)
    end
    if not d.shutter then return end
    if not dark then
        if d.dark then d.shutter:SetVisibility(COLLAPSED) end
    elseif not d.dark or raw~=d.shutterRaw then
        d.shutterPort:SetLayout(raw and layout(.378,.003,.394,.017) or layout(0,0,1,1))
        d.shutter:SetBrushColor(raw and {R=0,G=0,B=1,A=1} or BLACK)
        d.shutter:SetVisibility(HIT_TEST_INVISIBLE)
    end
    d.dark,d.shutterRaw=dark,raw
end
local palette={}
for i=0,7 do
    palette[i]={R=i&1,G=(i>>1)&1,B=(i>>2)&1,A=1}
end
local function write(d,word,raw,chroma,dark,blue)
    d.stage="root"
    assert(live(d.layer))
    if d.stockAt and (dark or not live(d.overlay)) then clearStock(d) end
    if d.route=="viewport" or d.family then
        -- A detached but still live root can accept marker writes indefinitely.
        d.check=(d.check or 0)+1
        if d.check>=(d.family and 12 or 32) then
            d.check=0
            d.stage="registration"
            if d.route=="viewport" then
                assert(live(d.viewport) and d.viewport:IsWidgetAdded(d.layer))
            else
                assert(live(d.parent) and d.parent:IsVisible() and address(d.layer:GetParent())==address(d.parent))
            end
        end
    end
    if d.raw~=raw then d.stage="background";background(d,raw) end
    if dark or d.dark then d.stage="shutter";shutter(d,raw,dark) end
    d.stage="marker"
    local changed = (d.word ~ word) | ((d.chroma or 0) ~ chroma) | ((d.blue or 0) ~ blue)
    -- Update only changed cells. Most consecutive frames touch four UMG brushes.
    while changed ~= 0 do
        local mask = changed & -changed
        local cell = d.bits[mask]
        assert(live(cell))
        local rgb=((chroma & mask)~=0 and 1 or 0) | ((word & mask)~=0 and 2 or 0)
                  | ((blue & mask)~=0 and 4 or 0)
        cell:SetBrushColor(palette[rgb])
        changed = changed ~ mask
    end
    d.word,d.chroma,d.blue=word,chroma,blue
end

-- Call after submitting both captures. A marker identifies a submitted pair, not
-- a render-thread fence. WGC still needs to discard stale and incomplete frames.
function M.mark(handle,sequence,rawEyes,age,dark)
    local d = owned[handle]
    if not d then return false,"display_inactive" end
    if type(sequence) ~= "number" or not math.tointeger(sequence) or sequence < 0 then
        return false,"display_sequence"
    end
    local byte = sequence & 255
    -- Family frames share the packed B2 transport. A stale eye-probe flag
    -- must never install the raw mode's opaque matte over the game views.
    local raw=not d.family and rawEyes==true
    -- Distinct prefixes prevent an in-flight HUD-only frame from being
    -- accepted as ordinary eye imagery during a transport transition.
    local word = (raw and 0xD60000 or 0xB20000) | (byte << 8) | (255-byte)
    -- Green keeps the exact legacy frame marker. Red and blue carry an
    -- independently checked distance back to the director's reference pose.
    local chroma=word
    if age and age>=0 and age<=65535 then
        chroma=age | (((age ~ (age>>8) ~ 0x5A)&255)<<16)
    end
    local blue=chroma
    if d.family and not age and sequence>0 and sequence<=0xFFFFFFFF then
        -- Green remains compatible with B2. Two distinct colour planes
        -- protect the complete pose id and cannot alias a director marker.
        chroma=sequence>>8
        blue=chroma ~ 0x5D9C33 ~ (byte*0x010101)
    end
    if not pcall(write,d,word,raw,chroma,dark==true,blue) then
        handle.failure=d.stage
        M.destroy(handle)
        return false,"display_update"
    end
    return true
end

return M
