"""Exercise VRM1 settings and VRT1 inventory on stock widgets without UE or OpenXR."""
from pathlib import Path
import struct
import unittest

from lupa.lua54 import LuaRuntime

SCRIPTS = Path(__file__).parent / "RCVRStereo" / "Scripts"


def frame(bits=0, pitch=-37, roll=12, left=66, right=68, seq=91):
    """Same 512-byte view and menu layout as host/stereo_feed.hpp."""
    data = bytearray(512)
    token = 877
    struct.pack_into("<4s6If", data, 0, b"RCV2", token, seq, 87654, 1, 960, 960, 90)
    struct.pack_into("<f", data, 60, -3.2)
    struct.pack_into("<f", data, 84, 3.2)
    struct.pack_into("<qI", data, 216, 123456700, 7)
    struct.pack_into("<II4sIIffff", data, 248, seq, token ^ 0xffffffff, b"VRM1",
                     seq, bits, pitch, roll, left, right)
    struct.pack_into("<I", data, 508, seq ^ 0xffffffff)
    return bytes(data)


MOCK = r"""
now,scans,spawns,removed,updates=1,0,0,0,0
os={clock=function() return now end}
function print() end
function FText(v) assert(type(v)=="string");return {value=v} end
local menus={}
function FindAllOf(k)
    assert(k=="WB_InGameMenu_C" or k=="WB_MainMenu_C" or k=="WB_Intranet_C")
    scans=scans+1
    return menus[k]
end
local function widget(kind,outer)
    local o={kind=kind,outer=outer,visible=true,opacity=1,children={},enabled=true}
    function o:IsValid() return not self.gone end
    function o:GetOuter() return self.outer end
    function o:GetParent() return self.parent end
    function o:IsVisible() return self.visible end
    function o:GetRenderOpacity() return self.opacity end
    function o:IsInViewport() return self.viewport end
    function o:GetIsEnabled() return self.enabled end
    function o:GetClass() return self end
    function o:GetFName() return self end
    function o:ToString() return self.kind end
    function o:GetChildrenCount() return #self.children end
    function o:GetChildAt(i) return self.children[i+1] end
    return o
end
function bag(localOwner)
    local w=widget("WB_Intranet_C")
    w.viewport=true
    local pc=widget("PC")
    function pc:IsLocalPlayerController()return localOwner end
    function w:GetOwningPlayer()return pc end
    local panel=widget("WB_TabPanel_C")
    panel.Button_TopRight=widget("Button")
    panel.Button_TopLeft=widget("Button")
    panel.card=0
    function panel:BndEvt__Button_TopRight_K2Node_ComponentBoundEvent_510_OnButtonClickedEvent__DelegateSignature()
        self.card=self.card+1
    end
    function panel:BndEvt__Button_TopLeft_K2Node_ComponentBoundEvent_496_OnButtonClickedEvent__DelegateSignature()
        self.card=self.card-1
    end
    w.WB_TabPanel=panel
    menus[w.kind]=menus[w.kind] or {}
    table.insert(menus[w.kind],w)
    return w
end
local function link(p,o)
    assert(not o.parent)
    p.children[#p.children+1]=o
    o.parent=p
    local slot=widget("Slot")
    o.slot=slot
    if p.kind=="CanvasPanel" then
        function slot:SetLayout(data)
            local a,b=data.Anchors.Minimum,data.Anchors.Maximum
            assert(a.X>=0 and a.Y>=0 and a.X<b.X and a.Y<b.Y and b.X<=1 and b.Y<=1)
            self.x,self.y,self.r,self.b=a.X,a.Y,b.X,b.Y
        end
        function slot:SetZOrder(z) self.z=z end
    else
        function slot:SetHorizontalAlignment(h) self.h=h end
        function slot:SetVerticalAlignment(v) self.v=v end
    end
    return slot
end
local function canvas(o)
    function o:AddChildToCanvas(item) return link(self,item) end
end
function stock(pause,kind,wrapped)
    local w=widget(pause and "WB_InGameMenu_C" or "WB_MainMenu_C")
    w.viewport=true
    w.WidgetTree=widget("WidgetTree",w)
    if pause then w.WB_ScrolledList=widget("List",w.WidgetTree)
    else w.WB_MainMenuButtonOptions=widget("Options",w.WidgetTree) end
    local host=widget(kind,w.WidgetTree)
    if kind=="Overlay" then
        function host:AddChildToOverlay(item) return link(self,item) end
    else canvas(host) end
    w.host=host
    w.native=widget("Native")
    link(host,w.native)
    if wrapped then
        local root=widget("SizeBox",w.WidgetTree)
        link(root,host)
        w.WidgetTree.RootWidget=root
        w.shell=widget("Shell")
        w.shell.viewport=true
        w.viewport=false
        link(widget("Outer",widget("WidgetTree",w.shell)),w)
    else w.WidgetTree.RootWidget=host end
    menus[w.kind]={w}
    return w
end
local lib=widget("GameplayStatics")
function StaticFindObject(path)
    if path=="/Script/Engine.Default__GameplayStatics" then return lib end
    local kind=assert(path:match("^/Script/UMG%.(%w+)$"))
    return widget(kind)
end
function lib:SpawnObject(cls,parent)
    assert(parent:IsValid())
    spawns=spawns+1
    local o=widget(cls.kind,parent)
    function o:SetVisibility(v)
        assert(v==3 or v==1,"overlay must not take input")
        self.visible=v==3;updates=updates+1
    end
    function o:RemoveFromParent()
        local p=assert(self.parent)
        assert(p.children[#p.children]==self and self.outer.kind=="WidgetTree")
        table.remove(p.children)
        self.parent=nil;removed=removed+1
    end
    if o.kind=="CanvasPanel" then canvas(o)
    elseif o.kind=="ScaleBox" then
        function o:SetStretch(v) assert(v==2) end
        function o:AddChild(v) assert(#self.children==0);return link(self,v) end
    elseif o.kind=="Border" then
        function o:SetBrushColor(v) self.color=v;updates=updates+1 end
    elseif o.kind=="TextBlock" then
        function o:SetJustification(v) assert(v==1) end
        function o:SetColorAndOpacity(v) assert(v.ColorUseRule==0 and v.SpecifiedColor.A==1) end
        function o:SetText(v) self.text=assert(v.value);updates=updates+1 end
    else error("unexpected widget "..o.kind) end
    return o
end
function labels(root)
    local values={}
    local function walk(o)
        if not o.visible then return end
        if o.text then values[o.text]=true end
        for _,child in ipairs(o.children) do walk(child) end
    end
    walk(root.host)
    return values
end
function layer(root)
    local children=root.host.children
    assert(children[1]==root.native and root.native.visible and #children==2)
    return children[2]
end
function show(bits)
    return menu.show({bits=bits,pitch=-37,roll=12,l=66,r=68})
end
"""


