-- VR pose solver. All data are plain palm and mesh transforms, in UE cm.
-- A row belongs to one equipped object only. No UObject references or calls.
local Support={classes={},profiles={}}
local canonical={}
-- VR tuning for the equipped player slots in the two local UFS manifests.
-- Measured socket/bone positions override these relative reach estimates.
local function family(group,token,reach,limit,radius,damping,port,names)
    for name in names:gmatch("%S+") do
        local class="WP_"..name.."_C"
        assert(not Support.classes[class],class)
        Support.classes[class]=true
        canonical[class:lower()]=class
        Support.profiles[class]={group=group,token=token,reach=reach,limit=limit,
            radius=radius,damping=damping,port=port}
    end
end
family("pistol","spare",.47,16,3.4,130,3,"Pistol SigSauer SigSauer_SQUlysses DesertEagle")
family("compact","short",.56,24,3.7,112,4,"SmgUzi IntraTec SterlingMk6")
family("carbine","curved",.53,34,4,91,11,"AKM Hecklerkoch")
family("rear","long",.42,32,4.2,86,-7,"SteyrAUG HKG11")
family("precision","long",.48,43,4.2,71,10,"BarrettM82_Sniper BarrettM82_explosive SniperRifle")
family("heavy","box",.47,39,5.1,62,9,"FnMinimi BrowningM60 HK21")
family("pump","shell",.53,41,4,85,8,"Mossberg ShotgunRemington")
family("automatic","shell",.48,38,4,80,8,"Spas12")
family("bullpup","shell",.39,36,4,87,-3,"MossbergBullpup")
family("launcher","round",.50,35,5.1,72,8,"GrenadeLauncher GrenadeLauncherM79 MM1GL")
family("tube","tube",.50,43,5.6,64,3,"RocketLauncher ATGM")
family("power","cell",.46,34,5.1,74,7,"Cryo")
family("rotary","box",.43,40,5.8,56,4,"Minigun")
-- Grip centres measured on the installed LOD0 meshes. Coordinates are
-- relative to the receiver in the fitted muzzle frame, before user trim.
-- Keep the receiver's collision envelope independent of a narrower grip.
-- The muzzle distance distinguishes these assets from alternate meshes.
local function mount(names,muzzle,x,y,z,radius,axis)
    for name in names:gmatch("%S+") do
        local profile=assert(Support.profiles["WP_"..name.."_C"])
        profile.mount={muzzle=muzzle,x=x,y=y,z=z,radius=radius,axis=axis}
    end
end
mount("Pistol",39.8,23.2,0,9.6,3.4)
mount("SigSauer SigSauer_SQUlysses",19.5,7.8,0,1.8,3.4)
mount("DesertEagle",27.3,8.7,0,1.8,3.4)
mount("SmgUzi",33.2,15.2,0,6.65,4.2)
mount("IntraTec",32.7,22.4,0,7.25,3.7)
mount("SterlingMk6",64.3,26,0,7.45,3.7)
mount("AKM",76.5,28.6,-.1,4.2,3.7)
mount("Hecklerkoch",83.4,30.5,-.1,7.45,4.2)
mount("HKG11",41.2,16.3,0,7.25,4.2)
mount("SteyrAUG",55.5,22.5,1.2,-4.2,3.4,"vertical")
mount("BarrettM82_Sniper BarrettM82_explosive",25,37,-.1,7.55,5.1)
mount("SniperRifle",108,36,-.1,12.3,4.2)
mount("FnMinimi",74.7,34,-.1,5,4.0)
mount("BrowningM60",113.7,34,0,10.05,5.1)
mount("HK21",78.1,32,0,9.95,3.4)
mount("Mossberg",65,31,0,4.4,3.7)
-- The Remington's sliding part spans x=35.7..56.9. Keep the four
-- fingers on its rear half, leaving elbow travel on shorter reaches.
mount("ShotgunRemington",84,43.8,-2.5,5.3,4)
mount("Spas12",88.5,28.5,.1,6.1,4)
mount("MossbergBullpup",78.9,30,0,-4,4.2,"angled")
mount("GrenadeLauncher GrenadeLauncherM79",60.8,28,0,7.6,3.7)
mount("MM1GL",66.2,46.6,-.3,-4.5,4,"vertical")
mount("RocketLauncher",51.9,25.4,0,-8.6,3.4,"vertical")
mount("ATGM",53.1,26,0,-8.6,3.4,"vertical")
mount("Cryo",109.8,34,0,9,4.2,"upper")
mount("Minigun",135.8,24,-.35,-.3,3.4,"upper")
-- Measured moving handle surface, in the same muzzle-aligned frame as
-- mount. A slider's animation pivot can be several cm inside the receiver.
-- These offsets refer to the mesh and are never mirrored between hands.
local function lever(names,x,y,z)
    for name in names:gmatch("%S+") do
        local profile=assert(Support.profiles["WP_"..name.."_C"])
        profile.lever={muzzle=profile.mount.muzzle,x=x,y=y,z=z}
    end
