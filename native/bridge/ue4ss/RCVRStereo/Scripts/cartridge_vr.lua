-- Manual ammunition props only. These short-lived visuals have no gameplay
-- collision, ownership of a chamber, or access to the ammo transaction.
local G,M=require("grasp"),require("motion")
local C={}
local function v(x,y,z) return {x=x,y=y,z=z} end
local I={x=0,y=0,z=0,w=1}
local half=math.sqrt(.5)
local forward={p=v(0,0,0),q={x=0,y=half,z=0,w=half}}
local function live(o) return o and o:IsValid() and o end
local function add(p,d,k) return v(p.x+d.x*k,p.y+d.y*k,p.z+d.z*k) end
local function dot(a,b) return a.x*b.x+a.y*b.y+a.z*b.z end
-- The upper face of every measured magazine is +Z, including side feeds.
-- Leave enough travel to clear the feed lips before enabling gravity and
-- spin. The Auto-9 insertion solver already uses a 15.5 cm rail.
local function travel(t)
    if t.auto then return 15.5 end
    local s=t.spec
    if not s then return 12 end
    local length=s.length
    if s.token=="spare" then return length-.8 end
    if s.axis=="side" then return math.min(length,math.max(13,length*.58)) end
    return math.min(length,math.max(10,length*(s.token=="short" and .74 or .67)))
end
-- The legacy sensor's port can be below or beside the actual seat. Its
-- catch gesture stays unchanged. When caught, guide both token and fingers
-- down the measured seat axis and keep that same path for ejection.
function C.insert(t,a)
    local r=a.pick
    if not (a.detachable and a.insertion and a.spare and a.hand and a.portHint
        and r and r.seat and r.entry and r.insert and r.alignTime) then return end
    local seat=r.seat
    local mouth=G.place(seat,{p=v(0,0,-travel(t)),q=I})
    local u=r.insert/r.alignTime
    local from,to=r.entry,mouth
    if u>=1 then
        local duration=r.insert/a.insertion
        u=math.min(1,(r.insert-r.alignTime)/math.max(.001,duration-r.alignTime))
        from,to=mouth,seat
    end
    local guided=G.place(a.portHint,M.blend(from,to,u*u*(3-2*u)))
    a.hand=G.place(guided,G.relative(a.spare,a.hand))
    a.spare=guided
end
-- Take over only a new magazine released by the catch, never a loose
-- spare dropped by the other hand. Physics starts on the exit sample.
function C.eject(t,w,stats,start,dt,floor)
    if start then
        local span=travel(t)
        t.feed={seat=t.seat or G.relative(w.pose,start),span=span,age=0,
            duration=math.max(.095,math.min(.18,span/138)),loaded=stats.ammo>0}
    end
    local b=t.feed
    if not b then return end
    if not start then b.age=b.age+dt end
    if b.age>=2 or (not start and stats.drop) then t.feed=nil;return end
    if not b.velocity then
        local seat=G.place(w.pose,b.seat)
        local axis=G.axes(seat.q).up
        local u=math.min(1,b.age/b.duration)
        local p=add(seat.p,axis,-b.span*u*(.4+.6*u))
        b.pose={p=p,q=seat.q}
        if u==1 then
            local velocity=v(0,0,0)
            if b.previous and dt>0 then
                local delta=add(seat.p,b.previous,-1)
                velocity=add(velocity,delta,math.min(1/dt,220/math.max(.01,math.sqrt(dot(delta,delta)))))
            end
            b.velocity=add(velocity,axis,-math.min(230,1.6*b.span/b.duration))
            b.spin=v(3,5,-2)
        end
        b.previous=seat.p
    elseif not b.pose.sleeping then
        b.pose,b.velocity=M.advance(b.pose,b.velocity,b.spin,dt)
        if b.pose.p.z<=floor+3 then
            b.pose.p.z=floor+3
            b.pose.sleeping=true
        end
    end
    stats.drop=b.pose
end
local function transform(z,d,len)
    return {Translation={X=0,Y=0,Z=z},Rotation={X=0,Y=0,Z=0,W=1},
        Scale3D={X=d,Y=d,Z=len}}
