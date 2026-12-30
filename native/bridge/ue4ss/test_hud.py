"""Run the production SBS display and native HUD on a restricted UE4SS mock."""
from pathlib import Path
import math
import unittest

from lupa.lua54 import LuaRuntime

SRC = Path(__file__).parent / "RCVRStereo" / "Scripts"
SOURCE = (SRC / "hud.lua").read_text(encoding="utf-8")
DISPLAY = (SRC / "display.lua").read_text(encoding="utf-8")
STORY = (SRC / "story_hud.lua").read_text(encoding="utf-8")
CONTROLS = (SRC / "controls.lua").read_text(encoding="utf-8")

MOCK = r"""
local src,ds,stories,family=...
local s={objects=0,layouts=0,shows=0,labels=0,traces=0,spread=0}
local serial=0
local function object(class)
    serial=serial+1
    local o={children={},class=class,id=serial}
    function o:GetAddress()return self.id end
    function o:IsValid() return not self.stale end
    function o:IsA(k) return self.class==k.name end
    function o:GetFullName() return self.name or self.class end
    return o
end
local keys={}
for _,k in ipairs({"UMG.CanvasPanel","UMG.Image","UMG.Border","UMG.ScaleBox","UMG.TextBlock",
    "Engine.TextureRenderTarget2D","Engine.Default__GameplayStatics","Engine.Default__KismetSystemLibrary"}) do
    keys[k]=object(k);keys[k].name=k
end
function StaticFindObject(name)return keys[name:match("^/Script/(.+)") ] end
local viewport=object("viewport")
function viewport:AddWidget(o)assert(not self.root);self.root=o end
function viewport:IsWidgetAdded(o)return o==self.root end
function viewport:RemoveWidget(o)assert(o==self.root);self.root=nil end
function FindFirstOf(name)
    assert(name=="GameViewportSubsystem")
    if family==true then return viewport end
end
function FText(v) if s.noFont then error("missing font") end return v end
local function slot(o)
    o.slot=object("slot")
    function o.slot:SetLayout(l)
        assert(o:IsValid() and not s.breakWidget)
        s.layouts=s.layouts+1
        self.l,self.t,self.r,self.b=l.Anchors.Minimum.X,l.Anchors.Minimum.Y,l.Anchors.Maximum.X,l.Anchors.Maximum.Y
    end
    function o.slot:SetZOrder(z) self.z=z end
    return o.slot
end
local function add(p,o)
    p.children[#p.children+1]=o
    o.parent=p
    return slot(o)
end
keys["Engine.Default__GameplayStatics"].SpawnObject=function(lib,kind,outer)
    assert(outer:IsValid())
    local o=object(kind.name)
    s.objects=s.objects+1
    function o:SetVisibility(q)
        assert(q==1 or q==3)
        self.on=q==3;s.shows=s.shows+1
    end
    function o:RemoveFromParent() self.removed=true end
    function o:GetParent()if not self.removed then return self.parent end end
    function o:IsVisible()return self.on and not self.removed end
    if kind.name=="UMG.CanvasPanel" then
        o.AddChildToCanvas=add
        if not s.root then s.root=o end
    elseif kind.name=="UMG.Image" then
        function o:SetBrushResourceObject(t)self.target=t end
    elseif kind.name=="UMG.Border" then
        function o:SetBrushColor(c)self.tint=c end
    elseif kind.name=="UMG.ScaleBox" then
        o.AddChild=add
        function o:SetStretch(q)assert(q==2)end
    elseif kind.name=="UMG.TextBlock" then
        function o:SetColorAndOpacity(c)
            assert(c.SpecifiedColor.G==1 and c.ColorUseRule==0)
            self.color=c.SpecifiedColor
            s.colors=(s.colors or 0)+1
        end
        function o:SetJustification(q)assert(q==1)end
        function o:SetText(v)self.label=v;s.labels=s.labels+1 end
    else error("invalid class") end
    return o
end

local function view(y) return {x=0,y=y,z=0,pitch=0,yaw=0,roll=0,fov=90} end
local function point(x,y,z) return {x=x,y=y,z=z} end
local pawn=object("player")
pawn.PawnInteractionComponent=object("interaction")
pawn.HealthComponent=object("health")
pawn.HealthComponent.Health,pawn.HealthComponent.MaxHealth=62,100
local pc=object("pc")
pc.IsLocalPlayerController=function()return true end
pc.Pawn=pawn
local fpp=object("FPP")
fpp.IsVisible=function()return true end
function fpp:GetClass()
    return {GetFName=function()return {ToString=function()return "WB_HUDFPP_C" end}end}
end
pawn.FPPHudWidget=fpp
local panel=object("UMG.CanvasPanel")
panel.IsVisible=fpp.IsVisible
panel.AddChildToCanvas=add
fpp.CanvasPanel_HUD=panel
local sample={pawn=pawn,pc=pc,world=object("world")}
local instance="/Engine/Transient.GameEngine_0.BP_MyGameInstance_C_0."
local function native(root,key,kind,path)
    local o=object(kind)
    root[key]=o
    o.name=kind.." "..instance..(path or kind.."_4")
    o.alpha,o.edits=1,0
    function o:GetOwningPlayer()return self.foreign and pawn or pc end
    function o:GetRenderOpacity()return self.alpha end
    function o:IsVisible()return not self.hidden end
    function o:SetRenderOpacity(v)
        assert(v~=self.alpha)
        self.alpha,self.edits=v,self.edits+1
        if self.fail then self.fail=false;error("after mutation") end
    end
    return o
end
if family then
    fpp.name="WB_HUDFPP_C "..instance.."WB_HUDFPP_C_1"
    function fpp:GetOwningPlayer()return pc end
    local main=native(pc,"HUDObject","WB_HUD_C")
    s.fpp,s.main=fpp,main
    s.hp=native(fpp,"BorderHealthBar","Border","WB_HUDFPP_C_1.WidgetTree.BorderHealthBar")
    s.ammo=native(fpp,"BorderWeaponsBar","Border","WB_HUDFPP_C_1.WidgetTree_0.BorderWeaponsBar")
    s.foreign=native(fpp,"WB_ReloadReminder","WB_ReloadReminder_C","WB_HUDFPP_C_99.WidgetTree.WB_ReloadReminder")
    s.stale=native(fpp,"WB_HealingReminder","WB_HealingReminder_C","WB_HUDFPP_C_1.WidgetTree.WB_HealingReminder")
    s.stale.alpha=.62
    s.objective=native(main,"CurrentObjectiveInfo","WB_CurrentObjectiveInfo_C")
    s.compass=native(main,"WB_Compass","WB_Compass_C","WB_HUD_C_4.WidgetTree.WB_Compass")
    s.loot=native(fpp,"LootWindow","WB_LootWindow_C")
    function s.replace(kind) return native(fpp,"CurrentReticle",kind or "WB_ReticleLaser_C") end
    s.dot=s.replace()
end
local a,b=object("Engine.TextureRenderTarget2D"),object("Engine.TextureRenderTarget2D")
a.name,b.name="L","R"
local display=assert(load(ds))()
local layer=assert(family and display.openFamily(sample) or display.create(sample,{a,b}))
function s.destroy()return display.destroy(layer)end
assert(display.mark(layer,1))
require=function(k)
    if k=="display" then return display end
    if k=="story_hud" and type(stories)=="string" then return assert(load(stories))() end
    if k=="story_hud" and stories then
        return {
            step=function(ctx,only)
                assert(ctx==s.ctx or only and ctx.p==s.ctx.p and ctx.layer==s.ctx.layer)
                if s.storyError then error("missing story widget") end
                return s.headline,s.first,s.second
            end,
            presented=function(on) s.presented=on end,
            reset=function()s.resets=(s.resets or 0)+1 end
        }
    end
    error("optional module unavailable")
end
print=function(v)s.log=(s.log or "")..v end
local m=assert(load(src))()
local packet={w=960,h=960,id=1,ns=1000000000,armInput=true,family=not not family}
local ctx={s=sample,p=packet,layer=layer,rig={},eyes={view(0),view(-3.2),view(3.2)}}
local w={held=true,actor=object("item"),kind="pistol",pose={p=point(50,12,-10)},muzzle=point(65,0,0),dir=point(1,0,0)}
function w.actor:GetCurrentSpread()s.spread=s.spread+1;return s.amount or 0 end
w.actor.CurrentAmmoInClip=22
local stats={ammo=23,reserve=49}
s.ctx,s.w,s.stats,s.interaction=ctx,w,stats,pawn.PawnInteractionComponent
keys["Engine.Default__KismetSystemLibrary"].LineTraceSingle=function(lib,self,p,q,channel,complex,ignore,debug,out,skip,color,hitColor,time)
    s.traces=s.traces+1
    assert(self==pawn and skip and ignore[1]==w.actor and channel==0 and complex and debug==0)
    assert(p.X==w.muzzle.x and q.X==p.X+15000*w.dir.x)
    if s.malformed then return true end
    if s.empty then return false end
    out.Time=(s.depth or 35)/15000
    return true
end
function s.frame()
    local ok,err=m.step(ctx,w,stats)
    assert(display.mark(layer,packet.id))
    packet.id=packet.id+1;packet.ns=packet.ns+10000000
    s.overlay=s.root.children[#s.root.children]
    return ok,err
end
function s.storyOnly()
    packet.pose=ctx.eyes
    local ok,err=m.storyOnly({p=packet,s=sample,layer=layer})
    packet.id=packet.id+1;packet.ns=packet.ns+10000000
    s.overlay=s.root.children[#s.root.children]
    return ok,err
end
function s.clearStoryOnly()m.resetStoryOnly()end
function s.release(handle)m.releaseLayer(handle)end
function s.trace()return m.trace(ctx,w)end
function s.reset()m.reset();assert(display.mark(layer,2))end
function s.contacts(scan)
    scan.visible={{p=scan.point},{p={x=400,y=110,z=0}},{p={x=700,y=-250,z=0}}}
end
function s.addScan(csi)
    local function widget(name,text)
        local o=object(name)
        o.alpha=1
        function o:IsVisible()return not self.hidden end
        function o:GetRenderOpacity()return self.alpha end
        function o:SetRenderOpacity(v)self.alpha=v end
        function o:GetClass()return self end
        function o:GetFName()return self end
        function o:ToString()return name end
        if text then function o:GetText()return text end end
        return o
    end
    local scan=widget(csi and "WB_CSI_Overlay_C" or "WB_ScanningInfo_C")
    function scan:IsInViewport()return true end
    function scan:GetOwningPlayer()return pc end
    local function line(t)
        local line=widget("WB_LetteredText_C")
        line.TextBlock=widget("TextBlock",t)
        line.TextBlock_Shadow=widget("TextBlock","SHADOW")
        return line
    end
    scan.WB_LetteredText_Title=line("РЕЗУЛЬТАТ СКАНИРОВАНИЯ")
    scan.WB_LetteredText_Desc=line("На месте преступления найдены улики. Сравните результаты с записями камер наблюдения в комнате охраны и вернитесь к лифту.")
    scan.WB_ImageShadowed=widget("WB_ImageShadowed_C")
    scan.WB_ImageShadowed.Image=widget("Image")
    scan.WB_ImageShadowed.Image.Brush={ResourceObject=widget("Texture2D")}
    if csi then
        scan.Scanner_status=widget("TextBlock","АНАЛИЗ")
        scan.ProgressBar_Scanning=widget("ProgressBar")
        scan.ProgressBar_Scanning.Percent=.37
    end
    function FindAllOf(k) if k==scan.class then return {scan} end end
    ctx.scan={started=packet.ns}
    return scan
end
function s.narrow()
    ctx.eyes[2].yaw,ctx.eyes[3].yaw=-3,3
    ctx.eyes[2].fov,ctx.eyes[3].fov=69,69
    packet.trim={{x=.04,y=.12,w=.60,h=.58},{x=.23,y=.34,w=.64,h=.61}}
end
function s.quest()
    -- Recorded Quest 3 capture dimensions and projection, with unequal crops.
    packet.w,packet.h=2801,3057
    for _,v in ipairs(ctx.eyes) do v.fov=111.15 end
    packet.trim={{x=.02,y=.04,w=.86,h=.94},{x=.12,y=.04,w=.86,h=.94}}
end
function s.inspect()
    local texts,sights={},{}
    s.frames,s.panels,s.icons,s.bars={},{},{},{}
    local function visit(root)
        if not root.on or root.removed then return end
        if root.class=="UMG.Image" and root.target then
            local slot=root.parent.slot
            local e=slot.l>=.5 and 1 or 0
            s.icons[#s.icons+1]={eye=e,l=2*slot.l-e,r=2*slot.r-e,t=slot.t,b=slot.b,texture=root.target.id}
        end
        if #root.children==2 and root.children[1].class=="UMG.Border"
            and root.children[2].class=="UMG.Border" and root.children[2].slot.t==.1 then
            local slot=root.slot
            local e=slot.l>=.5 and 1 or 0
            s.bars[#s.bars+1]={eye=e,l=2*slot.l-e,r=2*slot.r-e,fill=root.children[2].slot.r}
        end
        if root.label then
            texts[#texts+1]=root.label
            local slot=root.parent.parent.slot
            local e=slot.l>=.5 and 1 or 0
            s.panels[#s.panels+1]={text=root.label,eye=e,color=root.color,l=2*slot.l-e,r=2*slot.r-e,
                t=slot.t,b=slot.b,x=slot.l+slot.r-e,y=(slot.t+slot.b)*.5}
        end
        if #root.children==8 and root.children[1].class=="UMG.Border" then
            local slot=root.slot
            s.frames[#s.frames+1]={x=(slot.l+slot.r)*.5,y=(slot.t+slot.b)*.5,width=slot.r-slot.l}
        end
        if #root.children==10 and root.children[1].class=="UMG.Border" then
            local r=root.slot
            local right=root.children[4].slot
            sights[#sights+1]={x=(r.l+r.r)*.5,y=(r.t+r.b)*.5,width=r.r-r.l,gap=(right.r+right.l-1)*.5*(r.r-r.l)}
        end
        for _,q in ipairs(root.children)do visit(q)end
    end
    visit(s.overlay)
    s.crosses=#sights;s.left=sights[1];s.right=sights[2]
    s.captions=table.concat(texts," | ")
end
return s
"""


