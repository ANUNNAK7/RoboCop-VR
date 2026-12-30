-- Read-only Kismet scene queries, one instance per visual rig. Positions
-- and radii in UE centimetres. The reusable native scratch never escapes.
local Sweep = {}
Sweep.__index = Sweep
local min,max,sqrt,cos,sin = math.min,math.max,math.sqrt,math.cos,math.sin
local block = {
    {x=-7.5,y=0,z=0,r=3},{x=-2.5,y=0,z=0,r=3},
    {x= 2.5,y=0,z=0,r=3},{x= 7.5,y=0,z=0,r=3}
}
local function finite(n)
    return type(n)=="number" and n > -math.huge and n < math.huge
end
local function vec(a)
    return a and finite(a.x) and finite(a.y) and finite(a.z)
end
local function quat(a)
    assert(a and vec(a.p) and vec(a.q) and finite(a.q.w),"Invalid sweep pose")
    local q=a.q
    local n=sqrt(q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w)
    assert(n>1e-8 and finite(n),"Invalid sweep rotation")
    return q.x/n,q.y/n,q.z/n,q.w/n
end
local function lookup(name)
    local obj=uevr.api:find_uobject(name)
    assert(obj,"Missing scene query type "..name)
    return obj
end
function Sweep.new(probe,pawn,owner,point,shape)
    if shape==nil then shape=block end
    assert(type(shape)=="table" and #shape>=1 and #shape<=8,"Expected 1-8 sweep spheres")
    local nodes={}
    for i=1,#shape do
        local v=shape[i]
        assert(vec(v) and finite(v.r) and v.r>0,"Invalid sweep sphere")
        nodes[i]={x=v.x,y=v.y,z=v.z,r=v.r}
    end
    local sys=lookup("Class /Script/Engine.KismetSystemLibrary"):get_class_default_object()
    assert(sys and sys.SphereTraceSingle,"Missing Kismet SphereTraceSingle")
    return setmetatable({
        live=probe.live, pawn=pawn, owner=owner, ignore={pawn,owner}, nodes=nodes,
        sys=sys, point=point, a=point(0,0,0), b=point(0,0,0),
        hit=StructObject.new(lookup("ScriptStruct /Script/Engine.HitResult")),
        color=StructObject.new(lookup("ScriptStruct /Script/CoreUObject.LinearColor")),
        casts=0,queries=0,last_queries=0,hits=0
    },Sweep)
end

-- Optional, game-thread only. Preserve the exact winning FHitResult until
-- all hands and the prop have been resolved. Reuse the pool next tick.
function Sweep:beginFrame(extra)
    self.pool,self.used=self.pool or {},0
    self.extra=extra==true
end

-- Replace the optional exclusion. Never retain a list of old actors.
function Sweep:exclude(actor)
    local ignore=self.ignore
    ignore[1],ignore[2],ignore[3]=self.pawn,self.owner,nil
    if actor and actor~=self.pawn and actor~=self.owner and self.live(actor) then
        ignore[3]=actor
    end
end

-- Reflected FHitResult vectors have NetQuantize types. Copy scalar
-- components immediately, never store the view or pass it as an FVector.
local function unit(v)
    if not v then return end
    local x,y,z=v.X,v.Y,v.Z
    if not (finite(x) and finite(y) and finite(z)) then return end
    local m=sqrt(x*x+y*y+z*z)
    if m>1e-6 and finite(m) then return {x=x/m,y=y/m,z=z/m} end
end
local function query(self,from,to,first,span,r,pad,best,channel)
    local a,b,h,c=self.a,self.b,self.hit,self.color
    self.queries,self.last_queries=self.queries+1,self.last_queries+1
    -- Optional second channel tests complex geometry. Never draw debug shapes.
    local found=self.sys:SphereTraceSingle(self.pawn,a,b,r+pad,channel,channel==1,self.ignore,0,h,true,c,c,0)
    assert(type(found)=="boolean","Invalid SphereTraceSingle result")
    if not found then return best end
    local f=h.Time
    assert(finite(f) and f>=0 and f<=1,"Invalid sweep hit time")
    local inside=h.bStartPenetrating==true
    local depth=0
    if inside then
        local d=h.PenetrationDepth
        assert(finite(d),"Invalid sweep penetration depth")
        depth=max(0,d-pad)
        f=0
    end
    local t=min(1,first+f*span)
    if best and (t>best.t or (t==best.t and depth<=best.depth)) then return best end
    -- For a sphere swept across an edge Normal points towards its centre.
    -- ImpactNormal is the triangle face and can flip at a corner or seam.
    local n=unit(h.Normal) or unit(h.ImpactNormal)
    assert(n,"Missing sweep hit normal")
    local p=not inside and h.ImpactPoint
    local x,y,z
    if p then x,y,z=p.X,p.Y,p.Z end
    if not (finite(x) and finite(y) and finite(z)) then
        -- On initial overlap ImpactPoint can equal the sphere centre.
        x=a.X+(b.X-a.X)*f-r*n.x
        y=a.Y+(b.Y-a.Y)*f-r*n.y
        z=a.Z+(b.Z-a.Z)*f-r*n.z
    end
    local native
    if self.pool and (best and best.native or self.used<32) then
        native=h
        -- Recycle superseded candidates *within* this cast, retaining just
        -- one native hit per winning sweep, independent of the pad count.
        if best and best.native then self.hit=best.native
        else
            self.used=self.used+1
            self.hit=self.pool[self.used] or StructObject.new(lookup("ScriptStruct /Script/Engine.HitResult"))
        end
        self.pool[self.used]=native
    end
    return {t=t,normal=n,depth=depth,overlap=inside,native=native,channel=channel,
        point={x=x+n.x*depth,y=y+n.y*depth,z=z+n.z*depth},offset={
        x=x-from.x-(to.x-from.x)*t,
        y=y-from.y-(to.y-from.y)*t,
        z=z-from.z-(to.z-from.z)*t}}
end

local function narrow(self,fromPose,toPose,nodes,best,skip)
    local x,y,z,w=quat(fromPose)
    local X,Y,Z,W=quat(toPose)
    -- Relative world rotation q1 * inverse(q0), shortest arc including
    -- the double cover q and -q. Expose its axis for off-centre spheres.
    local i,j,k,s=X*w-W*x-Y*z+Z*y,Y*w-W*y-Z*x+X*z,Z*w-W*z-X*y+Y*x,W*w+X*x+Y*y+Z*z
    -- At an exact half turn either arc is shortest. Break the tie
    -- consistently even when an input quaternion changes its sign.
    if s<0 or (s==0 and (i<0 or (i==0 and (j<0 or (j==0 and k<0))))) then
        i,j,k,s=-i,-j,-k,-s
    end
    local m=sqrt(i*i+j*j+k*k)
    local angle=0
    if m>1e-9 then
        angle=2*math.atan(m,s)
        i,j,k=i/m,j/m,k/m
    else i,j,k=0,0,0 end
    local from,to=fromPose.p,toPose.p
    local dx,dy,dz=to.x-from.x,to.y-from.y,to.z-from.z
    local a,b=self.a,self.b
    for _,v in ipairs(nodes) do
        if v==skip then goto continue end
        local u,l,h=2*(y*v.z-z*v.y),2*(z*v.x-x*v.z),2*(x*v.y-y*v.x)
        local ox=v.x+w*u+y*h-z*l
        local oy=v.y+w*l+z*u-x*h
        local oz=v.z+w*h+x*l-y*u
        local ax,ay,az=j*oz-k*oy,k*ox-i*oz,i*oy-j*ox
        local bx,by,bz=j*az-k*ay,k*ax-i*az,i*ay-j*ax
        local radius=sqrt(ax*ax+ay*ay+az*az)
        -- The centre travels on an arc plus a linear translation. Cover
        -- the arc-to-chord gap conservatively. Normally one query per
        -- sphere, with a bounded extra cost for sharp turns.
        local steps=min(6,max(1,math.ceil(angle*sqrt(radius/(8*min(.5,v.r*.2))))))
        local span=1/steps
        local pad=radius*(1-cos(angle*span*.5))
        local px,py,pz=from.x+ox,from.y+oy,from.z+oz
        a.X,a.Y,a.Z=px,py,pz
        for n=1,steps do
            local first=(n-1)*span
            if best and first>best.t then break end
            local t=n*span
            local f,g=sin(angle*t),1-cos(angle*t)
            b.X,b.Y,b.Z=px+t*dx+f*ax+g*bx,py+t*dy+f*ay+g*by,pz+t*dz+f*az+g*bz
            local previous=best
            best=query(self,from,to,first,span,v.r,pad,best,0)
            if self.extra then best=query(self,from,to,first,span,v.r,pad,best,1) end
            if best and best~=previous then best.part=v.name end
            if n<steps then a.X,a.Y,a.Z=b.X,b.Y,b.Z end
        end
        ::continue::
    end
    return best
end

-- One enclosing capsule per chain or row of palm pads. These are negative
-- tests only. A coarse overlap never becomes a contact or a native event.
local function groupPads(pads)
    local groups={}
    local g
    for _,v in ipairs(pads) do
        if not g or g[1].name~=v.name or #g>=(v.name=="palm" and 3 or 8) then
            g={}
            groups[#groups+1]=g
        end
        g[#g+1]=v
    end
    for _,row in ipairs(groups) do
        local a,b=row[1],row[#row]
        local x,y,z=b.x-a.x,b.y-a.y,b.z-a.z
        local d=max(1e-12,x*x+y*y+z*z)
        local cap,sphere,reach=0,0,0
        for _,v in ipairs(row) do
            local i,j,k=v.x-a.x,v.y-a.y,v.z-a.z
            local t=max(0,min(1,(x*i+y*j+z*k)/d))
            cap=max(cap,v.r+sqrt((i-x*t)^2+(j-y*t)^2+(k-z*t)^2))
            sphere=max(sphere,v.r+sqrt((i-x*.5)^2+(j-y*.5)^2+(k-z*.5)^2))
            reach=max(reach,sqrt(v.x*v.x+v.y*v.y+v.z*v.z))
        end
        row.cap,row.sphere,row.reach=cap+.001,sphere+.001,reach
    end
    return groups
end
function Sweep:shape(nodes,axial)
    self.pads,self.axial=nodes,axial
    if not nodes or nodes.radius then return end
    local radius=0
    for _,v in ipairs(nodes) do
        radius=max(radius,sqrt(v.x*v.x+v.y*v.y+v.z*v.z)+v.r)
    end
    nodes.radius=radius+.06
end

local function rotated(q,v)
    local x,y,z=2*(q.y*v.z-q.z*v.y),2*(q.z*v.x-q.x*v.z),2*(q.x*v.y-q.y*v.x)
    return v.x+q.w*x+q.y*z-q.z*y,v.y+q.w*y+q.z*x-q.x*z,v.z+q.w*z+q.x*y-q.y*x
end
local function overlaps(self,r)
    local h,c=self.hit,self.color
    for channel=0,self.extra and 1 or 0 do
        self.queries,self.last_queries=self.queries+1,self.last_queries+1
        local ok=self.sys:SphereTraceSingle(self.pawn,self.a,self.b,r,channel,channel==1,self.ignore,0,h,true,c,c,0)
        assert(type(ok)=="boolean","Invalid SphereTraceSingle result")
        if ok then return true end
    end
    return false
end
local function grouped(self,from,to,best,skip,angle)
    local pads=self.pads
    if #pads<9 then return narrow(self,from,to,pads,best,skip) end
    pads.groups=pads.groups or groupPads(pads)
    local u,v,a,b=from.p,to.p,self.a,self.b
    local half=.5*sqrt((v.x-u.x)^2+(v.y-u.y)^2+(v.z-u.z)^2)
    local arc=2*sin(angle*.5)+(1-cos(angle*.5))
    for _,g in ipairs(pads.groups) do
        local test=true
        if #g>1 then
            local x,y,z=rotated(from.q,g[1])
            local i,j,k=rotated(from.q,g[#g])
            -- Bound translation either by expanding the chain around its
            -- midpoint in time, or by sweeping the enclosing group sphere.
            -- Include both the rotational displacement and chord inflation.
            local radius=g.reach*arc
            if g.cap+half<g.sphere then
                local dx,dy,dz=(u.x+v.x)*.5,(u.y+v.y)*.5,(u.z+v.z)*.5
                a.X,a.Y,a.Z=dx+x,dy+y,dz+z
                b.X,b.Y,b.Z=dx+i,dy+j,dz+k
                radius=radius+g.cap+half
            else
                local dx,dy,dz=(x+i)*.5,(y+j)*.5,(z+k)*.5
                a.X,a.Y,a.Z=u.x+dx,u.y+dy,u.z+dz
                b.X,b.Y,b.Z=v.x+dx,v.y+dy,v.z+dz
                radius=radius+g.sphere
            end
            test=overlaps(self,radius)
        end
        if test then best=narrow(self,from,to,g,best,skip) end
    end
    return best
end
-- Transform a world plane normal into palm coordinates. The support
-- distance changes when the wrist rolls or the fingers close.
function Sweep:support(q,n)
    local i,j,k=2*(q.z*n.y-q.y*n.z),2*(q.x*n.z-q.z*n.x),2*(q.y*n.x-q.x*n.y)
    local a,b,c=n.x+q.w*i+q.z*j-q.y*k,n.y+q.w*j+q.x*k-q.z*i,n.z+q.w*k+q.y*i-q.x*j
    local best,pad=-math.huge
    for _,v in ipairs(self.pads) do
        local value=v.r-a*v.x-b*v.y-c*v.z
        if value>best then best,pad=value,v end
    end
    return best,pad
end
-- Align a conservative box with the surface for the current cast. A slide
-- parallel to a wall then takes one fresh scene query even if the palm's
-- enclosing sphere overlaps the wall. The backend is optional on older builds.
local function makeBox(self)
    if not self.sys.BoxTraceSingle then return false end
    return {half=self.point(0,0,0),rot=StructObject.new(lookup("ScriptStruct /Script/CoreUObject.Rotator"))}
end
local function boxTest(self,from,to,n,angle)
    local x,y,z=n.x,n.y,n.z
    local len=sqrt(x*x+y*y)
    local i,j=0,1
    if len>1e-9 then i,j=-y/len,x/len end
    local u,v,w=-z*j,z*i,len
    local x0,y0,z0=math.huge,math.huge,math.huge
    local x1,y1,z1=-x0,-y0,-z0
    for pass=1,angle>1e-8 and 2 or 1 do
        local q=pass==1 and from.q or to.q
        for _,pad in ipairs(self.pads) do
            local a,b,c=rotated(q,pad)
            local dx,dy,dz,r=a*x+b*y+c*z,a*i+b*j,a*u+b*v+c*w,pad.r
            x0,y0,z0=min(x0,dx-r),min(y0,dy-r),min(z0,dz-r)
            x1,y1,z1=max(x1,dx+r),max(y1,dy+r),max(z1,dz+r)
        end
    end
    local mx,my,mz=(x0+x1)*.5,(y0+y1)*.5,(z0+z1)*.5
    local dx,dy,dz=mx*x+my*i+mz*u,mx*y+my*j+mz*v,mx*z+mz*w
    local a,b,h,c=self.a,self.b,self.hit,self.color
    a.X,a.Y,a.Z=from.p.x+dx,from.p.y+dy,from.p.z+dz
    b.X,b.Y,b.Z=to.p.x+dx,to.p.y+dy,to.p.z+dz
    -- Bound the entire rotational arc between the endpoints plus padding
    -- used by the detailed chord casts. A miss excludes every child pad.
    local pad=.001+2*self.pads.radius*(1-cos(angle*.5))
    local half,rot=self.box.half,self.box.rot
    half.X,half.Y,half.Z=(x1-x0)*.5+pad,(y1-y0)*.5+pad,(z1-z0)*.5+pad
    rot.Pitch,rot.Yaw,rot.Roll=math.deg(math.atan(z,len)),math.deg(math.atan(y,x)),0
    -- Only the native UE4SS adapter passes a plain table to the DLC.
    if self.box.pitchAlias then rot.pitch=rot.Pitch end
    for channel=0,self.extra and 1 or 0 do
        self.queries,self.last_queries=self.queries+1,self.last_queries+1
        local found=self.sys:BoxTraceSingle(self.pawn,a,b,half,rot,channel,channel==1,self.ignore,0,h,true,c,c,0)
        assert(type(found)=="boolean","Invalid BoxTraceSingle result")
        if found then
            local inside=h.bStartPenetrating
            return true,unit(inside and h.Normal or h.ImpactNormal) or n,
                inside and 0 or h.Time,inside and h.PenetrationDepth or 0,pad
        end
    end
    return false
end

local function detail(self,from,to,hint)
    local pads,a,b,h=self.pads,self.a,self.b,self.hit
    local q,r=from.q,to.q
    local angle=2*math.acos(min(1,math.abs(q.x*r.x+q.y*r.y+q.z*r.z+q.w*r.w)))
    local n,bound,depth,margin=hint
    if self.box==nil then
        local ok,box=pcall(makeBox,self)
        self.box=ok and box or false
    end
    -- Long shapes rarely fit inside an empty enclosing sphere. First
    -- reject the swept, oriented box directly along the model's long axis.
    if not hint and self.axial and self.box and angle<.4 then
        n={x=1-2*(q.y*q.y+q.z*q.z),y=2*(q.x*q.y+q.w*q.z),z=2*(q.x*q.z-q.w*q.y)}
        hint=n
    end
    if not (hint and self.box and angle<.4) then
        a.X,a.Y,a.Z=from.p.x,from.p.y,from.p.z
        b.X,b.Y,b.Z=to.p.x,to.p.y,to.p.z
        if not overlaps(self,pads.radius) then return end
        n=unit(h.bStartPenetrating and h.Normal or h.ImpactNormal)
    end
    if n and self.box and angle<.4 then
        local ok,found,normal,t,d,pad=pcall(boxTest,self,from,to,n,angle)
        if not ok then self.box=false
        elseif not found then return
        else n,bound,depth,margin=normal,t,d,pad end
    end
    -- UE4SS can opt into a bounded list of candidates per hand. Always
    -- confirm those with the same swept pads, never return the coarse hit.
    if self.selectPads then
        local candidates=self:selectPads(from,to,n,angle)
        if self.restPose==from and hint and bound and bound>0 and not self.extra and
           angle==0 and #candidates>1 and hint.x*n.x+hint.y*n.y+hint.z*n.z>1-1e-10 then
            -- The raw palm is stationary. Only the normal correction from
            -- Palms' 0.10 cm skin may remain. A translated box encloses
            -- every pad by 'margin', so no pad can beat that lower bound.
            local x,y,z=from.p.x-to.p.x,from.p.y-to.p.y,from.p.z-to.p.z
            local travel=x*n.x+y*n.y+z*n.z
            if travel>0 and x*x+y*y+z*z-travel*travel<1e-12 and
               math.abs(bound*travel+margin-.10)<1e-6 then
                local lead=candidates[1]
                local hit=narrow(self,from,to,{lead})
                if hit and not hit.overlap and (hit.t-bound)*travel<=margin+1e-8 and
                   hit.normal.x*n.x+hit.normal.y*n.y+hit.normal.z*n.z>1-1e-10 then return hit end
                return narrow(self,from,to,candidates,hit,lead)
            end
        end
        return narrow(self,from,to,candidates)
    end
    -- A coarse hit can only nominate the leading pad. An edge, a different
    -- normal or an earlier possible hit requires the remaining chains.
    local hit,skip
    if n and not self.extra and angle<.016 then
        local _,pad=self:support(r,n)
        local _,before=self:support(q,n)
        if pad==before then
            skip=pad
            hit=narrow(self,from,to,{pad})
            if hit and hit.normal.x*n.x+hit.normal.y*n.y+hit.normal.z*n.z>.9999 then
                if not bound then return hit end
                -- Limit error by the full pad path, including rotation,
                -- even when the centre moves nearly parallel to a wall.
                local dx,dy,dz=to.p.x-from.p.x,to.p.y-from.p.y,to.p.z-from.p.z
                local distance=sqrt(dx*dx+dy*dy+dz*dz)+angle*pads.radius
                if math.abs(hit.t-bound)*distance<.004 and math.abs(hit.depth-depth)<.004 then return hit end
            end
        end
    end
    return grouped(self,from,to,hit,skip,angle)
end
function Sweep:cast(fromPose,toPose,hint)
    self.casts,self.last_queries=self.casts+1,0
    assert(self.live(self.pawn) and self.live(self.owner),"Stale sweep rig")
    if self.ignore[3] and not self.live(self.ignore[3]) then self:exclude(nil) end
    local hit
    if self.pads then hit=detail(self,fromPose,toPose,hint)
    else hit=narrow(self,fromPose,toPose,self.nodes) end
    if hit then self.hits=self.hits+1 end
    return hit
end
return Sweep