end
-- Only shell/round branches in reload_visual have a real isolated
-- projectile. Never treat a complete magazine as an individual round.
local function profile(t)
    local s=t.spec
    local k=s and s.token
    local name=t.class:lower()
    if k=="shell" or k=="round" then
        local native=s.asset and t.roundPlace and t.roundDrop and t.mesh and t.seat~=nil
        return {native=native,
            shell=k=="shell",round=k=="round",heavy=true,d=s.depth,h=s.length}
    end
    if name=="wp_hkg11_c" then return {d=.92,h=3.45,caseless=true} end
    if name=="wp_sniperrifle_c" then return {d=1.32,h=7.68,precision=true} end
    if name=="wp_minigun_c" then return {d=1.2,h=7.1} end
    if name:find("^wp_barrettm82_") then return {d=1.98,h=13.7,heavy=true} end
    if name=="wp_deserteagle_c" then return {d=1.44,h=4.2} end
    if k=="short" or k=="spare" then return {d=1.07,h=3.08} end
    if k=="curved" or k=="long" or k=="box" then
        return {d=1.18,h=k=="box" and 7.5 or 5.85}
    end
end
local function launch(t,w,r,seq)
    local base
    if t.auto then
        -- reload.lua's measured Auto-9 port in the current mesh frame.
        -- A spent fragment may still be flying from a previous gesture.
        base=G.place(w.pose,{p=v(-1.52288,.75877,5.40069),
            q={x=0,y=0,z=half,w=half}})
    else
        local a=t.alt or {}
        local at=a.portPoint or a.magPoint
        local x=at and at.x or a.port or (a.profile and a.profile.port) or 4
        local y=a.volume and a.volume.centre or 0
        local z=math.max(2,math.min(14,(a.volume and a.volume[1] and a.volume[1].z1 or 7)-1.4))
        local point={p=v(x,y+math.max(1.7,r.d*.82),z),q=I}
        -- Convert from the reference grip to the actual mesh. Ejection
        -- stays on the same side of the receiver after a hand transfer.
        base=a.fit and G.place(w.pose,G.relative(a.fit,point)) or G.place(w.palm,point)
    end
    local speed=r.heavy and .78 or 1
    local velocity=G.place(base,{p=v(-34+seq*9,136+seq*10,112-seq*7),q=I}).p
    return G.place(base,forward),add(v(0,0,0),add(velocity,base.p,-1),speed),
        v(-6+seq,12+seq*2,8-seq)
end
local function asset(name,dir,typ)
    local pkg=(dir or "/Engine/BasicShapes/")..name
    local path=pkg.."."..name
    local obj=live(StaticFindObject(path))
    if not obj then
        local registry=live(StaticFindObject("/Script/AssetRegistry.Default__AssetRegistryHelpers"))
        if registry and EFindName then
            local key=EFindName.FNAME_Add
            obj=live(registry:GetAsset({PackageName=FName(pkg,key),AssetName=FName(name,key)}))
        elseif LoadAsset then obj=live(LoadAsset(path)) end
    end
    return obj and obj:GetFullName():gsub("%z+$","")==(typ or "StaticMesh").." "..path and obj