end
lever("AKM",17.05,4.0,5.55)
lever("BarrettM82_Sniper BarrettM82_explosive",25.2,5.2,10.35)
lever("BrowningM60",16.4,8.0,8.4)
lever("HKG11",-14.35,-3.05,7.75)
lever("IntraTec",11.15,-4.1,9.9)
lever("SterlingMk6",4.75,3.4,11.8)
lever("SteyrAUG",17.75,-4.0,10.15)
lever("SmgUzi",11.9,0,12.65)
-- FName preserves the first loaded spelling. In RC, WP_SmgUzi in the
-- manifest was actually reported as WP_SmgUZI_C by the player's inventory.
-- Match only the full identifiers above, never a prefix or enemy variant.
function Support.canonical(id)
    if type(id)=="string" then return canonical[id:lower()] end
    return nil
end
local aliases={__index=function(t,id)
    return rawget(t,Support.canonical(id))
end}
setmetatable(Support.classes,aliases)
setmetatable(Support.profiles,aliases)
local function vec(x,y,z)return {x=x,y=y,z=z} end
local function sub(a,b)return vec(a.x-b.x,a.y-b.y,a.z-b.z)end
local function dot(a,b)return a.x*b.x+a.y*b.y+a.z*b.z end
local function len(a)return math.sqrt(dot(a,a))end
local function inv(q)return {x=-q.x,y=-q.y,z=-q.z,w=q.w}end
local function mul(a,b)
    return {x=a.w*b.x+a.x*b.w+a.y*b.z-a.z*b.y,
        y=a.w*b.y-a.x*b.z+a.y*b.w+a.z*b.x,
        z=a.w*b.z+a.x*b.y-a.y*b.x+a.z*b.w,
        w=a.w*b.w-a.x*b.x-a.y*b.y-a.z*b.z}
end
local function normalized(q)
    local n=math.sqrt(dot(q,q)+q.w*q.w)
    if n>1e-6 and n<1e6 then return {x=q.x/n,y=q.y/n,z=q.z/n,w=q.w/n} end
end
local function blend(a,b,t)
    if not a or t>=1 then return b end
    local s=dot(a,b)+a.w*b.w<0 and -t or t
    local l=1-t
    return normalized({x=l*a.x+s*b.x,y=l*a.y+s*b.y,z=l*a.z+s*b.z,w=l*a.w+s*b.w}) or b
end
-- Taking the inverse of the *entire* socket basis bakes its local roll
-- (including a possible 180 degree flip) into the rendered asset. Keep the
-- forward axis, choose upright by the mesh, and retain the hand offset.
function Support.fit(G,base,socket,kind)
    local q=inv(assert(normalized(socket.q)))
    local up=G.axes(q).up
    local measured=kind=="animated" and normalized(base.q)
    -- Five legacy receivers are authored along +Z with -Y up. The
    -- socket still supplies the live forward axis, even during a swap.
    if G.axes(socket.q).z>.96 then
        up=G.place({p=vec(0,0,0),q=q},{p=vec(0,-1,0),q=q}).p
    elseif measured and math.abs(G.axes(socket.q).y)<.96 then
        local native=G.axes(mul(q,inv(measured))).up
        -- A badly tilted switch montage is a poor reference. Trust the
        -- measured up if local Z is not usable, resolve only the tilt,
        -- and never import a back-facing animation into a Z-up model.
        if up.y*up.y+up.z*up.z<.12 or
            (native.y*up.y+native.z*up.z>.65 and native.y*native.y+native.z*native.z>.8) then
            up=native
        end
    end
    if up.y*up.y+up.z*up.z<.04 then up=G.axes(q) end
    local tilt=math.atan(up.y,up.z)*.5
    local p=base.p
    return {p=vec(p.x,p.y,p.z),q=mul({x=math.sin(tilt),y=0,z=0,w=math.cos(tilt)},q)}
end
local function ready(h)
    return h and h.p and h.q and not h.reserved
end
local function gap(a,b)
    return a and b and len(sub(a,b)) or 0
