-- Receiver-mounted readout and gesture directions, using the existing
-- stereo HUD surface. No game actors, light emitters or new scene traces.
-- All physical offsets below are in cm, in the same component frames as
-- src/rcvr/counter.lua and src/rcvr/reload_visual.lua.
local M={}
local min,max,abs,sqrt=math.min,math.max,math.abs,math.sqrt
local function clamp(lo,n,hi)return min(hi,max(lo,n))end
local function finite(n)return type(n)=="number" and n>=-1e8 and n<=1e8 end
local function point(p)return p and finite(p.x) and finite(p.y) and finite(p.z)end
local function unit(q)
    return point(q) and finite(q.w) and abs(q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w-1)<.006
end
local function rotate(q,x,y,z,inverse)
    local a,b,c=q.y*z-q.z*y,q.z*x-q.x*z,q.x*y-q.y*x
    local w=inverse and -q.w or q.w
    return x+2*(w*a+q.y*c-q.z*b),y+2*(w*b+q.z*a-q.x*c),z+2*(w*c+q.x*b-q.y*a)
end
local function offset(t,p,x,y,z)
    t.x,t.y,t.z=p.x+x,p.y+y,p.z+z
end
-- Keep the entire stroke in BOTH eye crops. Seeing one member of a
-- stereo pair at the lens edge makes the near readout hard to fuse.
local function visible(ui,s,pt,w,h)
    for i=1,2 do
        local c=s[i]
        local x,y=ui.project(c,pt)
        local a,b=c.xscale*w*.5,c.yscale*h*.5
        if not x or x-a<.018 or x+a>.982 or y-b<.036 or y+b>.97 then return false end
    end
    return true
end
local function mount(t,w)
    local a=w.alt
    t.weapon,t.side,t.sign,t.guide=w,w.side,nil,nil
    -- Auto-9 is modelled on +Y. In particular its local right is -X.
    if w.auto9 then
        t.x,t.y,t.z,t.rx,t.ry,t.rz,t.radius=0,4.2,4.75,-1,0,0,2.3
        return
    end
    local f=a and a.fit
    if not (f and point(f.p) and unit(f.q)) then
        t.x,t.y,t.z,t.rx,t.ry,t.rz,t.radius=0,0,3.1,0,1,0,w.kind=="pistol" and 2.6 or 4.1
        return
    end
    -- Fit maps component coordinates to the grip. Convert the trigger
    -- and barrel to a receiver anchor once, preserving any rolled asset.
    local b=a.nodes and a.nodes[1]
    local short=a.pistol or a.profile and a.profile.group=="compact"
    local x,y,z=3.8,0,3.1
    if point(a.landmark) then
        local p=a.landmark
        x,y,z=rotate(f.q,p.x,p.y,p.z)
        x,z=x+(short and 1.4 or -1.5),z+3.1
    end
    if point(b) then y,z=b.y-f.p.y,b.z-.7-f.p.z end
    t.x,t.y,t.z=rotate(f.q,x,y,z,true)
    t.rx,t.ry,t.rz=rotate(f.q,0,1,0,true)
    t.radius=a.profile and a.profile.radius or (short and 3.4 or 4.1)
end

-- Original seven-segment typeface. Draw an unlit green rim around each
-- stroke on top of the eye image. No opaque plaque, scene bloom or light.
local masks={[0]=63,6,91,79,102,109,125,7,127,111}
local bars={{0,1.08,1.09,.205},{.58,.54,.205,.91},{.58,-.54,.205,.91},
    {0,-1.08,1.09,.205},{-.58,-.54,.205,.91},{-.58,.54,.205,.91},{0,0,1.09,.205}}
local glow={R=.004,G=.85,B=.12,A=.29}
local function fit(ui,s,g,node,l,t,r,b,color)
    if not node then return ui.add(s,g.obj,l,t,r,b,color) end
    ui.layout(node.slot,l,t,r,b)
    return node