end
-- Size a loose prop from the installed game only when it is a single,
-- near-axial mesh. Keep its texture, pivot and orientation independent
-- from the dimensions and coordinate system of the weapon skeleton.
local function single(r)
    if r.shell or r.round or r.caseless then return end
    local m=asset("SM_BulletSingle","/Game/Enviro/EXPO/Props/Meshes/")
    if not m then return end
    local b=m:GetBounds()
    local o,e=b.Origin,b.BoxExtent
    local x,y,z=e.X,e.Y,e.Z
    if not (math.min(x,y,z)>.03 and math.max(x,y,z)<200) then return end
    local q=I
    local sx,sy,sz=r.d/(2*x),r.d/(2*y),r.d/(2*z)
    local l,d,h
    if x>=y and x>=z then
        q={x=0,y=-half,z=0,w=half}
        l,d,h=x,y,z
        sx=r.h/(2*x)
    elseif y>=z then
        -- Both stock SM_BulletSingle meshes taper towards -Y (the
        -- primer is at +Y). Map that nose to canonical +Z before the
        -- feed transform sends it along magazine +X. Rotate the pivot
        -- by the same correction, including on free ejection.
        q={x=-half,y=0,z=0,w=half}
        l,d,h=y,x,z
        sy=r.h/(2*y)
    else l,d,h=z,x,y;sz=r.h/(2*z) end
    if not (l>1.55*math.max(d,h) and d/h>.63 and d/h<1.6) then return end
    local p=G.place({p=v(0,0,0),q=q},{p=v(-o.X*sx,-o.Y*sy,-o.Z*sz),q=I}).p
    if dot(p,p)>r.h*r.h*4 then return end
    r.single={Translation={X=p.x,Y=p.y,Z=p.z},Rotation={X=q.x,Y=q.y,Z=q.z,W=q.w},Scale3D={X=sx,Y=sy,Z=sz}}
    r.body=m
    print(string.format("[RCVR2] CARTRIDGE SM_BulletSingle %.2fx%.2f cm\n",r.d,r.h))
