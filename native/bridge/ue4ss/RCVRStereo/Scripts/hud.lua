-- UE4SS game thread. The green cross, health bar and mechanical ammo
-- counter use pooled Slate brushes. No light, collision or replicated actor.
local M={}
local display=require("display")
local sin,cos,rad,abs=math.sin,math.cos,math.rad,math.abs
local max,min,floor=math.max,math.min,math.floor
local green={R=.086,G=1,B=.205,A=1}
local edge={R=.058,G=1,B=.21,A=.84}
local glass={R=.001,G=.028,B=.014,A=.48}
local caption
local shade={R=.001,G=.011,B=.008,A=.93}
local clear={R=0,G=0,B=0,A=0}
local state,failed,failedStory,trace,repair
local function live(o) return o and o:IsValid() end
local function get(o,k) return o[k] end
local function field(o,k)
    if o then
        local ok,v=pcall(get,o,k)
        if ok then return v end
    end
end
local function number(n) return type(n)=="number" and n>=-1e8 and n<=1e8 end
local function point(v) return v and number(v.x) and number(v.y) and number(v.z) end
local function report(text) print("[RCVR2] HUD "..text.."\n") end

-- The same ray supplies both the projected marker and firing direction.
-- No retained FHitResult or UObject reference to a struck actor. Use the
-- stock UE4SS LineTraceMod convention for the out parameter and query.
local function query(t,ctx,w)
    if not live(t.lib) then
        t.lib=StaticFindObject("/Script/Engine.Default__KismetSystemLibrary")
        assert(live(t.lib) and t.lib.LineTraceSingle,"LineTraceSingle unavailable")
    end
    local start,dir,a,b=w.muzzle,w.dir,t.a,t.b
    local range=15000
    a.X,a.Y,a.Z=start.x,start.y,start.z
    b.X,b.Y,b.Z=a.X+range*dir.x,a.Y+range*dir.y,a.Z+range*dir.z
    local out={}
    t.ignore[1]=live(w.actor) and w.actor or nil
    local hit=t.lib:LineTraceSingle(ctx.s.pawn,a,b,0,true,t.ignore,0,out,true,clear,clear,0)
    if hit==false then return {x=b.X,y=b.Y,z=b.Z} end
    assert(hit and number(out.Time) and out.Time>=0 and out.Time<=1,"bad trace result")
    local depth=out.Time*range
    if depth<.1 then return nil end
    return {x=a.X+depth*dir.x,y=a.Y+depth*dir.y,z=a.Z+depth*dir.z}
end
function M.trace(ctx,w)
    if not (w and w.held and not w.carry and point(w.muzzle) and point(w.dir)) then return end
    local d=w.dir
    if abs(d.x*d.x+d.y*d.y+d.z*d.z-1)>.01 then return end
    if not trace or trace.rig~=ctx.rig then trace={rig=ctx.rig,a={},b={},ignore={}} end
    local t=trace
    if t.frame==ctx.p and t.seq==ctx.p.id then return t.hit end
    t.frame,t.seq,t.hit=ctx.p,ctx.p.id,nil
    if t.retry and ctx.p.ns<t.retry then return end
    local ok,hit=pcall(query,t,ctx,w)
    if ok then
        t.hit,t.retry=hit,nil
    else
        if not t.warned then report("trace "..tostring(hit));t.warned=true end
        t.retry=ctx.p.ns+2e9
    end
    return t.hit
end

-- Undo UE yaw / pitch / roll including per-eye cant. Output coordinates
-- are in the symmetric capture before the host's asymmetric OpenXR crop.
local function camera(c,o,aspect,trim)
    local y,p,r=rad(o.yaw),rad(o.pitch),rad(o.roll)
    local cy,sy,cp,sp,cr,sr=cos(y),sin(y),cos(p),sin(p),cos(r),sin(r)
    c.x,c.y,c.z=o.x,o.y,o.z
    c.fx,c.fy,c.fz=cy*cp,sy*cp,sp
    c.rx,c.ry,c.rz=cy*sp*sr-sy*cr,sy*sp*sr+cy*cr,-cp*sr
    c.ux,c.uy,c.uz=-cy*sp*cr-sy*sr,-sy*sp*cr+cy*sr,cp*cr
    c.xscale=.5/math.tan(rad(o.fov)*.5)
    c.yscale=c.xscale*aspect
    c.cx,c.cy=.5,.5
    if trim then
        c.cx,c.cy=(.5-trim.x)/trim.w,(.5-trim.y)/trim.h
        c.xscale,c.yscale=c.xscale/trim.w,c.yscale/trim.h
    end
end
local function project(c,a)
    local dx,dy,dz=a.x-c.x,a.y-c.y,a.z-c.z
    local depth=dx*c.fx+dy*c.fy+dz*c.fz
    if depth<9 then return end
    return c.cx+c.xscale*(dx*c.rx+dy*c.ry+dz*c.rz)/depth,
           c.cy-c.yscale*(dx*c.ux+dy*c.uy+dz*c.uz)/depth
end
local function pin(c,f,r,u)
    return {x=c.x+c.fx*f+c.rx*r+c.ux*u,y=c.y+c.fy*f+c.ry*r+c.uy*u,z=c.z+c.fz*f+c.rz*r+c.uz*u}
end
-- Fit the whole visor to the intersection of the two optical crops.
-- Compute a single binocular offset, never clamp an eye independently.
-- World-space sights, enemy frames and labels on weapons bypass this.
-- The hand wheel uses a reachable depth, so it needs a separate parallax
-- check. Notifications use the more distant visor plane.
local plane,noticeDepth,storyDepth=240,320,460
local function envelope(s,depth)
    local head=s.head
    local center=pin(head,depth,0,0)
    local left,right,bottom,top=-1,1,-1,1
    for i=1,2 do
        local c=s[i]
        local x,y=project(c,center)
        if not x then return end
        -- Allow for eye cant and head roll at the edge of the plane.
        local cant=abs(c.fx*head.rx+c.fy*head.ry+c.fz*head.rz)
            +abs(c.fx*head.ux+c.fy*head.uy+c.fz*head.uz)
            +abs(c.rx*head.ux+c.ry*head.uy+c.rz*head.uz)
        local sx,sy=c.xscale*(1+cant),c.yscale*(1+cant)
        left,right=max(left,(.09-x)/sx),min(right,(.91-x)/sx)
        bottom,top=max(bottom,(y-.86)/sy),min(top,(y-.11)/sy)
    end
    return left,right,bottom,top