end
local function digits(ui,s,g,n,count)
    local width=count*1.69
    for j=0,max(count,g.columns or 0)-1 do
        local bits=j<count and masks[n%10] or 0
        for k,r in ipairs(bars) do
            local index=j*7+k
            local a=g[index]
            if j<count and g.columns~=count then
                local x,y=1+((r[1]/1.69)-.5-j)/count,.5-r[2]/2.66
                local dx,dy=r[3]*.5/width,r[4]*.5/2.66
                local ex,ey=dx+.092/width,dy+.092/2.66
                a=a or {}
                a.rim=fit(ui,s,g,a.rim,x-ex,y-ey,x+ex,y+ey,glow)
                a.core=fit(ui,s,g,a.core,x-dx,y-dy,x+dx,y+dy,ui.green)
                g[index]=a
            end
            if a then
                local on=bits&(1<<(k-1))~=0
                ui.show(a.rim,on)
                ui.show(a.core,on)
            end
        end
        n=n//10
    end
    g.columns=count
end
local function receiver(ui,s,t,w,n)
    if not (finite(n) and n>=0 and n<=9999 and n%1==0) then return end
    local head,q,p=s.head,w.pose.q,w.pose.p
    local x,y,z=rotate(q,t.x,t.y,t.z)
    offset(t.pt,p,x,y,z)
    x,y,z=t.pt.x-head.x,t.pt.y-head.y,t.pt.z-head.z
    local d=sqrt(x*x+y*y+z*z)
    if d<10 or d>180 then return end
    local a,b,c=rotate(q,t.rx,t.ry,t.rz)
    local side=-(x*a+y*b+z*c)
    t.sign=side< -5 and -1 or side>5 and 1 or t.sign or w.side=="l" and 1 or -1
    local count=n<10 and 1 or n<100 and 2 or n<1000 and 3 or 4
    local shift=t.sign*(t.radius+2.55+max(0,count-2)*.6422)
    offset(t.pt,t.pt,a*shift,b*shift,c*shift)
    local h=clamp(.032,2.02/d,.047)
    local width=h*count*1.69/2.66
    if not visible(ui,s,t.pt,width,h) then return end
    for i=1,2 do
        local g=ui.anchor(s,i,"receiver",t.pt,width,h)
        if g and g.ammo~=n then
            digits(ui,s,g,n,count)
            g.ammo=n
        end
    end
    return true
end

-- Tip at the group pivot. A pair of +/-38 degree bars leaves the actual
-- insertion hole visible. Rotate the group only when direction changes.
local function angle(widget,deg)widget:SetRenderTransformAngle(deg)end
local function chevron(ui,s,g,deg)
    if g.angle and abs(g.angle-deg)<.65 then return end
    if not g.style then
        -- A restricted Slate adapter can omit render rotation. In that case
        -- place small square strokes explicitly instead of dropping guidance.
        if pcall(angle,g.obj,deg) then
            for _,side in ipairs({-1,1}) do
                local x,y=.5-.68/4.55,.5+side*.54/4.55
                for pass=1,2 do
                    local dx,dy=pass==1 and .244 or .214,pass==1 and .054 or .031
                    local r=ui.add(s,g.obj,x-dx,y-dy,x+dx,y+dy,pass==1 and ui.shade or ui.green)
                    angle(r.obj,-38*side)
                end
            end
            g.style="bars"
        else g.style="dots" end
    elseif g.style=="bars" then angle(g.obj,deg) end
    if g.style=="dots" then
        local a=math.rad(deg)
        local c,d=math.cos(a),math.sin(a)
        for i=-4,4 do
            local x,y=-abs(i)*.078,i*.061
            local u,v=.5+x*c-y*d,.5+x*d+y*c
            g[i]=fit(ui,s,g,g[i],u-.046,v-.046,u+.046,v+.046,ui.green)
        end
    end
    g.angle=deg
