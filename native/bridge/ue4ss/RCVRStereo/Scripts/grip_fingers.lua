-- Keep the shared squeeze ramp, slide, lever and magazine gestures.
local G=require("grasp")
local M={}
-- Mesh-local cm for both installed editions. Each row has the stock muzzle
-- position (asset guard), then a virtual pivot for G.triggerPivot. It seats
-- the 1.34 cm index pad on the *front* of the curved trigger at full pull.
-- Example: SK_AKM weapon_triger is at (.09,4.55,3.72), but the blade
-- itself is near (0,.17,-1.33). Positions checked against LOD0 triangles
-- with tools/check_native_triggers.py. No vertex work in the game thread.
local seats={}
local function seat(names,mx,my,mz,x,y,z,fixed)
    local row={mx=mx,my=my,mz=mz,p={x=x,y=y,z=z},fixed=fixed}
    for name in names:gmatch("%S+") do seats["wp_"..name:lower().."_c"]=row end
end
seat("AKM",                    .08, 76.13, 7.48,   0,   1.68, .11)
seat("BarrettM82_Sniper BarrettM82_explosive",
                               .05, 23.18, 9.33,   .34, 5.32,3.35)
seat("BerettaAuto9",          1.22, 32.12, 7.41,   .01, 6.48,3.68)
seat("BrowningM60",              0,113.03,12.15,   .09, 5.70,3.73)
seat("Cryo",                     0,109.75,-2.00,  -.04, 9.29,6.49)
seat("DesertEagle",              0, 25.87, 8.70,  -.08, 6.42,3.64)
seat("HK21",                   .10, 77.50, 9.47,  -.04, 6.47,3.25)
seat("HKG11",                 -.29, 40.21, 8.86,     0, 5.99,3.36)
seat("IntraTec",              -.07, 31.69, 7.89,     0, 6.52,3.79)
seat("Minigun",                  0,135.66,-6.76,   .14, 6.89,7.02)
seat("MM1GL",                 -.35, 65.70, 7.93,     0, 5.85,4.11)
seat("Mossberg",                 0, 64.41, 8.70,     0, 6.73,3.25)
seat("MossbergBullpup",        .64, 77.64,13.92,     0, 7.19,3.24)
seat("SigSauer SigSauer_SQUlysses",
                              -.07, 17.89, 7.77,  -.01, 6.94,3.70)
seat("SmgUzi",                -.02, 32.42, 7.31,     0, 5.90,3.73)
seat("Spas12",                 .17, 88.05, 9.33,     0, 5.13,3.60)
seat("SterlingMk6",              0, 63.87, 6.99,     0, 9.57,3.35)
seat("SteyrAUG",             -1.53, 54.82, 8.17, -1.35, 6.58,2.79)
-- Fixed blades are part of the receiver. The five +Z meshes keep their
-- original axes here; Support.fit already performs the basis change.
seat("ATGM",                     0, 50.91,14.93,  -.06, 7.45,4.06,true)
seat("FnMinimi",               .05, 73.53,12.93,     0, 7.14,3.21,true)
seat("GrenadeLauncher GrenadeLauncherM79",
                                 0,-10.00,60.00,     0,-4.88,12.29,true)
seat("Hecklerkoch",            .05, 82.86, 9.33,     0, 7.45,3.45,true)
seat("Pistol",                 .05,-15.12,36.85,  -.05,-11.01,21.50,true)
seat("RocketLauncher",           0, 49.90,14.19,     0, 5.84,4.22,true)
seat("ShotgunRemington",      2.61, -9.69,83.43,  2.57,-4.46,6.28,true)
seat("SniperRifle",            .18,-17.07,106.63,  .17,-10.94,21.83,true)
local function profile(alt,class)
    local row=seats[class:lower()]
    local p=alt.socket and alt.socket.p
    if row and p and (p.x-row.mx)^2+(p.y-row.my)^2+(p.z-row.mz)^2<.35^2 then return row end
end
-- Only the equip-time reader sees the substitute. Never send a synthetic
-- key into UE or change the real bone indices read by the reload solver.
local synthetic={to_string=function()return "surface_trigger" end}
function M.bind(S,alt,probe,item,mesh,class,rig)
    local row=profile(alt,class)
    if not row then return S.bind(alt,G,probe,item,mesh,class,rig,"FPP") end
    local count
    local proxy=setmetatable({},{__index=mesh})
    if row.fixed then
        function proxy:GetNumBones()
            count=mesh:GetNumBones()
            return count+1
        end
        function proxy:GetBoneName(i)
            if i==count then return synthetic end
            return mesh:GetBoneName(i)
        end
    end
    function proxy:GetSocketTransform(key,space)
        local k=key:to_string():lower():gsub("%z+$","")
        if space==2 and (key==synthetic or not row.fixed and
            (k=="triger" or k=="trigger" or k:match("_trigg?er$"))) then
            local p=row.p
            alt.indexRest=.85
            return {Translation={X=p.x,Y=p.y,Z=p.z}}
        end
        return mesh:GetSocketTransform(key,space)
    end
    S.bind(alt,G,probe,item,proxy,class,rig,"FPP")
    if row.fixed and count and alt.bones then alt.bones[count+1]=nil end