end
local function visor(s)
    local left,right,bottom,top=envelope(s,plane)
    if not left then s.fit=nil;return end
    local f=min(1,(right-left)/.70,(top-bottom)/.78)
    if f<=0 then s.fit=nil;return end
    s.fit=f
    s.vx=min(right-.35*f,max(0,left+.35*f))
    s.vy=min(top-.39*f,max(0,bottom+.39*f))
end
local function panel(s,x,y,depth)
    local d=depth or plane
    return pin(s.head,d,d*(s.vx+x*s.fit),d*(s.vy+y*s.fit))
end
local function length(c,a)
    return math.sqrt((a.x-c.x)^2+(a.y-c.y)^2+(a.z-c.z)^2)
end

-- SetLayout copies the incoming struct by value. Avoid six temporary
-- tables per moving group per eye, particularly during automatic fire.
local lo,hi={},{}
local bounds={Anchors={Minimum=lo,Maximum=hi},
    Offsets={Left=0,Top=0,Right=0,Bottom=0},Alignment={X=0,Y=0}}
local function layout(slot,l,t,r,b)
    lo.X,lo.Y,hi.X,hi.Y=l,t,r,b
    slot:SetLayout(bounds)
end
local function spawn(s,kind,parent)
    local o=s.lib:SpawnObject(kind,parent)
    assert(live(o))
    o:SetVisibility(3)
    return o
end
local function add(s,parent,l,t,r,b,color)
    local obj=spawn(s,color and s.border or s.canvas,parent)
    if color then obj:SetBrushColor(color) end
    local slot=parent:AddChildToCanvas(obj)
    assert(live(slot))
    layout(slot,l,t,r,b)
    return {obj=obj,slot=slot,on=true}
end
local function show(n,on)
    if n.on~=on then n.obj:SetVisibility(on and 3 or 1);n.on=on end
end
local function hide(s,key)
    for i=1,2 do
        local g=s[i][key]
        if g then show(g,false) end
    end
end
local function group(s,c,key)
    local g=c[key]
    if not g then
        g=add(s,s.root,0,0,0,0)
        c[key]=g
    end
    return g
end
local function place(g,i,c,x,y,w,h)
    local dx,dy=c.xscale*w*.5,c.yscale*h*.5
    -- Do not let an off-axis overlay spill into the other eye or pose row.
    if not x or x-dx<.018 or x+dx>.982 or y-dy<.036 or y+dy>.97 then
        show(g,false)
        return
    end
    if not g.x or abs(x-g.x)+abs(y-g.y)>.00020 or
        abs(g.dx-dx)+abs(g.dy-dy)>.00022 then
        layout(g.slot,(i-1+x-dx)*.5,y-dy,(i-1+x+dx)*.5,y+dy)
        g.x,g.y,g.dx,g.dy=x,y,dx,dy
    end
    show(g,true)
    return true
end
local function anchor(s,i,key,pt,w,h)
    local c=s[i]
    local g=group(s,c,key)
    local x,y=project(c,pt)
    if place(g,i,c,x,y,w,h) then return g end
end

-- src/rcvr/visor.lua aperture and distance response. Sample weapon spread
-- at most 20 times/s. A shot is an observed ammo decrease, never a button.
local function sight(s,ctx,w,ammo,dist)
    local now=ctx.p.ns*1e-9
    local a=s.aperture
    if not a or a.actor~=w.actor or now-a.at>.12 or now<a.at then
        local hud=field(ctx.s.pawn,"FPPHudWidget")
        local reticle=live(hud) and field(hud,"CurrentReticle") or nil
        local function pixels(k,default)
            local n=live(reticle) and field(reticle,k)
            return number(n) and n>0 and n<500 and n or default
        end
        a={at=now,actor=w.actor,base=pixels("MinPixelSpread",11),
            slope=pixels("PixelSpreadPerDegree",15),bloom=0,spread=0,goal=0,next=now}
        s.aperture=a
    end
    local dt=now-a.at
    if now>=a.next then
        local ok,v=pcall(function() return w.actor:GetCurrentSpread() end)
        if ok and number(v) and v>=0 and v<180 then
            a.goal=min(1,v*a.slope/a.base);a.next=now+.05
        else a.goal,a.next=0,now+1 end
    end
    a.spread=a.spread+(a.goal-a.spread)*(1-math.exp(-dt*13))
    a.bloom=a.bloom*math.exp(-dt*8.6)
    local delta=ammo and a.ammo and a.ammo-ammo
    if delta and delta>=1 and delta<=4 then a.bloom=min(1,a.bloom+.64*delta) end
    a.at,a.ammo=now,ammo
    -- The measured muzzle hit is authoritative even with an NPC lock.
    -- Start reducing size just past arm's reach. Keep a visible response
    -- beyond 20 m instead of reaching a fixed size in the next room.
    local t=max(0,dist-180)/640
    local angular=min(.046,max(1.15/dist,.011+.021/(1+t)))
    local band=dist<300 and 1 or dist<1000 and 2 or dist<2500 and 3 or 4
    if s.sightBand~=band and now>=(s.sightLog or 0) then
        s.sightBand,s.sightLog=band,now+1.5
        report(("sight range=%.1fm width=%.2fmrad scan=%s"):format(dist*.01,angular*1000,tostring(ctx.scan~=nil)))
    end
    return angular,floor((.41+.055*a.spread+.115*a.bloom)*48+.5)/48
end
local axes={{0,0},{1,0},{-1,0},{0,1},{0,-1}}
local function cross(s,ctx,w,pt,ammo)
    if not point(pt) then s.aperture=nil;hide(s,"cross");return end
    local width,gap=sight(s,ctx,w,ammo,length(s.head,pt))
    local span=width*(gap+.155)*2
    for i=1,2 do
        local g=anchor(s,i,"cross",pt,span,span)
        if g and g.gap~=gap then
            for j,d in ipairs(axes) do
                local x=.5+d[1]*gap*width/span
                local y=.5+d[2]*gap*width/span
                for m=1,2 do
                    local h=(m==1 and .151 or .097)*width/span
                    local k=j*2+m
                    if not g[k] then
                        g[k]=add(s,g.obj,x-h,y-h,x+h,y+h,m==1 and shade or green)
                    else layout(g[k].slot,x-h,y-h,x+h,y+h) end
                end
            end
            g.gap=gap
        end
    end
