"""Only mask labels of a complete, local, binocular notice."""
from pathlib import Path
from lupa.lua54 import LuaRuntime

source=Path(__file__).with_name('RCVRStereo') / 'Scripts' / 'story_hud.lua'
lua=LuaRuntime()
lua.execute(r"""
local m=assert(load(...))()
local function obj(id,name)
    local o={name=name,id=id,alpha=1,visible=true}
    function o:IsValid() return not self.stale end
    function o:GetAddress() return self.id end
    function o:IsVisible() return self.visible end
    function o:GetRenderOpacity() return self.alpha end
    function o:SetRenderOpacity(v) self.alpha=v end
    function o:GetClass() return self end
    function o:GetFName() return self end
    function o:ToString() return self.name end
    return o
end
local pc=obj(1)
local w=obj(3,'WB_QuickInfo_C')
local box=obj(5,'VerticalBox')
local label=obj(6,'TextBlock')
local icon=obj(7,'Image')
local owner=pc
function w:GetOwningPlayer() return owner end
function w:IsInViewport() return true end
w.WidgetTree=obj(4)
w.WidgetTree.RootWidget=box
function box:GetChildrenCount() return 2 end
function box:GetChildAt(i) return i==0 and icon or label end
local msg="Запас батареек OCP полон"
function label:GetText() return obj(8,msg) end
local lookups=0
function FindAllOf(c)
    lookups=lookups+1
    if w.name==c then return {w} end
end
local ctx={s={pc=pc,pawn=obj(2)},p={token=1,ns=0}}
local function sample(n)
    ctx.p.ns=ctx.p.ns+(n or 90000000)
    return m.step(ctx)
end
assert(sample()==msg and label.alpha==1)
m.presented(false)
assert(label.alpha==1)
m.presented(true)
assert(label.alpha==0 and icon.alpha==1 and w.alpha==1)
for _=1,20 do assert(sample(10000000)==msg);m.presented(true) end
assert(lookups==1)
msg="Просканируйте терминал управления лифтом и откройте дверь"
local a,b,c=sample()
assert(a.." "..b.." "..c==msg and utf8.len(a)<=32 and utf8.len(b)<=32)
m.presented(true)
assert(label.alpha==0)
w.visible=false
assert(not sample());m.presented(false)
assert(label.alpha==1)
w.visible=true
m.reset()
owner=obj(9)
assert(not sample());m.reset()
owner=pc
msg=string.rep("Я",97)
assert(not sample());m.reset()
msg=string.rep("Я",96)
a,b,c=sample()
assert(a..b..c==msg and utf8.len(c)==32)
m.presented(true)
ctx.p.token=2
label.alpha=.31
sample()
m.presented(true)
m.reset()
assert(label.alpha==.31)
label.alpha=1
w.name='WB_ScanningInfo_C'
assert(not sample() and sample())
m.presented(true)
assert(label.alpha==0)
m.reset()
assert(label.alpha==1)
label.stale=true
assert(not sample() and not sample())

-- A real QuickInfo can outlive a scanner toggle. A localized title with
-- Cyrillic Р (D0 A0), nonbreaking spaces and markup must survive Windows.
m.reset()
label.stale=false
w.name="WB_QuickInfo_C"
msg="Боезапас полон"
local scan=obj(14,"WB_ScanningInfo_C")
scan.IsInViewport=w.IsInViewport
scan.GetOwningPlayer=w.GetOwningPlayer
local title=obj(15,"WB_LetteredText_C")
scan.WB_LetteredText_Title=title
title.TextBlock=obj(16,"TextBlock")
title.TextBlock_Shadow=obj(17,"TextBlock")
function title.TextBlock:GetText()return "<B>РЕЗУЛЬТАТ</>\u{00A0}СКАНИРОВАНИЯ" end
function title.TextBlock_Shadow:GetText()error("read shadow") end
function FindAllOf(k)
    if k==w.name then return {w} end
    if k==scan.name then return {scan} end
end
assert(sample()==msg)
m.presented(true)
assert(label.alpha==0)
ctx.scan={}
local row,second=sample(10000000)
assert(row=="РЕЗУЛЬТАТ СКАНИРОВАНИЯ" and not second)
m.presented(true)
assert(title.alpha==0 and label.alpha==1)
title.alpha=1
sample()
m.presented(true)
assert(title.alpha==0)
m.reset()
assert(title.alpha==1)

-- CSI has far more decorations than a notification. Read its named status,
-- clue count and progress even if its entire WidgetTree is inaccessible.
ctx.scan=nil
scan.name="WB_CSI_Overlay_C"
w.visible=false
scan.Scanner_status=obj(18,"TextBlock")
function scan.Scanner_status:GetText()return "ПОИСК УЛИК" end
scan.WB_StaticText_CluesCounter=obj(19,"WB_StaticText_C")
function scan.WB_StaticText_CluesCounter:GetText()return "1 / 4" end
scan.ProgressBar_Scanning=obj(20,"ProgressBar")
scan.ProgressBar_Scanning.Percent=.526
scan.Details=3
local a,b,c,data
for _=1,7 do a,b,c,data=sample() end
assert(a=="ПОИСК УЛИК" and b=="1 / 4" and c=="СКАНИРОВАНИЕ 53%" and data.progress==53)
m.presented(true,false,false)
assert(scan.ProgressBar_Scanning.alpha==1 and scan.Scanner_status.alpha==0)
m.presented(true,false,true)
assert(scan.ProgressBar_Scanning.alpha==0 and scan.alpha==1)
scan.ProgressBar_Scanning.Percent=1
a,b,c,data=sample()
assert(data.progress==100)
m.presented(false)
assert(scan.ProgressBar_Scanning.alpha==1 and scan.Scanner_status.alpha==1)
m.reset()

-- A separate result and the investigation strip coexist in one eye pair.
local info=obj(22,"WB_ScanningInfo_C")
info.GetOwningPlayer=w.GetOwningPlayer
info.IsInViewport=w.IsInViewport
info.WB_LetteredText_Title=title
function FindAllOf(k)
    if k==scan.name then return {scan} end
    if k==info.name then return {info} end
    if k==w.name then return {w} end
end
ctx.scan={}
a,b,c,data=sample()
assert(a=="РЕЗУЛЬТАТ СКАНИРОВАНИЯ" and b=="ПОИСК УЛИК" and c=="1 / 4" and data.progress==100)
m.presented(true,false,true)
assert(scan.ProgressBar_Scanning.alpha==0 and title.alpha==0)
scan.ProgressBar_Scanning.Percent=.39
a,b,c,data=sample()
assert(data.progress==39)
m.reset()
assert(scan.ProgressBar_Scanning.alpha==1 and title.alpha==1)
ctx.scan=nil
info.visible=false
scan.visible=false

-- The intro cue is a separate WB_CutsceneText with a cinematic lifetime.
w.name="WB_CutsceneText_C"
w.visible=true
msg="ПРОВЕРКА\nДИРЕКТИВ"
ctx.p.ns=ctx.p.ns+90000000
assert(not m.step(ctx,true))
ctx.p.ns=ctx.p.ns+90000000
local headline,_,_,cue=m.step(ctx,true)
assert(headline=="ПРОВЕРКА ДИРЕКТИВ" and cue.source==w.name)
m.presented(true)
assert(label.alpha==0)
m.reset()
assert(label.alpha==1)
""",source.read_text(encoding="utf-8"))
print("Story HUD ownership, wrapping, visibility, polling, binocular commit and reset OK")
