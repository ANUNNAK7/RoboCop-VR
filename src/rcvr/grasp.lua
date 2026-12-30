-- Coordinate frames of the virtual palm, avatar socket and rendered prop.
local Grasp={}
local function v(x,y,z) return {x=x,y=y,z=z} end
local function sub(a,b) return v(a.x-b.x,a.y-b.y,a.z-b.z) end
local function add(a,b) return v(a.x+b.x,a.y+b.y,a.z+b.z) end
local function times(a,s) return v(a.x*s,a.y*s,a.z*s) end
local function dot(a,b) return a.x*b.x+a.y*b.y+a.z*b.z end
local function unit(a)
    local n=math.sqrt(dot(a,a))
    if n>1e-5 and n<1e6 then return times(a,1/n) end
end
local function cross(a,b)
    return v(a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x)
end
local function inv(q) return {x=-q.x,y=-q.y,z=-q.z,w=q.w} end
local function mul(a,b)
    return {x=a.w*b.x+a.x*b.w+a.y*b.z-a.z*b.y,
            y=a.w*b.y-a.x*b.z+a.y*b.w+a.z*b.x,
            z=a.w*b.z+a.x*b.y-a.y*b.x+a.z*b.w,
            w=a.w*b.w-a.x*b.x-a.y*b.y-a.z*b.z}
end
-- Same grouping as p + (u * q.w + cross(q,u)) * 2, u=cross(q,p).
-- Carry intermediate vectors in registers: poses and contact pads escape
-- this call and must remain independent across hands and successive ticks.
local function rotated(q,x,y,z)
    local qx,qy,qz,w=q.x,q.y,q.z,q.w
    local ux,uy,uz=qy*z-qz*y,qz*x-qx*z,qx*y-qy*x
    return x+(ux*w+(qy*uz-qz*uy))*2,
           y+(uy*w+(qz*ux-qx*uz))*2,
           z+(uz*w+(qx*uy-qy*ux))*2
end
local function rotate(q,p) return v(rotated(q,p.x,p.y,p.z)) end
local function spin(axis,t)
    local z=times(axis,math.sin(t/2))
    z.w=math.cos(t/2)
    return z
end
local function basis(f,up)
    local x=assert(unit(f),"Missing forward")
    local y=assert(unit(cross(up,x)),"Bad thumb edge")
    local z=cross(x,y)
    local tr=x.x+y.y+z.z
    local a,b,c,d
    if tr>0 then
        a,b,c,d=y.z-z.y,z.x-x.z,x.y-y.x,1+tr
    elseif x.x>y.y and x.x>z.z then
        a,b,c,d=1+x.x-y.y-z.z,y.x+x.y,z.x+x.z,y.z-z.y
    elseif y.y>z.z then
        a,b,c,d=x.y+y.x,1+y.y-x.x-z.z,z.y+y.z,z.x-x.z
    else
        a,b,c,d=x.z+z.x,y.z+z.y,1+z.z-x.x-y.y,x.y-y.x
    end
    local n=math.sqrt(a*a+b*b+c*c+d*d)
    return {x=a/n,y=b/n,z=c/n,w=d/n}
end
function Grasp.axes(q)
    local f=v(rotated(q,1,0,0))
    f.up=v(rotated(q,0,0,1))
    return f
end
-- Classify once in the receiver frame. Never change grip mid-stroke
-- when the leading wrist rolls or the hand crosses the centre line.
function Grasp.rackStyle(d,free,grip,leverFace)
    if leverFace==1 or leverFace==-1 then
        return grip and "fist" or "pinch",leverFace
    end
    local y,z=d.y,d.z
    local face=free=="l" and -1 or 1
    -- A centred draw from the main palm can already be 3.88 cm off
    -- the bore axis on the fitted Auto-9. Preserve a clear top zone.
    if math.abs(y)>=4.5 and math.abs(y)>math.max(1.3*z,-.85*z) then
        return "side",y<0 and -1 or 1
    end
    if z< -5 then return "under",face end
    return "over",face
end
Grasp.slideTravel=6.7
-- Palm pose relative to the moving top handle. The forefinger crosses
-- the far lip and the thumb stays on the near side, as on the Auto-9.
local function overhand(sign)
    -- The avatar's middle knuckle is almost ten cm beyond palm_world.
    -- Straddle the slide with the thumb on the near face.
    local y,r=math.rad(sign*43),math.rad(-sign*45)
    return {p=v(0,-sign*5.45,4.45),
        q={x=math.cos(y)*math.sin(r),y=math.sin(y)*math.sin(r),
           z=math.sin(y)*math.cos(r),w=math.cos(y)*math.cos(r)}}
