"""Offline contract of the SBS UMG adapter. No game, renderer or UE4SS installation."""
from pathlib import Path
import unittest

from lupa.lua54 import LuaRuntime

SOURCE = (Path(__file__).parent / "RCVRStereo/Scripts/display.lua").read_text(encoding="utf-8")

MOCK = r"""
return function(source,case,family)
    local s = {calls=0,writes=0,added=0,removed=0,detached=0,spawned=0,hudAdds=0,forbidden=0}
    local function object(name)
        return {name=name,IsValid=function(self) return not self.invalid end,
            GetFullName=function(self) return self.name end,
            GetAddress=function(self) return self end,
            IsA=function(self,c) return self.class == c end}
    end
    local classes = {}
    for _,k in ipairs({"UMG.CanvasPanel","UMG.Image","UMG.Border","Engine.TextureRenderTarget2D",
                       "Engine.Default__GameplayStatics"}) do
        classes["/Script/"..k] = object(k)
    end
    local canvas = classes["/Script/UMG.CanvasPanel"]
    local rt = classes["/Script/Engine.TextureRenderTarget2D"]
    local player = object("PC")
    player.IsLocalPlayerController = function() return case ~= "remote" end
    s.sample = {pc=player,world=object("World")}
    s.targets = {object("left"),object(case=="alias" and "left" or "right")}
    s.targets[1].class = rt
    s.targets[2].class = case=="wrongTexture" and canvas or rt
    if case=="badTarget" then s.targets[2].invalid = true end
    if case=="badWorld" then s.sample.world.invalid = true end
    local function newslot()
        local slot = object("slot")
        function slot:SetLayout(layout)
            if case=="badLayout" then error("no layout") end
            self.bounds = layout
        end
        function slot:SetZOrder(z) self.z = z end
        return slot
    end
    local parent = object("game canvas")
    parent.class = canvas
    parent.IsVisible = function() return case~="hiddenHud" end
    function parent:AddChildToCanvas(o)
        assert(o==s.root and not s.mounted)
        s.hudAdds = s.hudAdds+1
        s.mounted = true
        s.hudSlot = newslot()
        return s.hudSlot
    end
    local hud = object("HUD")
    hud.IsVisible = function() return true end
    hud.GetClass = function() return {GetFName=function()
        return {ToString=function() return case=="menu" and "WB_Menu_C" or "WB_HUDFPP_C" end}
    end} end
    hud.CanvasPanel_AlwaysVisible = parent
    if case=="controllerHud" then player.HUDObject = hud
    elseif case~="noSurface" then player.Pawn = {FPPHudWidget=hud,IsValid=function() return true end} end
    local viewport = object("GameViewportSubsystem")
    function viewport:AddWidget(o,bounds)
        assert(o==s.root and #o.children==(family and 24 or 26) and o.visibility==3 and not s.mounted)
        s.added = s.added+1
        s.bounds = bounds
        if case=="falseResult" then return false end
        if case=="silentFailure" then return end
        s.mounted = true
        if case=="failedAfterAttach" then error("attach failed") end
        if case=="modern" then return true end  -- older versions return void
    end
    function viewport:IsWidgetAdded(o) assert(o==s.root) return s.mounted==true end
    function viewport:RemoveWidget(o)
        assert(o==s.root)
        if case=="badRemove" then error("missing method") end
        s.removed = s.removed+1
        s.mounted = false
    end
    function classes_statics_spawn(self,kind,outer)
        local o = object(kind.name)
        o.class = kind
        s.spawned = s.spawned+1
        function o:SetVisibility(v)
            if s.failSwitch and self.target=="right" then error("retired") end
            self.visibility=v
        end
        if kind == canvas then
            if outer==player then s.root=o else assert(outer==s.root) end
            function o:SetClipping(mode) self.mode=mode end
            function o:GetParent() return s.mounted and parent or nil end
            o.children={}
            function o:AddChildToCanvas(child)
                assert(child.visibility==3)
                table.insert(self.children,child)
                child.slot = newslot()
                return child.slot
            end
            function o:RemoveFromParent()
                s.detached=s.detached+1
                s.mounted=false
            end
        elseif kind.name == "UMG.Image" then
            assert(outer==s.root)
            function o:SetBrushResourceObject(target)
                assert(target.class==rt)
                if case=="brushError" and target==s.targets[2] then error("brush failed") end
                self.target=target.name
            end
        elseif kind.name == "UMG.Border" then
            assert(outer==s.root)
            if case=="badMarker" and s.spawned==19 then return nil end
            function o:SetBrushColor(c)
                if c.R==0 and c.G==0 and c.B==1 and c.A==1 and self==s.root.children[29] then self.blue=true;return end
                assert(c.A==1 and (family or c.R==c.B) and (c.R==1 or c.R==0)
                    and (c.G==1 or c.G==0) and (c.B==1 or c.B==0))
                if s.failWrite then error("world unloaded") end
                s.writes=s.writes+1
                self.value,self.rb,self.b=c.G,c.R,c.B
            end
        else error("invalid class") end
        return o
    end
    classes["/Script/Engine.Default__GameplayStatics"].SpawnObject=classes_statics_spawn
    local env = {pcall=pcall,assert=assert,error=error,ipairs=ipairs,type=type,math=math,
        StaticFindObject=function(k)
            s.calls=s.calls+1
            if family and (k=="/Script/UMG.Image" or k=="/Script/Engine.TextureRenderTarget2D") then
                s.forbidden=s.forbidden+1
                error("no image classes in the game view")
            end
            if case=="missingClass" and k=="/Script/UMG.Image" then return nil end
            return classes[k]
        end,
        FindFirstOf=function(k)
            assert(k=="GameViewportSubsystem")
            s.calls=s.calls+1
            if case=="hud" or case=="noSurface" or case=="hiddenHud" or case=="menu"
               or case=="controllerHud" then return nil end
            return viewport
        end}
    local function forbidden() s.forbidden=s.forbidden+1 error("unknown API") end
    setmetatable(env,{__index=forbidden,__newindex=forbidden})
    local module=assert(load(source,"display","t",env))()
    assert(s.calls==0 and s.forbidden==0)
    local trim
    if case=="packed" or case=="legacyTrim" then
        s.targets.packed=case=="packed"
        trim={{x=.05,y=.04,w=.8,h=.9},{x=.15,y=.04,w=.8,h=.9}}
    end
    if family then
        s.sample.world.ExtraReferencedObjects={object("existing")}
        s.remount=function()
            s.handle,s.failure=module.openFamily(s.sample,true)
        end
        s.remount()
    elseif case=="world" or case=="noRefs" then
        local other=object("game-owned")
        s.sample.world.ExtraReferencedObjects=case=="world" and {other} or nil
        s.remount=function()
            s.handle,s.failure=module.create(s.sample,s.targets,trim,true)
        end
        s.reorder=function()
            local refs=s.sample.world.ExtraReferencedObjects
            refs[1],refs[2]=refs[2],refs[1]
        end
        s.remount()
    else
        s.handle,s.failure=module.create(s.sample,s.targets,trim)
    end
    s.mark=function(n,raw,age,dark) return module.mark(s.handle,n,raw,age,dark) end
    s.overlay=function() return module.overlay(s.handle) end
    s.destroy=function() return module.destroy(s.handle) end
    s.forge=function() return module.destroy({route="hud",layer=s.root}) end
    s.word=function(rb)
        local word=0
        local first=family and 1 or 3
        local channel=rb=="blue" and "b" or rb and "rb" or "value"
        for i=first,first+23 do word=(word<<1) | s.root.children[i][channel] end
        return word
    end
    return s
end
"""