end
local function snapshot(p)return vec(p.x,p.y,p.z)end
local function clamp(x,lo,hi) return math.max(lo,math.min(hi,x)) end
-- Prefer a measured palm socket in mesh space over a switch animation.
-- Some authored "VRGrip" sockets are forward support points, not handles.
local function gripSocket(p,item,mesh,key)
    local k=p.field(item,key)
    if not (k and mesh.DoesSocketExist and mesh:DoesSocketExist(k)) then return end
    local name=(type(k)=="string" and k or k.to_string and k:to_string() or ""):lower():gsub("%z+$","")
    if name=="none" or name=="root" or name=="weapon_root" then return end
    local t=mesh:GetSocketTransform(k,2)
    local a=t and t.Translation
    if a and a.X*a.X+a.Y*a.Y+a.Z*a.Z<135^2 then
        return {p=vec(a.X,a.Y,a.Z),q={x=0,y=0,z=0,w=1}}
    end
end
-- Enumerate only on equip, never per hand or per tick. No guessed FNames
-- go into UObject calls. All candidate positions are component-space.
local function landmarks(alt,mesh)
    if not (mesh.GetNumBones and mesh.GetBoneName and mesh.GetSocketTransform) then return end
    local count=mesh:GetNumBones()
    if not (count>0 and count<=256) then return end
    local out={}
    alt.bones={}
    for i=0,count-1 do
        local key=mesh:GetBoneName(i)
        local name=key:to_string():lower():gsub("%z+$","")
        if i<32 then alt.bones[i+1]=name end
        local role
        -- Intratec has a MagazineTrigger as well as a trigger. AKM and
        -- HKG11 spell the latter Triger. Never anchor on an end marker.
        if name=="trigger" or name=="triger" or name:match("_trigg?er$") then role="trigger"
        elseif name=="weapon_pompa" then role="fore"
        elseif name=="weapon_loader" and alt.profile.group=="bullpup" then role="fore"
        elseif name:find("pump",1,true) or name:find("forearm",1,true) or name:find("fore_end",1,true)
            or name:find("forend",1,true) or name:find("handguard",1,true) or name:find("foregrip",1,true) then role="fore"
        elseif name:find("grip_l",1,true) or name:find("hand_l",1,true) then role="left"
        elseif name:find("grip_r",1,true) or name=="handle" or name=="weapon_handle"
            or name=="weapon_grip" or name=="hand_r" then role="handle"
        elseif name=="magazine" or name=="weapon_magazine" or name=="mag" or name=="weapon_mag"
            or name=="box" and alt.profile.group=="heavy" then role="mag"
        elseif alt.profile.group=="launcher" and (name=="weapon_ammo" or name=="mm1_tube_bullets")
            or alt.profile.group=="tube" and name=="load" then role="feed" end
        if role and not out[role] then
            local ok,t=pcall(function()return mesh:GetSocketTransform(key,2) end)
            local pt=ok and t and t.Translation
            if pt and pt.X*pt.X+pt.Y*pt.Y+pt.Z*pt.Z<115^2 then
                out[role]={p=vec(pt.X,pt.Y,pt.Z),q={x=0,y=0,z=0,w=1},name=name,key=key}
            end
        end
    end
    return out
