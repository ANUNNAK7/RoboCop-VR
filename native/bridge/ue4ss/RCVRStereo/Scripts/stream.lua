-- Two 256-byte blocks. The view and optional articulated pose share an ID.
local M={}
local function range(n,a,b) return n>=a and n<=b end
function M.parse(s,now)
    if type(s)~="string" or #s~=512 or s:sub(1,4)~="RCV2" then return nil,"format" end
    local token,id,stamp,flags,w,h,fov,at=string.unpack("<I4I4I4I4I4I4f",s,5)
    if flags&1==0 then return nil,"idle" end
    -- XR, monitor preview, camera log, or one hidden diagnostic pair.
    -- Only visible stereo modes can suppress the main viewport's 3D pass.
    local trim,profile,eyeProbe,rawEyes
    -- Reserved profile 3. Older adapters explicitly reject it, so they
    -- cannot accidentally put SceneCaptures over the engine's stereo view.
    local family=flags==0x46534dd9
    if family then
        flags,profile=1,"fast"
    elseif flags&64~=0 then
        local low=flags&255
        -- Only packed live feeds may request a per-eye graphics profile.
        -- Strip extension bits before processing desktop/action flags.
        if low&128~=0 then
            -- 110 probes the pair while still showing ordinary eye images.
            -- 100 requests a HUD-only surface after the GPU pair is known.
            -- Neither mode grants diagnostic export or monitor preview.
            if low&4~=0 then
                eyeProbe,rawEyes=true,low&6==4
                low=low&0xf9
            end
            local code=low&24
            if code==24 then return nil,"packing" end
            profile=code==0 and "fast" or (code==8 and "lite" or "cadence")
            low=low&0x67
        end
        if low~=65 and low~=97 then return nil,"packing" end
        local function unpackTrim(v)
            local l,t,r,b=(v>>8)&63,(v>>14)&63,(v>>20)&63,(v>>26)&63
            return {x=l/256,y=t/256,w=(256-l-r)/256,h=(256-t-b)/256}
        end
        trim={unpackTrim(flags),unpackTrim(string.unpack("<I4",s,229))}
        flags=low&63
    end
    if flags~=1 and flags~=3 and flags~=33 and flags~=35 and flags~=11 and flags~=23 then return nil,"mode" end
    local valid,gestures=string.unpack("<I4I4",s,225)
    local tail,complement=string.unpack("<I4I4",s,249)
    if token==0 or token+complement~=0xffffffff or tail~=id or valid&7~=7 then return nil,"torn" end
    if math.abs(stamp-now)>1 then return nil,"expired" end
    local cap=eyeProbe and 3072 or 2560
    if not(range(w,128,cap) and range(h,128,cap) and w*h<=8750000 and range(fov,20,165)) then return nil,"bounds" end
    local packet={token=token,id=id,w=w,h=h,fov=fov,flags=flags,profile=profile,eyeProbe=eyeProbe,family=family,
        rawEyes=rawEyes,gestures=trim and (gestures&255) or gestures,trim=trim,pose={}}
    for j=1,7 do
        if valid&(1<<(j-1))~=0 then
            local x,y,z,p,yaw,r=string.unpack("<ffffff",s,at)
            if not (range(x,-500,500) and range(y,-500,500) and range(z,-500,500)
                and range(p,-90.01,90.01) and range(yaw,-180.01,180.01) and range(r,-180.01,180.01)) then
                return nil,"pose"
            end
            packet.pose[j]={x=x,y=y,z=z,pitch=p,yaw=yaw,roll=r,fov=fov}
        end
        at=at+24
    end
    local l,r=packet.pose[2],packet.pose[3]
    local ipd2=(l.x-r.x)^2+(l.y-r.y)^2+(l.z-r.z)^2
    if not range(ipd2,1,225) then return nil,"ipd" end
    local a,b,c,d,ns=string.unpack("<ffffi8",s,at)
    if ns<=0 or not(range(a,0,1) and range(b,0,1) and range(c,0,1) and range(d,0,1)) then return nil,"input" end
    packet.leftGrip,packet.rightGrip,packet.leftTrigger,packet.rightTrigger,packet.ns=a,b,c,d,ns
    packet.shoulderDraws,packet.hipPresses,packet.hipDraws=string.unpack("<I4I4I4",s,233)
    if (eyeProbe or family) and (profile=="fast" or profile=="lite") then
        packet.stableShadows=packet.hipDraws&0x80000000~=0
        packet.fullFX=packet.hipDraws&0x40000000~=0
        packet.hipDraws=packet.hipDraws&0x3fffffff
        if family then
            packet.cinematicFX=packet.hipDraws&0x20000000~=0
            packet.familyScale=packet.hipDraws&0x10000000~=0 and 80 or 100
            packet.latency=(packet.hipDraws>>26)&3
            packet.familyTextures=packet.hipDraws&0x02000000~=0
            packet.familyTaa=packet.hipDraws&0x01000000~=0
            packet.familyPacing=packet.hipDraws&0x00800000~=0
            packet.hipDraws=packet.hipDraws&0x007fffff
        end
    end
    -- The high byte counts consecutive focused, tracked-head samples with
    -- live stick actions. A grip can be outside the HMD cameras while its
    -- thumbstick still updates. Only a new host can certify that case.
    -- A zero byte keeps the old requirement for both tracked grips.
    local run=(valid>>24)&255
    if flags&2==0 and valid&0x87==0x87 and (run>0 or valid&31==31) then
        local lx,ly,rx,ry=string.unpack("<bbbb",s,245)
        if lx~=-128 and ly~=-128 and rx~=-128 and ry~=-128 then
            packet.lx,packet.ly,packet.rx,packet.ry=lx/127,ly/127,rx/127,ry/127
            packet.stickRun=run
        end
    elseif (flags==1 or flags==33) and run>=2 and valid&0xff80==0 and a==0 and b==0 and c==0 and d==0
        and s:sub(257,260)~="VRM1" and s:sub(257,260)~="VRT1" then
        -- The host observed live axes but withheld video authorization.
        -- Do not populate normal axes, arm actions or a valid stickRun.
        local lx,ly,rx,ry=string.unpack("<bbbb",s,245)
        if lx~=-128 and ly~=-128 and lx*lx+ly*ly>(127*.18)^2 and rx*rx+ry*ry<(127*.24)^2 then
            packet.walkGap={run=run,x=lx/127,y=ly/127}
        end
    end
    -- Right-hand-only control is an explicit live host mode. No virtual
    -- left pose or synthetic left trigger is supplied to the game.
    local rightOnly=valid&31==0x17 and valid&0x300==0x100 and (packet.stickRun or 0)>0
    if flags&2==0 and (valid&31==31 or rightOnly) then
        packet.armInput=valid&0x300==0x100
        packet.preview=valid&0x300==0x200
        if packet.armInput then
            packet.a,packet.b=valid&0x400~=0,valid&0x800~=0
            packet.r3=valid&0x8000~=0
            if rightOnly then
                packet.leftLost=true
                packet.leftGrip,packet.leftTrigger=0,0
                packet.x,packet.y,packet.l3=false,false,false
            else
                packet.x,packet.y=valid&0x1000~=0,valid&0x2000~=0
                packet.l3=valid&0x4000~=0
            end
        end
    end
    local kind=s:sub(257,260)
    if kind=="IK02" or kind=="QAE2" then
        if kind=="QAE2" and string.unpack("<I4",s,261)==packet.id and
            string.unpack("<I4",s,509)==packet.id then packet.testEyes=true end
        packet.ik=s
        local lean=(valid>>16)&255
        packet.lean=lean<=176 and lean/16 or 0
    end
    if kind=="QAE1" and string.unpack("<I4",s,261)==packet.id and
        (string.unpack("<I4",s,509) ~ packet.id)==0xffffffff then packet.testEyes=true end
    if kind=="VRT1" and flags&2==0 and valid&0xff80==0 and a==0 and b==0 and c==0 and d==0 then
        local seq,serial,step=string.unpack("<I4I4f",s,261)
        if seq==packet.id and (string.unpack("<I4",s,509) ~ seq)==0xffffffff and
            ((serial==0 and step==0) or (serial>0 and serial<=seq and seq-serial<=32 and (step==1 or step==-1))) then
            packet.menu={tab=step,serial=serial,token=token}
        end
    elseif kind=="VRM1" then
        local seq,bits,pitch,roll,l,r=string.unpack("<I4I4ffff",s,261)
        if seq==packet.id and (string.unpack("<I4",s,509) ~ seq)==0xffffffff and bits<0x20000
            and range(pitch,-90,90) and range(roll,-90,90) and range(l,0,85) and range(r,0,85) then
            packet.menu={bits=bits,pitch=pitch,roll=roll,l=l,r=r}
        end
    end
    return packet