end
local function guide(ui,s,t,w,stats,slide)
    local frame=slide and stats.slideFrame or not slide and stats.portFrame
    local p=frame and frame.p or (slide and stats.slideHint or not slide and stats.portHint)
    if not point(p) then return end
    local key=slide and "rackArrow" or "portArrow"
    local q=frame and frame.q or w.pose.q
    if not unit(q) then return end
    local c=s.head
    local x,y,z=rotate(q,c.x-p.x,c.y-p.y,c.z-p.z,true)
    local sign=y< -4 and -1 or y>4 and 1 or t.guide or w.side=="l" and 1 or -1
    t.guide=sign
    local oy,oz,ax,ay,az
    if not slide then
        local radius=w.alt and w.alt.profile and w.alt.profile.radius
        oy=sign*(stats.sideFeed and 1.4 or (radius or (w.kind=="shotgun" and 4 or 2.6))+.35)
        oz=-.3
        ax,ay,az=0,-sign*(stats.sideFeed and .42 or .82),1
    elseif w.kind=="shotgun" then
        oy,oz,ax,ay,az=sign*4.85,2.4,stats.pumpReturn and 1 or -1,0,0
    else
        oy,oz,ax,ay,az=sign*.55,1.3,-1,0,0
    end
    offset(t.arrow,p,rotate(q,0,oy,oz))
    y,z=y-oy,z-oz
    local d=x*x+y*y+z*z
    if d<100 or d>180^2 then return end
    -- Project on the binocular view plane. Looking down the barrel,
    -- a rearward rack reads as down and its return reads as up.
    local dot=ax*x+ay*y+az*z
    if dot*dot>.97*d*(ax*ax+ay*ay+az*az) then
        if slide then ax,ay,az=0,0,ax else ax,ay,az=0,-sign,0 end
        dot=ay*y+az*z
    end
    dot=dot/d
    ax,ay,az=rotate(q,ax-dot*x,ay-dot*y,az-dot*z)
    local h=clamp(.060,4.55/sqrt(d),.095)
    if not visible(ui,s,t.arrow,h,h) then return end
    for i=1,2 do
        local eye=s[i]
        local right=ax*eye.rx+ay*eye.ry+az*eye.rz
        local down=-(ax*eye.ux+ay*eye.uy+az*eye.uz)
        local g=ui.anchor(s,i,key,t.arrow,h,h)
        if g then chevron(ui,s,g,math.deg(math.atan(down,right))) end
    end
    return true
end
local function clear(ui,s)
    ui.hide(s,"receiver")
    ui.hide(s,"portArrow")
    ui.hide(s,"rackArrow")
end
local function update(ui,s,t,ctx,w,stats,n)
    if not (w and w.held and not w.carry and not w.spinning) then
        if t.weapon then clear(ui,s);t.weapon=nil end
        return not t.fallback
    end
    local pose=w.pose
    if not (pose and point(pose.p) and unit(pose.q)) then
        if t.weapon then clear(ui,s);t.weapon=nil end
        t.fallback=true
        return false
    end
    if t.fallback then
        ui.hide(s,"ammo");ui.hide(s,"segments");ui.hide(s,"port");ui.hide(s,"slide")
        t.fallback=nil
    end
    if t.weapon~=w or t.side~=w.side then mount(t,w) end
    -- Native clip accounting changes on seating. A removed magazine
    -- has no loaded rounds even while the old inventory value persists.
    if stats.noMagazine then n=0 end
    if not receiver(ui,s,t,w,n) then ui.hide(s,"receiver") end
    local manual=not ctx.p.simpleReload and not stats.busy
    if not (manual and guide(ui,s,t,w,stats,false)) then ui.hide(s,"portArrow") end
    if not (manual and guide(ui,s,t,w,stats,true)) then ui.hide(s,"rackArrow") end
    return true
end
function M.step(ui,s,ctx,w,stats,n)
    local t=s.weaponInk
    if not t then t={pt={},arrow={}};s.weaponInk=t end
    if t.failed then return false end
    local ok,res=pcall(update,ui,s,t,ctx,w,stats,n)
    if ok then return res end
    t.failed=true
    pcall(clear,ui,s)
    print("[RCVR2] HUD weapon fallback "..tostring(res).."\n")
    return false
end
return M