class MenuVR(unittest.TestCase):
    def setUp(self):
        self.lua = LuaRuntime(unpack_returned_tuples=True)
        self.lua.execute(MOCK)
        self.lua.globals().menu = self.lua.execute((SCRIPTS / "menu_vr.lua").read_bytes())
        self.parse = self.lua.execute((SCRIPTS / "stream.lua").read_bytes()).parse

    def test_inventory_pages(self):
        self.lua.execute("""
            local wrong=bag(false)
            local hidden=bag(true)
            hidden.visible=false
            inventory=bag(true)
            panel=inventory.WB_TabPanel
            assert(show(0)=="tabs" and spawns==0)
        """)
        def packet(seq,serial,direction):
            wire=bytearray(frame(seq=seq))
            struct.pack_into("<4sIIf",wire,256,b"VRT1",seq,serial,direction)
            return bytes(wire)
        show=self.lua.globals().menu.show
        panel=self.lua.globals().panel
        def page(seq, serial, direction):
            return show(self.parse(packet(seq,serial,direction),87654).menu)
        self.assertEqual(page(91,0,0),'tabs')
        self.assertEqual(page(92,92,1),'tabs')
        self.assertEqual(page(95,92,1),'tabs')
        self.assertEqual(panel.card,1)
        self.assertEqual(page(100,100,-1),'tabs')
        self.assertEqual(panel.card,0)
        panel.Button_TopLeft.enabled=False
        self.assertEqual(page(102,102,-1),'tabs')
        panel.Button_TopLeft.enabled=True
        self.assertEqual(page(103,102,-1),'tabs')
        self.assertEqual(panel.card,0)
        self.lua.globals().inventory.viewport=False
        self.assertFalse(page(104,104,1))
        self.assertEqual(panel.card,0)
        for wire in (packet(99,0,1),packet(99,100,-1),packet(110,24,-1),packet(99,99,2),
                     packet(99,99,0),packet(99,99,float("nan"))):
            self.assertIsNone(self.parse(wire,87654).menu)

    def test_inventory_packet_isolated_from_game_controls(self):
        data=bytearray(frame())
        struct.pack_into("<4sIIf",data,256,b"VRT1",91,91,-1)
        struct.pack_into("<III",data,16,0x46534dd9,2112,2304)
        struct.pack_into("<I",data,224,127)
        sample=self.parse(bytes(data),87654)
        self.assertTrue(sample.family)
        self.assertEqual((sample.menu.tab,sample.menu.serial),(-1,91))
        self.assertFalse(sample.armInput or sample.stickRun or sample.walkGap)
        for offset,fmt,value in [(16,"I",3),(224,"I",0x17f),(224,"I",0xff),
                                 (212,"f",.98),(260,"I",90),(508,"I",0)]:
            bad=bytearray(data)
            struct.pack_into("<"+fmt,bad,offset,value)
            self.assertIsNone(self.parse(bytes(bad),87654).menu)

    def test_badge_and_selection_on_both_hosts(self):
        for pause, kind in ((False, "Overlay"), (True, "CanvasPanel")):
            with self.subTest(kind=kind):
                self.lua.globals().pause = pause
                self.lua.globals().kind = kind
                self.lua.execute("""
                    local w=stock(pause,kind,pause)
                    assert(show(0))
                    local root=layer(w)
                    local slot=root.slot
                    if pause then
                        assert(slot.x==0 and slot.y==0 and slot.r==1 and slot.b==1 and slot.z==995)
                    else assert(slot.h==0 and slot.v==0) end
                    local initial=labels(w)
                    assert(initial.Y and initial["НАСТРОЙКИ VR"] and not initial["Размах рук"])
                    assert(show(1))
                    local page=labels(w)
                    assert(not page.Y and page["Размах рук"] and page["Вручную"] and page["С Lumen"])
                    local created=spawns
                    local rows=root.children[2].children[2].children[5]
                    for i=0,7 do
                        local bits=1|(i<<1)
                        assert(show(bits))
                        assert((not not labels(w)["A   Сменить режим перезарядки"])==(i==4))
                        for k=0,7 do
                            local bar=rows.children[3*k+1]
                            assert(bar.kind=="CanvasPanel" and bar.visible==(i==k))
                        end
                        local before=updates
                        for _=1,20 do assert(show(bits)) end
                        assert(before==updates and spawns==created)
                    end
                    assert(show(0) and labels(w).Y and not labels(w)["Перезарядка"])
                    assert(show(1) and spawns==created)
                    menu.clear()
                    assert(#w.host.children==1 and w.host.children[1]==w.native)
                    w.viewport=false
                    if w.shell then w.shell.viewport=false end
                """)

    def test_invisible_and_paused_views(self):
        self.lua.execute("""
            local main=stock(false,"Overlay",true)
            local pause=stock(true,"CanvasPanel")
            main.shell.visible=false;pause.enabled=false
            assert(not show(1) and spawns==0)
            local n=scans
            assert(not show(1) and scans==n)
            now=now+.4
            main.shell.visible=true;main.opacity=.02
            pause.enabled=true;pause.WB_ScrolledList.visible=false
            assert(not show(1) and spawns==0)
            now=now+.4
            main.opacity=1;main.WB_MainMenuButtonOptions.visible=false
            pause.WB_ScrolledList.visible=true;pause.viewport=false
            assert(not show(1) and spawns==0)
            now=now+.4
            main.WB_MainMenuButtonOptions.visible=true;pause.viewport=true
            assert(show(1) and labels(pause)["Размах рук"] and #main.host.children==1)
        """)

    def test_change_tree_unmount_and_remount_same_data(self):
        self.lua.execute("""
            local main=stock(false,"CanvasPanel")
            assert(show(1))
            local old=layer(main)
            main.viewport=false
            local pause=stock(true,"Overlay",true)
            assert(show(1) and removed==1 and not old.parent)
            assert(#main.host.children==1 and labels(pause)["Размах рук"])
            pause.shell.viewport=false
            assert(not show(1) and removed==2 and #pause.host.children==1)
            menu.clear();menu.clear()
            main.viewport=true
            assert(show(0) and labels(main).Y and removed==2)
            menu.clear();menu.clear()
            assert(removed==3 and #main.host.children==1)
        """)

    def test_vrm1_values_guide_progress_and_confirmation(self):
        self.lua.execute('root=stock(true,"CanvasPanel")')
        bits = 1 | (7 << 1) | (1 << 10) | (1 << 11) | (1 << 12) | (5 << 13)
        data = self.parse(frame(bits), 87654)
        self.assertIsNone(data.ik)
        self.assertEqual((data.menu.bits, data.menu.pitch, data.menu.roll, data.menu.l, data.menu.r),
                         (bits, -37, 12, 66, 68))
        show = self.lua.globals().menu.show
        self.assertTrue(show(data.menu))
        self.lua.execute("""
            local t=labels(root)
            for _,label in ipairs({"Повторите A для сброса","Подтвердить","По кнопке B",
                    "Облегчённое","Л 66   П 68 см","-37°","12°"}) do assert(t[label],label) end
        """)
        for mode, progress in ((1, 0), (1, 7), (2, 10)):
            self.assertTrue(show(self.parse(frame(1 | mode << 4 | progress << 6), 87654).menu))
            self.lua.globals().progress = progress
            self.lua.globals().mode = mode
            self.lua.execute("""
                local t=labels(root)
                assert(t[mode==1 and "Положение кистей" or "Размах рук"])
                assert(not t["Перезарядка"] and t["B   Отменить"])
                local panel=layer(root).children[2].children[2]
                local guide=panel.children[#panel.children]
                for i=1,10 do assert((guide.children[3+i].color.G>.8)==(i<=progress)) end
            """)
        self.assertTrue(show(self.parse(frame(1, left=0, right=0), 87654).menu))
        self.assertTrue(self.lua.eval('labels(root)["Замерить"]'))

    def test_vrm1_bad_extension_is_ignored_without_losing_valid_view(self):
        for offset, fmt, value in ((256, "4s", b"XXXX"), (260, "I", 92), (508, "I", 0),
                                   (264, "I", 0x20000), (268, "f", -91), (272, "f", float("nan")),
                                   (276, "f", -.1), (280, "f", 85.1)):
            with self.subTest(offset=offset):
                data = bytearray(frame(1))
                struct.pack_into("<" + fmt, data, offset, value)
                parsed = self.parse(bytes(data), 87654)
                self.assertEqual(parsed.id, 91)
                self.assertIsNone(parsed.menu)
                self.assertIsNone(parsed.ik)
        self.assertEqual(self.parse(frame(1), 87656), (None, "expired"))


if __name__ == "__main__":
    unittest.main()