end
-- Auto-9 has its own holster and twirl path. Keep the original rotation
-- and palm-space spin centre. Align only the mesh carried by each hand.
function M.sidearm(alt,class,rig,base)
    local row=profile(alt,class)
    if not row then return base end
    local r,l=G.triggerPivot(rig.r,"r"),G.triggerPivot(rig.l,"l")
    if not (r and l) then return base end
    local point=G.place({p={x=0,y=0,z=0},q=base.q},{p=row.p,q=base.q}).p
    local function at(p)
        return {p={x=p.x-point.x,y=p.y-point.y,z=p.z-point.z},q=base.q}
    end
    alt.pad,alt.leftPad,alt.landmark=r,l,row.p
    alt.gripKey,alt.leftFit,alt.indexRest="weapon_trigger",at(l),.85
    return at(r)
end
-- On both measured hands the shared open pose leaves a 10 mm gap.
-- It is purely visual: raw trigger values still drive fire and gestures.
function M.index(arm,side,alt,value)
    if alt.landmark and alt.gripKey and alt.gripKey:match("trigg?er$")
        and arm.gripPoints and arm.gripPoints.side==side and not arm.partialPose then
        local rest=alt.indexRest or .72
        return rest+(1-rest)*value
    end
    return value
end
local support={foreSlim=true,fore=true,foreHeavy=true,foreTube=true,cup=true}
local function clamp(x,a,b) return math.max(a,math.min(b,x)) end
local function sub(a,b) return {x=a.x-b.x,y=a.y-b.y,z=a.z-b.z} end
local function rotate(q,v)
    local x,y,z=q.y*v.z-q.z*v.y,q.z*v.x-q.x*v.z,q.x*v.y-q.y*v.x
    return {x=v.x+2*(q.w*x+q.y*z-q.z*y),
            y=v.y+2*(q.w*y+q.z*x-q.x*z),
            z=v.z+2*(q.w*z+q.x*y-q.y*x)}
end
-- Shortest arc from a rest link to the fitted direction. Both are in
-- mesh space. Applying a local Euler offset to the joint would twist
-- mirrored hands and depend on the imported axes of each phalanx.
local function aim(a,b,len)
    local x,y,z=a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x
    local w=len+a.x*b.x+a.y*b.y+a.z*b.z
    local n=math.sqrt(x*x+y*y+z*z+w*w)
    if n>1e-5 then return {x=x/n,y=y/n,z=z/n,w=w/n} end
end
-- Interpolate the actual prepared fore-end poses between nominal sizes.
-- Do not pop from one class of grip to the next at 4 and 5 centimetres.
local function poses(r,face)
    if face=="cup" then return "cup","cup",0 end
    if r<4.1 then return "foreSlim","fore",math.max(0,(r-3.6)/.5) end
    if r<5.3 then return "fore","foreHeavy",(r-4.1)/1.2 end
    return "foreHeavy","foreTube",math.min(1,(r-5.3)/.4)
