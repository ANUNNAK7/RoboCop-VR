-- Right shoulder draw. Input is the raw tracked controller in world cm,
-- before IK or contact constraints. The host owns inventory and input routing.
local Shoulder={}

function Shoulder.reset(s)
    if s then s.rig,s.down,s.used=nil,nil,nil end
end

local function valid(p)
    return p and p.x and p.y and p.z and p.x*p.x+p.y*p.y+p.z*p.z<math.huge
end

-- Call every frame, including blocked frames. The first valid sample
-- establishes a baseline. No buffered Grip may survive a tracking gap.
function Shoulder.step(s,dt,rig,grip,allowed)
    local hand=rig and rig.r and rig.r.controller
    if not (rig and rig.shown and dt and dt>=.001 and dt<=.055
        and type(grip)=="boolean" and valid(hand) and valid(rig.eye)
        and valid(rig.pack) and valid(rig.rightPack)) then
        Shoulder.reset(s)
        return false
    end
    local right,left,eye=rig.rightPack,rig.pack,rig.eye
    local rx,ry=right.x-left.x,right.y-left.y
    local width2=rx*rx+ry*ry
    if not (width2>=1 and width2<=100^2) then Shoulder.reset(s);return false end
    if rig~=s.rig then
        Shoulder.reset(s)
        s.rig=rig
    end
    local edge=allowed and grip and s.down==false
    if allowed then s.down=grip else s.down=nil end
    if not (edge or s.used) then return false end

    -- Both ammo anchors share body yaw. Their difference gives the right
    -- axis even while looking down or turning the head independently.
    local width=math.sqrt(width2)
    local x,y,z=hand.x-eye.x,hand.y-eye.y,hand.z-eye.z
    local forward=(x*ry-y*rx)/width
    local lateral=(x*rx+y*ry)/width
    -- A short vertical extension covers an overhand reach. Keep the
    -- shoulder separate from face-level interactions and the thigh tray.
    local dx,dy,dz=hand.x-right.x,hand.y-right.y,hand.z-right.z
    dz=math.max(0,dz-5,-dz)
    local d2=dx*dx+dy*dy+dz*dz
    if s.used then
        if d2>=42^2 or forward>=15 or lateral<=0 or z<=-39 then s.used=nil end
        return false
    end
    if d2>35^2 or forward>8 or lateral<6 or z< -31 then return false end
    if lateral<16 and forward> -10 and not (z>=12 and forward<=0) then return false end
    s.used=true
    return true
end

return Shoulder