end
-- Align the working fingertip pair, not the wrist, to the contact. On
-- the far side the wrist approaches from above with the palm inverted.
-- Compute the transforms once. No skeleton or UObject reads on a pull.
local rackPads={
    side={x=9.9,y=7.15,z=2.3,out=3.65,tilt=9},
    under={x=9.1,y=7.1,z=2.0,out=3.65,tilt=-37},
    pinch={x=8.50,y=6.9,z=3.1,out=.68,tilt=6},
    fist={x=9.15,y=6.35,z=1.48,out=.68,tilt=16}
}
local topGrips={l=overhand(1),r=overhand(-1)}
local rackGrips={l={},r={}}
for side,bank in pairs(rackGrips) do
    local s=side=="l" and 1 or -1
    for role,pt in pairs(rackPads) do
        local variants={}
        bank[role]=variants
        for face=-1,1,2 do
            local across=s==face
            local tilt=spin(v(0,1,0),math.rad(across and 40 or pt.tilt))
            local q=across and mul(tilt,spin(v(1,0,0),s*math.pi)) or tilt
            variants[face]={q=q,p=sub(v(0,face*pt.out,0),rotate(q,v(pt.x,s*pt.y,pt.z)))}
        end
    end
end
function Grasp.topGrip(side,style,face)
    local pair=rackGrips[side][style]
    return pair and pair[face] or topGrips[side]
end
-- Match the model's dimensions while seated, carried and resuming after
-- a pause. The contact is on the leading edge, so a change of magazine
-- length never shifts the fingers or makes a wide drum pass through them.
local pockets={l={},r={}}
local function pocket(key,x,y,z,gesture)
    local q={x=0,y=0,z=0,w=1}
    pockets.l[key]={p=v(x,y,z),q=q,gesture=gesture}
    pockets.r[key]={p=v(x,-y,z),q=q,gesture=gesture}
end
function Grasp.foreStyle(radius)
    if radius>=5.45 then return "foreTube" end
    return radius<4 and "foreSlim" or radius>=5 and "foreHeavy" or "fore"
end
local function foreX(x,radius)
    return x-math.max(3.55,.65*radius+.88)
end
local function sizePocket(key,token,w,d,h)
    if token=="round" or token=="tube" or token=="cell" then
        -- Cylinder centre in the cradle formed by the three middle
        -- pads and the opposing thumb. Avoid using the box's corner.
        if d<4.9 then pocket(key,6.70,5.02,.7,"fore")
        elseif d<5.7 then pocket(key,6.47,4.46,.4,"fore")
        elseif d<7 then pocket(key,6.26,6.38,.4,"foreHeavy")
        elseif d<8.2 then pocket(key,5.70,6.60,.4,"foreTube")
        else pocket(key,5.56,6.42,.4,"foreTube") end
    elseif w<=5.5 and d<=3.35 then
        -- Thumb presses the far face; the narrow HKG11 feed is held
        -- farther from the palm to keep that face against the thumb.
        local x=9.65-w*.5-math.max(0,d-2.65)*.39
        pocket(key,x,5.16-.425*d+(d<1.6 and .13 or 0),.8,"magazine")
    else
        -- Wide magazines and drums rest against the opposed thumb.
        -- The last two links wrap the corner instead of crossing the box.
        if h and h<10 then pocket(key,9.88-w*.5,3.88+d*.5,0,"crate")
        else pocket(key,9.72-w*.5,3.98+d*.5,.6,"crate") end
    end
end
sizePocket("spare","spare",4.1,2.4)
sizePocket("short","short",3.8,2.4)
sizePocket("long","long",6.6,3)
sizePocket("curved","curved",6.1,2.8)
sizePocket("box","box",10,7)
sizePocket("round","round",4.6,4.6)
sizePocket("tube","tube",5.3,5.3)
sizePocket("cell","cell",6,6)
-- The Auto-9 is held at its own 15-degree feed angle, with the index
-- wrapped around the forward edge. This is the centre, not the pivot.
pocket("WP_BerettaAuto9_C",8.57,3.94,.66,"carry")
function Grasp.reloadPocket(side,token,class,dimensions)
    local bank=pockets[side]
    if not bank then return end
    if class and not bank[class] then
        local row=dimensions or Grasp.reloadDimensions and Grasp.reloadDimensions(class)
        if row and row.width and row.depth and row.width>0 and row.depth>0 then
            sizePocket(class,token,row.width,row.depth,row.length)
        end
    end
    return bank[class] or bank[token] or bank.spare
end
function Grasp.hand(arm,down)
    return {p=arm.palm_world,q=basis(arm.axes,arm.axes.up),grip=down}
end
function Grasp.place(frame,localPose)
    local p,a=localPose.p,frame.p
    local x,y,z=rotated(frame.q,p.x,p.y,p.z)
    return {p=v(a.x+x,a.y+y,a.z+z),q=mul(frame.q,localPose.q)}
end
function Grasp.relative(frame,obj)
    local q,p,a=inv(frame.q),obj.p,frame.p
    return {p=v(rotated(q,p.x-a.x,p.y-a.y,p.z-a.z)),q=mul(q,obj.q)}
end
local function palm(wrist,middle,index,pinky)
    local f=assert(unit(sub(middle,wrist)))
    return {p=add(wrist,times(f,4)),q=basis(f,sub(index,pinky))}