end
-- Distal curl and thumb elevation in degrees. Cup the base of a pistol
-- from below, with the opposing thumb outside the moving slide.
local style={
    under={4,-3},side={6,-6},upper={8,-8},vertical={9,-10},
    angled={7,-7},cup={13,-6}
}
local close={index=-3,middle=-.7,ring=1.4,pinky=4}
local function solve(arm,chain,c)
    local basis=arm.palmInverse
    local base=rotate(basis,sub(chain[1].p,arm.hand.p))
    local thumb=chain.name=="thumb"
    local s=c.sign
    local taper=style[c.face]
    -- The barrel beyond the handguard can taper down to 3 cm.
    local narrow=math.max(0,(3.4-c.r)/.4)
    local links={}
    local px,py=0,0
    for i=1,3 do
        local j=chain[i]
        local link=i==3 and sub(j.p,chain[2].p) or sub(chain[i+1].p,j.p)
        local len=math.sqrt(link.x^2+link.y^2+link.z^2)
        if not (len>.1 and len<9 and j[c.a] and j[c.b]) then return end
        local a,b=rotate(j[c.a],link),rotate(j[c.b],link)
        local v=rotate(basis,{x=a.x+(b.x-a.x)*c.t,y=a.y+(b.y-a.y)*c.t,z=a.z+(b.z-a.z)*c.t})
        local yaw=math.atan(s*v.y,v.x)
        local elevation
        if thumb then
            -- On a slim handle lowering the thumb all the way would
            -- carry its tip past the middle and onto the finger side.
            local depth=c.face=="cup" and 1 or clamp((c.r-3.3)/.45,0,1)
            elevation=math.atan(v.z,math.sqrt(v.x*v.x+v.y*v.y))+math.rad(taper[2]*depth+7*narrow)
            if c.face=="cup" then yaw=yaw+math.rad(5*(i-1)) end
        else
            -- Keep the four pads in order and converge towards the middle
            -- of the palm. Curl the last link most, not the entire finger.
            elevation=math.rad(close[chain.name]*1.55)
            yaw=yaw+math.rad((taper[1]+11*narrow)*((i-1)/2)^2)
        end
        local h=math.cos(elevation)
        links[i]={link=link,len=len,yaw=yaw,h=h,z=math.sin(elevation)}
        -- Match the outermost contact sample of grasp.shape. The distal
        -- segment is inferred from the previous bone on this skeleton.
        if i==3 then
            len=.8*len
            local pieces=math.ceil(len/(1.55*(thumb and 1.65 or 1.34)))
            len=len*(1-.5/pieces)
        end
        px,py=px+h*len*math.cos(yaw),py+h*len*math.sin(yaw)
    end
    local turn=0
    if c.face~="cup" then
        -- Rotate the curved chain around its knuckle until the final pad
        -- reaches the cylinder in the palm plane. Select the nearer arc.
        local x,y=c.x+4-base.x,s*(c.y-base.y)
        local d2,p2=x*x+y*y,px*px+py*py
        if d2*p2<1e-6 then return end
        local delta=math.atan(px*y-py*x,px*x+py*y)
        local angle=math.acos(clamp((d2+p2-c.r*c.r)/(2*math.sqrt(d2*p2)),-1,1))
        turn=clamp(delta+(delta<0 and angle or -angle),-.18,.18)
    end
    for i,u in ipairs(links) do
        local yaw=u.yaw+turn
        local goal=rotate(c.inverse,{x=u.h*math.cos(yaw),y=s*u.h*math.sin(yaw),z=u.z})
        local q=aim(u.link,goal,u.len)
        if not q then return end
        u.rotation=q
    end
    return links
end

-- Planning, collision and rendering need not consume a grip in the same
-- tick. Never reuse the key of a pose that any of them currently hold.
local slots={"rcvrForeA","rcvrForeB","rcvrForeC","rcvrForeD"}
local function spareKey(arm,cached)
    for _,key in ipairs(slots) do
        if arm.gesture~=key and not (cached and cached.key==key)
            and not (arm.shapePlan and arm.shapePlan.gesture==key) then return key end
    end
end

-- Call after G.fore, before any reload override. Contact is optional.
-- Its pad is the local centre of the grip, relative to palm_world.
function M.fit(plan,arm,side,alt,contact)
    if type(plan)~="table" or not support[plan.gesture] or not alt or not arm
        or not arm.gripPoints or arm.gripPoints.side~=side or arm.partialPose
        or not arm.palmInverse or not arm.digits or #arm.digits~=5 then return plan end
    if contact and contact.side and contact.side~=side then contact=nil end
    -- A seated box is the same shape as the loose token. Use the same
    -- palm pocket and prepared rotations so all fingers close around the
    -- edges. Keep the 85 ms support blend for both skeleton and collision.
    local box=contact and contact.magazine and contact.magPose
    if box=="magazine" or box=="crate" or box=="carry" then
        local joint=arm.digits[1][1]
        if joint and joint[box] then plan.gesture=box;return plan end
    end
    local face=contact and contact.face or (alt.cup or plan.gesture=="cup") and "cup" or alt.axis
    if not style[face] then face="under" end
    local r=contact and contact.radius or alt.profile and alt.profile.radius
    if face=="cup" then r=3.4 end
    if type(r)~="number" or not (r>=3 and r<=6.5) then return plan end
    local pad=contact and contact.pad or alt.pads and alt.pads[side] or G.foreCenter(arm,side,r)
    if not pad or type(pad.x)~="number" or type(pad.y)~="number"
        or not (math.abs(pad.x)<20 and math.abs(pad.y)<20) then return plan end
    local cached=arm.supportFit
    if cached and cached.digits==arm.digits and cached.face==face and cached.r==r
        and cached.x==pad.x and cached.y==pad.y then
        plan.gesture=cached.key
        return plan
    end
    -- A steady contact needs no allocations, skeleton reads or trig.
    local q=arm.palmInverse
    local c={digits=arm.digits,face=face,r=r,x=pad.x,y=pad.y,sign=arm.gripPoints.sign,
        inverse={x=-q.x,y=-q.y,z=-q.z,w=q.w},key=spareKey(arm,cached)}
    c.a,c.b,c.t=poses(r,face)
    local solved={}
    for i,chain in ipairs(arm.digits) do
        if #chain~=3 or (chain.name~="thumb" and not close[chain.name]) then return plan end
        solved[i]=solve(arm,chain,c)
        if not solved[i] then return plan end
    end
    for i,chain in ipairs(arm.digits) do
        for j,joint in ipairs(chain) do joint[c.key]=solved[i][j].rotation end
    end
    arm.supportFit,plan.gesture=c,c.key
    return plan
end
return M