class DisplayTest(unittest.TestCase):
    def mount(self, case="legacy", family=False):
        s = LuaRuntime(unpack_returned_tuples=True).execute(MOCK)(SOURCE, case, family)
        self.addCleanup(lambda: self.assertEqual(s.forbidden, 0))
        return s

    def bounds(self, data, l, t, r, b):
        self.assertAlmostEqual(data.Anchors.Minimum.X, l)
        self.assertAlmostEqual(data.Anchors.Minimum.Y, t)
        self.assertAlmostEqual(data.Anchors.Maximum.X, r)
        self.assertAlmostEqual(data.Anchors.Maximum.Y, b)
        self.assertEqual([data.Offsets[k] for k in ("Left", "Top", "Right", "Bottom")], [0]*4)
        self.assertEqual((data.Alignment.X, data.Alignment.Y), (0, 0))

    def test_viewport(self):
        for case in ("legacy", "modern", "packed"):
            with self.subTest(case=case):
                s = self.mount(case)
                self.assertEqual(s.handle.route, "viewport")
                self.assertTrue(s.mounted and s.bounds.bAutoRemoveOnWorldRemoved)
                self.assertGreater(s.bounds.ZOrder, 0)
                self.bounds(s.bounds, 0, 0, 1, 1)
                self.assertEqual(s.spawned, 27)
                self.assertEqual(s.hudAdds, 0)
                for index, target in enumerate(("left", "right")):
                    image = s.root.children[1+index]
                    self.assertEqual(image.target, target)
                    self.bounds(image.slot.bounds, index/2, 0, (index+1)/2, 1)
                for i in range(24):
                    cell = s.root.children[i+3]
                    self.bounds(cell.slot.bounds, .404+i*.008, .002, .412+i*.008, .018)
                    self.assertGreater(cell.slot.z, 0)
                self.assertTrue(s.forge() and s.mounted)
                self.assertTrue(s.destroy() and s.destroy())
                self.assertEqual((s.removed, s.detached, s.mounted), (1, 0, False))
                self.assertEqual(s.mark(1), (False, "display_inactive"))

    def test_family_transparent_marker_and_hud(self):
        for case in ("world", "modern", "hud"):
            with self.subTest(case=case):
                s=self.mount(case,True)
                self.assertTrue(s.handle.family)
                self.assertEqual((s.spawned,s.word()),(25,0))
                self.bounds(s.hudSlot.bounds if case=="hud" else s.bounds,0,0,1,1)
                hud=s.overlay()
                self.bounds(hud.slot.bounds,0,0,1,1)
                self.assertEqual((hud.visibility,hud.slot.z),(3,2))
                for i in range(24):
                    bit=s.root.children[1+i]
                    self.assertEqual(bit.name,"UMG.Border")
                    self.bounds(bit.slot.bounds,.404+i*.008,.002,.412+i*.008,.018)
                    self.assertGreater(bit.slot.z,hud.slot.z)
                for seq in (*range(257), 0x12345678, 0xFFFFFFFF):
                    self.assertIs(s.mark(seq,seq%2==0),True)
                    self.assertEqual(s.word(),0xB20000 | ((seq&255)<<8) | (255-(seq&255)))
                    if seq:
                        self.assertEqual(s.word(True),seq>>8)
                        self.assertEqual(s.word("blue"),(seq>>8)^0x5D9C33^((seq&255)*0x010101))
                self.assertEqual(s.spawned,26)
                self.assertTrue(s.mark(257,True,5,True))
                self.assertEqual((s.word(),s.word(True)),(0xB201FE,0x5F0005))
                shutter=s.root.children[26]
                self.assertEqual((shutter.visibility,shutter.slot.z,shutter.value),(3,3,0))
                self.assertTrue(s.mark(258,True,5,False))
                self.assertEqual(shutter.visibility,1)
                self.assertTrue(s.destroy())
                self.assertFalse(s.mounted)

    def test_family_detects_and_remounts_lost_layers(self):
        for case in ("world","hud"):
            with self.subTest(case=case):
                s=self.mount(case,True)
                self.assertIs(s.mark(7),True)
                s.overlay()
                old=s.root
                s.mounted=False
                for seq in range(10):
                    self.assertIs(s.mark(seq),True)
                self.assertEqual(s.mark(17),(False,"display_update"))
                self.assertEqual(s.handle.failure,"registration")
                self.assertTrue(s.destroy())
                self.assertEqual(old.visibility,1)
                self.assertIsNone(s.sample.world.ExtraReferencedObjects[2])
                s.remount()
                self.assertTrue(s.mounted)
                self.assertEqual(s.word(),0)
                self.assertTrue(s.mark(17))
                self.assertEqual(s.word(),0xB211EE)
                self.assertIsNotNone(s.overlay())
                self.assertTrue(s.destroy())
                self.assertEqual(s.sample.world.ExtraReferencedObjects[1].name,"existing")

    def test_family_refuses_invalid_owners_and_transient_failures(self):
        for case in ("badWorld","remote","menu","noSurface","hiddenHud","badMarker"):
            s=self.mount(case,True)
            self.assertIsNone(s.handle)
            self.assertFalse(s.mounted)
        s=self.mount("world",True)
        s.failWrite=True
        self.assertEqual(s.mark(19),(False,"display_update"))
        self.assertIsNone(s.sample.world.ExtraReferencedObjects[2])
        self.assertEqual(s.root.visibility,1)

    def test_external_only_preserves_exact_green_id_and_reference(self):
        s = self.mount()
        for raw in (False, True):
            for age in (0, 1, 255, 256, 12263, 65535):
                self.assertTrue(s.mark(13, raw, age))
                self.assertEqual(s.word(), (0xD6 if raw else 0xB2) << 16 | 0x0df2)
                self.assertEqual(s.word(True), ((age ^ (age >> 8) ^ 0x5a) & 255) << 16 | age)
            for age in (None, -1, 65536):
                self.assertTrue(s.mark(13, raw, age))
                self.assertEqual(s.word(True), s.word())

    def test_marker_all_sequences(self):
        s = self.mount()
        before, calls = 0, s.calls
        self.assertEqual((s.word(), s.writes), (0, 24))
        for sequence in [*range(512), 65536, 65536, 0x7FFFFFFF, 0x1234, 0x1234]:
            written = s.writes
            self.assertTrue(s.mark(sequence))
            byte = sequence % 256
            expected = (0xB2 << 16) + byte*256 + 255-byte
            self.assertEqual(s.word(), expected)
            self.assertEqual(s.writes-written, (before ^ expected).bit_count())
            before = expected
        self.assertEqual((s.calls, s.spawned), (calls, 27))
        for n in (-1, 0.1, "1", None, float("inf"), float("nan")):
            self.assertEqual(s.mark(n), (False, "display_sequence"))
            self.assertEqual(s.word(), before)
        self.assertTrue(s.destroy())

    def test_projection_fallback_uses_original_umg_trim_once(self):
        s = self.mount("legacyTrim")
        self.assertEqual(s.handle.route, "viewport")
        self.assertEqual(s.spawned, 29)
        for i, x in enumerate((.05, .15)):
            panel = s.root.children[i+1]
            self.bounds(panel.slot.bounds, i/2, 0, (i+1)/2, 1)
            self.assertEqual(panel.mode, 3)
            self.bounds(panel.children[1].slot.bounds, -x/.8, -.04/.9, (1-x)/.8, .96/.9)
        self.assertTrue(s.mark(3))
        self.assertTrue(s.destroy())

    def test_world_ownership_and_reorder(self):
        s=self.mount("world")
        refs=s.sample.world.ExtraReferencedObjects
        self.assertEqual(s.handle.ownership,"world")
        self.assertEqual(refs[2].name, "UMG.CanvasPanel")
        self.assertTrue(s.mark(1,True))
        s.reorder()
        self.assertTrue(s.destroy())
        self.assertIsNone(refs[1])
        self.assertEqual(refs[2].name,"game-owned")
        # A previous slot is reusable only when still empty in the same world.
        refs[1]=refs[2]
        s.remount()
        self.assertEqual(refs[1].name,"game-owned")
        self.assertEqual(refs[3].name,"UMG.CanvasPanel")
        self.assertTrue(s.destroy())
        self.assertIsNone(refs[3])

    def test_root_release_on_failure(self):
        s=self.mount("world")
        s.failWrite=True
        self.assertEqual(s.mark(123), (False,"display_update"))
        self.assertIsNone(s.sample.world.ExtraReferencedObjects[2])
        self.assertEqual(s.handle.failure,"marker")
        self.assertFalse(s.mounted)

    def test_lost_registration_and_older_world(self):
        s=self.mount("noRefs")
        self.assertEqual(s.handle.ownership,"viewport")
        s.mounted=False
        for seq in range(31):
            self.assertTrue(s.mark(seq))
        self.assertEqual(s.mark(31),(False,"display_update"))
        self.assertEqual(s.handle.failure,"registration")
        self.assertEqual(s.root.visibility,1)

    def test_hud_fallback(self):
        for case in ("hud", "controllerHud", "falseResult", "silentFailure", "failedAfterAttach"):
            with self.subTest(case=case):
                s = self.mount(case)
                self.assertEqual(s.handle.route, "hud")
                self.assertEqual(s.hudAdds, 1)
                self.bounds(s.hudSlot.bounds, 0, 0, 1, 1)
                self.assertTrue(s.mark(9))
                self.assertTrue(s.destroy())
                self.assertFalse(s.mounted)
                self.assertEqual(s.detached, 1)

    def test_raw_eyes_beneath_existing_hud(self):
        for case in ("packed","legacyTrim","hud"):
            with self.subTest(case=case):
                s=self.mount(case)
                children=s.root.children
                images=[children[i].children[1] if case=="legacyTrim" else children[i] for i in (1,2)]
                hud=s.overlay()
                before=s.spawned
                self.assertTrue(s.mark(5))
                self.assertEqual(s.word(),0xB205FA)
                for raw in (True,True,False,True,None):
                    self.assertTrue(s.mark(5,raw))
                    self.assertEqual(s.word(),0xD605FA if raw else 0xB205FA)
                    self.assertEqual(s.spawned,before+1)
                    self.assertEqual([x.visibility for x in images],[3,3])
                    for j in (0,1):
                        port=children[j+1].slot
                        self.assertEqual(port.z,-1)
                        self.bounds(port.bounds,*((j*.5+.24,.49,j*.5+.25,.5) if raw else (j*.5,0,j*.5+.5,1)))
                    self.assertEqual([x.target for x in images],["left","right"])
                    matte=children[28]
                    self.bounds(matte.slot.bounds,0,0,1,1)
                    self.assertEqual((matte.value,matte.visibility,matte.slot.z),(0,3 if raw else 1,0))
                    self.assertEqual((hud.visibility,hud.slot.z),(3,2))
                    self.assertEqual((children[3].visibility,children[3].slot.z),(3,1))
                self.assertTrue(s.mark(255,True))
                self.assertIs(s.mark(2,True,10,True),True)
                curtain=children[len(children)]
                self.assertEqual(curtain.visibility,3)
                self.assertTrue(curtain.blue)
                self.assertEqual(s.word(),0xD602FD)
                self.assertTrue(s.mark(2,True,10,False))
                self.assertEqual(curtain.visibility,1)
                self.assertTrue(s.destroy())
                self.assertFalse(s.mounted)
                self.assertEqual(s.root.visibility,1)

    def test_raw_background_failure_hides_the_entire_private_layer(self):
        for restore in (False,True):
            s=self.mount("badRemove")
            self.assertTrue(s.mark(8,restore))
            s.failSwitch=True
            self.assertEqual(s.mark(9,not restore),(False,"display_update"))
            self.assertFalse(s.mounted)
            self.assertEqual(s.root.visibility,1)

    def test_failures_leave_no_overlay(self):
        cases = {"badWorld": "sample", "remote": "sample", "badTarget": "targets", "alias": "targets",
                 "wrongTexture": "targets", "missingClass": "classes", "badLayout": "layout",
                 "brushError": "image", "badMarker": "marker", "noSurface": "no_surface",
                 "menu": "no_surface", "hiddenHud": "no_surface"}
        for case, reason in cases.items():
            with self.subTest(case=case):
                s = self.mount(case)
                self.assertIsNone(s.handle)
                self.assertEqual(s.failure, "display_"+reason)
                self.assertFalse(s.mounted)
                self.assertEqual(s.hudAdds, 0)

    def test_stale_viewport(self):
        s = self.mount("badRemove")
        s.failWrite = True
        self.assertEqual(s.mark(42), (False, "display_update"))
        self.assertEqual((s.detached, s.mounted), (1, False))
        self.assertTrue(s.destroy())
        self.assertEqual(s.mark(9), (False, "display_inactive"))


if __name__ == "__main__":
    unittest.main()