end
local function point(a) return v(a.X,a.Y,a.Z) end
local function transform(t)
    local p,q=t.Translation,t.Rotation
    return {p=point(p),q={x=q.X,y=q.Y,z=q.Z,w=q.W}}
end
local function valid(t)
    local n=dot(t.q,t.q)+t.q.w*t.q.w
    return n>.998 and n<1.002 and dot(t.p,t.p)<=32^2
end
local function fitNative(rig,native)
    local function socket(name)
        return point(rig.source:GetSocketLocation(assert(rig.keys[name])))
    end
    local hand=palm(socket("hand_r"),socket("middle_01_r"),socket("index_01_r"),socket("pinky_01_r"))
    local model=transform(native:K2_GetComponentToWorld())
    return Grasp.relative(hand,model)
end
local function fitReference(rig)
    local arm=rig.r
    local f=assert(unit(sub(arm.finger.p,arm.hand.p)))
    local hand={p=add(arm.hand.p,times(f,4)),q=basis(f,arm.edge)}
    return Grasp.relative(hand,assert(rig.socket))
end
function Grasp.fit(rig,native)
    if native then
        local ok,offset=pcall(fitNative,rig,native)
        if ok and valid(offset) then return offset,"animated" end
    end
    local ok,offset=pcall(fitReference,rig)
    if ok and valid(offset) then return offset,"avatar" end
    return {p=v(0,0,0),q={x=0,y=0,z=0,w=1}},"origin"
end
-- The 12-bone first-person asset uses local +Y as forward, +Z as up.
-- An animated hand may be partway through an idle or switch montage.
-- Keep the measured palm offset but never bake that transient turn into the grip.
function Grasp.equippedFit(rig)
    local ref=Grasp.fit(rig,nil)
    local p=ref.p
    if p.x<2 or p.x>14 or math.abs(p.y)>8 or math.abs(p.z)>8 then p=v(8.3,-4.37,2.87) end
    -- Measured from the first-person hand and item in the Courthouse.
    if math.abs(p.x-8.30)<.25 and math.abs(p.y+4.37)<.25 then p=v(8.33,-3.88,1.85) end
    return {p=p,q=spin(v(0,0,1),-math.pi/2)},"FPP"
end
function Grasp.trim(base,t)
    if not t then return base end
    local q=mul(spin(v(0,0,1),math.rad(t.yaw or 0)),mul(
        spin(v(0,1,0),math.rad(t.pitch or 0)),spin(v(1,0,0),math.rad(t.roll or 0))))
    return Grasp.place({q=q,p=v(t.x or 0,t.y or 0,t.z or 0)},base)