class HUDTest(unittest.TestCase):
    def mount(self,stories=False,family=False):
        return LuaRuntime(unpack_returned_tuples=True).execute(MOCK, SOURCE, DISPLAY, stories, family)

    def test_family_masks_only_stock_leaves_when_both_eyes_ready(self):
        s=self.mount(family=True)
        masked=(s.hp,s.ammo,s.dot,s.compass,s.objective)
        self.assertTrue(all(w.edits==0 for w in masked))
        for _ in range(25):
            self.assertTrue(s.frame()[0])
        s.inspect()
        self.assertEqual(s.crosses,2)
        self.assertTrue(all(w.alpha==0 and w.edits==1 for w in masked))
        for w in (s.foreign,s.stale,s.loot,s.main):
            self.assertEqual(w.edits,0)
        s.ammo.alpha=.6  # game started a fade while we owned the leaves
        s.reset()
        self.assertEqual(s.ammo.alpha,.6)
        self.assertTrue(all(w.alpha==1 for w in (s.hp,s.dot,s.compass,s.objective)))
        self.assertTrue(s.frame()[0])
        self.assertEqual(s.dot.alpha,0)
        self.assertTrue(s.destroy())
        self.assertEqual(s.dot.alpha,1)
        self.assertEqual(s.ammo.alpha,.6)

    def test_family_reticle_uses_game_projection_before_marker_crop(self):
        # The UB swap chain actually observed after 125% DPI conversion
        # is 4224 x 2376. Its reticle is drawn before the top crop.
        # The raw XR recommendation remains 2112 x 2304 in the packet.
        for fov,aspect in ((100,4/3),(90,(4224/2)/2376)):
            s=self.mount(family=True)
            s.ctx.p.w,s.ctx.p.h,s.ctx.p.fov=2112,2304,fov
            for eye in s.ctx.eyes.values():
                eye.fov=fov
            s.w.muzzle.z=13
            self.assertTrue(s.frame()[0])
            s.inspect()
            self.assertEqual(s.crosses,2)
            scale=.5/math.tan(math.radians(fov/2))
            for mark,center,sign in ((s.left,.25,1),(s.right,.75,-1)):
                self.assertAlmostEqual(mark.x,center+sign*.5*scale*3.2/100)
                self.assertAlmostEqual(mark.y,.5-scale*aspect*13/100)

    def test_family_restores_before_menus_hud_failure_or_replacement(self):
        s=self.mount(family=True)
        for target,key in ((s.ctx.p,"menu"),(s.ctx.s.pc,"bShowMouseCursor"),(s.ctx.s.pawn,"HintShown")):
            self.assertTrue(s.frame()[0])
            self.assertEqual(s.hp.alpha,0)
            target[key]=True
            self.assertTrue(s.frame()[0])
            self.assertEqual(s.hp.alpha,1)
            target[key]=False
        self.assertTrue(s.frame()[0])
        other=s.replace()
        self.assertTrue(s.frame()[0])
        self.assertEqual((s.dot.alpha,other.alpha),(1,0))
        foreign=s.replace()
        foreign.foreign=True
        self.assertTrue(s.frame()[0])
        self.assertEqual((other.alpha,foreign.edits),(1,0))
        menu=s.replace("WB_Menu_C")
        self.assertTrue(s.frame()[0])
        self.assertEqual(menu.edits,0)
        s.overlay.stale=True
        s.breakWidget=True
        self.assertFalse(s.frame()[0])
        self.assertEqual(s.hp.alpha,1)

    def test_family_rollback_on_partial_write_and_stale_viewport(self):
        s=self.mount(family=True)
        s.hp.fail=True
        self.assertTrue(s.frame()[0])
        self.assertTrue(all(w.alpha==1 for w in (s.hp,s.dot,s.ammo)))
        self.assertTrue(s.frame()[0])
        self.assertEqual(s.hp.alpha,0)
        s.overlay.removed=True
        self.assertTrue(s.frame()[0])
        self.assertTrue(all(w.alpha==1 for w in (s.hp,s.dot,s.ammo)))
        s=self.mount(family="fallback")
        self.assertTrue(s.frame()[0])
        self.assertTrue(all(w.edits==0 for w in (s.hp,s.dot,s.ammo)))

    def test_distance_eases_reticle_scale_without_changing_impacts(self):
        s=self.mount()
        widths=[]
        for cm in (100,180,600,1100,1500,2000,2400,15000):
            s.depth=cm-s.w.muzzle.x
            self.assertTrue(s.frame()[0])
            s.inspect()
            self.assertEqual(s.crosses,2)
            self.assertAlmostEqual(s.left.x,.25+.25*3.2/cm,delta=.00011)
            self.assertAlmostEqual(s.right.x,.75-.25*3.2/cm,delta=.00011)
            self.assertAlmostEqual(s.left.width,s.right.width)
            widths.append(s.left.width)
        self.assertAlmostEqual(widths[0],widths[1])
        self.assertTrue(all(b<=a+1e-12 for a,b in zip(widths,widths[1:])))
        self.assertAlmostEqual(widths[5]/widths[0],.515,delta=.025)
        self.assertLess(widths[-1],widths[-2])
        self.assertGreaterEqual(widths[-1]/widths[0],.34)

    def test_locked_enemy_and_distant_wall_share_physical_range(self):
        s=self.mount()
        s.ctx.scan=s.ctx.p
        s.ctx.scan.started=s.ctx.scan.since=s.ctx.p.ns
        s.ctx.scan.locks=s.ctx.scan.count=1
        s.ctx.scan.role="СНАЙПЕР"
        s.ctx.scan.point=s.w.muzzle
        widths=[]
        for cm in (200,600,1200,2000,4500,8500):
            # The scanner deliberately has a different point. It cannot
            # substitute its target's depth for the physical impact.
            s.stats.hit=s.w.pose.p
            s.stats.hit.x,s.stats.hit.y,s.stats.hit.z=cm,cm*.1,0
            self.assertTrue(s.frame()[0])
            s.inspect()
            self.assertEqual((s.traces,s.crosses),(0,2))
            self.assertAlmostEqual(s.left.x,.275+.25*3.2/cm,delta=.00011)
            self.assertAlmostEqual(s.right.x,.775-.25*3.2/cm,delta=.00011)
            widths.append(s.left.width)
        self.assertTrue(all(b<a for a,b in zip(widths,widths[1:])))
        self.assertLess(widths[-1],.43*widths[0])

    def test_real_story_reader_scanning_widget_two_eyes_and_restore(self):
        s=self.mount(stories=STORY)
        scan=s.addScan()
        for projection in ("quest","narrow"):
            s[projection]()
            self.assertTrue(s.frame()[0])
            s.inspect()
            self.assertIn("source=WB_ScanningInfo_C",s.log)
            self.assertIn("pair=true",s.log)
            self.assertIn("icon=true",s.log)
            self.assertEqual(s.captions.count("РЕЗУЛЬТАТ СКАНИРОВАНИЯ"),2)
            self.assertNotIn("SHADOW",s.captions)
            self.assertEqual(scan.WB_LetteredText_Title.alpha,0)
            self.assertEqual(scan.WB_LetteredText_Desc.alpha,0)
            self.assertEqual(scan.WB_ImageShadowed.alpha,0)
            self.assertEqual(scan.alpha,1)
            self.assertEqual(sorted(i.eye for i in s.icons.values()),[0,1])
            for icon in s.icons.values():
                self.assertEqual(icon.texture,scan.WB_ImageShadowed.Image.Brush.ResourceObject.id)
                self.assertGreater(icon.l,.09)
                self.assertLess(icon.r,.91)
                self.assertGreater(icon.t,.10)
                self.assertLess(icon.b,.87)
            for eye in (0,1):
                group=[p for p in s.panels.values() if p.eye==eye and "СКАНЕР" not in p.text and p.text not in ("23","62%")]
                self.assertGreaterEqual(len(group),5)
                self.assertIn("улики", " ".join(p.text for p in group))
                self.assertIn("лифту.", " ".join(p.text for p in group))
                for p in group:
                    self.assertGreater(p.l,.09)
                    self.assertLess(p.r,.91)
                    self.assertLess(p.b,.86)
                    if projection=="quest":
                        self.assertLess(abs(p.x-.5),.09)
                        self.assertLess(abs(p.y-.5),.09)
        s.reset()
        for part in (scan.WB_LetteredText_Title,scan.WB_LetteredText_Desc,scan.WB_ImageShadowed):
            self.assertEqual(part.alpha,1)

    def test_story_icon_and_text_restore_together_on_failed_eye(self):
        s=self.mount(stories=STORY)
        scan=s.addScan()
        self.assertTrue(s.frame()[0])
        s.inspect()
        self.assertEqual(len(s.icons),2)
        s.ctx.eyes[2].x=322
        self.assertTrue(s.frame()[0])
        s.inspect()
        self.assertEqual(len(s.icons),0)
        self.assertNotIn("РЕЗУЛЬТАТ СКАНИРОВАНИЯ",s.captions)
        self.assertEqual(scan.WB_ImageShadowed.alpha,1)
        self.assertEqual(scan.WB_LetteredText_Title.alpha,1)
        s.ctx.eyes[2].x=0
        scan.WB_ImageShadowed.Image.Brush.ResourceObject.stale=True
        self.assertTrue(s.frame()[0])
        s.inspect()
        self.assertEqual(len(s.icons),0)
        self.assertEqual(scan.WB_ImageShadowed.alpha,1)
        self.assertEqual(s.captions.count("РЕЗУЛЬТАТ СКАНИРОВАНИЯ"),2)

    def test_investigation_progress_percentage_and_bar_follow_both_eyes(self):
        s=self.mount(stories=STORY)
        s.quest()
        scan=s.addScan(True)
        for value in (37,52,100):
            scan.ProgressBar_Scanning.Percent=value/100
            for _ in range(70 if value==37 else 12):
                self.assertTrue(s.storyOnly()[0])
            s.inspect()
            self.assertEqual(s.captions.count(f"СКАНИРОВАНИЕ {value}%"),2)
            self.assertEqual(scan.ProgressBar_Scanning.alpha,0)
            self.assertEqual(sorted(i.eye for i in s.bars.values()),[0,1])
            for bar in s.bars.values():
                self.assertAlmostEqual(bar.fill,value/100)
                self.assertGreater(bar.l,.28)
                self.assertLess(bar.r,.72)
        s.clearStoryOnly()
        self.assertEqual(scan.ProgressBar_Scanning.alpha,1)

    def test_story_without_avatar_uses_tracked_eyes_and_single_surface(self):
        s=self.mount(stories=STORY)
        s.quest()
        scan=s.addScan()
        self.assertTrue(s.frame()[0])
        initial=s.overlay
        self.assertEqual(scan.WB_LetteredText_Title.alpha,0)
        for _ in range(25):
            self.assertTrue(s.storyOnly()[0])
        self.assertTrue(initial.removed)
        s.inspect()
        self.assertEqual(s.captions.count("РЕЗУЛЬТАТ СКАНИРОВАНИЯ"),2)
        self.assertNotIn("62%",s.captions)
        self.assertNotIn("СКАНЕР",s.captions)
        self.assertEqual(s.crosses,0)
        self.assertEqual(s.traces,1)
        self.assertEqual(scan.WB_ImageShadowed.alpha,0)
        previous=s.overlay
        s.clearStoryOnly()
        self.assertTrue(previous.removed)
        self.assertEqual(scan.WB_LetteredText_Title.alpha,1)
        for _ in range(12):
            self.assertTrue(s.storyOnly()[0])
        prior=s.overlay
        self.assertTrue(s.frame()[0])
        self.assertTrue(prior.removed)
        s.clearStoryOnly()
        self.assertFalse(s.overlay.removed)
        s.inspect()
        self.assertEqual(s.crosses,2)
        self.assertEqual(s.captions.count("РЕЗУЛЬТАТ СКАНИРОВАНИЯ"),2)

    def test_release_layer_restores_only_its_stock_mask_and_preserves_aim(self):
        for mode in ("frame","storyOnly"):
            s=self.mount(stories=STORY)
            scan=s.addScan()
            for _ in range(60):
                self.assertTrue(s[mode]()[0])
            title=scan.WB_LetteredText_Title
            self.assertEqual(title.alpha,0)
            s.trace()
            count=s.traces
            s.release(s.ctx.rig)
            self.assertFalse(s.overlay.removed)
            self.assertEqual(title.alpha,0)
            s.release(s.ctx.layer)
            self.assertTrue(s.overlay.removed)
            self.assertEqual(title.alpha,1)
            self.assertEqual(scan.WB_ImageShadowed.alpha,1)
            s.release(s.ctx.layer)
            s.trace()
            self.assertEqual(s.traces,count)
            self.assertTrue(s[mode]()[0])
            self.assertFalse(s.overlay.removed)

    def test_collected_overlay_restores_both_eyes_and_bounds_repeated_loss(self):
        for mode in ("frame","storyOnly"):
            s=self.mount(stories=True)
            s.headline="УЛИКА"
            self.assertTrue(s[mode]()[0])
            old=s.overlay
            old.stale=True
            self.assertTrue(s[mode]()[0])
            self.assertNotEqual(old.id,s.overlay.id)
            self.assertFalse(old.removed)  # no RemoveFromParent on dead UObjects
            self.assertEqual(s.resets,1)
            s.inspect()
            self.assertEqual(s.captions.count(s.headline),2)
            self.assertEqual(s.crosses,2 if mode=="frame" else 0)
            s.overlay.stale=True
            count=s.objects
            for _ in range(99):
                self.assertFalse(s[mode]()[0])
            self.assertEqual(s.objects,count)
            self.assertEqual(s.resets,2)
            self.assertTrue(s[mode]()[0])
            self.assertEqual(s.log.count("restored overlay"),2)
            self.assertNotIn("disabled",s.log)
            s.inspect()
            self.assertEqual(s.captions.count(s.headline),2)

    def test_widget_fault_is_not_retried_as_collection(self):
        s=self.mount()
        self.assertTrue(s.frame()[0])
        s.w.muzzle.y=20
        s.breakWidget=True
        self.assertFalse(s.frame()[0])
        self.assertTrue(s.overlay.removed)
        count=s.objects
        s.breakWidget=False
        s.ctx.p.ns+=2_000_000_000
        self.assertFalse(s.frame()[0])
        self.assertEqual(s.objects,count)
        self.assertIn("disabled",s.log)
        s.release(s.ctx.layer)
        self.assertTrue(s.frame()[0])

    def test_two_visor_planes_and_small_asymmetric_eye_crops(self):
        s=self.mount()
        s.w.held=False
        s.ctx.action=s.ctx.eyes[1]
        s.ctx.action.label="ЛИФТ"
        s.ctx.scan=s.ctx.p
        scan=s.ctx.scan
        scan.started=scan.since=scan.ns
        scan.count=scan.locks=1
        scan.point=s.w.muzzle
        scan.role="СТРЕЛОК"
        self.assertTrue(s.frame()[0])
        s.inspect()
        def find(text):
            return sorted((p for p in s.panels.values() if text in p.text),key=lambda p:p.eye)
        for text,width,depth in (("[A]",.198,320),("СКАНЕР",.412,320),("СТРЕЛОК",.297,320),("62%",.041,240)):
            panels=[p for p in find(text) if text!="62%" or p.text==text]
            self.assertEqual(len(panels),2)
            l,r=panels
            self.assertAlmostEqual(l.x-r.x,.5*6.4/depth)
            self.assertAlmostEqual(l.r-l.l,.5*width)
            self.assertAlmostEqual(l.y,r.y)
        self.assertLess(find("СКАНЕР")[0].y,find("СТРЕЛОК")[0].y)
        self.assertGreater(find("СКАНЕР")[0].y,.375)
        self.assertGreater(find("[A]")[0].y,.60)
        self.assertLess(find("[A]")[0].y,.63)
        s.narrow()
        for wheel in (False,True):
            if wheel:
                s.ctx.p.questWheel=s.ctx.eyes[2]
                s.ctx.p.questWheel.selected=0
            self.assertTrue(s.frame()[0])
            s.inspect()
            self.assertEqual(len(s.panels),12 if wheel else 8)
            for p in s.panels.values():
                self.assertGreater(p.l,.07)
                self.assertLess(p.r,.93)
                self.assertGreater(p.t,.09)
                self.assertLess(p.b,.89)
                self.assertEqual(s.captions.count(p.text),2 if p.text!="62%" or wheel else 4)

    def test_story_stereo_padding_pool_wheel_and_reset(self):
        s=self.mount(stories=True)
        s.ctx.action=s.ctx.eyes[1]
        s.ctx.action.label="ЛИФТ"
        s.headline,s.first,s.second="УВЕДОМЛЕНИЕ OCP","УЛИКА","АНАЛИЗ"
        labels=(s.headline,s.first,s.second,"[A] ЛИФТ")
        for narrow in (False,True):
            if narrow:
                s.narrow()
            self.assertTrue(s.frame()[0])
            self.assertTrue(s.presented)
            s.inspect()
            for eye in (0,1):
                group={p.text:p for p in s.panels.values() if p.eye==eye}
                for a,b in zip(labels,labels[1:]):
                    self.assertLess(group[a].b,group[b].t)
                    self.assertGreater(group[a].l,.09)
                    self.assertLess(group[a].r,.91)
            for name in labels[:-1]:
                left,right=sorted((p for p in s.panels.values() if p.text==name),key=lambda p:p.eye)
                if not narrow:
                    self.assertAlmostEqual(left.x-right.x,.5*6.4/460)
                    self.assertAlmostEqual(left.r-left.l,.205)
                    self.assertLess(abs(left.y-.5),.067)
                    self.assertAlmostEqual(left.y,right.y)
            idle=s.objects,s.labels,s.layouts,s.shows
            for _ in range(10):
                self.assertTrue(s.frame()[0])
            self.assertEqual(idle,(s.objects,s.labels,s.layouts,s.shows))
        s.ctx.p.questWheel=s.ctx.eyes[1]
        s.ctx.p.questWheel.selected=0
        self.assertTrue(s.frame()[0])
        self.assertIs(s.presented,False)
        s.inspect()
        for label in labels:
            self.assertNotIn(label,s.captions)
        s.ctx.p.questWheel=None
        s.headline,s.first=None,None
        self.assertTrue(s.frame()[0])
        self.assertTrue(s.presented)
        s.inspect()
        self.assertEqual(s.captions.count(s.second),2)
        self.assertNotIn(labels[0],s.captions)
        self.assertNotIn(labels[1],s.captions)
        s.reset()
        self.assertEqual(s.resets,1)

    def test_story_never_claims_partial_or_missing_copies(self):
        s=self.mount(stories=True)
        s.headline,s.first="",None
        self.assertTrue(s.frame()[0])
        self.assertIs(s.presented,False)
        s.second="УЛИКА"
        self.assertTrue(s.frame()[0])
        self.assertTrue(s.presented)
        # Artificially move one lens out of the binocular area.
        s.ctx.eyes[2].x,s.ctx.eyes[2].y=210,40
        self.assertTrue(s.frame()[0])
        self.assertIs(s.presented,False)
        s.inspect()
        self.assertNotIn(s.second,s.captions)
        s.ctx.eyes[2].x,s.ctx.eyes[2].y=0,-3.2
        self.assertTrue(s.frame()[0])
        self.assertTrue(s.presented)
        s.noFont=True
        s.headline="УЛИКА ОБНАРУЖЕНА"
        self.assertTrue(s.frame()[0])
        self.assertIs(s.presented,False)
        s.inspect()
        self.assertNotIn(s.second,s.captions)

    def test_story_failure_hides_only_its_own_text(self):
        s=self.mount(stories=True)
        s.headline="СКАНИРОВАНИЕ"
        self.assertTrue(s.frame()[0])
        s.inspect()
        self.assertEqual(s.captions.count(s.headline),2)
        s.storyError=True
        self.assertTrue(s.frame()[0])
        self.assertIs(s.presented,False)
        s.inspect()
        self.assertEqual(s.crosses,2)
        self.assertNotIn(s.headline,s.captions)
        self.assertIn("missing story widget",s.log)

    def test_stereo_hit_depth_motion_bloom_and_pool(self):
        s=self.mount()
        self.assertAlmostEqual(s.trace().x,100)
        self.assertTrue(s.frame()[0])
        s.inspect()
        self.assertEqual((s.traces,s.crosses),(1,2))
        self.assertAlmostEqual(s.left.x,.25+.008)
        self.assertAlmostEqual(s.right.x,.75-.008)
        self.assertIn("23",s.captions)
        self.assertEqual(s.captions.count("62%"),2)
        self.assertLess(s.objects,100)
        idle=(s.objects,s.shows,s.layouts,s.labels)
        for _ in range(50):
            self.assertTrue(s.frame()[0])
        self.assertEqual((s.objects,s.shows,s.layouts,s.labels),idle)
        self.assertLessEqual(s.spread,11)
        gap=s.left.gap
        s.stats.ammo=22
        s.frame()
        s.inspect()
        self.assertGreater(s.left.gap,gap)
        self.assertIn("22",s.captions)
        s.depth=135
        s.w.muzzle.y=20
        s.frame()
        s.inspect()
        self.assertAlmostEqual(s.left.x,.25+.25*23.2/200)
        self.assertAlmostEqual(s.right.x,.75+.25*16.8/200)
        s.ctx.eyes[2].roll=90
        s.frame()
        s.inspect()
        self.assertAlmostEqual(s.left.x,.25)
        self.assertAlmostEqual(s.left.y,.5-.5*23.2/200)
        s.w.muzzle.y=1500
        s.frame()
        s.inspect()
        self.assertEqual(s.crosses,0)

    def test_aim_rejection_reset_and_stale(self):
        s=self.mount()
        s.empty=True
        self.assertAlmostEqual(s.trace().x,15065)
        s.frame()
        s.malformed=True
        s.frame()
        s.inspect()
        self.assertEqual(s.crosses,0)
        self.assertIn("trace",s.log)
        s.frame()
        self.assertEqual(s.traces,2)
        s.reset()
        self.assertTrue(s.overlay.removed)
        s.malformed=False
        s.w.held=False
        s.frame()
        self.assertEqual(s.traces,2)
        s.w.held=True
        s.w.dir.x=0
        self.assertIsNone(s.trace())
        s.w.dir.x=1
        s.breakWidget=True
        self.assertFalse(s.frame()[0])
        self.assertFalse(s.frame()[0])

    def test_prompt_hints_and_health(self):
        s=self.mount()
        s.interaction.bInteractionCandidateInActivationRange=True
        s.frame()
        s.inspect()
        self.assertNotIn("[A]",s.captions)
        s.ctx.actionChecked=True
        s.frame()
        s.inspect()
        self.assertNotIn("[A]",s.captions)
        s.ctx.actionChecked=False
        s.interaction.bAttemptingInteraction=True
        s.ctx.p.armInput=False
        s.frame()
        s.inspect()
        self.assertIn("[E] ДЕРЖИ",s.captions)
        s.ctx.p.x=True
        s.frame()
        s.inspect()
        self.assertIn("62%",s.captions)
        self.assertIn("ЗАПАС 49",s.captions)
        s.ctx.p.y=True
        s.ctx.p.simpleReload=True
        s.stats.slideHint=s.w.muzzle
        s.stats.portHint=s.w.pose.p
        s.stats.spare=s.w.pose
        s.frame()
        s.inspect()
        self.assertIn("МАГАЗИН",s.captions)
        self.assertNotIn("[Y]",s.captions)
        self.assertNotIn("АВТО",s.captions)
        # 2 armoured health panels, percent glyphs, prompt corners, spare
        # and both reload hints. All static widgets must remain pooled.
        self.assertLessEqual(s.objects,128)
        idle=s.objects,s.labels,s.layouts,s.shows
        for _ in range(32):
            self.assertTrue(s.frame()[0])
        self.assertEqual((s.objects,s.labels,s.layouts,s.shows),idle)
        s.stats.tokenVisible=True
        s.frame()
        s.inspect()
        self.assertNotIn("МАГАЗИН",s.captions)

    def test_quest_wheel_selection_and_reuse(self):
        lua=LuaRuntime(unpack_returned_tuples=True)
        s=lua.execute(MOCK,SOURCE,DISPLAY,False)
        wheel=lua.eval("{selected=0}")
        hand=lua.eval("{x=50,y=-10,z=-5}")
        s.ctx.eyes[4]=hand
        s.ctx.p.questWheel=wheel
        def find(name):
            return sorted((p for p in s.panels.values() if p.text==name),key=lambda p:p.eye)
        self.assertTrue(s.frame()[0])
        s.inspect()
        names=("РЫВОК","ЩИТ","ВОЛНА","ВРЕМЯ")
        base={}
        for name in names:
            left,right=find(name)
            self.assertAlmostEqual(left.x-right.x,.5*6.4/50)
            self.assertGreater(left.color.G,left.color.B)
            base[name]=(left.x,left.y,left.r-left.l,left.b-left.t)
        for name in ("УДАР","ИНВЕНТАРЬ","НАВЫКИ","РЕЖИМ","ПРАВЫЙ СТИК"):
            self.assertNotIn(name,s.captions)
        self.assertEqual(s.captions.count("ЛЕВОЙ РУКОЙ"),2)
        total=s.objects
        for idx,(dy,dz) in enumerate(((0,9),(11,0),(0,-9),(-11,0)),1):
            hand.y,hand.z=-10+dy,-5+dz
            self.assertTrue(s.frame()[0])
            s.inspect()
            self.assertEqual(wheel.selected,idx)
            self.assertEqual(s.captions.count("ОТПУСТИ Y"),2)
            for n,name in enumerate(names,1):
                left,right=find(name)
                x,y,width,height=base[name]
                self.assertAlmostEqual(left.x,x)
                self.assertAlmostEqual(left.y,y)
                self.assertEqual(left.color.B,right.color.B)
                if n==idx:
                    self.assertGreater(left.r-left.l,width*1.25)
                    self.assertGreater(left.b-left.t,height*1.25)
                    self.assertEqual(left.color.B,1)
                else:
                    self.assertAlmostEqual(left.r-left.l,width)
                    self.assertLess(left.color.B,.3)
        writes=(s.labels,s.colors,s.layouts,s.shows)
        for _ in range(50):
            self.assertTrue(s.frame()[0])
        self.assertEqual(s.objects,total)
        self.assertEqual((s.labels,s.colors,s.layouts,s.shows),writes)
        hand.y=-10
        self.assertTrue(s.frame()[0])
        self.assertEqual(wheel.selected,0)
        s.ctx.p.questWheel=None
        self.assertTrue(s.frame()[0])
        s.inspect()
        for name in names:
            self.assertNotIn(name,s.captions)

    def test_power_release_uses_game_component_and_stereo_feedback(self):
        for family in (False,True):
            lua=LuaRuntime(unpack_returned_tuples=True)
            s=lua.execute(MOCK,SOURCE,DISPLAY,False,family)
            lua.execute(r"""
                local s,source=...
                local c=assert(load(source))()
                local ctx=s.ctx
                local p,pawn=ctx.p,ctx.s.pawn
                ctx.s.yaw=0
                p.flags,p.token,p.lx,p.ly,p.rx,p.ry=1,7,0,0,0,0
                p.leftTrigger,p.rightTrigger,p.leftGrip,p.rightGrip=0,0,0,1
                p.pose={{yaw=0},{},{},{x=50,y=-10,z=-5},{}}
                local find=StaticFindObject
                local cls={IsValid=function()return true end}
                function StaticFindObject(path)
                    if path=="/Game/Blueprints/Abilities/Abilities/GA_Shield.GA_Shield_C" then return cls end
                    return find(path)
                end
                local count=0
                pawn.AbilitySystemComponent={
                    IsValid=function()return true end,
                    TryActivateAbilityByClass=function(self,kind)
                        assert(kind==cls)
                        count=count+1
                        return count==1
                    end,
                }
                local function tick(y,f,r,u)
                    p.y=y
                    p.ns=p.ns+25000000
                    ctx.eyes[4]={x=f,y=r,z=u}
                    p.pose[4]=ctx.eyes[4]
                    c.step(ctx.s,p)
                    assert(c.command(p)=="")
                    assert(s.frame())
                end
                local function start()
                    c.reset()
                    tick(false,50,-10,-5)
                    for j=1,12 do tick(true,50,-10,-5) end
                    assert(p.questWheel and p.questWheel.selected==0)
                end
                -- At 21 cm the old front-plane rejection discarded an
                -- otherwise centered hit. A release must submit once.
                start()
                tick(true,21,.29,-2.1)
                assert(p.questWheel.selected==2 and count==0)
                for j=1,5 do tick(true,21,.29,-2.1) end
                tick(false,21,.29,-2.1)
                assert(count==1 and p.questNotice=="ЩИТ")
                s.inspect()
            """,s,CONTROLS)
            self.assertEqual(s.captions.count("ЩИТ"),2)
            self.assertNotIn("ОТПУСТИ Y",s.captions)
            # The hand mesh can be constrained by a two-handed grip.
            lua.execute(r"""
                local s,source=...
                local c=assert(load(source))()
                local ctx,p=s.ctx,s.ctx.p
                ctx.pose={origin={x=0,y=0,z=0},yaw=0,left={hand={p={x=50,y=-10,z=-5}}}}
                local function tick(y,r)
                    p.y=y
                    p.ns=p.ns+25000000
                    ctx.eyes[4]={x=50,y=r,z=-5}
                    p.pose[4]=ctx.eyes[4]
                    c.step(ctx.s,p)
                    assert(c.command(p)=="")
                    assert(s.frame())
                end
                tick(false,-10)
                for j=1,12 do tick(true,-10) end
                tick(true,1)
                assert(p.questWheel.selected==2)
                tick(false,1)
                assert(p.questNotice:find("НЕДОСТУПНО"))
                s.inspect()
            """,s,CONTROLS)
            self.assertEqual(s.captions.count("ЩИТ  ·  НЕДОСТУПНО"),2)

    def test_left_palm_routes_current_ik_and_quest_y_release(self):
        for family in (False,True):
            lua=LuaRuntime(unpack_returned_tuples=True)
            s=lua.execute(MOCK,SOURCE,DISPLAY,False,family)
            lua.execute(r"""
                local s,source=...
                local c=assert(load(source))()
                local ctx=s.ctx
                local sample,p=ctx.s,ctx.p
                sample.yaw=90
                local walk=0
                function sample.pawn:IsMoveInputIgnored() return false end
                function sample.pawn:AddMovementInput(v,gain) walk=walk+1 end
                p.flags,p.token,p.lx,p.ly,p.rx,p.ry=1,7,0,0,0,0
                p.leftTrigger,p.rightTrigger,p.leftGrip,p.rightGrip=0,0,0,1
                p.pose={{yaw=0},{},{},{x=46,y=-10,z=-5},{}}
                -- No visual hand fallback. Place the post-IK wrist in a
                -- rotated actor and apply the 4cm palm socket after IK.
                ctx.eyes[4]={x=50,y=40,z=-75}
                ctx.body={bind={left={handSocket={p={x=4,y=0,z=0}}}}}
                local wrist={x=46,y=-10,z=-5}
                ctx.pose={origin={x=0,y=0,z=0},yaw=90,left={hand={p=wrist,q={x=0,y=0,z=0,w=1}}}}
                local function tick(y)
                    p.y=y
                    p.ns=p.ns+30000000
                    c.step(sample,p)
                    local cmd=c.command(p)
                    for i=1,3 do
                        local eye=ctx.eyes[i]
                        eye.x,eye.y,eye.yaw=(2.5-i)*6.4,walk*3,90
                        if i==1 then eye.x=0 end
                    end
                    ctx.pose.origin.y=walk*3
                    assert(s.frame())
                    return cmd
                end
                for i,name in ipairs({"DASH","SHIELD","WAVE","TIME"}) do
                    c.reset()
                    wrist.y,wrist.z=-10,-5
                    p.pose[4]={x=46,y=-10,z=-5}
                    p.ly=0
                    tick(false)
                    p.ly=.6
                    for j=1,8 do assert(tick(true)=="") end
                    local w=assert(p.questWheel)
                    assert(w.selected==0 and w.drawn and math.abs(w.depth-50)<.001)
                    local nextY=i==2 and 1 or i==4 and -21 or -10
                    local nextZ=i==1 and 4 or i==3 and -14 or -5
                    wrist.y,wrist.z=nextY,nextZ
                    -- Looking alone or the IK solver moving the wrist must
                    -- not activate a power while the controller is still.
                    tick(true)
                    assert(w.selected==0)
                    p.pose[4]={x=46,y=nextY,z=nextZ}
                    assert(tick(true)=="" and w.selected==i)
                    for j=1,10 do assert(tick(true)=="" and w.selected==i) end
                    local command=" "..name.." "..p.id
                    assert(tick(false)==command and not p.questWheel)
                    assert(tick(false)==command)
                end
                assert(walk>=80)
            """,s,CONTROLS)

    def test_infinite_reserve_on_both_huds(self):
        s=self.mount()
        s.ctx.p.x=True
        s.stats.reserve=99999
        for scan in (False,True):
            if scan:
                s.ctx.scan=s.ctx.p
                s.ctx.scan.started=s.ctx.p.ns
            self.assertTrue(s.frame()[0])
            s.inspect()
            self.assertEqual(s.captions.count("ЗАПАС ∞"),2)
            self.assertNotIn("99999",s.captions)
        s.stats.reserve=0
        s.frame()
        s.inspect()
        self.assertIn("ЗАПАС 0",s.captions)
        self.assertNotIn("∞",s.captions)

    def test_scanner_visible_contacts_pooled_and_dismissed(self):
        s=self.mount()
        s.ctx.scan=s.ctx.p
        scan=s.ctx.scan
        scan.started=scan.since=scan.ns
        scan.count,scan.locks,scan.index=3,1,1
        scan.point,scan.vitals,scan.role=s.w.muzzle,75,"СНАЙПЕР"
        s.contacts(scan)
        for _ in range(40):
            s.frame()
        s.inspect()
        self.assertIn("СНАЙПЕР",s.captions)
        self.assertIn("75%",s.captions)
        self.assertEqual(len(s.frames),6)
        count=s.objects
        s.ctx.scan=None
        s.frame()
        s.inspect()
        self.assertEqual(len(s.frames),0)
        self.assertNotIn("СНАЙПЕР",s.captions)
        s.ctx.scan=scan
        s.frame()
        self.assertEqual(s.objects,count)

    def test_scanner_keeps_action_visible_and_reuses_stereo_frames(self):
        s=self.mount()
        s.ctx.scan=s.ctx.p
        scan=s.ctx.scan
        scan.started=scan.since=scan.ns
        scan.count=1
        scan.locks=1
        scan.point=s.w.muzzle
        s.ctx.action=s.ctx.eyes[1]
        s.ctx.action.label="ЛИФТ"
        s.ctx.action.hold=True
        self.assertTrue(s.frame()[0])
        for _ in range(40):
            s.frame()
        s.inspect()
        self.assertIn("[A] ДЕРЖИ ЛИФТ",s.captions)
        self.assertIn("СКАНЕР",s.captions)
        self.assertIn("ЗАПАС 49",s.captions)
        self.assertEqual(len(s.frames),2)
        self.assertAlmostEqual(s.frames[1].x,.25+.25*3.2/65)
        self.assertAlmostEqual(s.frames[2].x,.75-.25*3.2/65)
        self.assertEqual(s.crosses,2)
        idle=(s.objects,s.shows,s.layouts,s.labels)
        for _ in range(70):
            s.frame()
        self.assertEqual(idle,(s.objects,s.shows,s.layouts,s.labels))
        s.ctx.action.approach=True
        s.ctx.scan=None
        s.frame()
        s.inspect()
        self.assertIn("БЛИЖЕ  ЛИФТ",s.captions)
        s.ctx.action.guide="ШАГ НАЗАД"
        s.ctx.action.label="ВЫБИТЬ ДВЕРЬ"
        s.frame()
        s.inspect()
        self.assertIn("ШАГ НАЗАД",s.captions)
        self.assertNotIn("[A]",s.captions)
        self.assertNotIn("СКАНЕР",s.captions)
        self.assertEqual(len(s.frames),0)
        self.assertEqual(s.crosses,2)

    def test_no_font_and_firing_endpoint(self):
        s=self.mount()
        s.noFont=True
        s.stats.hit=s.w.muzzle
        s.frame()
        s.inspect()
        self.assertEqual((s.crosses,s.traces),(2,0))
        self.assertIn("font unavailable",s.log)
        self.assertGreater(s.objects,80)
        for n in (112,51,2,0):
            s.stats.ammo=n
            self.assertTrue(s.frame()[0])
        s.w.held=False
        s.frame()
        s.inspect()
        self.assertEqual(s.crosses,0)


    def test_full_health_hidden_except_scanner_and_exact_healing(self):
        s=self.mount()
        hp=s.ctx.s.pawn.HealthComponent
        for value,text in ((100,None),(87,"87%"),(99.9,"99%"),(100,None)):
            hp.Health=value
            s.ctx.p.ns+=110_000_000
            self.assertTrue(s.frame()[0])
            s.inspect()
            self.assertEqual([p.text for p in s.panels.values() if "%" in p.text], [text,text] if text else [])
        s.ctx.p.x=True
        s.frame();s.inspect()
        self.assertNotIn("100%",s.captions)
        s.ctx.scan=s.ctx.p
        s.ctx.scan.started=s.ctx.p.ns
        s.frame();s.inspect()
        self.assertIn("100%",s.captions)
        s.ctx.scan=None
        s.frame();s.inspect()
        self.assertNotIn("100%",s.captions)

    def test_selected_story_and_custom_pin_stereo_reuse_and_crop(self):
        for mode in ("quest","narrow"):
            lua=LuaRuntime(unpack_returned_tuples=True)
            s=lua.execute(MOCK,SOURCE,DISPLAY,False)
            s[mode]()
            s.ctx.scan=lua.eval('{started=1e9,goal={lines={"Здание суда","Вызовите лифт"},point={x=2000,y=0,z=0},customPoint={x=-530,y=-300,z=120}}}')
            self.assertTrue(s.frame()[0])
            s.inspect()
            for text in ("ЗАДАНИЕ","Здание суда","Вызовите лифт","ЦЕЛЬ 20 М","МЕТКА 6 М"):
                panels=[p for p in s.panels.values() if text in p.text]
                self.assertEqual(len(panels),2,(mode,s.captions))
                self.assertEqual({p.eye for p in panels},{0,1})
                for p in panels:
                    self.assertTrue(.02<p.l<p.r<.98 and .04<p.t<p.b<.97)
            allocated=s.objects
            for i in range(35):
                self.assertTrue(s.frame()[0])
            self.assertEqual(s.objects,allocated)
            s.ctx.p.questWheel=lua.eval("{selected=0}")
            s.frame();s.inspect()
            self.assertNotIn("Здание суда",s.captions)
            s.ctx.p.questWheel=None
            s.ctx.scan=None
            s.frame();s.inspect()
            for name in ("ЗАДАНИЕ","МЕТКА","ЦЕЛЬ"):
                self.assertNotIn(name,s.captions)

if __name__=="__main__":
    unittest.main()