end

local function health(s,ctx)
    local now=ctx.p.ns
    if not s.refresh or now>=s.refresh then
        local comp=field(ctx.s.pawn,"HealthComponent")
        s.refresh=now+100000000
        local previousHP=s.hp
        s.hp,s.maxHP=nil,nil
        if live(comp) then
            local hp,limit=field(comp,"Health"),field(comp,"MaxHealth")
            if number(hp) and hp>=0 then
                if previousHP and hp<previousHP then ctx.p.rawImpact=true end
                s.hp=hp
                if number(limit) and limit>0 and hp<=limit then s.maxHP=limit end
            end
        end
    end
    local h=s.maxHP and (s.hp>=s.maxHP and 100 or min(99,floor(100*s.hp/s.maxHP+.5)))
    s.percent=h
    if not h or not s.fit or h==100 and not ctx.scan then hide(s,"health");hide(s,"healthText");return end
    local pt=panel(s,-.253,-.365)
    if s.lastHealth~=h then s.lastHealth=h;s.healthDigits=tostring(h).."%" end
    for i=1,2 do
        local g=anchor(s,i,"health",pt,.160*s.fit,.029*s.fit)
        if g and g.hp~=h then
            local right=.18+.49*h*.01
            if not g.bar then
                -- Slim visor rails, armour icon, charge, percentage.
                add(s,g.obj,0,0,1,1,glass)
                for _,v in ipairs({0,.944}) do
                    add(s,g.obj,0,v,1,v+.056,edge)
                    local y=v==0 and 0 or .83
                    add(s,g.obj,0,y,.011,y+.17,edge)
                    add(s,g.obj,.989,y,1,y+.17,edge)
                end
                add(s,g.obj,.049,.31,.080,.64,green)
                add(s,g.obj,.105,.31,.136,.64,green)
                add(s,g.obj,.066,.46,.119,.73,green)
                add(s,g.obj,.174,.31,.676,.69,edge)
                add(s,g.obj,.18,.36,.67,.64,shade)
                g.bar=add(s,g.obj,.18,.36,right,.64,green)
            else layout(g.bar.slot,.18,.36,right,.64) end
            g.hp=h
        end
    end
    caption(s,"healthText",panel(s,-.201,-.365),s.healthDigits,.041*s.fit,.021*s.fit,true)
end

-- UMG scales Cyrillic text to a fixed angular envelope. Text is rebuilt
-- only on a value change, never for camera motion or counter movement.
local function textNode(s,g,bare)
    if not s.scale then
        s.scale=StaticFindObject("/Script/UMG.ScaleBox")
        s.text=StaticFindObject("/Script/UMG.TextBlock")
        assert(live(s.scale) and live(s.text) and FText,"text unavailable")
    end
    if not bare then
        add(s,g.obj,0,0,1,1,glass)
        if g.framed then
            for _,u in ipairs({0,.93}) do
                add(s,g.obj,u,0,u+.07,.056,edge)
                add(s,g.obj,u,.944,u+.07,1,edge)
            end
        end
    end
    local box=spawn(s,s.scale,g.obj)
    local slot=g.obj:AddChildToCanvas(box)
    layout(slot,.04,.06,.96,.94)
    -- ScaleToFit, not Fill. Fill gave TextBlock its default font size,
    -- so the glyphs could overflow their panel even when anchors shrank.
    box:SetStretch(2)
    local txt=spawn(s,s.text,box)
    txt:SetColorAndOpacity({SpecifiedColor=green,ColorUseRule=0})
    txt:SetJustification(1)
    if txt.SetShadowColorAndOpacity and txt.SetShadowOffset then
        txt:SetShadowColorAndOpacity({R=0,G=.026,B=.007,A=.90})
        txt:SetShadowOffset({X=1,Y=1})
    end
    assert(live(box:AddChild(txt)))
    g.text=txt
end
local function write(s,g,label,bare)
    if not g.text then textNode(s,g,bare) end
    if g.value~=label then
        g.text:SetText(FText(label))
        g.value=label
    end
end
caption=function(s,key,pt,label,w,h,bare)
    if not label or s.noText then hide(s,key);return false end
    local paired=true
    for i=1,2 do
        local g=anchor(s,i,key,pt,w,h)
        if not g then paired=false
        elseif g.value~=label then
            g.framed=key=="title" or key=="readout"
            local ok,err=pcall(write,s,g,label,bare)
            if not ok then
                report("font unavailable "..tostring(err))
                s.noText=true
                hide(s,key)
                return false
            end
        end
    end
    -- First result means the font works (ammo fallback). The second
    -- confirms that this particular label is visible in both eye crops.
    return true,paired
end
local function visorText(s,key,x,y,label,w,h,depth)
    if not label or not s.fit then hide(s,key);return end
    local _,paired=caption(s,key,panel(s,x,y,depth),label,w*s.fit,h*s.fit)
    if not paired then hide(s,key) end
    return paired
end

-- Stock notifications need their own copy in each eye. Keep the optional
-- reader isolated so a missing widget or module cannot disable the sight.
local storyOK,storyHud=pcall(require,"story_hud")
if not storyOK or type(storyHud)~="table" or type(storyHud.step)~="function" then storyHud=nil end
local function resetStory()
    if storyHud and storyHud.reset then pcall(storyHud.reset) end
end
local storyKeys={"storyTitle","storyFirst","storySecond","storyThird","storyFourth","storyFifth"}
local function storyIcon(s,texture)
    if not live(texture) then return false end
    if not s.image then s.image=StaticFindObject("/Script/UMG.Image") end
    if not live(s.image) then return false end
    local pt=panel(s,-.187,-.104,storyDepth)
    for i=1,2 do
        local g=anchor(s,i,"storyIcon",pt,.052*s.fit,.052*s.fit)
        if not g then return false end
        if not g.image then
            g.image=spawn(s,s.image,g.obj)
            layout(g.obj:AddChildToCanvas(g.image),0,0,1,1)
        end
        if texture~=g.texture then
            g.image:SetBrushResourceObject(texture)
            g.texture=texture
        end
    end
    return true