end
-- Directions in palm space (inward, elevation), in degrees. First two
-- links measured on the local game's animated hand at the Courthouse.
-- The short terminal link is estimated. Mirror only the inward axis.
local wrapAngles={
    middle={{64,-1},{108,0},{143,0}},
    ring={{74,0},{110,1},{146,1}},
    pinky={{72,2},{104,2},{140,2}},
    thumb={{55,20},{27,-8},{17,-15}},
    -- Rest the index on the front of the trigger. The idle game pose
    -- extends the fingertip more than three centimetres past it.
    index={{17,-2},{54,-1},{83,0}},
    pressed={{28,-2},{68,-1},{98,0}}
}
-- Fore-end axis runs along palm +Z. Fitted to the Courthouse knuckles
-- and phalanx lengths, with the two distal links following the surface
-- at nominal radii 3.6 / 4.1 / 5.3 cm. The thumb wraps the opposite side.
local supportAngles={
    -- Cradle the magazine floor plate. Fingers clear the trigger hand,
    -- thumb lies on the outer edge instead of crossing the slide.
    cup={
        middle={{49,-1},{76,-2},{101,-3}}, ring={{47,1},{77,1},{108,2}},
        pinky={{37,4},{69,5},{103,5}}, index={{48,-3},{73,-3},{92,-2}},
        thumb={{90,18},{96,20},{105,20}}
    },
    side={
        middle={{38,1},{84,0},{131,0}}, ring={{46,1},{91,1},{137,2}},
        pinky={{51,3},{98,3},{146,4}}, index={{41,-4},{91,-3},{136,-3}},
        thumb={{56,13},{39,12},{15,7}}
    },
    under={
        middle={{56,1},{94,0},{134,0}}, ring={{54,2},{103,2},{139,3}},
        pinky={{54,5},{95,5},{132,6}}, index={{55,-5},{102,-4},{142,-3}},
        thumb={{54,10},{47,14},{26,15}}
    },
    -- Opposed index/thumb for a short lug, or a full wrap with the lug
    -- projecting between index and middle when the player closes Grip.
    pinch={
        index={{54,-3},{93,-5},{143,-6}}, thumb={{60,-4},{26,-4},{6,-3}},
        middle={{80,-2},{124,-2},{165,-1}},ring={{79,1},{131,1},{167,2}},
        pinky={{72,4},{129,4},{159,4}}
    },
    fist={
        index={{77,1},{111,1},{152,1}},middle={{81,-4},{115,-4},{154,-2}},
        ring={{76,-1},{123,0},{161,2}},pinky={{69,2},{116,4},{155,3}},
        thumb={{56,2},{39,-20},{20,-42}}
    },
    fore={
        middle={{80,-1},{90,-1},{131,0}}, ring={{66,1},{85,1},{126,1}},
        pinky={{39,5},{67,5},{99,4}}, index={{75,-3},{90,-3},{130,-1}},
        thumb={{70,23},{53,27},{26,30}}
    },
    foreSlim={
        middle={{87,-1},{99,-1},{145,0}}, ring={{71,1},{95,1},{141,1}},
        pinky={{46,5},{77,5},{111,4}}, index={{84,-3},{100,-3},{145,-2}},
        thumb={{59,23},{45,26},{14,29}}
    },
    foreHeavy={
        middle={{79,-1},{80,-1},{109,-1}}, ring={{65,3},{75,2},{105,2}},
        pinky={{43,7},{60,5},{86,4}}, index={{75,-4},{79,-3},{109,-2}},
        thumb={{97,21},{67,23},{47,24}}
    },
    foreTube={
        middle={{77,0},{77,0},{103,-1}}, ring={{65,-1},{71,-1},{99,2}},
        pinky={{45,5},{58,4},{81,4}}, index={{73,-3},{75,-2},{103,-2}},
        thumb={{113,20},{78,22},{55,24}}
    },
    twirl={
        middle={{-4,0},{3,0},{11,0}}, ring={{-5,0},{1,0},{10,0}},
        pinky={{-9,0},{0,0},{8,0}}, index=wrapAngles.pressed,
        -- Bring the knuckle out of the rotation plane, then extend flat.
        thumb={{-35,10},{-3,4},{0,0}}
    },
    -- Auto-9 magazine follows its tilted socket. The edge of a box
    -- magazine with an upright feed follows a different path.
    carry={
        middle={{30,0},{80,-1},{116,2}}, ring={{23,0},{75,2},{110,4}},
        pinky={{2,3},{52,1},{102,2}}, index={{-3,-1},{58,-1},{105,-1}},
        thumb={{50,-7},{41,-7},{1,-7}}
    },
    magazine={
        middle={{61,-1},{90,0},{153,0}}, ring={{40,2},{85,2},{129,2}},
        pinky={{5,6},{60,5},{101,4}}, index={{51,-3},{91,-4},{145,-4}},
        thumb={{66,0},{30,0},{-6,0}}
    },
    crate={
        middle={{65,2},{87,2},{97,1}}, ring={{49,0},{81,0},{98,1}},
        pinky={{30,4},{59,4},{93,4}}, index={{58,-3},{86,-4},{98,-4}},
        thumb={{1,21},{1,19},{1,15}}
    },
    -- Pinch the brass base of the 45-degree shell. Fold the outer
    -- fingers against the palm and leave the nose clear for insertion.
    shell={
        middle={{84,1},{124,0},{164,-1}}, ring={{74,2},{129,1},{167,1}},
        pinky={{70,4},{123,4},{158,3}}, index={{53,-5},{100,-5},{158,-6}},
        thumb={{60,-3},{25,-3},{6,-4}}
    },
    top={
        middle={{95,-1},{97,-1},{98,0}}, ring={{81,1},{91,1},{99,1}},
        pinky={{36,5},{89,5},{108,5}}, index={{94,-3},{97,-2},{105,-2}},
        thumb={{90,55},{89,54},{76,51}}
    }
}
local closedThumb={{57,0},{47,-29},{17,-56}}
local identity={x=0,y=0,z=0,w=1}
local function aimLink(link,basisQ,sign,angles)
    if not link then return end
    local y,z=math.rad(sign*angles[1]),math.rad(angles[2])
    local b=rotate(basisQ,v(math.cos(y)*math.cos(z),math.sin(y)*math.cos(z),math.sin(z)))
    local r=cross(link,b)
    local w=1+dot(link,b)
    local n=math.sqrt(dot(r,r)+w*w)
    if n<1e-6 then return end
    return {x=r.x/n,y=r.y/n,z=r.z/n,w=w/n}
end
local function prepareWrap(chain,basisQ,sign)
    for i,joint in ipairs(chain) do
        local nextJoint=chain[i+1]
        local dir=unit(nextJoint and sub(nextJoint.p,joint.p) or sub(joint.p,chain[i-1].p))
        joint.wrap=aimLink(dir,basisQ,sign,wrapAngles[chain.name][i])
        for name,angles in pairs(supportAngles) do
            joint[name]=aimLink(dir,basisQ,sign,angles[chain.name][i])
            if not joint[name] then chain.partial=true end
        end
        -- Remove the reference hand's fan before curling each link. The
        -- knuckles retain their authored spacing and the thumb stays opposed.
        if chain.name~="thumb" then
            joint.straight=aimLink(dir,basisQ,sign,{0,0})
        else
            joint.closed=aimLink(dir,basisQ,sign,closedThumb[i])
        end
        if chain.name=="index" then joint.pressed=aimLink(dir,basisQ,sign,wrapAngles.pressed[i]) end
    end