end
local brass={X=.87,Y=.46,Z=.106}
local copper={X=.64,Y=.21,Z=.066}
local red={X=.68,Y=.024,Z=.012}
local steel={X=.18,Y=.22,Z=.27}
local dark={X=.048,Y=.052,Z=.063}
local propellant={X=.42,Y=.27,Z=.105}
local function part(owner,class,mesh,pose,material,color,parts,family)
    assert(live(mesh))
    local m=assert(live(owner:AddComponentByClass(class,false,pose,false)))
    m:SetVisibility(false,false)
    m:SetMobility(2)
    m:SetCollisionEnabled(0)
    m:SetGenerateOverlapEvents(false)
    m:SetCastShadow(false)
    m:SetVisibleInSceneCaptureOnly(not family)
    assert(m:SetStaticMesh(mesh)~=false)
    if m.SetLightingChannels then m:SetLightingChannels(true,false,true) end
    if material and m.SetMaterial then m:SetMaterial(0,material) end
    if color and m.SetVectorParameterValueOnMaterials then
        m:SetVectorParameterValueOnMaterials(FName("Color"),color)
    end
    m:SetHiddenInGame(false,false)
    parts[#parts+1]=m
end
local function localPart(p,scale)
    return {Translation={X=p.p.x,Y=p.p.y,Z=p.p.z},Rotation={X=p.q.x,Y=p.q.y,Z=p.q.z,W=p.q.w},Scale3D=scale}
end
-- A single rigid cartridge travels with the magazine actor. The actor's
-- root is in weapon space for an isolated skinned branch, but in feed
-- space for an unweighted box. Do not write a second transform per tick.
local function loadTop(t,b)
    local s=t.spec
    local r=t.top
    if not r then
        r=assert(profile(t))
        r.d=math.min(r.d,s.depth*.74)
        r.h=math.min(r.h,s.width*.92)
        pcall(single,r)
        r.part=assert(live(StaticFindObject("/Script/Engine.StaticMeshComponent")))
        if not r.single then
            r.body=assert(asset(r.caseless and "Cube" or "Cylinder"))
            r.nose=assert(asset("Sphere"))
            local ok,mat=pcall(asset,"BasicShapeMaterial",nil,"Material")
            if ok then r.material=mat end
        end
        t.top=r
    end
    local p={p=v(0,0,s.tip-r.d*.09),q=forward.q}
    if not b.composite then p=G.place(t.seat,p) end
    local a=r.single
    b.round={}
    if a then
        local u,q=a.Translation,a.Rotation
        local localPose=G.place(p,{p=v(u.X,u.Y,u.Z),q={x=q.X,y=q.Y,z=q.Z,w=q.W}})
        part(b.owner,r.part,r.body,localPart(localPose,a.Scale3D),nil,nil,b.round,t.family)
    else
        local tip=r.h*.24
        local function detail(mesh,z,d,h,color)
            local frame=G.place(p,{p=v(0,0,z),q=I})
            part(b.owner,r.part,mesh,localPart(frame,{X=d*.01,Y=d*.01,Z=h*.01}),r.material,color,b.round,t.family)
        end
        detail(r.body,-tip*.5,r.d,r.h-tip,r.caseless and propellant or brass)
        detail(r.nose,r.h*.5-tip,r.d*.87,tip*2,copper)
    end
end
local function showTop(t,b,on)
    if on and not b.round then loadTop(t,b) end
    if b.round then
        for _,m in ipairs(b.round) do assert(live(m)):SetVisibility(on,false) end
    end
    b.loaded=on
end
function C.loaded(t,b,on)
    if b.loaded==on or b.noTop or not t.magazine or not b.owner then return end
    local ok,why=pcall(showTop,t,b,on)
    if not ok then
        b.noTop=true
        pcall(showTop,t,b,false)
        print("[RCVR2] CARTRIDGE feed unavailable "..t.class.." "..tostring(why).."\n")
    end
end
local function make(t,s,r,b)
    if not r.body then
        pcall(single,r)
        if not r.single then
            r.body=assert(asset(r.caseless and "Cube" or "Cylinder"),"missing round mesh")
            r.nose=not r.shell and asset("Sphere") or r.body
            local ok,mat=pcall(asset,"BasicShapeMaterial",nil,"Material")
            if ok then r.material=mat end
            print("[RCVR2] CARTRIDGE composite "..t.class.." material="..tostring(not not r.material).."\n")
        end
        r.actor=assert(live(StaticFindObject("/Script/Engine.Actor")))
        r.root=assert(live(StaticFindObject("/Script/Engine.SceneComponent")))
        r.part=assert(live(StaticFindObject("/Script/Engine.StaticMeshComponent")))
    end
    local p=b.pose.p
    local o=assert(live(s.world:SpawnActor(r.actor,{X=p.x,Y=p.y,Z=p.z},{Pitch=0,pitch=0,Yaw=0,Roll=0})))
    assert(o~=t.pawn and o~=t.item)
    b.owner=o
    o:SetActorEnableCollision(false)
    -- One unit-scale root drives all three fixed details with a single
    -- transform write. Auto-attachment is local to this disposable actor.
    b.out=transform(0,1,1)
    b.root=assert(live(o:AddComponentByClass(r.root,false,b.out,false)))
    b.root:SetMobility(2)
    if r.box then
        -- Some installed meshes (e.g. Minimi) have no separately weighted
        -- payload. Reproduce their measured envelope rather than leaving
        -- the hand empty or showing a second complete receiver.
        local spec=t.spec
        local function box(z,w,d,h,color)
            local a=transform(z,d*.01,h*.01)
            a.Scale3D.X=w*.01
            part(o,r.part,r.body,a,r.material,color,b,t.family)
        end
        box(-.13,spec.width,spec.depth,spec.length-.72,steel)
        box(-spec.tip+.28,spec.width+.46,spec.depth+.48,.56,dark)
        box(spec.tip-.44,spec.width+.12,spec.depth+.18,.48,dark)
        return
    end
    local function partDetail(asset,z,d,h,tint)
        part(o,r.part,asset,r.single or transform(z,d*.01,h*.01),r.material,tint,b,t.family)
    end
    local d,h=r.d,r.h
    if r.single then partDetail(r.body,0,d,h);return end
    if r.caseless then
        -- The G11 cartridge is a solid rectangular block, without a rim.
        partDetail(r.body,-h*.04,d,h*.92,propellant)
        partDetail(r.nose,h*.39,d*.62,h*.22,copper)
        return
    elseif r.shell then
        partDetail(r.body,h*.09,d*.89,h*.82,red)
        partDetail(r.body,-h*.39,d*.93,h*.20,brass)
    elseif r.round then
        partDetail(r.body,-h*.10,d*.94,h*.76,brass)
        partDetail(r.nose,h*.27,d*.91,h*.46,dark)
    else
        local tip=h*(h>5 and .28 or .23)
        partDetail(r.body,-tip*.5,d,h-tip,r.precision and steel or brass)
        partDetail(r.nose,h*.5-tip,d*.86,tip*2,copper)
    end
    partDetail(r.body,-h*.48,d*1.04,h*.04,brass)
end
local function render(t,s,r,b,pose)
    if r.native and not b.fallback then
        if t.roundPlace(t,b.key,s,pose) or not pose then return end
        -- The measured family profile remains usable when the isolated
        -- branch fails validation on an alternate mesh or LOD.
        b.fallback=true
    end
    if not b.root then
        if not pose then return end
        make(t,s,r,b)
    end
    if pose then
        local a,q=b.out.Translation,b.out.Rotation
        a.X,a.Y,a.Z=pose.p.x,pose.p.y,pose.p.z
        q.X,q.Y,q.Z,q.W=pose.q.x,pose.q.y,pose.q.z,pose.q.w
        assert(live(b.root)):K2_SetWorldTransform(b.out,false,{},true)
    end
    if b.shown~=(pose~=nil) then
        b.shown=pose~=nil
        for _,m in ipairs(b) do assert(live(m)):SetVisibility(b.shown,false) end
    end
end
function C.payload(t,b,s,pose)
    if not b.composite then
        local r=t.magazine and {box=true,caseless=true} or profile(t)
        if not r then return end
        r.native=false
        b.composite=r
    end
    if pose and b.pose==pose and pose.sleeping and b.shown then return true end
    b.pose=pose
    render(t,s,b.composite,b,pose)
    return b.shown
end
local function visible(ctx,p)
    local eye=ctx.eyes and ctx.eyes[1]
    if not eye then return true end
    local d=add(p,eye,-1)
    local d2=dot(d,d)
    if d2>300^2 or d2<5^2 then return false end
    if not (eye.yaw and eye.pitch) then return true end
    local y,x=math.rad(eye.yaw),math.rad(eye.pitch)
    local along=math.cos(x)*(d.x*math.cos(y)+d.y*math.sin(y))+d.z*math.sin(x)
    return along>0 and along*along>d2*.04
end
function C.reset(t)
    local r=t.cartridges
    t.cartridges=nil
    if not r then return end
    for _,b in ipairs(r) do
        local token=t[b.key]
        if token and not token.failed then pcall(t.roundDrop,token) end
        t[b.key]=nil
        if b.owner then pcall(function() if live(b.owner) then b.owner:K2_DestroyActor() end end) end
    end
end
local function step(t,ctx,w,eject)
    local r=t.cartridges
    if not r then
        r=profile(t)
        t.cartridges=r or false
        if not r then return end
        r.seq=0
    end
    local s=ctx.s
    r.active=false
    for _,b in ipairs(r) do
        if b.pose then
            b.age=b.age+ctx.dt
            b.pose,b.velocity=M.advance(b.pose,b.velocity,b.spin,ctx.dt)
            if b.age>.96 or b.pose.p.z<ctx.pose.origin.z or not visible(ctx,b.pose.p) then b.pose=nil end
            render(t,s,r,b,b.pose)
            if b.pose then r.active=true end
        end
    end
    if not eject then return end
    local pose,velocity,spin=launch(t,w,r,r.seq%4)
    if not visible(ctx,pose.p) then return end
    local i=1
    if r[1] and r[1].pose and (not r[2] or not r[2].pose or r[2].age>r[1].age) then i=2 end
    r.seq=r.seq+1
    local b=r[i] or {key="extracted"..i}
    r[i]=b
    b.pose,b.velocity,b.spin,b.age=pose,velocity,spin,0
    render(t,s,r,b,pose)
    r.active=true
end
function C.step(t,ctx,w,eject)
    local r=t.cartridges
    if r==false or not (eject or r and r.active) then return end
    local ok,err=pcall(step,t,ctx,w,eject)
    if not ok then
        C.reset(t)
        t.cartridges=false
        print("[RCVR2] VR cartridge hidden "..tostring(err).."\n")
    end
end
return C