end
local function storyProgress(s,percent)
    local pt=panel(s,0,-.177,storyDepth)
    for i=1,2 do
        local g=anchor(s,i,"storyProgress",pt,.303*s.fit,.008*s.fit)
        if not g then return false end
        if not g.fill then
            add(s,g.obj,0,0,1,1,shade)
            g.fill=add(s,g.obj,0,.1,1,.9,green)
        end
        if percent~=g.progress then
            layout(g.fill.slot,0,.1,percent*.01,.9)
            g.progress=percent
        end
    end
    return true
end
local function story(s,ctx)
    if not storyHud or s.storyFailed then return end
    local ok,title,line1,line2,detail
    if not ctx.p.questWheel and s.fit and not s.noText then
        ok,title,line1,line2,detail=pcall(storyHud.step,ctx,s.only)
        if not ok then
            report("story unavailable "..tostring(title))
            s.storyFailed=true
            resetStory()
            title=nil
        end
    end
    local ready=ok and (title and title~="" or line1 and line1~="" or line2 and line2~="")
    local iconReady,barReady=false,false
    if ready then
        local lines=detail and detail.lines or {title,line1,line2}
        local count=#lines
        if detail and detail.icon then
            local copied,visible=pcall(storyIcon,s,detail.icon)
            iconReady=copied and visible==true
        end
        if detail and detail.progress then
            local copied,visible=pcall(storyProgress,s,detail.progress)
            barReady=copied and visible==true
        end
        local dy=count>3 and .028 or .031
        local top=count>3 and -.154+(count-1)*dy or -.063
        for i,key in ipairs(storyKeys) do
            local label=lines[i]
            if not label or label=="" then hide(s,key)
            elseif not visorText(s,key,iconReady and .028 or 0,top-(i-1)*dy,
                    label,iconReady and .355 or .41,i==1 and .0235 or .0215,storyDepth) then ready=false;break end
        end
        if detail and (s.storyName~=detail.source or s.storyPaired~=ready) then
            local a,b=s[1].storyTitle,s[2].storyTitle
            report(("story source=%s rows=%d pair=%s L=(%.3f,%.3f) R=(%.3f,%.3f) icon=%s progress=%s"):format(
                detail.source,count,tostring(ready),a and a.x or -1,a and a.y or -1,b and b.x or -1,b and b.y or -1,
                tostring(iconReady),tostring(detail.progress)))
            s.storyName,s.storyPaired=detail.source,ready
        end
        s.storyVisible=true
    end
    if not ready and s.storyVisible then
        for _,key in ipairs(storyKeys) do hide(s,key) end
        if not title then s.storyName=nil end
        s.storyVisible=false
    end
    if not ready or not iconReady then hide(s,"storyIcon") end
    if not ready or not barReady then hide(s,"storyProgress") end
    if storyHud.presented and not pcall(storyHud.presented,ready==true,iconReady,barReady) then
        resetStory()
    end
end
-- Font-independent counter fallback with the masks of src/rcvr/counter.lua.
local masks={[0]=63,6,91,79,102,109,125,7,127,111}
local bars={{.20,.12,.80,.20},{.75,.18,.88,.48},{.75,.52,.88,.82},
    {.20,.80,.80,.88},{.12,.52,.25,.82},{.12,.18,.25,.48},{.20,.46,.80,.54}}