end
local function blendTurn(a,b,t)
    if t<=0 then return a end
    if t>=1 then return b end
    local s=dot(a,b)+a.w*b.w<0 and -t or t
    local x,y,z,w=(1-t)*a.x+s*b.x,(1-t)*a.y+s*b.y,(1-t)*a.z+s*b.z,(1-t)*a.w+s*b.w
    local n=math.sqrt(x*x+y*y+z*z+w*w)
    return {x=x/n,y=y/n,z=z/n,w=w/n}
end

-- All grip landmarks use the same origin as palm_world and the contact
-- nodes, four centimetres ahead of hand_[lr]. Never infer a new weapon
-- offset from a partial chain or a different size avatar.
local function localPoint(arm,x,y,z)
    local base=arm.hand.p
    local a,b,c=rotated(arm.palmInverse,x-base.x,y-base.y,z-base.z)
    return a-4,b,c
end
local function preparePoints(arm,side)
    local roots={}
    for _,chain in ipairs(arm.digits) do
        if #chain==3 and chain[1].wrap and chain[2].wrap then
            local p=chain[1].p
            roots[chain.name]=v(localPoint(arm,p.x,p.y,p.z))
        end
    end
    local m,i,p=roots.middle,roots.index,roots.pinky
    if not (m and i and p and m.x>8 and m.x<12 and i.z-p.z>6 and i.z-p.z<11) then return end
    local sign=side=="r" and -1 or 1
    arm.gripPoints={side=side,sign=sign,x=m.x,z=(i.z+p.z)*.5,
        handle=v(m.x-2,sign*3.9,m.z)}
end
function Grasp.handleCenter(arm,side)
    local g=arm and arm.gripPoints
    if g and g.side==side then return g.handle end
end
function Grasp.foreCenter(arm,side,radius)
    local g=arm and arm.gripPoints
    if not g or g.side~=side or not (radius and radius>0 and radius<=8) then return end
    if g.radius~=radius then
        local x=foreX(g.x,radius)
        g.fore,g.radius=v(x,g.sign*(radius+.5),g.z),radius
    end
    return g.fore
end