end
-- UE player camera supplies only position and body heading in VR. The
-- rotation of each optical axis, including its cant, is already in the packet.
-- In the monitor test follow the original pitch as well, so mouse look works.
function M.world(s,packet)
    local rad=math.rad(s.yaw)
    local a,b=math.cos(rad),math.sin(rad)
    local pitch=packet.flags&2~=0 and s.pitch or 0
    local result={}
    for i=1,7 do
        local p=packet.pose[i]
        if p then
            result[i]={x=s.x+p.x*a-p.y*b,y=s.y+p.x*b+p.y*a,z=s.z+p.z,
                       pitch=p.pitch+pitch,yaw=(s.yaw+p.yaw+180)%360-180,roll=p.roll,fov=p.fov}
        end
    end
    return result
end
-- Bind transforms are reported once per visual actor. A missing optional
-- joint is encoded as a zero quaternion, never used as a rotation.
function M.skeleton(bind,p,height)
    if not range(height,55,245) then return nil end
    local parts={string.pack("<c4I4I4f","BND2",p.token,p.id,height)}
    local function vec(v)
        parts[#parts+1]=v and string.pack("<fff",v.x,v.y,v.z) or string.rep("\0",12)
    end
    vec(bind.head);vec(bind.footL);vec(bind.footR)
    for _,a in ipairs({bind.left,bind.right}) do
        for _,id in ipairs({"upper","lower","hand","cuff"}) do
            local j=a[id]
            vec(j and j.p)
            parts[#parts+1]=j and string.pack("<ffff",j.q.x,j.q.y,j.q.z,j.q.w) or string.rep("\0",16)
        end
        vec(a.finger);vec(a.edge)
    end
    parts[#parts+1]=string.pack("<I4",p.id)
    local raw=table.concat(parts)
    if #raw==328 then return raw end
end
function M.body(p,s,generation)
    local raw=p.ik
    if not raw then return end
    local id,gen,x,y,z,yaw,at=string.unpack("<I4I4ffff",raw,261)
    if id~=p.id or gen~=generation or string.unpack("<I4",raw,509)~=id
        or not(range(x,-500,500) and range(y,-500,500) and range(z,-500,500)
        and range(yaw,-180.01,180.01)) then return end
    local angle=math.rad(s.yaw)
    local a,b=math.cos(angle),math.sin(angle)
    local result={
        origin={x=s.x+a*x-b*y,y=s.y+b*x+a*y,z=s.z+z},
        yaw=(s.yaw+yaw+180)%360-180,left={},right={}
    }
    for _,arm in ipairs({result.left,result.right}) do
        for _,name in ipairs({"upper","lower","hand","cuff"}) do
            local px,py,pz,qx,qy,qz,qw
            px,py,pz,qx,qy,qz,qw,at=string.unpack("<fffffff",raw,at)
            local n=qx*qx+qy*qy+qz*qz+qw*qw
            if not (name=="cuff" and n==0) then
                if not(range(n,.98,1.02) and range(px,-500,500) and range(py,-500,500)
                    and range(pz,-500,500)) then return end
                arm[name]={p={x=px,y=py,z=pz},q={x=qx,y=qy,z=qz,w=qw}}
            end
        end
    end
    return result
end
function M.reader(path)
    local file,previous,at,duplicate
    local function close()
        if file then file:close() end
        file,previous,duplicate=nil,nil,nil
    end
    local function read()
        if not file then
            file=io.open(path,"rb")
            if not file then return nil,"no_channel" end
            file:setvbuf("no")
        end
        if not file:seek("set",0) then close(); return nil,"seek" end
        local data=file:read(512)
        if not data then close(); return nil,"empty" end
        local now=os.time()
        -- Faster UE ticks can read the same 512 bytes several times. Only
        -- the sequence guard consumes this immutable duplicate header.
        if data==previous and at==now and duplicate then return duplicate end
        local packet,err=M.parse(data,now)
        if packet then
            previous,at=data,now
            duplicate=duplicate or {}
            duplicate.id,duplicate.token,duplicate.ns=packet.id,packet.token,packet.ns
        else previous=nil end
        return packet,err
    end
    return read,close
end
return M