end
local function align(alt,G,mesh,rig,kind)
    local ok,marks=pcall(landmarks,alt,mesh)
    marks=ok and marks or {}
    -- On SK_Pistol, cyngiel is behind the magazine. It is the hammer
    -- pin, not the trigger. The magazine is centred in the pistol grip.
    if alt.class:lower()=="wp_pistol_c" and not marks.trigger then marks.handle=marks.mag or marks.handle end
    local fit=alt.fit
    local function contact(side)
        local arm=rig and rig[side]
        if not arm then return end
        if marks.trigger then return G.triggerPivot(arm,side) end
        return G.handleCenter(arm,side)
    end
    local anchor=marks.trigger or marks.handle or alt.handle
    local pad=contact("r")
    if anchor and (marks.trigger or marks.handle or pad) then
        pad=pad or (marks.trigger and vec(13.1,-4,4.4) or vec(8,-3.9,0))
        local pivot=G.place({p=vec(0,0,0),q=fit.q},anchor).p
        local offset=sub(pad,pivot)
        if math.abs(offset.x)<55 and math.abs(offset.y)<12 and math.abs(offset.z)<45 then
            fit.p,alt.gripKey=offset,anchor.name
            -- The mesh is never reflected. Match the opposite hand to
            -- the same physical bone even when the asset is asymmetric.
            local left=contact("l") or vec(pad.x,-pad.y,pad.z)
            alt.leftFit={p=sub(left,pivot),q=fit.q}
            alt.pad,alt.leftPad,alt.landmark=pad,left,anchor.p
        end
    end
    -- The standard portable mesh origin lies inside the grip. A switch
    -- montage, including a loot pickup, is never a rest pose for the hand.
    if not alt.gripKey and pad and not anchor then
        fit.p,alt.gripKey=pad,"palm centre"
        alt.leftFit={p=contact("l") or vec(pad.x,-pad.y,pad.z),q=fit.q}
    end
    local bull=alt.profile.group=="bullpup"
    local a=fit.p
    local plausible=kind=="animated" and a.x>0 and a.x<11 and a.y< -1 and a.z> -3 and a.z<6
    if not alt.gripKey and (bull or not plausible) then
        -- No stock VR handle. Do not copy the sidearm offset from the
        -- avatar's reference pose onto this receiver.
        if alt.pistol then fit.p,alt.gripKey=vec(8.33,-3.88,1.85),"pistol palm"
        elseif bull then fit.p,alt.gripKey=vec(3.6,-3.9,1.5),"bullpup palm"
        else fit.p,alt.gripKey=vec(4.5,-3.9,1.8),"long palm" end
    end
    local second=marks.fore or marks.left
    if second then
        local a=G.place(fit,second).p
        if a.x>14 and a.x<75 and math.abs(a.y)<10 and math.abs(a.z)<14 then
            alt.forward,alt.anchor,alt.contact=a.x,second.name,a
            if second.name:find("pump",1,true) or second.name=="weapon_loader" or second.name=="weapon_pompa" then
                alt.slideKey,alt.slideAxis=second.key,G.axes(inv(fit.q))
            end
        end
    end
    if marks.mag and not alt.shotgun then
        local m=G.place(fit,marks.mag).p
        local sideFeed=alt.class:lower()=="wp_sterlingmk6_c" or marks.mag.name=="box"
        if m.x>=-18 and m.x<=45 and math.abs(m.z)<18 and math.abs(m.y)<(sideFeed and 18 or 10) then
            alt.port,alt.magKey,alt.magPoint=m.x,marks.mag.key,m
        end
    end
    if marks.feed then
        local m=G.place(fit,marks.feed).p
        if math.abs(m.x)<55 and math.abs(m.y)<13 and math.abs(m.z)<21 then
            alt.feedKey,alt.magPoint,alt.port=marks.feed.name,m,m.x
        end
    end
end
-- Only move an identified part on the mod's temporary world component.
-- Reuse its original transform, so repeated gestures never accumulate drift.
function Support.animate(alt,object)
    if not alt.slideKey or alt.slideError then return end
    local amount=alt.shift or 0
    if amount==(alt.applied or 0) then return end
    local ok,err=pcall(function()
        if not alt.slide then
            local t=object:GetBoneTransformByName(alt.slideKey,1)
            local a=t.Translation
            alt.slide,alt.rest=t,vec(a.X,a.Y,a.Z)
        end
        local a,b,u=alt.slide.Translation,alt.rest,alt.slideAxis
        a.X,a.Y,a.Z=b.x-amount*u.x,b.y-amount*u.y,b.z-amount*u.z
        object:SetBoneTransformByName(alt.slideKey,alt.slide,1)
        alt.applied=amount
    end)
    if not ok then alt.slideError=tostring(err) end