-- Curl the fingers on the temporary body only. Rest poses are immutable.
-- Each child inherits the hand motion between changes of grip amount.
function Grasp.prepare(rig,read)
    for _,side in ipairs({"l","r"}) do
        local arm=rig[side]
        arm.curl,arm.wrap,arm.relax,arm.squeeze=0,0,0,0
        arm.gesture,arm.assist=nil,nil
        arm.nodes,arm.shapePlan,arm.pivot=nil,nil,nil
        arm.palmInverse,arm.gripPoints,arm.partialPose=nil,nil,nil
        arm.digits={}
        if arm.edge and arm.finger then
            local f=unit(sub(arm.finger.p,arm.hand.p))
            local edge=unit(arm.edge)
            if f and edge then
                local axis=unit(sub(edge,times(f,dot(edge,f))))
                if axis then
                    local basisQ=basis(f,axis)
                    arm.palmInverse=inv(basisQ)
                    arm.downAxis=cross(axis,f)
                    for _,name in ipairs({"middle","ring","pinky","index","thumb"}) do
                        local chain={name=name,axis=axis,curl=0}
                        if name=="thumb" then
                            -- Oppose the thumb across the palm on both mirrored hands.
                            chain.axis=unit(add(times(axis,.65),times(cross(axis,f),side=="l" and .76 or -.76)))
                        end
                        for i=1,3 do
                            local key=name.."_0"..i.."_"..side
                            if not rig.keys[key] then break end
                            chain[i]=read(key)
                        end
                        if #chain>=2 then
                            prepareWrap(chain,basisQ,side=="r" and -1 or 1)
                            arm.partialPose=arm.partialPose or chain.partial
                            arm.digits[#arm.digits+1]=chain
                        end
                    end
                    preparePoints(arm,side)
                end
            end
        end
    end
end
local curls={normal={55,124,165},index={49,110,152},thumb={14,34,52}}
local function jointTurn(arm,chain,sign,i,a,trim,wrap,gesture,assist)
    local joint=chain[i]
    local target=gesture and joint[gesture]
    if target and assist>=1 then return target end
    local held=wrap and wrap>0 and joint.wrap
    if held and joint.pressed then held=blendTurn(held,joint.pressed,(a-.42)/.58) end
    if held and wrap>=1 and not target then return held end
    local angles=curls[chain.name] or curls.normal
    local q=joint.closed and blendTurn(identity,joint.closed,a)
        or spin(chain.axis,math.rad(sign*angles[i]*a))
    if trim and joint.straight then
        q=mul(q,joint.straight)
        if arm.downAxis and a<1 then
            q=mul(spin(arm.downAxis,math.rad(3*(1-a))),q)
        end
    end
    if held then q=blendTurn(q,held,wrap) end
    return target and blendTurn(q,target,assist) or q
end
local function approach(old,target,dt)
    local k=math.min(1,math.max(0,dt)*12)
    local a=old+math.max(-k,math.min(k,target-old))
    return math.abs(a-target)<.00001 and target or a
end
-- Input sources have separate degrees of freedom. Touch is a hint, not
-- optical finger tracking. Each chain keeps its own spring position.
local relaxed={index=.055,middle=.105,ring=.145,pinky=.18}
local function ease(t) return t*t*(3-2*t) end
function Grasp.plan(arm,grip,controls,dt,held,supported)
    if not arm.digits or #arm.digits==0 or not controls then return grip end
    -- Planning can run twice in a tick during a hand-off. Commit only in flex.
    local index=math.max(0,math.min(1,controls.index or 0))
    local idle=not held and not supported and grip==0 and index<.055 and not controls.thumb
    local t={grip=grip,wrap=approach(arm.wrap or 0,held and grip or 0,dt),
        squeeze=approach(arm.squeeze or 0,grip,dt),
        supportStep=math.max(0,dt)*15,lastGesture=arm.gesture,lastAssist=arm.assist,
        relax=approach(arm.relax or 0,idle and 1 or 0,dt*(supported and 1.8 or .8))}
    local amount=ease(t.squeeze)
    for _,chain in ipairs(arm.digits) do
        local target=amount
        if chain.name=="index" then
            target=held and (.42+.58*index) or index
        elseif chain.name=="thumb" then
            target=math.max(held and amount*.79 or amount,controls.thumb and .58 or 0)
        elseif chain.name=="ring" then target=amount*.985
        elseif chain.name=="pinky" then target=amount*.965 end
        -- With no input the outer fingers rest progressively farther in.
        -- Flatten on support. Never force a pointing index into a fist.
        if not held and t.relax>0 and relaxed[chain.name] then
            target=math.max(target,relaxed[chain.name]*ease(t.relax))
        end
        t[chain.name]=approach(chain.curl,target,dt)
    end
    return t
end
-- Overlay the current gesture without mutating a cached contact shape or
-- the independent analog finger inputs. The host can re-plan mid-frame.
function Grasp.support(plan,t,id)
    if type(plan)~="table" or not t or t.free~=id or not supportAngles[t.grasp] then return plan end
    local weight=math.min(1,math.max(0,t.weight or 0))
    if weight<=0 then return plan end
    local gesture=t.grasp
    if gesture=="top" and rackPads[t.rackStyle] then gesture=t.rackStyle end
    if gesture=="carry" and t.profile and t.profile.token then
        gesture=Grasp.reloadPocket(id,t.profile.token,t.class,t.dimensions).gesture
    end
    local last=plan.lastGesture==gesture and plan.lastAssist or 0
    local result={}
    for k,value in pairs(plan) do result[k]=value end
    result.gesture,result.assist=gesture,math.min(weight,last+(plan.supportStep or 1))
    return result
end
-- Use identical finger geometry for the visible hand and its collision
-- pads. The support anchor and finger closure finish on the same tick.
function Grasp.fore(plan,alt)
    if type(plan)~="table" or not alt then return plan end
    plan.gesture=alt.forePose or "fore"
    plan.assist=ease(math.max(0,math.min(1,alt.blend or 0)))
    return plan
end
local function pad(nodes,r,name,x,y,z)
    nodes[#nodes+1]={x=x,y=y,z=z,r=r,name=name}
end
-- The input and final pass can see different analog values in one tick.
-- At full weight jointTurn returns only the authored rotation. Reuse its
-- pads and transforms, still tracking live curls for a smooth release.
local function fixedPose(arm,gesture,assist)
    return assist==1 and supportAngles[gesture] and not arm.partialPose
end
-- Contact points in the animated palm's local frame. The same cumulative
-- rotations drive the skeleton. Do not query the game for each finger bone.
function Grasp.shape(arm,side,plan)
    if type(plan)~="table" or not arm.palmInverse then return end
    local old=arm.shapePlan
    if old and old.gesture==plan.gesture and old.assist==plan.assist then
        if fixedPose(arm,plan.gesture,plan.assist) or
           (old.wrap==plan.wrap and plan.middle==old.middle and plan.index==old.index and
            plan.thumb==old.thumb and plan.pinky==old.pinky and plan.ring==old.ring) then
            return arm.nodes
        end
    end
    local nodes={}
    for _,z in ipairs({-2.1,2.1}) do
        for _,x in ipairs({-2.6,.6,3.3}) do pad(nodes,2.52,"palm",x,0,z) end
    end
    pad(nodes,2.6,"palm",0,0,0)
    local sign=side=="r" and -1 or 1
    for _,chain in ipairs(arm.digits) do
        local origin=chain[1].p
        local x,y,z=origin.x,origin.y,origin.z
        local radius=chain.name=="thumb" and 1.65 or 1.34
        for i,joint in ipairs(chain) do
            local nextJoint=chain[i+1]
            local link=nextJoint and sub(nextJoint.p,joint.p) or times(sub(joint.p,chain[i-1].p),.8)
            local turn=jointTurn(arm,chain,sign,i,plan[chain.name],true,plan.wrap,plan.gesture,plan.assist)
            local dx,dy,dz=rotated(turn,link.x,link.y,link.z)
            local len=math.sqrt(dx*dx+dy*dy+dz*dz)
            if len>9 or len~=len then return end
            local pieces=math.max(1,math.ceil(len/(1.55*radius)))
            for n=1,pieces do
                local offset=(n-.5)/pieces
                pad(nodes,radius,chain.name,localPoint(arm,x+dx*offset,y+dy*offset,z+dz*offset))
            end
            x,y,z=x+dx,y+dy,z+dz
        end
    end
    arm.nodes,arm.shapePlan=nodes,plan
    return nodes
end
-- Centre of the curled index link in the same local space used by flex().
-- Compute once per rig without replacing the collision shape of this frame.
function Grasp.indexPivot(arm,side)
    if arm.pivot then return arm.pivot end
    local fallback=v(8.3,side=="r" and -3.9 or 3.9,2.4)
    local nodes,plan=arm.nodes,arm.shapePlan
    local shape=arm.digits and Grasp.shape(arm,side,{gesture="twirl",assist=1,wrap=1,
        index=1,middle=.36,ring=.36,pinky=.36,thumb=.35})
    arm.nodes,arm.shapePlan=nodes,plan
    local pads={}
    for _,p in ipairs(shape or {}) do
        if p.name=="index" then pads[#pads+1]=p end
    end
    local p=pads[math.ceil(#pads*.6)]
    arm.pivot=p and p.x>3 and p.x<14 and math.abs(p.y)<10 and math.abs(p.z)<8
        and v(p.x,p.y,p.z) or fallback
    return arm.pivot
end
-- Trigger sockets are at the hinge, slightly above the finger pad.
-- Leave indexPivot itself on the finger for the Auto-9 spin.
function Grasp.triggerPivot(arm,side)
    local g=arm and arm.gripPoints
    if not g or g.side~=side then return end
    if not g.trigger then
        local p=Grasp.indexPivot(arm,side)
        if p.x<10 or p.y*g.sign<2 or p.y*g.sign>6 or p.z<1 or p.z>5 then return end
        g.trigger=v(p.x+.1,p.y,p.z+1.25)
    end
    return g.trigger
end

-- Two conservative boxes in the grip frame. Courthouse landmarks are in
-- component space, so include the same palm offset as equippedFit above.
-- Only the lateral centre is mirrored when the holding hand changes.
local shells={
    {x0=4.8,x1=27.2,y=2.15,z0=3.0,z1=10.05},
    {x0=4.3,x1=12.1,y=2.05,z0=-5.7,z1=3.1}
}
local fallbackPads={{x=0,y=0,z=0,r=2.6}}
local min,max=math.min,math.max
-- Rotate one sampled point without constructing intermediate vectors in
-- the per-pad loop. The pose remains local to the moving item throughout.
local function padPoint(t,a,centre)
    local q,p=t.q,t.p
    local x=q.y*a.z-q.z*a.y
    local y=q.z*a.x-q.x*a.z
    local z=q.x*a.y-q.y*a.x
    return p.x+a.x+2*(q.w*x+q.y*z-q.z*y),
           p.y+a.y+2*(q.w*y+q.z*x-q.x*z)-centre,
           p.z+a.z+2*(q.w*z+q.x*y-q.y*x)
end
-- Segment vs. expanded box. Preserve the first face crossed even if the
-- tracked point has already reached the other side by the next frame.
local function slab(a,b,lo,hi,axis,enter,leave,face)
    if a<lo then
        if b<lo then return 2,0 end
        local t=(lo-a)/(b-a)
        if t>enter then enter,face=t,-axis end
        if b>hi then leave=min(leave,(hi-a)/(b-a)) end
    elseif a>hi then
        if b>hi then return 2,0 end
        local t=(hi-a)/(b-a)
        if t>enter then enter,face=t,axis end
        if b<lo then leave=min(leave,(lo-a)/(b-a)) end
    elseif b<lo then leave=min(leave,(lo-a)/(b-a))
    elseif b>hi then leave=min(leave,(hi-a)/(b-a)) end
    return enter,leave,face
end
function Grasp.separate(hand,pads,pose,prev,volume)
    if not hand or not pose then return nil,nil end
    local t=Grasp.relative(pose,hand)
    local p=t.p
    local centre=volume and volume.centre or (hand.side=="r" and 3.88 or -3.88)
    if not pads or #pads==0 then pads=fallbackPads end
    t.pads,t.side=pads,hand.side
    if prev then
        local delta=sub(prev.p,p)
        if prev.side~=hand.side or dot(delta,delta)>38^2 then prev=nil end
    end
    local a=prev and prev.p or p
    -- Distant hands need neither per-digit transforms nor scene queries.
    if max(p.x,a.x)<(volume and volume.rear or -14) or min(p.x,a.x)>(volume and volume.range or 46) or max(p.y,a.y)<centre-21 or
        min(p.y,a.y)>centre+21 or max(p.z,a.z)<-25 or min(p.z,a.z)>29 then return nil,t end
    local lx,hx,ly,hy,lz,hz=0,0,0,0,0,0
    local time,face,overlap=2,nil,false
    for i,node in ipairs(pads) do
        local r=node.r
        local x,y,z=padPoint(t,node,centre)
        local ax,ay,az
        if prev then
            local old=prev.pads and prev.pads[i]
            ax,ay,az=padPoint(prev,old and old.name==node.name and old or node,centre)
        end
        for _,box in ipairs(volume or shells) do
            local x0,x1,y0,y1,z0,z1=box.x0-r,box.x1+r,-box.y-r,box.y+r,box.z0-r,box.z1+r
            local ix,iy,iz=x>=x0 and x<=x1,y>=y0 and y<=y1,z>=z0 and z<=z1
            if iy and iz then lx,hx=min(lx,x0-x),max(hx,x1-x) end
            if ix and iz then ly,hy=min(ly,y0-y),max(hy,y1-y) end
            if ix and iy then lz,hz=min(lz,z0-z),max(hz,z1-z) end
            if ix and iy and iz then overlap=true end
            if prev and ((iy and iz) or (ix and iz) or (ix and iy)) then
                local u,v,n=slab(ax,x,x0,x1,1,0,1)
                if u<=v then u,v,n=slab(ay,y,y0,y1,2,u,v,n) end
                if u<=v then u,v,n=slab(az,z,z0,z1,3,u,v,n) end
                if n and u<=v and u<time and ((math.abs(n)==1 and iy and iz) or
                        (math.abs(n)==2 and ix and iz) or (math.abs(n)==3 and ix and iy)) then
                    time,face=u,n
                end
            end
        end
    end
    if not face and not overlap then return nil,t end
    if not face then
        -- New contact, reconstructed pose or finger curl in place. Pick
        -- the shortest whole-hand separation, not a different one per pad.
        local best=min(-lx,hx,-ly,hy,-lz,hz)
        face=best==-lx and -1 or best==hx and 1 or best==-ly and -2 or
             best==hy and 2 or best==-lz and -3 or 3
    end
    local push=face==-1 and lx or face==1 and hx or face==-2 and ly or face==2 and hy or face==-3 and lz or hz
    push=max(-16,min(16,push+(face<0 and -.02 or .02)))
    if math.abs(face)==1 then p.x=p.x+push
    elseif math.abs(face)==2 then p.y=p.y+push
    else p.z=p.z+push end
    return Grasp.place(pose,t),t
end

function Grasp.flex(rig,side,amount,dt)
    local arm=rig[side]
    if not arm.digits or not arm.last then return end
    local plan=type(amount)=="table" and amount or nil
    arm.curl=approach(arm.curl,plan and plan.grip or amount,dt)
    local wrap=plan and plan.wrap or 0
    arm.relax,arm.squeeze=plan and plan.relax or 0,plan and plan.squeeze or arm.curl
    local gesture,assist=plan and plan.gesture or nil,plan and plan.assist or nil
    local switched=gesture~=arm.gesture or assist~=arm.assist
    local changed=wrap~=arm.wrap or switched
    local fixed=not switched and fixedPose(arm,gesture,assist)
    arm.gesture,arm.assist=gesture,assist
    arm.wrap=wrap
    local h=arm.last.hand
    local rot=mul(h.q,inv(arm.hand.q))
    local sign=side=="r" and -1 or 1
    for _,chain in ipairs(arm.digits) do
        local a=plan and plan[chain.name] or approach(chain.curl,amount,dt)
        local trim=plan~=nil and chain.name~="thumb"
        local update=changed or a~=chain.curl or trim~=(chain.trim or false)
        chain.curl,chain.trim=a,trim
        if update and not fixed then
            local x,y,z=h.p.x,h.p.y,h.p.z
            local r,last=rot,arm.hand.p
            for i,joint in ipairs(chain) do
                local p=joint.p
                local dx,dy,dz=rotated(r,p.x-last.x,p.y-last.y,p.z-last.z)
                x,y,z=x+dx,y+dy,z+dz
                r=mul(rot,jointTurn(arm,chain,sign,i,a,trim,wrap,gesture,assist))
                local q=mul(r,joint.q)
                local xf=joint.transform
                local u,orientation=xf.Translation,xf.Rotation
                u.X,u.Y,u.Z=x,y,z
                orientation.X,orientation.Y,orientation.Z,orientation.W=q.x,q.y,q.z,q.w
                rig.mesh:SetBoneTransformByName(joint.key,xf,1)
                last=joint.p
            end
        end
    end
end
return Grasp
