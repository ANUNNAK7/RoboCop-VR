"""Pass the actual C++ packet through the production Lua decoder and game loop."""
from pathlib import Path
import math
import struct
import subprocess
import sys
import tempfile

from lupa.lua54 import LuaRuntime

SRC = Path(__file__).parent / "RCVRStereo" / "Scripts"


def test(path):
    lua = LuaRuntime(unpack_returned_tuples=True, encoding=None)
    frame = path.read_bytes()
    assert len(frame) == 512
    stream = lua.execute((SRC / "stream.lua").read_bytes())

    def packet(data=frame, now=1234567):
        return stream[b"parse"](data, now)

    def rejected(data, reason, now=1234567):
        assert packet(data, now) == (None, reason)

    def change(field, fmt, value):
        out = bytearray(frame)
        struct.pack_into("<" + fmt, out, field, value)
        return bytes(out)

    p = packet()
    assert p[b"id"] == 254 and p[b"token"] == 87 and p[b"flags"] == 3
    assert p[b"ns"] == 1234567800000 and p[b"w"] == 768 and p[b"fov"] == 90
    rejected(frame[1:], b"format")
    rejected(frame, b"expired", 1234569)
    rejected(change(248, "I", 253), b"torn")
    rejected(change(252, "I", 0), b"torn")
    rejected(change(224, "I", 3), b"torn")
    rejected(change(16, "I", 0), b"idle")
    rejected(change(16, "I", 1027), b"mode")
    for mode in (1, 3, 11, 23, 33, 35):
        assert packet(change(16, "I", mode))[b"flags"] == mode
    for mode, name in [(65,None),(193,b"fast"),(201,b"lite"),(209,b"cadence")]:
        for bit in (0,32):
            data=packet(change(16,"I",mode|bit))
            assert data[b"flags"]==1+bit and data[b"profile"]==name
    for mode in (199,207,215,231,239,247):
        data=packet(change(16,"I",mode))
        assert data[b"eyeProbe"] and not data[b"rawEyes"] and data[b"flags"]==1+(mode&32)
    for mode in (197,205,213,229,237,245):
        data=packet(change(16,"I",mode|0x55885500))
        assert data[b"eyeProbe"] and data[b"rawEyes"] and data[b"flags"]==1+(mode&32)
        assert data[b"trim"][1][b"x"]==(0x55&63)/256
    for mode in (197,199,205,207,229,231,237,239,193,201,213,3):
        value=bytearray(change(16,"I",mode))
        struct.pack_into("<I",value,240,0x80000005)
        p2=packet(bytes(value))
        opted=mode not in (193,201,213,3)
        assert bool(p2[b"stableShadows"])==opted
        assert p2[b"hipDraws"]==(5 if opted else 0x80000005)
        assert not packet(change(16,"I",mode))[b"stableShadows"]
        struct.pack_into("<I",value,240,0xc0000005)
        p3=packet(bytes(value))
        assert bool(p3[b"fullFX"])==opted and bool(p3[b"stableShadows"])==opted
        assert p3[b"hipDraws"]==(5 if opted else 0xc0000005)
    for mode in (0x46534dd9,197):
        for flag in range(0,0x40000000,0x00800000):
            value=bytearray(change(16,"I",mode))
            struct.pack_into("<I",value,240,0xc0000005|flag)
            optics=packet(bytes(value))
            assert bool(optics[b"cinematicFX"])==(mode==0x46534dd9 and bool(flag&0x20000000))
            assert optics[b"familyScale"]==((80 if flag&0x10000000 else 100) if mode==0x46534dd9 else None)
            assert optics[b"latency"]==(((flag>>26)&3) if mode==0x46534dd9 else None)
            assert optics[b"familyTaa"]==(bool(flag&0x01000000) if mode==0x46534dd9 else None)
            assert optics[b"familyTextures"]==(bool(flag&0x02000000) if mode==0x46534dd9 else None)
            assert optics[b"familyPacing"]==(bool(flag&0x00800000) if mode==0x46534dd9 else None)
            assert optics[b"hipDraws"]==(5 if mode==0x46534dd9 else 5|flag)
            assert optics[b"fullFX"] and optics[b"stableShadows"]
    for mode in (217,195,69,221,223):
        rejected(change(16,"I",mode),b"packing")
    for mode in (43,55):
        rejected(change(16,"I",mode),b"mode")
    rejected(change(24, "I", 16384), b"bounds")
    rejected(change(28, "f", math.nan), b"bounds")
    rejected(change(32, "f", math.inf), b"pose")
    rejected(change(60, "f", 3.2), b"ipd")
    rejected(change(212, "f", 1.01), b"input")
    rejected(change(216, "q", -17), b"input")
    axes = bytearray(frame)
    struct.pack_into("<I", axes, 224, 0x9f)
    struct.pack_into("<bbbb", axes, 244, -64, 127, -127, 32)
    assert packet(bytes(axes))[b"lx"] is None
    struct.pack_into("<I", axes, 16, 1)
    vr_sticks = packet(bytes(axes))
    for mode,armed,preview in ((0,False,False),(0x100,True,False),(0x200,False,True),(0x300,False,False)):
        struct.pack_into("<I",axes,224,31|mode|0x1800)
        hands = packet(bytes(axes))
        assert hands[b"armInput"] == armed and hands[b"preview"] == preview
        assert bool(hands[b"b"]) == armed and bool(hands[b"x"]) == armed
        assert not hands[b"a"] and not hands[b"y"]
    struct.pack_into("<I",axes,224,0x9f)
    assert [vr_sticks[k] for k in (b"lx", b"ly", b"rx", b"ry")] == [-64/127, 1, -1, 32/127]
    for unseen in (0x1f, 0x8f, 0x97):
        struct.pack_into("<I", axes, 224, unseen)
        assert packet(bytes(axes))[b"lx"] is None
    struct.pack_into("<I", axes, 224, 0x9f)
    struct.pack_into("<b", axes, 246, -128)
    assert packet(bytes(axes))[b"lx"] is None
    # A saturated run counter must not overlap lean, pose or face bits.
    # Live sticks remain useful while the wrists leave the tracking volume.
    struct.pack_into("<bbbb", axes, 244, 0, 127, 0, 0)
    struct.pack_into("<ffff", axes, 200, .5, .25, 1, .75)
    for run in (1, 21, 255):
        for poses in (7, 15, 23, 31):
            mask = run << 24 | 176 << 16 | 0xfd80 | poses
            struct.pack_into("<I", axes, 224, mask)
            sample = packet(bytes(axes))
            assert sample[b"stickRun"] == run and sample[b"ly"] == 1
            assert bool(sample[b"armInput"]) == bool(poses & 16)
            assert bool(sample[b"leftLost"]) == (poses == 23)
            if poses == 23:
                assert sample[b"pose"][4] is None and sample[b"pose"][5]
                assert sample[b"leftTrigger"] == sample[b"leftGrip"] == 0
                assert sample[b"rightTrigger"] == .75 and sample[b"rightGrip"] == .25
                assert sample[b"a"] and sample[b"b"] and sample[b"r3"]
                assert not (sample[b"x"] or sample[b"y"] or sample[b"l3"])
            elif poses == 31:
                assert sample[b"x"] and sample[b"y"] and sample[b"l3"]
                assert sample[b"leftTrigger"] == 1 and sample[b"leftGrip"] == .5
    for mask in (0x197, 0x01000117, 0x01000297, 0x01000397):
        struct.pack_into("<I", axes, 224, mask)
        sample = packet(bytes(axes))
        assert not sample[b"armInput"] and not sample[b"leftLost"]
    struct.pack_into("<I", axes, 224, 0xff000197)
    struct.pack_into("<b", axes, 244, -128)
    sample = packet(bytes(axes))
    assert not sample[b"armInput"] and not sample[b"stickRun"] and sample[b"ly"] is None
    for yaw in range(-180, 181, 5):
        h = math.radians(yaw)
        base = lua.table_from({b"x": 10, b"y": 20, b"z": 165, b"yaw": yaw, b"pitch": 23})
        views = stream[b"world"](base, p)
        for i, side in ((2, -1), (3, 1)):
            eye = views[i]
            assert abs(eye[b"x"] - (10 - side * 3.2 * math.sin(h))) < 1e-5
            assert abs(eye[b"y"] - (20 + side * 3.2 * math.cos(h))) < 1e-5
            assert eye[b"pitch"] == 23
        vr = packet(change(16, "I", 1))
        assert stream[b"world"](base, vr)[2][b"pitch"] == 0

    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:
        folder = Path(tmp)
        (folder / "QA").mkdir()
        if len(sys.argv)>2:
            fixture = lua.execute(b"""
                local function v(x,y,z)return {x=x,y=y,z=z} end
                local function arm(y)
                    local function joint(x) return {p=v(x,y,148),q={x=0,y=0,z=0,w=1}} end
                    return {upper=joint(0),lower=joint(30),hand=joint(62),cuff=joint(47),
                            finger=v(69,y,148),edge=v(0,0,5)}
                end
                return {head=v(0,0,169),footL=v(0,-14,8),footR=v(0,14,8),left=arm(-20),right=arm(20)}
            """)
            bind = stream[b"skeleton"](fixture, p, 175)
            assert len(bind)==328
            src, dst = folder / "bind.rcvr", folder / "pose.rcvr"
            src.write_bytes(bind)
            subprocess.run([sys.argv[2],"--ik",str(src),str(dst)],check=True)
            sample = packet(dst.read_bytes())
            base = lua.table_from({b"x":100,b"y":200,b"z":175,b"yaw":90})
            result = stream[b"body"](sample,base,254)
            assert result and stream[b"body"](sample,base,253) is None
            assert abs(result[b"origin"][b"z"])<.001
            for name, pos in ((b"left",(36,-20,153)),(b"right",(40,21,151))):
                wrist=result[name][b"hand"][b"p"]
                arm_yaw=math.radians(result[b"yaw"]-90)
                wx=wrist[b"x"]*math.cos(arm_yaw)-wrist[b"y"]*math.sin(arm_yaw)+result[b"origin"][b"y"]-200
                wy=wrist[b"x"]*math.sin(arm_yaw)+wrist[b"y"]*math.cos(arm_yaw)-result[b"origin"][b"x"]+100
                assert math.dist((wx,wy,wrist[b"z"]),pos)<.05
            print("PASS IK -> Lua: 8 bone transforms, 90 degree camera yaw and generation checks")
        channel = folder / "frame.rcvr"
        channel.write_bytes(frame)
        controls = lua.execute((SRC / "controls.lua").read_bytes())
        env = lua.execute(MOCK, folder.as_posix().encode(), stream, controls)
        main=(SRC / "main.lua").read_bytes()
        lua.execute(b"saved=LoopInGameThreadAfterFrames; EngineTickAvailable=false")
        lua.execute(main, name="main.lua")
        assert b"STOP" in env[b"log"] and not env[b"tick"]
        lua.execute(b"EngineTickAvailable=true; LoopInGameThreadAfterFrames=function() error('tick unavailable') end")
        lua.execute(main, name="main.lua")
        assert b"STOP engine tick" in env[b"log"] and not env[b"tick"]
        lua.execute(b"LoopInGameThreadAfterFrames=saved")
        lua.execute(main, name="main.lua")
        tick = env[b"tick"]

        def update(i,flags=3,sticks=None,run=None,token=87,xr72=False):
            data = bytearray(frame)
            struct.pack_into("<I",data,4,token)
            struct.pack_into("<I",data,252,0xffffffff-token)
            struct.pack_into("<I",data,12,env[b"time"])
            struct.pack_into("<I",data,16,flags)
            if sticks is not None:
                struct.pack_into("<I", data, 224, 0x9f if run is None else 0x87 | run << 24)
                struct.pack_into("<bbbb", data, 244, *sticks)
            for offset in (8, 248):
                struct.pack_into("<I", data, offset, i)
            struct.pack_into("<q", data, 216, 1234567800000 + i*10_000_000)
            if xr72:
                # Direct, full FX and released controllers. Use display
                # time, not the wall time taken by the test machine.
                struct.pack_into("<ffffq", data, 200, 0, 0, 0, 0, 1234567800000 + i*10**9//72)
                struct.pack_into("<I", data, 240, 0x40000000)
            with channel.open("r+b") as f:
                f.write(data)
            assert not tick()

        for seq in range(254, 260):
            update(seq)
        assert env[b"made"] == 1 and env[b"draws"] == 6 and env[b"code"] == 259, dict(env)
        status = folder / "QA" / "state.txt"
        assert status.read_text().strip() == "87 STEREO"
        tick()
        assert env[b"draws"] == 6
        env[b"pause"] = True
        update(260)
        assert env[b"stopped"] == 1 and status.read_text().strip() == "87 MONO MENU"
        env[b"pause"] = False
        for seq in range(261, 270):
            update(seq)
        assert env[b"made"] == 2 and env[b"stopped"] == 1
        env[b"scene"] = b"WorldB"
        update(270)
        assert env[b"made"] == 3 and env[b"stopped"] == 2
        env[b"fail"] = True
        update(271)
        assert env[b"stopped"] == 3 and status.read_text().strip() == "87 ERROR"
        for seq in range(272, 310):
            update(seq)
        assert env[b"made"] == 3
        env[b"time"] += 4
        for _ in range(20):
            tick()
        assert env[b"stopped"] == 3
        env[b"time"], env[b"fail"] = 1234567, False
        env[b"pc"][b"bShowMouseCursor"]=True
        for i in range(310,337):
            update(i)
        assert env[b"made"]==3 and b"MENU" in env[b"log"]
        env[b"pc"][b"bShowMouseCursor"]=False
        env[b"pc"][b"bCinematicMode"]=True
        for i in range(337,350):
            update(i)
        assert env[b"made"]==3 and env[b"cinema"]==0 and status.read_text().strip()=="87 MONO CUT"
        assert env[b"cuts"]==0 and not env[b"muted"] and not env[b"rig"] and not env[b"layer"]
        count=env[b"cinema"]
        env[b"pc"][b"bCinematicMode"]=False
        for i in range(350,365):
            update(i,35 if 352<=i<362 else 3)
            if i==357: assert env[b"muted"]
            if i==358: assert not env[b"muted"], "restore if a refresh packet was skipped"
            if i==359: assert env[b"muted"]
        assert env[b"made"]==4 and status.read_text().strip()=="87 STEREO"
        assert env[b"cuts"]==0 and env[b"cinema"]==count
        update(365,35)
        assert env[b"muted"]
        env[b"action"]=True
        update(366,35)
        assert env[b"cinema"]==count+1 and env[b"cuts"]==1 and env[b"muted"]
        assert status.read_text().strip()=="87 STEREO ACTION"
        env[b"pc"][b"bIsPlayingMovie"]=True
        update(367,35)
        assert not env[b"muted"] and env[b"stopped"]==4 and status.read_text().strip()=="87 MONO MOVIE"
        env[b"pc"][b"bIsPlayingMovie"]=False
        env[b"action"]=False
        for i in range(368,380):
            update(i,35)
        assert env[b"muted"]
        update(380,3)
        assert not env[b"muted"]
        update(381,35)
        assert env[b"muted"]
        env[b"fail"]=True
        update(382,35)
        assert not env[b"muted"] and env[b"stopped"]==5 and status.read_text().strip()=="87 ERROR"
        # Clear the fault with an expired channel. Repeat the real dispatch
        # using VR packets, including a held input across a scripted action.
        env[b"time"] += 4
        for _ in range(20):
            tick()
        env[b"time"], env[b"fail"] = 1234567, False
        held, neutral = (0, 127, 127, 0), (0, 0, 0, 0)
        for i in range(383, 403):
            update(i, 1, held)
        assert env[b"walks"] == 0 and env[b"turns"] == 0
        update(403, 1, neutral)
        update(404, 1, held)
        assert env[b"walks"] == 1 and env[b"turns"] == 1
        tick()  # Same sequence number, no duplicate walk request.
        env[b"action"] = True
        update(405, 1, held)
        env[b"action"] = False
        update(406, 1, held)
        assert env[b"walks"] == 1 and env[b"turns"] == 1
        update(407, 1, neutral)
        update(408, 1, held)
        env[b"pause"] = True
        update(409, 1, held)
        env[b"pause"] = False
        for i in range(410, 418):
            update(i, 1, held)
        assert env[b"walks"] == 2 and env[b"turns"] == 2
        update(418, 1, neutral)
        update(419, 1, held)
        assert env[b"walks"] == 3 and env[b"turns"] == 3
        # A fast game may read the same valid frame several times while the
        # host publishes one new pose. Those repeats are not torn transfers.
        made, stopped, draws = env[b"made"], env[b"stopped"], env[b"draws"]
        def partial():
            with channel.open("r+b") as f:
                f.seek(248)
                f.write(struct.pack("<I", 0))
            assert not tick()
        tick()
        tick()
        partial()
        assert env[b"stopped"] == stopped and status.read_text().strip() == "87 STEREO"
        assert env[b"draws"] == draws and env[b"walks"] == 3
        update(420, 1, held)
        assert env[b"made"] == made and env[b"draws"] == draws + 1
        assert env[b"walks"] == 4 and env[b"turns"] == 4
        # A burst of fast engine ticks during a single display interval must
        # never tear down either hand, HUD or the cameras.
        for _ in range(60):
            tick()
        assert env[b"stopped"] == stopped and status.read_text().strip() == "87 STEREO"
        assert env[b"draws"] == draws + 1 and env[b"walks"] == 4
        partial()
        partial()
        update(420, 1, held)  # a valid duplicate ends the torn streak
        partial()
        partial()
        assert env[b"stopped"] == stopped and env[b"walks"] == 4
        partial()
        assert env[b"stopped"] == stopped + 1 and status.read_text().strip() == "87 MONO"
        for i in range(421,445):
            update(i, 35)
        assert env[b"rig"]
        env[b"clock"] += .16
        for _ in range(3):
            tick()
        assert not env[b"rig"] and status.read_text().strip() == "87 MONO"
        # Host delivers live sticks and a tracked HMD while both grip
        # transforms are out of frame. Validate the real tick dispatch.
        for i in range(445,470):
            update(i, 1, neutral, 100)
        before = env[b"walks"]
        update(470, 1, held, 101)
        update(471, 1, held, 102)
        assert env[b"walks"] == before + 2
        update(475, 1, held, 2)
        update(476, 1, held, 3)
        assert env[b"walks"] == before + 2
        update(477, 1, neutral, 4)
        update(478, 1, held, 5)
        assert env[b"walks"] == before + 3
        # A late GPU probe needs fresh target creation. Switching Slate's
        # content back and forth must retain those exact render targets.
        made=env[b"made"]
        update(479,199)
        assert env[b"made"]==made+1 and env[b"probe"] and not env[b"raw"]
        for i,flag in enumerate((197,229,199,193,197),480):
            update(i,flag)
            assert env[b"made"]==made+1 and env[b"raw"]==(flag in (197,229))
        # A different host token, same map and resolution: rebuild both
        # targets to let init_resource register the new session.
        update(485,199,token=88)
        assert env[b"made"]==made+2 and env[b"probe"] and not env[b"raw"]
        update(486,197,token=88)
        assert env[b"raw"] and env[b"bg"]
        # Direct without motion keeps primary refresh bounded. A real hit
        # keeps it alive on every delivered pair, then returns to idle cost.
        idle=[]
        for i in range(487,507):
            update(i,229,token=88)
            idle.append(env[b"muted"])
        assert any(idle) and not all(idle)
        env[b"impact"]=True
        for i in range(507,582):
            update(i,229,token=88)
            assert not env[b"muted"], i
            if i==508:
                # The engine ticked twice for the same Direct pose. This
                # frame already advanced FX and rendered both eyes.
                draws=env[b"draws"]
                env[b"clock"]+=.005
                tick()
                assert env[b"muted"] and env[b"draws"]==draws
                env[b"clock"]+=.010
                tick()
                assert not env[b"muted"] and env[b"draws"]==draws
            elif i==510:
                env[b"clock"]+=.004
                tick()
                assert env[b"muted"]  # a fresh FX pair restores it immediately
        quiet=[]
        for i in range(582,595):
            update(i,229,token=88)
            quiet.append(env[b"muted"])
        assert any(quiet) and not any(all(quiet[j:j+3]) for j in range(7)),quiet
        # Only after 10 calm pairs may Direct skip up to four primary frames.
        assert not any(all(quiet[j:j+5]) for j in range(len(quiet)-4)),quiet
        env[b"clock"]+=.16
        for _ in range(3): tick()
        assert not env[b"rig"] and not env[b"layer"]
        update(595,193,token=88)
        assert env[b"made"]==made+3 and not env[b"probe"] and not env[b"raw"]
        env[b"fail"]=True
        update(596,197,token=88)
        assert env[b"code"]==595 and not env[b"layer"] and not env[b"rig"]
        # A stock modal uses exactly the same input route as a menu. Its
        # placement hint must never migrate to a pause, movie or front end.
        env[b"fail"]=False
        def verify_mode(begin,expected):
            for i in range(begin,begin+25):
                update(i,197,token=89)
            assert status.read_text().strip()=="89 "+expected, (env[b"log"],status.read_text())
        env[b"pawnClass"]=b"CH_FPPCharacter_DLC_Murphy_C"
        verify_mode(600,"STEREO")
        assert env[b"human"] is True
        env[b"pawn"][b"bInputEnabled"]=False
        env[b"action"]=True
        env[b"officerAction"]=True
        before=env[b"cinema"]
        update(625,197,token=89)
        assert env[b"cinema"]==before+1
        env[b"action"]=False
        update(626,197,token=89)
        assert env[b"cinema"]==before+1 and status.read_text().strip()=="89 MONO CUT"
        env[b"officerAction"]=False
        env[b"pawn"][b"bInputEnabled"]=True
        env[b"pawnClass"]=b"CH_FPPCharacter_C"
        env[b"pawn"][b"HintShown"]=True
        verify_mode(627,"MONO POPUP")
        assert not env[b"rig"] and not env[b"layer"]
        env[b"pc"][b"bShowMouseCursor"]=True
        verify_mode(650,"MONO POPUP")
        env[b"pause"]=True
        verify_mode(675,"MONO MENU")
        env[b"pause"]=False
        env[b"scene"]=b"MAP_StartingMap"
        verify_mode(700,"MONO MENU")
        env[b"scene"]=b"WorldB"
        env[b"pc"][b"bShowMouseCursor"]=False
        env[b"pc"][b"bIsPlayingMovie"]=True
        verify_mode(725,"MONO MOVIE")
        env[b"pc"][b"bIsPlayingMovie"]=False
        env[b"pc"][b"bShowMouseCursor"]=True
        env[b"pawn"][b"HintShown"]=False
        verify_mode(750,"MONO MENU")
        env[b"pc"][b"bShowMouseCursor"]=False
        verify_mode(775,"STEREO")
        env[b"pc"][b"bCinematicMode"]=True
        verify_mode(800,"MONO CUT")
        env[b"talking"]=True
        verify_mode(825,"MONO DIALOG")
        env[b"talking"]=False
        env[b"pc"][b"bCinematicMode"]=False
        verify_mode(850,"STEREO")
        env[b"action"]=True
        verify_mode(875,"STEREO ACTION")
        env[b"action"]=False
        env[b"noPawn"]=True
        env[b"movieWidget"]=True
        verify_mode(900,"MONO MOVIE")
        env[b"movieWidget"]=False
        verify_mode(925,"MONO")
        env[b"noPawn"]=False
        verify_mode(950,"STEREO")
        # A visible skip widget can arrive after the dialogue window.
        env[b"pc"][b"bCinematicMode"]=True
        env[b"dialogWidget"]=True
        verify_mode(975,"MONO DIALOG")
        env[b"skipWidget"]=True
        verify_mode(1000,"MONO CUT")
        env[b"choices"]=True
        verify_mode(1025,"MONO DIALOG")
        env[b"choices"]=False
        verify_mode(1050,"MONO CUT")
        env[b"skipWidget"]=False
        verify_mode(1075,"MONO DIALOG")
        env[b"dialogWidget"]=False
        env[b"pc"][b"bCinematicMode"]=False
        verify_mode(1100,"STEREO")
        # The pawn remains the view target in some skippable films.
        env[b"skipWidget"]=True
        for i in range(1125,1200):
            update(i,197,token=89)
        verify_mode(1200,"MONO CUT")
        env[b"pc"][b"bShowMouseCursor"]=True
        verify_mode(1225,"MONO CUT")
        env[b"pause"]=True
        verify_mode(1250,"MONO MENU")
        env[b"pause"]=False
        env[b"pc"][b"bShowMouseCursor"]=False
        env[b"skipWidget"]=False
        env[b"pawnClass"]=b"CH_FPPCharacter_DLC_C"
        verify_mode(1275,"STEREO")
        assert env[b"human"] is False
        # A collected HUD in UB must not tear down the two live captures.
        # Enter the retry on an omitted main view, then publish the SAME pair.
        seq=1300
        while seq<1310 and not env[b"muted"]:
            update(seq,229,token=89)
            seq+=1
        assert env[b"muted"]
        def counts():
            return tuple(env[k] for k in (b"made",b"stopped",b"layers",b"draws",b"inputs",b"marks",b"stories"))

        # update() uses a 10 ms pose interval. Run real intermediate ticks
        # without sleeping or making the pose stream appear to time out.
        first,epoch,clock=seq,env[b"time"],env[b"clock"]
        def deliver(token=89):
            nonlocal seq
            env[b"time"]=epoch+(seq-first)//100
            env[b"clock"]=clock+(seq-first)/100
            update(seq,229,token=token)
            seq+=1

        def lost_after(interval,allowed=True,token=89):
            made,stopped,layers,draws,inputs,marks,stories=counts()
            for _ in range(interval-1):
                deliver(token)
            env[b"lostMarks"]=1
            deliver(token)
            # Only the marker may run twice. No second controller sample,
            # eye render, story HUD pass or new camera pair on a repair.
            assert counts()==(made,stopped+int(not allowed),layers+int(allowed),
                              draws+interval,inputs+interval,marks+interval+int(allowed),
                              stories+interval-int(not allowed)), (seq,counts(),env[b"log"])
            assert not env[b"muted"] and env[b"lostMarks"]==0
            if allowed:
                assert env[b"rig"] and env[b"layer"] and env[b"raw"]
                assert env[b"code"]==seq-1 and status.read_text().strip()==f"{token} STEREO"
                before=counts()
                assert not tick() and counts()==before  # duplicate host pose
            else:
                assert not env[b"layer"] and not env[b"rig"] and status.read_text().strip()==f"{token} ERROR"

        lost_after(1)
        lost_after(6000)  # a minute of successful markers in the same rig
        lost_after(1000)  # another 10 seconds, same world
        lost_after(1)     # even a freshly restored layer can be detached
        lost_after(1)
        lost_after(1,False)  # a fourth loss inside two seconds must stop
        before=counts()
        for _ in range(32):
            deliver()
        assert counts()==before

        # A rolling window drops just the oldest repair. At t=2.1 the
        # repairs at 1.0 and 1.9 are still counted, even in a new bucket.
        for _ in range(25):
            deliver(93)
        assert status.read_text().strip()=="93 STEREO"
        lost_after(1,token=93)
        lost_after(100,token=93)
        lost_after(90,token=93)
        lost_after(20,token=93)
        lost_after(1,False,token=93)

        # A healthy layer can go permanently stale, too. Fail once on the
        # old handle and once on its replacement, then stay stopped.
        for _ in range(25):
            deliver(94)
        assert status.read_text().strip()=="94 STEREO"
        made,stopped,layers,draws,inputs,marks,stories=counts()
        env[b"lostMarks"]=2
        for _ in range(25):
            deliver(94)
        assert counts()==(made,stopped+1,layers+1,draws+1,inputs+1,marks+2,stories)
        assert status.read_text().strip()=="94 ERROR" and not env[b"rig"] and not env[b"layer"]

        # A newly mounted layer that fails its same-frame retry is fatal.
        made,stopped,layers,draws,inputs,marks,stories=counts()
        env[b"lostMarks"]=2
        for i in range(seq,seq+50):
            update(i,197,token=90)
        assert counts()==(made+1,stopped+1,layers+2,draws+1,inputs+1,marks+2,stories)
        assert env[b"lostMarks"]==0 and status.read_text().strip()=="90 ERROR"
        assert not env[b"rig"] and not env[b"layer"] and not env[b"muted"]
        # Do not recreate on a stale world or an unrelated marker error.
        for token,reason in ((91,b"display_update"),(92,b"display_sequence")):
            env[b"lostMarks"],env[b"markError"]=1,reason
            env[b"invalidateOnLoss"]=token==91
            for i in range(seq+50,seq+100):
                update(i,197,token=token)
            assert status.read_text().strip()==f"{token} ERROR"
            assert not env[b"layer"] and not env[b"rig"]
        assert env[b"layers"]==layers+4
        # UE4SS exposes identities even though a level reload may reuse a
        # previous name. Do not fetch three long reflected names each frame.
        env[b"worldId"],env[b"pawnId"]=111,222
        env[b"markError"],env[b"lostMarks"]=None,0
        env[b"invalidateOnLoss"]=False
        before=env[b"labels"]
        for i in range(seq+100,seq+196):
            update(i,229,token=93)
        assert env[b"labels"]-before==9, env[b"labels"]-before
        made=env[b"made"]
        env[b"pawnId"]=223
        update(seq+196,229,token=93)
        assert env[b"made"]==made+1
        env[b"worldId"]=112
        update(seq+197,229,token=93)
        assert env[b"made"]==made+2
        # Feed actual 72 Hz packets to the production dispatch. Under
        # pressure UE may sample only every other pose. Both eye captures
        # still run for each of those poses, including suppressed main views.
        pose=seq+200
        def xr(ticks=2):
            nonlocal pose
            pose+=ticks
            env[b"clock"]+=ticks/72
            before=env[b"draws"]
            update(pose,229,token=95,xr72=True)
            assert env[b"draws"]==before+1
            return bool(env[b"muted"])
        assert not any([xr() for _ in range(9)])
        assert [xr() for _ in range(20)]==[True,False]*10
        assert not xr(3)  # 41.67 ms cannot use the quiet exception
        env[b"noBudget"]=True
        assert not any([xr() for _ in range(16)])
        env[b"noBudget"]=False
        assert [xr() for _ in range(12)]==[False]*9+[True,False,True]
        for key in (b"impact",b"shot"):
            env[key]=True
            assert not any([xr() for _ in range(27)])  # all pairs for 750 ms
            assert [xr() for _ in range(11)]==[False]*9+[True,False]
        env[b"scan"]=True
        assert not any([xr() for _ in range(16)])
        env[b"scan"]=False
        assert [xr() for _ in range(10)]==[False]*9+[True]
        assert [xr(1) for _ in range(12)]==[False,True]*6
    print("PASS 72 Hz full FX: quiet, third tick, lost background, impact, fire and scan")
    print("PASS Direct: repeated FX pose bounded, 9 label reads in 96 pairs, same-name travel")
    print("PASS HUD recovery: one tick and pair, 60s/10s and consecutive losses, rate limit, stale scene, failed retry")
    print("PASS popup isolation: stock hint, cursor, pause, starting map, movie and return to stereo")
    print("PASS raw eyes: probe, live fallback, fresh session, pose timeout and capture failure")
    print("PASS pose race: repeated frames, isolated torn write, recovery, persistent fault")
    print("PASS Quest stream: fresh sticks, duplicate suppression, pause, action lockout and neutral re-arm")
    print("PASS C++ -> Lua: 73 headings, 15 rejection cases, wrap, cinema, action, flat movie, viewport restore, pause, level, fault")


MOCK = b"""
local root,stream,controls=...
local s={time=1234567,made=0,stopped=0,draws=0,scene="WorldA",cinema=0,cuts=0,inputs=0,marks=0,stories=0}
s.labels=0
local world={IsValid=function()return not s.removed end,GetFullName=function()s.labels=s.labels+1;return s.scene end}
local pawn={GetFullName=function()s.labels=s.labels+1;return 'pawn' end,GetClass=function()s.labels=s.labels+1;return {
    GetFName=function()return {ToString=function()return s.pawnClass or 'CH_FPPCharacter_C' end}end}end}
s.pawn=pawn
local modules={rcvr_paths={root=root},stream=stream,rig={},display={},controls=controls}
local controlStep=controls.step
function controls.step(...)
    local camera=...
    s.human=camera.murphy
    s.inputs=s.inputs+1
    return controlStep(...)
end
modules.hud={resetStoryOnly=function()end}
function modules.hud.storyOnly(ctx)
    assert(ctx.layer==s.layer and ctx.p.id==s.code and not s.layer.detached)
    s.stories=s.stories+1
end
local map=stream.world
function stream.world(cam,p)
    if s.impact then p.rawImpact=true;s.impact=nil end
    if s.shot then p.rawShot=true;s.shot=nil end
    if s.scan then p.rawAction=true end
    return map(cam,p)
end
s.pc={}
s.walks,s.turns=0,0
function s.pc:IsLookInputIgnored()return false end
function s.pc:GetControlRotation()return {Pitch=-5,Yaw=0,Roll=0} end
function s.pc:SetControlRotation(rot)
    assert(math.abs(rot.Yaw-1.05)<.00001 and rot.Pitch==-5 and rot.Roll==0)
    s.turns=s.turns+1
end
function pawn:IsMoveInputIgnored()return false end
function pawn:IsValid()return true end
function s.pc:IsValid()return true end
function s.pc:GetAddress()return 7 end
function pawn:GetPendingMovementInputVector()return {X=1,Y=0,Z=0} end
function pawn:AddMovementInput(v,gain,force)
    assert(gain==1 and force==false and v.X>.99 and v.Y>0 and v.Z==0)
    s.walks=s.walks+1
end
function FindAllOf(name)
    local key=({WB_MoviePlayer_C="movieWidget",WB_DialogueWindow_C="dialogWidget",
                WB_DialogueOption_C="choices",WB_SkipBox_C="skipWidget"})[name]
    if not key or not s[key] then return {} end
    return {{IsValid=function()return true end,IsVisible=function()return s[key] end,
        GetRenderOpacity=function()return 1 end,IsInViewport=function()return true end,
        GetOwningPlayer=function()return s.pc end}}
end
function s.pc:GetViewTarget()
    if not s.action and not s.talking then return end
    return {IsValid=function()return true end,GetClass=function()return {
        GetFName=function()return {ToString=function()return s.talking and 'BP_PlayerInDialogue_C' or s.officerAction and 'BP_AvatarRealScaleMesh_Murphy_C' or 'BP_Lever_Opener_C' end}end}end}
end
function modules.rig.director(cam,p,origin)
    assert(origin and (s.pc.bCinematicMode or s.action or s.officerAction or s.skipWidget))
    s.cinema=s.cinema+1
    return p.pose[2],p.pose[3]
end
function modules.rig.camera()
    if s.noPawn then return nil,"no pawn" end
    return {pawn=pawn,world=world,worldId=s.worldId,pawnId=s.pawnId,pc=s.pc,x=0,y=0,z=165,pitch=0,yaw=0,roll=0,fov=85}
end
function modules.rig.create(cam,w,h,flags,trim,fov,profile,probe)
    assert(w==768 and h==768 and not s.rig)
    s.removed=false
    s.made=s.made+1
    s.probe=probe
    s.rig={world=world,width=w,height=h,targets={1,2},rgb=true}
    return s.rig
end
function modules.rig.render(r,l,right,cut)
    assert(r==s.rig and l.y<0 and right.y>0)
    if cut then s.cuts=s.cuts+1 end
    if s.fail then return false,"test" end
    s.draws=s.draws+1
    return true
end
function modules.rig.background(r,cam,on)
    assert(r==s.rig)
    s.bg=on==true and not s.noBudget
    return s.bg,s.bg and "pawn" or "off"
end
function modules.rig.suppressMain(r)
    assert(r==s.rig and s.layer and not s.muted)
    s.muted=true
    return true
end
function modules.rig.restoreMain()
    assert(s.muted)
    s.muted=false
    return true
end
function modules.rig.destroy(r)
    assert(not s.layer and r==s.rig and not s.muted)
    s.stopped=s.stopped+1
    s.rig=nil
    return true
end
function modules.display.create(cam,rt)
    assert(rt==s.rig.targets and not s.layer and not s.muted and not s.removed)
    s.layers=(s.layers or 0)+1
    s.layer={route="viewport"}
    return s.layer
end
function modules.display.mark(layer,code,raw,age,dark)
    assert(layer==s.layer)
    s.marks=s.marks+1
    if s.markDraw==s.draws then
        assert(layer~=s.lastLayer and s.lastLayer.detached)
        assert(code==s.lastCode and raw==s.lastRaw and age==s.lastAge and dark==s.lastDark)
    end
    s.markDraw,s.lastLayer,s.lastCode,s.lastRaw,s.lastAge,s.lastDark=s.draws,layer,code,raw,age,dark
    if (s.lostMarks or 0)>0 then
        s.lostMarks=s.lostMarks-1
        s.removed=s.invalidateOnLoss
        if not s.markError or s.markError=="display_update" then
            modules.display.destroy(layer)
        end
        return false,s.markError or "display_update"
    end
    s.code,s.raw=code,raw
    return true
end
function modules.display.destroy(layer)
    if layer.detached then return true end
    assert(s.layer==layer)
    layer.detached=true
    s.layer=nil
    return true
end
function StaticFindObject(name)
    return {IsValid=function()return true end,IsGamePaused=function()return s.pause end}
end
function require(name)return assert(modules[name])end
function LoopInGameThreadAfterFrames(n,func)assert(n==1);s.tick=func end
os.time=function()return s.time end
s.clock=1
os.clock=function()return s.clock end
print=function(line)s.log=line end
return s
"""

if __name__ == "__main__":
    test(Path(sys.argv[1]))