end
function Support.bind(alt,G,p,item,mesh,class,rig,kind)
    local profile=assert(Support.profiles[class])
    alt.class,alt.profile,alt.shotgun=class,profile,profile.token=="shell"
    alt.port,alt.pistol=profile.port,profile.group=="pistol"
    alt.detachable=profile.token=="spare" or profile.token=="long" or profile.token=="short"
        or profile.token=="curved" or profile.token=="box"
    alt.remaining=2
    local fit=alt.fit
    local point=fit.p
    -- Bound the initial offset. A hand on the animated source can still
    -- be at the hip during the first equipped frame.
    point.x=clamp(point.x,-5,13)
    point.y=clamp(point.y,-6,3)
    point.z=clamp(point.z,-4,7)
    for _,key in ipairs({"VRGripSocketName","VRSocketName"}) do
        local ok,s=pcall(gripSocket,p,item,mesh,key)
        if ok and s then
            local pt=G.place(fit,s).p
            if pt.x>14 and pt.x<80 and math.abs(pt.y)<15 and math.abs(pt.z)<20 then
                alt.forward,alt.anchor,alt.raw=pt.x,key,s
            elseif not alt.gripKey and len(pt)<14 then
                s.name=key
                alt.handle=s
                fit.p=vec(point.x-pt.x,point.y-pt.y,point.z+2-pt.z)
                alt.gripKey=key
            end
        end
    end
    align(alt,G,mesh,rig,kind)
    local mount=profile.mount
    local pump=alt.anchor=="weapon_loader" or alt.anchor=="weapon_pompa"
    if mount and not alt.raw and (not alt.contact or pump) and rig and alt.socket
        and math.abs(len(alt.socket.p)-mount.muzzle)<1.1 then
        -- A pump's pivot may lie close to its top edge. Keep its bone
        -- for animation while gripping the middle of the visible part.
        local origin=fit.p
        alt.forward=origin.x+mount.x
        alt.contact=vec(alt.forward,origin.y+mount.y,origin.z+mount.z)
        alt.anchor=alt.anchor or "mesh"
        alt.axis=mount.axis
        if mount.radius~=profile.radius then
            alt.profile=setmetatable({radius=mount.radius,hullRadius=profile.radius},{__index=profile})
        end
    end
    alt.forePose=G.foreStyle(alt.profile.radius)
    if rig then
        local r=alt.profile.radius
        alt.pads={l=G.foreCenter(rig.l,"l",r),r=G.foreCenter(rig.r,"r",r)}
    end
    if alt.raw and not alt.contact then
        alt.contact=G.place(fit,alt.raw).p
        alt.forward=alt.contact.x
    end
    -- Both Barrett variants have an aiming socket inside the receiver.
    -- Their separate TrueMuzzle spans the physical barrel. Keep the
    -- game's aiming socket untouched for the actual shot.
    local tip=G.place(fit,alt.socket).p
    if class:lower():find("^wp_barrettm82_") and tip.x<60 and mesh.DoesSocketExist then
        local ok,front=pcall(function()
            local strings=uevr.api:find_uobject("Class /Script/Engine.KismetStringLibrary"):get_class_default_object()
            local key=strings:Conv_StringToName("TrueMuzzle")
            if not mesh:DoesSocketExist(key) then return end
            local v=mesh:GetSocketTransform(key,2).Translation
            return G.place(fit,{p=vec(v.X,v.Y,v.Z),q=fit.q}).p
        end)
        if ok and front and front.x>85 and front.x<145 and math.abs(front.y)<9 and math.abs(front.z)<18 then
            tip=front
        end
    end
    -- If the Barrett's TrueMuzzle query is unavailable, the authored aim
    -- socket can lie behind a verified, physically present handguard.
    local minimum=alt.anchor=="mesh" and alt.forward+2 or 18
    local reach=clamp(tip.x,math.max(minimum,alt.shotgun and 50 or 18),140)
    local off=clamp(tip.y,-4,4)
    local low=profile.group=="rotary" or profile.group=="power"
    local height=clamp(tip.z,low and -16 or 3,alt.pad and 17 or 14)
    alt.span=reach
    local forward=math.min(profile.limit,reach*profile.reach)
    alt.forward=clamp(alt.forward or forward,alt.pistol and 12 or 15,reach-2)
    alt.contact=alt.contact or vec(alt.forward,off,alt.pistol and 0 or height-4)
    alt.contact.x=alt.forward
    alt.anchor=alt.anchor or "fore-end"
    local radius=p.field(item,"VRGripCollisionRadius")
    alt.radius=type(radius)=="number" and clamp(radius+12,18,24) or 20
    alt.volume={centre=off,range=reach+19,rear=-32,
        {x0= -5,x1=reach,y=3.0,z0=height-4,z1=height+3.3},
        {x0= -3,x1=11,y=2.7,z0=math.min(-5,height-2),z1=math.max(4,height)},
        {x0=12,x1=math.min(reach,alt.forward+14),y=3.3,z0=height-6,z1=height-2}}
    if not alt.pistol and (alt.shotgun or reach>=50) then
        alt.volume[4]={x0= -24,x1= -4,y=3.1,z0=height-6,z1=height+2}
    end
    alt.nodes={}
    for i=0,6 do alt.nodes[i+1]={x=i*reach/6,y=off,z=height,r=4} end
    if alt.volume[4] then alt.nodes[8]={x=-16,y=off,z=height-2,r=4} end
    -- Dense, overlapping support spheres used only after a negative test
    -- on the whole model. Include the rear, the grip and the measured tip.
    local r=profile.radius
    local count=math.ceil(reach/(r*1.52))
    local hull={}
    for i=0,count do
        local t=i/count
        hull[#hull+1]={x=reach*t,y=off+(tip.y-off)*t,z=height+(tip.z-height)*t,r=r,name="body"}
    end
    if alt.volume[4] then
        for i=1,4 do hull[#hull+1]={x=-i*5.5,y=off,z=height-2,r=r,name="rear"} end
    end
    hull[#hull+1]={x=2,y=off,z=-2,r=4,name="handle"}
    alt.hull=hull
end
function Support.drop(alt,dt,main)
    if main.grip then alt.taken=true;alt.remaining=0;return false end
    alt.remaining=math.max(0,(alt.remaining or 2)-dt)
    return alt.taken or alt.remaining<.00001
end
local function handFit(alt,G,id,trim)
    local fit=alt.fit
    if id=="l" then fit=alt.leftFit or {q=fit.q,p=vec(fit.p.x,-fit.p.y,fit.p.z)} end
    return G.trim(fit,trim)
end
function Support.world(alt,G,pose,id,trim)
    return G.place(pose,handFit(alt,G,id,trim))
end
-- The palm faces inward on vertical handles and down on top handles.
-- Local Z always runs along the actual part that the fingers encircle.
local upright={x=0,y=0,z=0,w=1}
local angled={x=0,y=math.sin(.125),z=0,w=math.cos(.125)}
local under={l={x=.5,y=.5,z=.5,w=.5},r={x=-.5,y=.5,z=-.5,w=.5}}
local upper={l={x=-.5,y=-.5,z=.5,w=.5},r={x=.5,y=-.5,z=-.5,w=.5}}
-- Place the incoming palm on the existing receiver before changing
-- ownership. Reversing the fitted transform preserves its world pose
-- even when the mesh has a noncentral pivot or the player adjusted it.
local origin={p=vec(0,0,0),q=upright}
function Support.receive(alt,G,world,id,trim)
    return G.place(world,G.relative(handFit(alt,G,id,trim),origin))
end
-- A sidearm rests on the open heel of the other hand. Measure the floor
-- plate of the seated model, including its feed angle. The old fore-end
-- target was ahead of the guard and rotated the muzzle down on a brace.
function Support.floorplate(alt,G,frame,spec)
    local point,axis=vec(5.65,-3.9,-8.25),upright
    if frame and spec and spec.tip then
        local seat=G.place(alt.fit,frame)
        local bottom=G.place(seat,{p=vec(0,0,-spec.tip),q=upright})
        local p=bottom.p
        if p.x>1 and p.x<12 and math.abs(p.y)<8 and p.z< -4 and p.z> -14 and G.axes(bottom.q).up.z>.85 then
            point,axis=p,bottom.q
        end
    end
    alt.cup={p=point,l=mul(axis,under.l),r=mul(axis,under.r)}
    alt.pads={l=vec(4.5,2.7,-1.05),r=vec(4.5,-2.7,-1.05)}
    alt.forePose="cup"
    alt.dock=nil
end
-- The palm centre sits below and beside the barrel. Steering directly
-- along the line between the two controller origins introduces yaw, even
-- if the player already has their hands exactly on the model. Cache the
-- same palm offset for both the aiming calculation and the visible hand.
local function gripFrame(alt,G,id,trim)
    local shift=alt.shotgun and alt.shift or 0
    local dock=alt.dock
    if dock and dock.side==id and dock.shift==shift and dock.trim==trim and
        (not trim or dock.pitch==trim.pitch and dock.roll==trim.roll and dock.yaw==trim.yaw
            and dock.x==trim.x and dock.y==trim.y and dock.z==trim.z) then return dock end
    -- Place the closing pads around the fore-end. The palm centre belongs
    -- below the contact, with the index edge forward and thumb on the inside.
    local left=id=="l"
    local sign=left and 1 or -1
    local cup=alt.cup
    local orient=cup and cup[id] or alt.axis=="vertical" and upright or alt.axis=="angled" and angled
        or alt.axis=="upper" and upper[id] or under[id]
    local a=cup and cup.p or alt.contact
    local centreline=cup and a or vec(alt.forward-shift,a.y,a.z)
    if not left then
        local p=alt.fit.p
        local q=alt.leftFit and alt.leftFit.p or vec(p.x,-p.y,p.z)
        centreline=vec(centreline.x+q.x-p.x,a.y+q.y-p.y,a.z+q.z-p.z)
    end
    local goal=G.trim({p=centreline,q=orient},trim)
    local radius=alt.profile and alt.profile.radius or 4
    local grip=alt.pads and alt.pads[id] or vec(3,sign*radius,0)
    local wrist=G.place(goal,{p=vec(-grip.x,-grip.y,-grip.z),q=upright}).p
    local d=len(wrist)
    dock={side=id,shift=shift,trim=trim,goal=goal,pad={p=grip,q=upright},reach=d}
    if d>8 and wrist.x>5 then dock.axis={p=vec(wrist.x/d,wrist.y/d,wrist.z/d),q=upright} end
    if trim then
        dock.pitch,dock.roll,dock.yaw=trim.pitch,trim.roll,trim.yaw
        dock.x,dock.y,dock.z=trim.x,trim.y,trim.z
    end
    alt.dock=dock
    return dock
end
function Support.target(alt,G,hand,pose,id,dt,trim)
    local dock=gripFrame(alt,G,id,trim)
    local goal=G.place(pose,dock.goal)
    if alt.blendSide~=id then alt.blend,alt.blendSide=0,id end
    alt.blend=math.min(1,(alt.blend or 0)+(dt or .1)/.085)
    local t=alt.blend^2*(3-2*alt.blend)
    -- Interpolate the actual contact of the fingers. Blending palm origins
    -- instead lets the hand swing through the receiver during wrist roll.
    local q=blend(hand.q,goal.q,t)
    local localPad=dock.pad
    local pad=G.place({p=vec(0,0,0),q=q},localPad).p
    local centre=sub(goal.p,pad)
    if t<1 then
        local start=G.place(hand,localPad).p
        centre.x=centre.x+(start.x-goal.p.x)*(1-t)
        centre.y=centre.y+(start.y-goal.p.y)*(1-t)
        centre.z=centre.z+(start.z-goal.p.z)*(1-t)
    end
    return centre,G.axes(q)
end
local function assist(row,G,dt,main,off,id,blocked,lo,hi,radius,mount,trim)
    local other=id=="r" and "l" or "r"
    local q=main.q
    if blocked or not (dt>=.001 and dt<=.055) or not ready(main) or row.basis~=id or gap(main.p,row.prev)>48 then
        row.held,row.turn,row.tail,row.seek,row.prevOff=nil,nil,nil,nil,nil
        row.basis=id
        row.prev=snapshot(main.p)
        row.prevGrip=blocked and not not (off and off.grip) or false
        if blocked or not (dt>=.001 and dt<=.055) or not ready(main) then return q end
    end
    row.prev=snapshot(main.p)
    local latched=row.held
    local gripping=off and off.grip
    if gripping and not row.prevGrip then row.seek=.18 end
    row.prevGrip=not not gripping
    local ok=gripping and main.grip and ready(off) and not off.sceneBlocked and not off.busy
        and not off.gesture and (row.portable or (off.index or 0)<.55) and gap(off.p,row.prevOff)<48
    row.prevOff=ready(off) and snapshot(off.p) or nil
    if not ok then row.seek=nil end
    row.held=nil
    if ok and (latched or row.seek or row.portable or row.cupping) then
        local v=sub(off.p,main.p)
        local d=len(v)
        local dock=mount and mount.pads and not row.cup and gripFrame(mount,G,other,trim)
        local f=dock and dock.axis and G.place({p=origin.p,q=q},dock.axis).p or G.axes(main.q)
        local along=dot(f,v)
        -- The inner band is reserved for a hand-off. Acquire near the axis
        -- but allow the supporting wrist to guide the mesh after capture.
        if row.cup then
            -- A brace stabilises the firing wrist. Its position below the
            -- floor plate is not a second point on the line of fire.
            if row.cupping then row.held=other end
        elseif d>=12 and (not dock or math.abs(d-dock.reach)<36) and ((latched and d<=hi+5 and along>.20*d)
            or (d>=lo and d<=hi and along>=(row.portable and .42 or .66)*d and d*d-along*along<=radius*radius)) then
            -- A pump is a sliding joint, not an aiming pivot. Rotating
            -- the receiver from its own stroke changes the measured
            -- travel and can fire a sound even with the off-hand still.
            if mount and mount.shotgun and mount.staged then
                row.held,row.turn,row.tail=other,nil,nil
            else
                local qSwing=normalized({x=f.y*v.z-f.z*v.y,y=f.z*v.x-f.x*v.z,z=f.x*v.y-f.y*v.x,w=d+along})
                if qSwing then
                    q=mul(qSwing,main.q)
                    row.held=other
                    row.tail=.14
                end
            end
        end
        if row.seek then row.seek=row.seek>dt and row.seek-dt or nil end
    end
    if row.held or row.tail then
        -- Use shortest-arc interpolation and an exponential response. One
        -- damping step per pose, independent of how often the pad is polled.
        q=blend(row.turn or main.q,q,1-math.exp(-dt*38))
        if not row.held then row.tail=row.tail>dt and row.tail-dt or nil end
    end
    row.turn=q
    return q,row.held
end
function Support.pistol(G,rig,fit,frame,spec)
    local row={fit=fit}
    Support.floorplate(row,G,frame,spec)
    return row
end
local function cupZone(row,G,main,off)
    if not (row.cup and ready(main) and ready(off) and off.grip and main.grip) then return false end
    local p=G.relative(main,off).p
    local d=dot(p,p)
    if row.held then return d<27^2 and p.z<6 and p.x> -12 end
    -- Reserve same-height contact right at the grip for a direct pass.
    -- Also accept the old forward approach under the guard.
    return d<25^2 and p.x>=-6 and math.abs(p.y)<19 and
        (p.z< -3 and p.z> -22 or p.x>=11 and p.z<7)
end
function Support.brace(row,G,dt,main,off,id,blocked)
    row.cupping=cupZone(row,G,main,off)
    local q,other=assist(row,G,dt,main,off,id,blocked,13,24,11)
    if not other then row.blend=nil end
    return q,other
end
local function palm(a,b,id)
    if id=="l" then return a,b end
    return b,a
end
-- The inventory object stays in the last chosen hand while the user
-- relaxes their Grip. A new nearby press transfers ownership, a distant
-- unrelated press cannot steal it. Do not retain pose history across warps.
function Support.step(alt,G,dt,a,b,trim,blocked)
    local row=alt.support
    if not row then row={};alt.support=row end
    local l,r=ready(a),ready(b)
    local id=alt.primary
    if not id then id=l and a.grip and not (r and b.grip) and "l" or "r" end
    local main,off=palm(a,b,id)
    if not ready(main) and ready(off) then
        id=id=="l" and "r" or "l"
        main,off=off,main
        row.world=nil
    end
    local frozen=blocked or not ready(main) or not (dt>=.001 and dt<=.055)
    local newGrip=off and off.grip and not (id=="r" and row.l or id=="l" and row.r)
    row.cup=alt.cup
    row.cupping=cupZone(row,G,main,off)
    local nest=row.primaryGrip and not main.grip and off and off.grip and row.held
    local nearby=not frozen and not alt.staged and ready(off) and not off.sceneBlocked and not off.busy and not off.gesture and not row.cupping
        and not main.sceneBlocked and not main.gesture and (off.index or 0)<.55
        and gap(main.p,off.p)<(nest and 18 or 12)
    if nearby and alt.primary and (newGrip or (row.primaryGrip and not main.grip and off.grip)) then
        id=id=="l" and "r" or "l"
        main,off=off,main
    end
    row.l,row.r,row.primaryGrip=a and a.grip,b and b.grip,main and main.grip
    local switched=alt.primary and id~=alt.primary
    alt.primary=id
    if frozen then
        alt.support={l=row.l,r=row.r}
        alt.assist,alt.blend,alt.receiving=nil,nil,nil
        return nil,nil,nil,main
    end
    local fit=alt.fit
    if not row.length then
        row.length=math.max(25,math.min(72,len(G.place(fit,alt.socket).p)+12))
    end
    row.portable=alt.volume~=nil
    local hi=alt.span and math.min(88,alt.span+10) or row.length
    if alt.profile then hi=math.min(hi,alt.forward+(alt.pistol and 10 or 18)) end
    local q,second=assist(row,G,dt,main,off,id,switched or row.pass~=nil,row.portable and 12 or 16,
        hi,alt.radius or 14,alt,trim)
    -- Keep the anchor at the measured palm. A short rotational filter
    -- damps only small one-handed jitter, never smear a tracking jump.
    if row.rotation and not second and not row.tail and not switched
        and math.abs(dot(q,row.rotation)+q.w*row.rotation.w)>.92 then
        q=blend(row.rotation,q,1-math.exp(-dt*(alt.profile and alt.profile.damping or 115)))
    end
    local prior=row.world
    alt.receiving=nil
    if switched and alt.profile and prior and alt.asset then
        local start=Support.receive(alt,G,prior,id,trim)
        if gap(start.p,main.p)<31 then row.pass={age=0,from=start} end
    end
    local pos=main.p
    if row.pass then
        local pass=row.pass
        pass.age=pass.age+dt
        if pass.age>=.105 or gap(pass.from.p,main.p)>36 or main.sceneBlocked or not main.grip then
            row.pass=nil
        else
            local u=pass.age/.105
            local t=u*u*(3-2*u)
            local d=sub(pos,pass.from.p)
            local p=pass.from.p
            pos=vec(p.x+d.x*t,p.y+d.y*t,p.z+d.z*t)
            q=blend(pass.from.q,q,t)
            alt.receiving=t
        end
    end
    row.rotation=q
    local pose={p=pos,q=q}
    local world=Support.world(alt,G,pose,id,trim)
    if not alt.profile and switched and prior and gap(prior.p,world.p)<44 then row.transfer=.12 end
    if not alt.profile and prior and row.transfer and gap(prior.p,world.p)<(row.recovered and 100 or 44) then
        local t=1-math.exp(-dt*(row.recovered and 28 or 45))
        local v=sub(world.p,prior.p)
        world.p=vec(prior.p.x+t*v.x,prior.p.y+t*v.y,prior.p.z+t*v.z)
        world.q=blend(prior.q,world.q,t)
        row.transfer=row.transfer>dt and row.transfer-dt or nil
    elseif not alt.profile then row.transfer,row.recovered=nil,nil end
    alt.assist=second
    row.world=world
    return world,id,second,pose
end
return Support