local function segments(s,pt,n)
    for i=1,2 do
        local count=max(2,#tostring(n))
        local g=anchor(s,i,"segments",pt,.016*count,.027)
        if g and g.value~=n then
            if not g.background then g.background=add(s,g.obj,0,0,1,1,shade) end
            local rest=n
            for j=0,max(count,g.count or 0)-1 do
                local bits=j<count and masks[rest%10] or 0
                for m,r in ipairs(bars) do
                    local idx=j*7+m
                    if j<count then
                        local l,t=1+(r[1]-1-j)/count,r[2]
                        local right,b=1+(r[3]-1-j)/count,r[4]
                        if not g[idx] then
                            g[idx]=add(s,g.obj,l,t,right,b,green)
                        elseif g.count~=count then layout(g[idx].slot,l,t,right,b) end
                    end
                    show(g[idx],bits&(1<<(m-1))~=0)
                end
                rest=rest//10
            end
            g.value,g.count=n,count
        end
    end
end
local function counter(s,w,n)
    local origin=w and w.pose and w.pose.p
    if not (n and point(origin)) then
        hide(s,"ammo");hide(s,"segments");return
    end
    local dist=length(s.head,origin)
    if dist<12 or dist>180 then hide(s,"ammo");hide(s,"segments");return end
    -- Face the player, keep the digits upright and on the inside of the
    -- receiver. The gun's twist must not mirror the readout in the left eye.
    local c=s.head
    local side=(origin.x-c.x)*c.rx+(origin.y-c.y)*c.ry+(origin.z-c.z)*c.rz
    if side>5 then s.sign=-1 elseif side< -5 then s.sign=1 end
    local x=(s.sign or -1)*(w.kind=="pistol" and 5.2 or 7.5)
    local pt={x=origin.x+c.rx*x+c.ux*2.7,y=origin.y+c.ry*x+c.uy*2.7,z=origin.z+c.rz*x+c.uz*2.7}
    local size=min(.037,max(.024,1.65/dist))
    if n~=s.clip then s.clip,s.count=n,string.format("%02d",n) end
    if not caption(s,"ammo",pt,s.count,size*#s.count*.65,size) then
        segments(s,pt,n)
    end
end
local function hint(s,key,v,slide)
    if not point(v) then hide(s,key);return end
    for i=1,2 do
        local g=anchor(s,i,key,v,.033,.031)
        if g and not g.done then
            -- A channel with an open centre at the magazine port and
            -- horizontal rails on the slide. Do not mask the actual slot.
            if slide then
                add(s,g.obj,.12,.07,.88,.21,green)
                add(s,g.obj,.12,.79,.88,.93,green)
            else
                add(s,g.obj,.07,.10,.21,.90,green)
                add(s,g.obj,.79,.10,.93,.90,green)
            end
            g.done=true
        end
    end
end

local okWeapon,weaponHud=pcall(require,"weapon_hud")
local weaponUI={anchor=anchor,add=add,show=show,hide=hide,layout=layout,
    project=project,green=green,shade=shade}
local function candidate(ref)
    if ref and ref.Get and not ref.GetFullName then ref=ref:Get() end
    if live(ref) then return ref end
end
local function interaction(ctx)
    local pawn=ctx.s.pawn
    local input=field(pawn,"PawnInteractionComponent")
    if not live(input) or input.bIsInteracting==true then return end
    local hold=input.bAttemptingInteraction==true
    if not hold and input.bInteractionCandidateInActivationRange~=true then return end
    if not hold and (input.AreInteractionsBlocked and input:AreInteractionsBlocked()
        or pawn.CanInteract and not pawn:CanInteract()) then return end
    local button=ctx.p.armInput and "[A] " or "[E] "
    local ok,target=pcall(function()
        return candidate(field(input,"CurrentInteractionCandidate"))
            or candidate(field(input,"InteractionWith"))
            or candidate(field(ctx.s.pc,"AimingTarget"))
    end)
    if not ok or not target then
        if hold and not ctx.p.armInput then return button.."ДЕРЖИ" end
        return
    end
    local actions=package.loaded.action
    if actions and actions.handsOnly and actions.handsOnly(target) then return end
    if hold then return button.."ДЕРЖИ" end
    if ok and target then
        if field(target,"bUseShootAsInteractionKey")==true then
            return ctx.p.armInput and "КУРОК" or "ЛКМ"
        end
        local path=target:GetFullName():lower()
        if path:find("elevator",1,true) then return button.."ЛИФТ" end
        if path:find("door",1,true) or path:find("gate",1,true) then return button.."ОТКРЫТЬ" end
        if path:find("weapon",1,true) then return button.."ВЗЯТЬ ОРУЖИЕ" end
        if path:find("loot",1,true) or path:find("pickup",1,true) then return button.."ВЗЯТЬ" end
    end
    -- Unidentified engine candidates may be stock throw/grab controls.
    -- Actual VR quest actions are labelled by action.step above this fallback.
    if not ctx.p.armInput then return button.."ДЕЙСТВИЕ" end
end
local function reserveLabel(n)
    if n==99999 then return "ЗАПАС ∞" end
    if number(n) and n>=0 and n<99999 then return "ЗАПАС "..floor(n) end
end
-- Order is shared with controls.lua. Centre and radius are held in the
-- head's view space: locomotion moves the whole panel, reaching moves only
-- the pointer. The two eyes see the very same hand-sized plane in space.
local options={
    {"РЫВОК",0,.170},{"ЩИТ",.214,0},{"ВОЛНА",0,-.170},{"ВРЕМЯ",-.214,0}
}
for i,o in ipairs(options) do o.key="ability"..i end
local selectedInk={R=.48,G=1,B=1,A=1}
local function option(s,w,i,o,x,y,k)
    local active=w.selected==i
    local pt=pin(s.head,w.depth,w.depth*(x+o[2]*k),w.depth*(y+o[3]*k))
    local _,placed=caption(s,o.key,pt,o[1],(active and .184 or .135)*k,(active and .056 or .040)*k)
    if not placed then return false end
    for eye=1,2 do
        local g=s[eye][o.key]
        if (g.active==true)~=active then
            g.text:SetColorAndOpacity({SpecifiedColor=active and selectedInk or green,ColorUseRule=0})
            g.active=active
        end
    end
    return true
end
-- Read the post-IK left palm. A raw grip is a backup only if an optional
-- bind transform is not available. Never infer a hover from the right hand.
local function palm(ctx)
    local pose=ctx.pose
    local hand=pose and pose.left and pose.left.hand
    if not (hand and point(hand.p) and point(pose.origin) and number(pose.yaw)) then
        return ctx.eyes[4]
    end
    local x,y,z=hand.p.x,hand.p.y,hand.p.z
    local b=ctx.body and ctx.body.bind and ctx.body.bind.left
    local d=b and b.handSocket and b.handSocket.p
    local q=hand.q
    if point(d) and q then
        local tx,ty,tz=2*(q.y*d.z-q.z*d.y),2*(q.z*d.x-q.x*d.z),2*(q.x*d.y-q.y*d.x)
        x=x+d.x+q.w*tx+q.y*tz-q.z*ty
        y=y+d.y+q.w*ty+q.z*tx-q.x*tz
        z=z+d.z+q.w*tz+q.x*ty-q.y*tx
    end
    local a=rad(pose.yaw)
    local c,r=cos(a),sin(a)
    return {x=pose.origin.x+c*x-r*y,y=pose.origin.y+r*x+c*y,z=pose.origin.z+z}
end
local function hitTest(w,dx,dy)
    -- Reserve a real neutral area even when the previous cell was enlarged.
    if (dx/.079)^2+(dy/.064)^2<=1 then return 0 end
    local hit,nearest=0,math.huge
    for i,o in ipairs(options) do
        local dist=((dx-o[2])/.144)^2+((dy-o[3])/.119)^2
        if dist<nearest and dist<=(w.selected==i and 1.18^2 or 1) then hit,nearest=i,dist end
    end
    return hit
end
local function axes(h,pt)
    if not point(pt) then return 0,0,0 end
    local a,b,c=pt.x-h.x,pt.y-h.y,pt.z-h.z
    return a*h.fx+b*h.fy+c*h.fz,a*h.rx+b*h.ry+c*h.rz,a*h.ux+b*h.uy+c*h.uz
end
local function selection(w,f,r,u,x,y,k,grip,ctx,h)
    local a=w.origin
    local motion=a and grip and (a.x-grip.x)^2+(a.y-grip.y)^2+(a.z-grip.z)^2
    local distance=(r-w.r)^2+(u-w.u)^2+(f-w.f)^2
    -- The support hand can stay on the gun while the controller reaches
    -- for a label. In that case use its live world pose, never the right hand.
    if motion and motion>=3^2 and distance<1.8^2 then
        f,r,u=axes(h,ctx.eyes[4])
    end
    if f<14 or f>98 then return 0 end
    local dx,dy=(r/f-x)/k,(u/f-y)/k
    if not w.moved then
        if a and (not motion or motion<2.2^2) or not a and distance<2.2^2 then return 0,dx,dy end
        w.moved=true
    end
    return hitTest(w,dx,dy),dx,dy
end
-- A small binocular marker stays on the same plane as the labels. It
-- follows the exact test point, including when a support grip limits IK.
local function cursor(s,w,h,x,y,k,dx,dy)
    if not dx or abs(dx)>.35 or abs(dy)>.29 then hide(s,"choiceDot");return end
    local pt=pin(h,w.depth,w.depth*(x+dx*k),w.depth*(y+dy*k))
    for i=1,2 do
        local g=anchor(s,i,"choiceDot",pt,.014*k,.014*k)
        if not g then hide(s,"choiceDot");return end
        if not g.ready then
            add(s,g.obj,0,0,1,1,glass)
            add(s,g.obj,.16,.16,.84,.84,selectedInk)
            g.ready=true
        end
    end
end
local function wheelPanel(s,ctx,w)
    local p=ctx.p
    w.drawn,w.grip=nil,nil
    if not s.fit or s.noText or p.leftLost or not p.armInput or p.preview then return end
    local pt,h=palm(ctx),s.head
    local grip=p.pose and p.pose[4]
    if not point(grip) then grip=nil end
    local f,r,u=axes(h,pt)
    if not w.depth then
        w.f,w.r,w.u,w.origin=f,r,u,grip
        w.depth=min(57,max(45,f))
        w.x=min(-.085,max(-.24,r/w.depth))
        w.y=min(.035,max(-.135,u/w.depth))
    end
    local left,right,bottom,top=envelope(s,w.depth)
    if not left then return end
    local k=min(1,(right-left)/.70,(top-bottom)/.50)
    if k<=0 then return end
    local x=max(left+.33*k,min(right-.33*k,w.x))
    local y=max(bottom+.22*k,min(top-.22*k,w.y))
    local choice,dx,dy=selection(w,f,r,u,x,y,k,grip,ctx,h)
    w.selected=choice
    for i,o in ipairs(options) do
        if not option(s,w,i,o,x,y,k) then return end
    end
    local text=w.selected>0 and "ОТПУСТИ Y" or "ЛЕВОЙ РУКОЙ"
    local _,paired=caption(s,"title",pin(h,w.depth,x*w.depth,y*w.depth),text,.205*k,.033*k)
    if not paired then return end
    cursor(s,w,h,x,y,k,dx,dy)
    w.drawn,w.grip=p.ns,grip
    return true
end
local function commands(s,ctx)
    local w=ctx.p.questWheel
    if not w and not s.wheel then return end
    s.wheel=w~=nil
    if w and wheelPanel(s,ctx,w) then return end
    if w then w.selected=0;hide(s,"title") end
    hide(s,"choiceDot")
    for _,o in ipairs(options) do hide(s,o.key) end
end
local function prompt(s,ctx,stats)
    local p=ctx.p
    local action=ctx.action
    if action and action.label then
        local prefix=action.spike and "ШТЫРЬ  " or action.approach and "БЛИЖЕ  " or action.touch and "ЛАДОНЬ  " or action.hold and "[A] ДЕРЖИ " or "[A] "
        s.title,s.due=action.guide or prefix..action.label,nil
    elseif ctx.actionChecked then
        s.title,s.due=nil,nil
    elseif not s.due or p.ns>=s.due or s.arm~=p.armInput then
        local ok,title=pcall(interaction,ctx)
        s.title,s.due,s.arm=ok and title or nil,p.ns+80000000,p.armInput
    end
    local title=s.title
    if not title and stats.showSafety then title="ОГОНЬ ЗАБЛОКИРОВАН" end
    commands(s,ctx)
    local wheel=p.questWheel
    if not wheel and not action and p.x and not ctx.scan then
        local hp=s.percent and s.percent<100 and tostring(s.percent).."%"
        local reserve=reserveLabel(stats.reserve)
        if hp or reserve then title=(hp and "HP "..hp or "")..(hp and reserve and "   " or "")..(reserve or "") end
    end
    -- Keep room between a low action prompt and the lower health line.
    local objective=action and action.objective
    if not wheel then
        if p.questNotice and not (p.a or p.b or p.x) then title,objective=p.questNotice,true end
        visorText(s,"title",0,-.245,title,objective and .278 or .198,objective and .032 or .0235,noticeDepth)
    end
    local spare=stats.spare and stats.spare.p
    if point(spare) and not stats.tokenVisible then
        local h=s.head
        local pt={x=spare.x+5*h.ux,y=spare.y+5*h.uy,z=spare.z+5*h.uz}
        caption(s,"spare",pt,s.kind=="shotgun" and "ПАТРОН" or "МАГАЗИН",.105,.029)
    else hide(s,"spare") end
end

-- A single cycling target, as in 0.0.49. Place the converging bars at
-- the *same world point* in both views. The neutral colour wash and the
-- acquisition sweep are duplicated per eye, below the marker row.
local cardinal={"N","NE","E","SE","S","SW","W","NW"}
local tint={R=.012,G=.33,B=.135,A=.066}
local tick={R=.01,G=1,B=.175,A=.71}
local contacts={"other1","other2","other3"}
local function brackets(s,g,colour)
    if g.ready then return end
    for _,u in ipairs({0,.74}) do
        for _,j in ipairs({0,.74}) do
            local a,b=u==0 and 0 or .945,j==0 and 0 or .955
            add(s,g.obj,a,j,a+.055,j+.26,colour)
            add(s,g.obj,u,b,u+.26,b+.045,colour)
        end
    end
    g.ready=true
end
local function secondary(s,scan)
    local j=0
    if scan and scan.point and scan.visible then
        for k,r in ipairs(scan.visible) do
            if k~=scan.index and j<3 and point(r.p) then
                j=j+1
                local width=max(.033,min(.126,42/max(64,length(s.head,r.p))))
                for i=1,2 do
                    local g=anchor(s,i,contacts[j],r.p,width,width*1.35)
                    if g then brackets(s,g,tick) end
                end
            end
        end
    end
    for k=j+1,s.markers or 0 do hide(s,contacts[k]) end
    s.markers=j
end
local taskRows={"objective1","objective2","objective3","objective4"}
local function guide(s,pt,key,title)
    local labelKey=key.."Range"
    if not point(pt) or not s.fit then hide(s,key);hide(s,labelKey);return end
    local c=s.head
    local x,y,z=pt.x-c.x,pt.y-c.y,pt.z-c.z
    local depth=x*c.fx+y*c.fy+z*c.fz
    local side=x*c.rx+y*c.ry+z*c.rz
    local up=x*c.ux+y*c.uy+z*c.uz
    local meters=max(1,floor(math.sqrt(x*x+y*y+z*z)*.01+.5))
    local rx,uy=side/max(depth,1),up/max(depth,1)
    local edgeOnly=depth<9 or abs(rx-s.vx)>.286*s.fit or abs(uy-s.vy)>.149*s.fit
    local text=title.." "..meters.." М"
    if edgeOnly then
        -- Offscreen and rear directions share one head-relative bearing
        -- for both eyes. Do not clamp an eye projection independently.
        local right=side>=0
        local cue=depth<0 and (right and "СПРАВА СЗАДИ" or "СЛЕВА СЗАДИ") or
            abs(up)>abs(side) and (up>0 and "ВВЕРХ" or "ВНИЗ") or (right and ">" or "<")
        hide(s,key)
        visorText(s,labelKey,right and .235 or -.235,key=="mission" and .279 or .305,
            text.."  "..cue,.205,.021,noticeDepth)
        return
    end
    local d=max(100,depth)
    local mark=pin(c,d,d*rx,d*uy)
    for i=1,2 do
        local g=anchor(s,i,key,mark,.026*s.fit,.026*s.fit)
        if not g then hide(s,key);hide(s,labelKey);return end
        if not g.done then
            add(s,g.obj,.20,.20,.80,.80,shade)
            add(s,g.obj,.36,.36,.64,.64,green)
            for _,u in ipairs({0,.91}) do
                add(s,g.obj,u,.23,u+.09,.77,edge)
                add(s,g.obj,.23,u,.77,u+.09,edge)
            end
            g.done=true
        end
    end
    local _,shown=caption(s,labelKey,pin(c,d,d*rx,d*(uy-.027*s.fit)),text,.115*s.fit,.019*s.fit)
    if not shown then hide(s,labelKey) end
end
local function mission(s,goal)
    local rows=goal and goal.lines
    local active=rows and #rows>0
    if not goal and not s.hasGoal then return end
    s.hasGoal=goal~=nil
    local t=goal and goal.point
    local side=s.taskSide or .231
    if t then
        local x,y,z=t.x-s.head.x,t.y-s.head.y,t.z-s.head.z
        local rx=x*s.head.rx+y*s.head.ry+z*s.head.rz
        if abs(rx)>.13*max(1,x*s.head.fx+y*s.head.fy+z*s.head.fz) then side=rx>0 and -.231 or .231 end
    end
    s.taskSide=side
    visorText(s,"objective",side,.144,active and "ЗАДАНИЕ" or nil,.112,.021,noticeDepth)
    for i,k in ipairs(taskRows) do
        visorText(s,k,side,.144-.025*i,rows and rows[i],.221,.023,noticeDepth)
    end
    guide(s,t,"mission","ЦЕЛЬ")
    guide(s,goal and goal.customPoint,"pin","МЕТКА")
end
local function scanner(s,ctx,stats)
    local scan=ctx.scan
    if not scan and not s.scanning then return end
    s.scanning=scan~=nil
    mission(s,scan and not ctx.p.questWheel and scan.goal or nil)
    if not scan then
        secondary(s,nil);hide(s,"targetInfo");hide(s,"tint");hide(s,"readout");hide(s,"scanX");hide(s,"scanY");hide(s,"frame")
        return
    end
    local now=ctx.p.ns
    local f=max(0,min(1,(now-scan.started)/230000000))
    for i=1,2 do
        local c=s[i]
        if not c.tint then
            c.tint=add(s,s.root,(i-1)*.5,.034,i*.5,.035)
            add(s,c.tint.obj,0,0,1,1,tint)
            add(s,c.tint.obj,0,.996,1,1,tick)
        end
        if f~=c.tint.progress then
            layout(c.tint.slot,(i-1)*.5,.034,i*.5,.035+f*.93)
            c.tint.progress=f
        end
        show(c.tint,true)
    end
    local heading=floor(((ctx.eyes[1].yaw or 0)+22.5)%360/45)+1
    local hp=s.percent and ("   HP "..s.percent.."%") or ""
    local reserve=reserveLabel(stats.reserve)
    local ammo=reserve and "   "..reserve or ""
    local label=(scan.count or 0)>0 and ("ЦЕЛИ "..scan.count) or "ПОИСК"
    local deg=floor(((ctx.eyes[1].yaw or 0)%360+2.5)/5)*5%360
    local wheel=ctx.p.questWheel
    if wheel then hide(s,"readout")
    else
        local text=("%s %03d°    СКАНЕР    %s%s%s"):format(cardinal[heading],deg,label,hp,ammo)
        visorText(s,"readout",0,.235,text,.412,.024,noticeDepth)
    end
    secondary(s,not wheel and scan or nil)
    local pt=scan.point
    if not point(pt) or wheel then
        hide(s,"targetInfo")
        hide(s,"scanX");hide(s,"scanY");hide(s,"frame")
        return
    end
    local distance=length(s.head,pt)
    local info=("%02d / %02d    %s    %d М"):format(scan.index or 1,scan.count or 1,
        scan.role or "ПРОТИВНИК",max(1,floor(distance*.01+.5)))
    if scan.vitals then info=info.."    "..scan.vitals.."%" end
    visorText(s,"targetInfo",0,.193,info,.297,.0215,noticeDepth)
    local remain=(1-max(0,min(1,(now-scan.since)/320000000)))^2
    local width=max(.066,min(.25,65/max(64,length(s.head,pt))))+.23*remain
    for i=1,2 do
        local c=s[i]
        local x,y=project(c,pt)
        local h,v,frame=group(s,c,"scanX"),group(s,c,"scanY"),group(s,c,"frame")
        if not h.ready then
            add(s,h.obj,0,0,1,1,tick)
            add(s,v.obj,0,0,1,1,tick)
            brackets(s,frame,green)
            h.ready=true
        end
        if x and x>.025 and x<.975 and y>.05 and y<.95 then
            if h.lock~=scan.locks or h.start~=scan.started then
                h.lock,h.start=scan.locks,scan.started
                h.from=v.on and v.x or (x>=.5 and .05 or .95)
                v.from=h.on and h.y or (y>=.5 and .07 or .93)
            end
            local u=x+(h.from-x)*remain
            local j=y+(v.from-y)*remain
            place(v,i,c,u,.50,.0038/c.xscale,.88/c.yscale)
            place(h,i,c,.5,j,.92/c.xscale,.0038/c.yscale)
            place(frame,i,c,u,j,width,width*1.35)
        else show(h,false);show(v,false);show(frame,false) end
    end
end

local function dispose()
    local s=state
    state=nil
    if s and s.layer.family then display.familyHUD(s.layer) end
    if s then resetStory() end
    if s and s.root then
        pcall(function() if live(s.root) then s.root:RemoveFromParent() end end)
    end
end
function M.reset()
    dispose()
    failed,failedStory,trace,repair=nil,nil,nil,nil
end
-- The two HUD modes share one overlay. A display replacement must put
-- stock labels back without invalidating the firing ray for this pose.
function M.releaseLayer(handle)
    if not handle then return end
    if state and state.layer==handle then dispose() end
    if failed==handle then failed=nil end
    if failedStory==handle then failedStory=nil end
    if repair and repair.layer==handle then repair=nil end
end
function M.resetStoryOnly()
    if state and state.only then dispose() end
    if repair and repair.only then repair=nil end
    failedStory=nil
end
local function step(ctx,w,stats,only)
    if state and (state.layer~=ctx.layer or state.only~=only) then dispose() end
    if state and not live(state.root) then
        -- Only a previously working canvas is recoverable. Release all
        -- children and the stock mask immediately, even during backoff.
        repair={layer=ctx.layer,only=only,due=state.nextRepair or 0}
        state.root=nil
        dispose()
    end
    if not state then
        if repair and (repair.layer~=ctx.layer or repair.only~=only) then repair=nil end
        if repair and ctx.p.ns<repair.due then return false end
        state={layer=ctx.layer,only=only,head={},[1]={},[2]={}}
        state.lib=StaticFindObject("/Script/Engine.Default__GameplayStatics")
        state.canvas=StaticFindObject("/Script/UMG.CanvasPanel")
        state.border=StaticFindObject("/Script/UMG.Border")
        assert(live(state.lib) and live(state.canvas) and live(state.border),"missing brush class")
        state.root=assert(display.overlay(ctx.layer),"no HUD surface")
        assert(live(state.root),"invalid HUD surface")
        if repair then
            -- Restore once in the same frame, then at most once a second
            -- if the game keeps collecting the new subtree.
            state.nextRepair,repair=ctx.p.ns+1000000000,nil
            report("restored overlay")
        end
    end
    local s=state
    local aspect=ctx.p.w/ctx.p.h
    -- UE's emulated stereo uses a fixed 4:3 projection in Rogue City
    -- (100 degrees horizontal). UB (90 degrees) uses the eye aspect.
    -- The HUD is drawn before Direct removes the top marker row.
    if ctx.p.family then
        -- The actual packed viewport is 16:9 including the hidden strip.
        -- Do not use the unpadded XR recommendation to place UB text.
        if ctx.p.fov==100 then aspect=4/3 elseif ctx.p.fov==90 then aspect=8/9 end
    end
    -- In a director shot both eyes and the visor undergo the same rigid
    -- transform. Project in tracking space without moving the game camera.
    local eyes=only and ctx.p.pose or ctx.eyes
    camera(s.head,eyes[1],aspect)
    camera(s[1],eyes[2],aspect,ctx.p.trim and ctx.p.trim[1])
    camera(s[2],eyes[3],aspect,ctx.p.trim and ctx.p.trim[2])
    visor(s)
    if only then story(s,ctx);return true end
    health(s,ctx)
    scanner(s,ctx,stats)
    local pt,n
    if w and w.held and not w.carry and not w.spinning then
        if not stats.storySafe then pt=point(stats.hit) and stats.hit or M.trace(ctx,w) end
        n=stats.ammo
        if n==nil and live(w.actor) then n=field(w.actor,"CurrentAmmoInClip") end
        if not (number(n) and n>=0 and n<=9999) then n=nil else n=floor(n) end
    end
    cross(s,ctx,w,pt,n)
    if not (okWeapon and weaponHud.step(weaponUI,s,ctx,w,stats,n)) then
        counter(s,w,n)
        hint(s,"port",stats.portHint,false)
        hint(s,"slide",stats.slideHint,true)
    end
    s.kind=w and w.kind
    story(s,ctx)
    prompt(s,ctx,stats)
    if s.layer.family then
        display.familyHUD(s.layer,s.fit and not s.noText and ctx or nil,s.root,s.percent~=nil)
    end
    if not s.reported or (pt and not s.tracked) then
        report("stereo hp="..tostring(s.percent or s.hp).. " ammo="..tostring(n).." aim="..
            (pt and string.format("%.1fcm",length(s.head,pt)) or "off"))
        s.reported,s.tracked=true,pt~=nil
    end
    return true
end
local empty={}
function M.storyOnly(ctx)
    if not storyHud or not ctx.layer or failedStory==ctx.layer then return false end
    local ok,result=pcall(step,ctx,nil,empty,true)
    if ok then return result end
    dispose()
    failedStory=ctx.layer
    report("story only unavailable "..tostring(result))
    return false,result
end
function M.step(ctx,w,stats)
    if not ctx.layer or failed==ctx.layer then return false end
    local ok,result=pcall(step,ctx,w,stats or empty)
    if ok then return result end
    dispose()
    failed=ctx.layer
    report("disabled "..tostring(result))
    return false,result
end
return M
