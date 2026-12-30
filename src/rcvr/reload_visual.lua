-- Local-only details on the avatar's temporary owner. A component moves
-- once per material group. The ribs, rims and feed lips are baked into
-- local instances once, never updated individually during tracking.
local Visual={}
Visual.__index=Visual
local I={x=0,y=0,z=0,w=1}
local function vec(x,y,z) return {x=x,y=y,z=z} end
-- LOD0 reference measurements from the two installed builds. Use the
-- rigid vertices of the named bone (including its descendants), not the
-- end marker or a guessed pivot. All coordinates in component-space cm.
-- +Z points into the feed, +X is the forward edge of a magazine.
local profiles={}
local function ammo(classes,token,w,d,h,path,n,index,key,center,axis,tilt,root)
    local p={token=token,width=w,depth=d,length=h,tip=h*.5,center=center,
        count=n,index=index,key=key or "weapon_magazine",root=root or "weapon_root",
        axis=axis,tilt=tilt or 0}
    if path then
        local prefix=path:sub(1,1)=="@" and "/Game/Animations/RoboAvatar/Weapons/" or "/Game/Meshes/Weapons/"
        p.path="SkeletalMesh "..prefix..path:gsub("^@","").."."..path:match("([^/]+)$")
        p.asset=p.path:lower()
    end
    for name in classes:gmatch("%S+") do profiles["wp_"..name:lower().."_c"]=p end
    return p
end
local auto=ammo("BerettaAuto9","spare",5.58,2.91,16.4,"BerettaAuto9/Beretta_mesh",12,8,nil,vec(.01,-.82,-2.19),nil,15)
local legacy=ammo("","spare",4.22,2.28,17.38,"BerettaAuto9/SK_BerettaAuto9",6,5,nil,vec(.02,-6.34,14.09),"vertical",15)
ammo("Pistol","spare",5.16,2.01,13.93,"TerminatorWeapons/Pistol/SK_Pistol",6,5,nil,vec(-.06,-6.33,14.40),"vertical",15)
ammo("SigSauer SigSauer_SQUlysses","spare",4.57,2.64,15.77,"SigSauer/SK_SigSauer",8,4,nil,vec(-.05,-.76,-.96),nil,15)
ammo("DesertEagle","spare",9.09,4.67,19.16,"DesertEagle/SK_DesertEagle",9,2,nil,vec(-.09,-1.27,-1.69),nil,15)
ammo("SmgUzi","short",3.98,2.64,24.26,"SmgUzi/SK_UZI",6,4,nil,vec(0,.26,-5.4))
ammo("IntraTec","short",4.18,3.10,25.3,"Intratec/Intratec",10,2,"magazine",vec(0,12.17,-5.5))
ammo("SterlingMk6","short",7.02,2.91,36.87,"SterlingMk6/Sk_sterlingMK6",14,6,nil,vec(16.38,15.97,8.43),"side",-18)
ammo("AKM","curved",8.58,3.10,22.16,"AKM/SK_AKM",5,3,nil,vec(0,12.1,-6.38),nil,-9)
ammo("SteyrAUG","long",10.25,4.46,23.38,"SteyrAUG/SK_SteyrAUG",6,2,nil,vec(-1.35,-17.01,-4.12),nil,-13)
ammo("HKG11","long",3.60,1.32,44.33,"HKG11/SK_HKG11",8,6,nil,vec(0,10.69,13.22),"vertical")
ammo("SniperRifle","long",8.39,2.45,8.53,"TerminatorWeapons/RailGun/SK_RailGun",4,2,nil,vec(.17,-8.02,31.09),"vertical")
ammo("BarrettM82_Sniper","long",16.37,4.61,21.89,"BarrettM82/SK_BarrettSniper",10,7,nil,vec(.34,16.45,.18))
ammo("BarrettM82_explosive","long",16.37,4.61,21.89,"BarrettM82/SK_BarrettM82",10,7,nil,vec(.34,16.45,.18))
ammo("HK21","box",7.85,3.54,16.99,"HK21/SK_HK21",6,2,nil,vec(0,16.2,2))
ammo("BrowningM60","box",13.01,19.37,16.58,"BrowningM60/SK_M60",23,6,"box",vec(11.12,10.29,2.85),"side",0,"root")
ammo("Mossberg","shell",2.75,2.74,7.78,"@Mossberg/SK_Mossberg500",7,6,"weapon_ammo",vec(0,4.85,-6.54),"axial")
ammo("MossbergBullpup","shell",2.75,2.74,7.78,"MossbergBullpup/SK_MossbergBullPulp",8,5,"weapon_bullet_01",vec(0,-11,13.96),"axial")
ammo("Spas12","shell",2.75,2.74,7.78,"Spas12/SK_Spas12",11,7,"weapon_bullet_01",vec(0,30.04,9.96),"axial")
ammo("GrenadeLauncher GrenadeLauncherM79","round",4.54,4.54,10.84,"TerminatorWeapons/DLC1/M79_GrenadeLauncher/SK_GrenadeLauncherM79",6,4,"weapon_ammo",vec(-.02,-10.49,20.64),"identity")
ammo("MM1GL","round",5.22,5.22,14.77,"MM1GrenadeLauncher/SK_M11",18,6,"bullet_01",vec(10.65,22.75,-10.64),"axial",0,"mm1_root")
ammo("RocketLauncher","tube",6.16,6.16,30.92,"@ATGM_Launcher/SK_ATGM",5,1,"rocket_mdl",vec(0,0,0),"axial",0,"geometry")
ammo("ATGM","tube",8.48,8.48,33.39,"ATGM_Launcher/SK_ATGM_Launcher",9,7,"rocket",vec(0,.56,14),"axial",0,"sk_atgm_launcher")
ammo("Cryo","cell",7.89,7.89,20.28,"DLC1/FreezeingGun/SK_FreezeGun",4,2,"weapon_ammo",vec(10.2,77.46,-2.94),"axial")
-- No separately weighted round or box in these four installed meshes.
local remington=ammo("ShotgunRemington","shell",2.75,2.74,7.78)
local shellDonors={"WP_MossbergBullpup_C","WP_Spas12_C","WP_Mossberg_C"}
ammo("Hecklerkoch","curved",11.64,24.83,18.55)
ammo("FnMinimi","box",9.79,24.09,19.95)
ammo("Minigun","box",14.4,15.6,17.8)
function Visual.dimensions(class)
    return type(class)=="string" and profiles[class:lower()] or nil
end
local function turn(pitch,yaw)
    if not pitch and not yaw then return I end
    local a=math.rad(pitch or yaw)*.5
    return {x=0,y=pitch and math.sin(a) or 0,z=yaw and math.sin(a) or 0,w=math.cos(a)}
end
-- Rows are cm offsets in the group's own frame, dimensions, optional Y/Z angle.
local function part(shape,tint,x,y,z,w,d,h,rows,pitch,yaw)
    local q=turn(pitch,yaw)
    local offset=(x~=0 or y~=0 or z~=0 or q~=I) and {p=vec(x,y,z),q=q}
    if rows then table.insert(rows,1,{0,0,0,w,d,h}) end
    return {shape=shape,tint=tint,localPose=offset,scale=vec(w*.01,d*.01,h*.01),rows=rows}
end
local colors={steel={.125,.155,.19},trim={.032,.04,.055},brass={.87,.46,.106},red={.68,.024,.012},
    crease={.235,.009,.006},green={.028,2.4,.28}}
-- Put the leading round along the feed direction (+X). Keep the same
-- visible tip as the mouth used by inventory.lua, including curved mags.
local function magazine(w,d,h,bend,auto)
    local z=h*.5
    local step=bend and 4 or 0
    local height=h-step
    local ribs={}
    for _,x in ipairs({-w*.31,0,w*.31}) do
        ribs[#ribs+1]={x,0,-.24,.26,d+.24,height-2.1}
    end
    if bend then ribs[#ribs+1]={.68,0,-z,w,d,4.7,-19} end
    local base=part("Cube","steel",0,0,step*.5,w,d,height-.7,ribs)
    local foot=part("Cube","trim",bend and 1.37 or auto and -.35 or 0,0,-z,w+(auto and 1.15 or .54),d+.55,.85,
        {{0,0,.53,w+.18,d+.18,.29}},bend and -19 or nil)
    local lips=part("Cube","trim",0,0,z-.74,w+.1,d+.08,.45,{
        {-.14,d*.41,.37,w-.32,.28,.66},{-.14,-d*.41,.37,w-.32,.28,.66},
        {-w*.45,0,.28,.25,d,.61}
    })
    local length=math.min(w-.9,4.8)
    local round=part("Cylinder","brass",-.25,0,z-.47,.97,.97,length-.58,{
        {0,0,-length*.5+.09,1,1,.16},{0,0,-length*.5+.21,.84,.84,.18},
        {0,0,length*.5-.16,.86,.86,.29},{0,0,length*.5+.06,.67,.67,.21},
        {0,0,length*.5+.21,.42,.42,.15}
    },90)
    return {base,foot,lips,round},{base,foot,lips}
end
-- One short chevron, two ordinary components using the reticle shader.
-- Tip points along +X. Keep the centre hollow so the port remains visible.
local arrow={part("Cube","green",-.68,-.54,0,1.94,.26,.24,nil,nil,38),
             part("Cube","green",-.68, .54,0,1.94,.26,.24,nil,nil,-38)}
local parts={
    portHint=arrow,slideHint=arrow,
    box={part("Cube","steel",0,0,0,10,7,10,{{0,0,-4.75,10.45,7.36,.63},{0,0,3.8,10.4,7.45,.3}}),
        part("Cube","trim",0,0,4.88,10.6,7.5,1.24,{{-3,0,-5,.61,7.28,8},{3,0,-5,.61,7.28,8}})},
    round={part("Cylinder","brass",0,0,0,4.6,4.6,7.6,{{0,0,-3.89,4.95,4.95,.28},{0,0,2.64,4.83,4.83,.34}}),
        part("Sphere","trim",0,0,3.4,4.5,4.5,4.5)},
    tube={part("Cylinder","steel",0,0,0,5.3,5.3,16,{{0,0,6.8,5.58,5.58,.41}}),
        part("Cylinder","brass",0,0,-6,5.6,5.6,2,{{0,0,-1.86,5.77,5.77,.25},{0,0,10,5.43,5.43,.68}})},
    cell={part("Cylinder","steel",0,0,0,6,6,13,{{0,0,5.57,6.5,6.5,.87}}),
        part("Cylinder","trim",0,0,-5.7,6.7,6.7,2,{{0,0,1.67,6.24,6.24,.35},{0,0,9.8,6.24,6.24,.35}})},
    shell={part("Cylinder","red",0,0,.35,2.06,2.06,5.76,{
            {0,0,2.87,2.14,2.14,.16},{0,0,2.55,2.1,2.1,.09},{0,0,-2.61,2.12,2.12,.11}}),
        part("Cylinder","brass",0,0,-3.05,2.15,2.15,1.39,{
            {0,0,-.74,2.38,2.38,.22},{0,0,.61,2.2,2.2,.15},{0,0,-.91,.54,.54,.095}}),
        part("Cylinder","trim",0,0,-3.9,.78,.78,.08,{{0,0,.52,2.17,2.17,.085}}),
        part("Cube","crease",0,0,3.31,1.77,.082,.041,{
            {0,0,0,1.77,.082,.041,nil,60},{0,0,0,1.77,.082,.041,nil,120}})},
    spent={part("Cylinder","brass",0,0,0,1.07,1.07,2.15,{
            {0,0,-1.21,1.12,1.12,.14},{0,0,-1.11,.94,.94,.12},{0,0,1.05,1.1,1.1,.1}},90),
        part("Cylinder","trim",1.1,0,0,.92,.92,.04,{{0,0,-2.4,.49,.49,.05}},90)}
}
parts.spare,parts.drop=magazine(4.1,2.4,11.4,false,true)
parts.drop_spare=parts.drop
parts.short,parts.drop_short=magazine(3.8,2.4,9.5)
parts.long,parts.drop_long=magazine(6.6,3,13)
parts.curved,parts.drop_curved=magazine(6.1,2.8,13,true)
parts.drop_box=parts.box
-- Lightweight substitutes for a receiver with no isolated skinned piece,
-- or for a runtime that cannot reproduce the bind transform. The assembled
-- object's leading face shares the same +Z tip as the insertion solver.
local function resize(list,xy,z,offset)
    local result={}
    for i,src in ipairs(list) do
        local p=src.localPose and src.localPose.p or vec(0,0,0)
        local s=src.scale
        local rows
        if src.rows then
            rows={}
            for j=2,#src.rows do
                local r=src.rows[j]
                rows[#rows+1]={r[1]*xy,r[2]*xy,r[3]*z,r[4]*xy,r[5]*xy,r[6]*z,r[7],r[8]}
            end
        end
        result[i]=part(src.shape,src.tint,p.x*xy,p.y*xy,(p.z+offset)*z,s.x*100*xy,s.y*100*xy,s.z*100*z,rows)
    end
    return result
end
local function substitute(spec,dropped)
    local w,d,h=spec.width,spec.depth,spec.length
    if spec.token=="shell" then return resize(parts.shell,d/2.38,h/7.34,.34) end
    if spec.token=="round" then return resize(parts.round,d/4.95,h/9.68,-.81) end
    if spec.token=="cell" then return resize(parts.cell,d/6.7,h/13.2,.1) end
    if spec.token=="tube" then
        local r=d*.75
        return {part("Cylinder","steel",0,0,-h*.075,r,r,h*.76,{
                {0,0,h*.36,d*.86,d*.86,h*.1},{0,0,h*.43,d*.74,d*.74,h*.07},
                {0,0,h*.49,d*.6,d*.6,h*.06},{0,0,h*.54,d*.44,d*.44,h*.05},
                {0,0,h*.565,d*.25,d*.25,h*.02}}),
            part("Cylinder","trim",0,0,-h*.46,d,d,h*.08,{{0,0,h*.1,r+.25,r+.25,h*.03}}),
            part("Cube","steel",0,0,-h*.32,.24,d,h*.2,{{0,0,0,d,.24,h*.2}})}
    end
    if d>10 then
        local ribs={{0,0,-h*.43,w+.24,d+.28,.5},{0,0,h*.43,w+.3,d+.34,.44}}
        for _,sign in ipairs({-1,1}) do
            ribs[#ribs+1]={sign*w*.35,0,0,.62,d+.27,h*.85}
            ribs[#ribs+1]={0,sign*d*.39,0,w+.28,.51,h*.85}
        end
        local body=part("Cube","steel",0,0,-.2,w-.3,d-.34,h-.8,ribs)
        local top=part("Cube","trim",0,0,h*.5-.55,w,d,1.1,{
            {0,0,-h+1,w,d,.9},{0,d*.5,-1.7,w*.52,.31,2.1},{0,-d*.5,-1.7,w*.52,.31,2.1}})
        if dropped then return {body,top} end
        local links={}
        for i=1,5 do links[i]={0,i*1.14,0,.96,.96,w*.65} end
        return {body,top,part("Cylinder","brass",0,-2.85,h*.5-.45,.96,.96,w*.65,links,90)}
    end
    local loaded,empty=magazine(math.max(2.8,w-.52),math.max(1.05,d-.48),h-.54,
        spec.token=="curved" or spec.axis=="side",spec==auto or spec==legacy)
    return dropped and empty or loaded
end
local function live(self,obj) return obj and self.probe.live(obj) end
-- Only queried during first creation. Negative results live until the
-- temporary owner changes, including failures on a device without ISM.
local function lookup(self,name)
    local cache=self.cache
    local obj=cache[name]
    if obj==false or live(self,obj) and (self.probe.name(obj) or ""):gsub("%z+$","")==name then return obj end
    obj=uevr.api:find_uobject(name)
    cache[name]=obj or false
    return obj
end
local function shape(self,name,model)
    local path="StaticMesh /Engine/BasicShapes/"..name.."."..name
    if name=="Cylinder" and model and model.spikeShape and not self.cache.triedCylinder then
        self.cache.triedCylinder=true
        local ok,mesh=pcall(model.spikeShape,self.probe,name)
        if ok and live(self,mesh) then self.cache[path]=mesh end
    end
    return lookup(self,path)
end
local function tint(self,m,kind)
    if not self.color then
        local cls=lookup(self,"Class /Script/Engine.KismetStringLibrary")
        self.color=cls:get_class_default_object():Conv_StringToName("Color")
    end
    m:SetVectorParameterValueOnMaterials(self.color,self.point(table.unpack(colors[kind])))
end
local function guide(self,rig,obj,model)
    if model and model.ink then
        local ok,mat=pcall(model.ink,self.probe,rig,obj,"guide")
        if ok and mat then return end
    end
    if model and model.green and obj.SetMaterial then
        local ok,mat=pcall(model.green,self.probe)
        if ok and live(self,mat) and pcall(function()obj:SetMaterial(0,mat)end) then return end
    end
    tint(self,obj,"green")
end
local function instances(obj,t,rows)
    local p,q,s=t.Translation,t.Rotation,t.Scale3D
    for _,r in ipairs(rows) do
        local rotation=turn(r[7],r[8])
        q.X,q.Y,q.Z,q.W=0,rotation.y,rotation.z,rotation.w
        p.X,p.Y,p.Z=r[1],r[2],r[3]
        s.X,s.Y,s.Z=r[4]*.01,r[5]*.01,r[6]*.01
        local index=obj:AddInstance(t,false)
        assert(index~=false and index~=-1 and index~=nil,"No detail instance")
    end
    s.X,s.Y,s.Z=1,1,1
end
local function component(rig,cls,asset)
    local m=assert(uevr.api:add_component_by_class(rig.owner,cls),"No detail component")
    m:SetVisibility(false,false)
    m:SetMobility(2)
    m:SetCollisionEnabled(0)
    m:SetGenerateOverlapEvents(false)
    m:SetCastShadow(false)
    assert(m:SetStaticMesh(asset)~=false,"Shape unavailable")
    return m
end
local function create(self,rig,spec,model)
    local name=spec.shape
    local asset=shape(self,name,model) or assert(shape(self,name=="Cube" and "Sphere" or "Cube",model),"Missing shapes")
    local lib=lookup(self,"Class /Script/Engine.KismetMathLibrary"):get_class_default_object()
    local s=spec.scale
    local t=lib:MakeTransform(rig.pos,rig.rot,self.point(s.x,s.y,s.z))
    local m
    if spec.rows and not self.cache.single then
        local cls=lookup(self,"Class /Script/Engine.InstancedStaticMeshComponent")
        if cls then
            local ok,obj=pcall(component,rig,cls,asset)
            if ok and obj.AddInstance and pcall(instances,obj,t,spec.rows) then m=obj end
        end
        if not m then
            self.cache.single=true
            t.Scale3D.X,t.Scale3D.Y,t.Scale3D.Z=s.x,s.y,s.z
        end
    end
    m=m or component(rig,assert(lookup(self,"Class /Script/Engine.StaticMeshComponent")),asset)
    if spec.tint=="green" then guide(self,rig,m,model) else pcall(tint,self,m,spec.tint) end
    m:SetHiddenInGame(false,false)
    self.count=self.count+1
    return {obj=m,transform=t,shown=false}
end
-- Only a newly-created copy on the mod's owner is edited. Shrink the
-- root about the centre of the payload and restore the original rigid
-- branch in component space. A failed readback must stay invisible.
local function isolate(m,spec)
    assert(m:GetNumBones()==spec.count,"different skeleton")
    local root,key=m:GetBoneName(0),m:GetBoneName(spec.index)
    local function label(k) return k:to_string():lower():gsub("%z+$","") end
    assert(label(root)==spec.root and label(key)==spec.key,"different bone")
    -- This is the only LOD checked for rigid, disjoint triangle groups.
    assert(m.SetForcedLOD,"no fixed LOD")
    m:SetForcedLOD(1)
    local kept=m:GetBoneTransformByName(key,1)
    local orig=m:GetBoneTransformByName(root,1)
    local c=spec.center
    orig.Translation.X,orig.Translation.Y,orig.Translation.Z=c.x,c.y,c.z
    orig.Scale3D.X,orig.Scale3D.Y,orig.Scale3D.Z=.00025,.00025,.00025
    m:SetBoneTransformByName(root,orig,1)
    m:SetBoneTransformByName(key,kept,1)
    local actual=m:GetBoneTransformByName(key,1)
    local small=m:GetBoneTransformByName(root,1).Scale3D
    for _,axis in ipairs({"X","Y","Z"}) do
        assert(math.abs(small[axis])<.0005,"root still visible")
        assert(kept.Scale3D[axis]>.7 and kept.Scale3D[axis]<1.4
            and math.abs(actual.Scale3D[axis]-kept.Scale3D[axis])<.002,"payload scaled")
        assert(math.abs(actual.Translation[axis]-kept.Translation[axis])<.025,"payload displaced")
    end
    local a,b=actual.Rotation,kept.Rotation
    assert(math.abs(a.X*b.X+a.Y*b.Y+a.Z*b.Z+a.W*b.W)>.9999,"payload rotated")
    return actual
end
local origin={p=vec(0,0,0),q=I}
function Visual.frame(G,spec)
    if not (spec and spec.center) then return end
    local x,u=vec(0,1,0),vec(0,0,1)
    if spec.axis=="vertical" then x,u=vec(0,0,1),vec(0,-1,0)
    elseif spec.axis=="axial" then x,u=vec(0,0,-1),vec(0,1,0)
    elseif spec.axis=="identity" then x=vec(1,0,0)
    elseif spec.axis=="side" then u=vec(-1,0,0) end
    x.up=u
    local frame=G.hand({palm_world=spec.center,axes=x},false)
    if spec.tilt~=0 then frame=G.place(frame,{p=origin.p,q=turn(spec.tilt)}) end
    return frame
end
local function native(self,rig,spec,row,model)
    local p,asset=self.probe,row.asset
    assert(live(self,asset) and (p.name(asset) or ""):lower():gsub("%z+$","")==spec.asset,"different asset")
    assert(rig.owner~=rig.pawn and live(self,rig.owner),"invalid owner")
    local cls=assert(lookup(self,"Class /Script/Engine.PoseableMeshComponent"),"no poseable mesh")
    local m=assert(uevr.api:add_component_by_class(rig.owner,cls),"no component")
    assert(m~=self.obj and m~=rig.mesh and m~=rig.source and m:GetOwner()==rig.owner,"foreign component")
    m:SetVisibility(false,false)
    m:SetMobility(2)
    m:SetCollisionEnabled(0)
    m:SetGenerateOverlapEvents(false)
    m:SetCastShadow(false)
    if m.SetSkinnedAssetAndUpdate then m:SetSkinnedAssetAndUpdate(asset,true)
    else m:SetSkeletalMesh(asset,true) end
    isolate(m,spec)
    if model and model.inventory then model.inventory(p,m,row.class) end
    local offset=self.G.relative(Visual.frame(self.G,spec),origin)
    local lib=lookup(self,"Class /Script/Engine.KismetMathLibrary"):get_class_default_object()
    local t=lib:MakeTransform(rig.pos,rig.rot,self.point(1,1,1))
    m:SetHiddenInGame(false,false)
    self.count=self.count+1
    return {obj=m,transform=t,shown=false},{{localPose=offset}}
end
local function prepare(self,rig,id,group,row,model)
    local spec=group.profile
    if not spec then group.specs=parts[id] or parts.spent;return end
    local why="no separate geometry"
    -- Remington's weapon_bullet is a locator with zero vertices. A
    -- resident shell from another shotgun has the same measured profile.
    -- No package load or search in the tracking loop.
    if spec==remington and live(self,row.asset) then
        for _,id in ipairs(shellDonors) do
            local donor=Visual.dimensions(id)
            local found,asset=pcall(lookup,self,donor.path)
            if found and live(self,asset) then
                spec,row=donor,{asset=asset,class=id}
                break
            end
        end
    end
    if spec.asset and row.asset then
        local ok,entry,specs=pcall(native,self,rig,spec,row,model)
        if ok then
            group[1],group.specs,group.mode,group.native=entry,specs,"native "..spec.key,true
            if group.profile==remington then group.mode=group.mode.." via "..row.class end
            return
        end
        why=tostring(entry)
    elseif spec.asset then why="no resident asset" end
    group.specs=substitute(spec,id=="drop" or id:sub(1,5)=="drop_")
    group.mode="fallback "..why
end
local function hide(self,entry)
    if entry.shown and live(self,entry.obj) then entry.obj:SetVisibility(false,false) end
    entry.shown=false
end
local marker={portHint=true,slideHint=true}
local function stationary(id)
    return marker[id] or type(id)=="string" and id~="drop" and id~="spare" and id~="spent"
end
-- Physical anchors are shared with collision / insertion. Shift only the
-- HUD chevron towards the viewer's side of the receiver. A small dead
-- zone avoids a left/right flip while looking straight along the barrel.
local function guidePose(self,rig,id,pose,row)
    local G=self.G
    local eye=rig.eye and G.relative(pose,{p=rig.eye,q=I}).p or vec(-35,-12,28)
    local sign=eye.y < -4 and -1 or eye.y>4 and 1 or self.guideSide or (row.free or row.other)=="r" and 1 or -1
    self.guideSide=sign
    local offset,axis
    if id=="portHint" then
        local radius=row.profile and row.profile.radius or (row.shotgun and 4 or 2.6)
        offset=vec(0,sign*(row.feedRoll and 1.4 or radius+.35),-.3)
        axis=vec(0,-sign*(row.feedRoll and .42 or .82),1)
    elseif row.shotgun then
        offset=vec(0,sign*4.85,2.4)
        axis=vec(row.pump and row.pump.back and 1 or -1,0,0)
    else
        offset=vec(0,sign*.55,1.3)
        axis=vec(-1,0,0)
    end
    local up=vec(eye.x,eye.y-offset.y,eye.z-offset.z)
    -- Project the gesture onto the view plane so even a short arrow
    -- remains a V. Looking straight down the sights, pull is down and
    -- return is up. Avoid the singularity when the player leans into it.
    local n=up.x^2+up.y^2+up.z^2
    if n<1 then up,n=vec(0,-sign,0),1 end
    local d=axis.x*up.x+axis.y*up.y+axis.z*up.z
    if d*d>.97*n*(axis.x^2+axis.y^2+axis.z^2) then
        axis=id=="portHint" and vec(0,-sign,0) or vec(0,0,axis.x)
        d=axis.y*up.y+axis.z*up.z
    end
    d=d/n
    axis.x,axis.y,axis.z=axis.x-d*up.x,axis.y-d*up.y,axis.z-d*up.z
    axis.up=up
    return G.place(pose,G.hand({palm_world=offset,axes=axis},false))
end
local function draw(self,rig,id,pose,show,model,row)
    local group=self.pool[id]
    if not pose then
        if group and group.active then
            for _,e in ipairs(group) do hide(self,e) end
            group.active=false
        end
        return
    end
    if marker[id] then pose=guidePose(self,rig,id,pose,row) end
    local profile=row and not marker[id] and (row.dimensions or Visual.dimensions(row.class)) or nil
    if group and group.profile~=profile then
        if group.active then
            for _,e in ipairs(group) do hide(self,e) end
            group.active=false
        end
        group=nil
    end
    if not group then
        if profile then
            local variants=self.variants[profile] or {}
            self.variants[profile]=variants
            group=variants[id] or {profile=profile}
            variants[id]=group
        else group={} end
        self.pool[id]=group
    end
    if group.native and not live(self,group[1].obj) then
        group[1],group.specs,group.active,group.native=nil,nil,false,nil
    end
    if not group.specs then prepare(self,rig,id,group,row,model) end
    if group.mode then self.ammoVisual=group.mode end
    -- Fragments at rest share immutable poses across ticks. Skip all
    -- transform writes after their first stationary frame.
    if pose.sleeping and group.active and group.pose==pose and group.show==show then return end
    if stationary(id) then
        local p,q=pose.p,pose.q
        if group.active and group.show==show and (p.x-group.x)^2+(p.y-group.y)^2+(p.z-group.z)^2<.0001
            and math.abs(q.x*group.i+q.y*group.j+q.z*group.k+q.w*group.w)>.99999995 then
            local valid=true
            if not group.native then
                for _,e in ipairs(group) do if not live(self,e.obj) then valid=false;break end end
            end
            if valid then return end
        end
        group.x,group.y,group.z=p.x,p.y,p.z
        group.i,group.j,group.k,group.w=q.x,q.y,q.z,q.w
    end
    group.active=true
    for i,spec in ipairs(group.specs) do
        local e=group[i]
        if not e or not group.native and not live(self,e.obj) then
            e=create(self,rig,spec,model)
            group[i]=e
        end
        local world=spec.localPose and self.G.place(pose,spec.localPose) or pose
        local t=e.transform
        local p,q=t.Translation,t.Rotation
        p.X,p.Y,p.Z=world.p.x,world.p.y,world.p.z
        q.X,q.Y,q.Z,q.W=world.q.x,world.q.y,world.q.z,world.q.w
        e.obj:K2_SetWorldTransform(t,false,rig.hit,true)
        if show~=e.shown then e.obj:SetVisibility(show,false);e.shown=show end
    end
    group.pose,group.show=pose,show
end
local function bind(self,obj)
    self.obj=obj
    self.hasMag,self.hasSlide=false,false
    if not (obj.GetOwner and obj.GetBoneTransformByName) then return end
    for i=0,obj:GetNumBones()-1 do
        local k=obj:GetBoneName(i)
        local name=k:to_string():lower()
        if name=="weapon_magazine" and obj.SetBoneScaleByName then
            local tr=obj:GetBoneTransformByName(k,1)
            local s=tr.Scale3D
            self.magLocal=vec(tr.Translation.X,tr.Translation.Y,tr.Translation.Z)
            self.mag={key=k,scale=self.point(s.X,s.Y,s.Z),tiny=self.point(.001,.001,.001)}
            self.hasMag=true
        elseif name=="weapon_zamek" and obj.SetBoneTransformByName then
            local t=obj:GetBoneTransformByName(k,1)
            self.top={key=k,t=t,base=t.Translation.Y}
            self.hasSlide=true
        end
    end
    if self.hasMag and self.probe.field then
        local p=self.probe
        local asset=p.live(p.field(obj,"SkeletalMesh")) or p.live(p.field(obj,"SkinnedAsset"))
        if not asset and obj.GetSkeletalMeshAsset then asset=p.live(obj:GetSkeletalMeshAsset()) end
        local path=asset and (p.name(asset) or ""):lower():gsub("%z+$","")
        self.auto={asset=asset,class="WP_BerettaAuto9_C",dimensions=path==legacy.asset and legacy or auto}
        self.auto.frame=Visual.frame(self.G,self.auto.dimensions)
    end
end
local function scaleMag(self,hidden)
    local m=self.mag
    if m and hidden~=self.hidden then
        self.obj:SetBoneScaleByName(m.key,hidden and m.tiny or m.scale,1)
        self.hidden=hidden
    end
end
local function setTop(self,amount)
    local top=self.top
    if top and amount~=self.amount then
        -- Absolute offset from the stored UE component-space animation pose.
        top.t.Translation.Y=top.base-amount*self.G.slideTravel
        self.obj:SetBoneTransformByName(top.key,top.t,1)
        self.amount=amount
    end
end
function Visual.new(probe,point,Grasp)
    return setmetatable({probe=probe,point=point,G=Grasp,pool={},variants={},cache={},count=0,hidden=false,amount=0},Visual)
end
function Visual:reset()
    if self.error or self.portError or self.slideError then self.cache={} end
    for _,group in pairs(self.pool) do
        if group.active then
            for _,entry in ipairs(group) do pcall(hide,self,entry) end
        end
        group.active=false
    end
    if live(self,self.obj) and live(self,self.owner) then
        pcall(scaleMag,self,false)
        pcall(setTop,self,0)
    end
    self.obj,self.mag,self.top,self.error,self.magLocal=nil,nil,nil,nil,nil
    self.portError,self.slideError,self.token=nil,nil,nil
    self.auto,self.ammoVisual=nil,nil
    self.trailing,self.guideSide=false,nil
    self.hasMag,self.hasSlide,self.hidden,self.amount=false,false,false,0
    -- Keep the hidden pool on a surviving owner across equipment changes.
    if not live(self,self.owner) then self.pool,self.cache,self.variants,self.owner,self.count={},{},{},nil,0 end
end
local function hint(self,rig,id,pose,show,model,key,row)
    if self[key] or not pose and not (self.pool[id] and self.pool[id].active) then return end
    local ok,err=pcall(draw,self,rig,id,pose,show,model,row)
    if not ok then
        pcall(draw,self,rig,id,nil,false)
        self[key]=tostring(err)
    end
end
local function hints(self,rig,row,show,model)
    hint(self,rig,"portHint",row and row.portHint,show,model,"portError",row)
    hint(self,rig,"slideHint",row and row.slideHint,show,model,"slideError",row)
end
local function validRig(self,rig)
    return rig and live(self,rig.owner) and (not rig.pawn or live(self,rig.pawn))
end
local function frame(self,rig,obj,result,show,model)
    if self.owner~=rig.owner or self.obj~=obj then
        self:reset()
        if self.owner~=rig.owner then self.pool,self.cache,self.variants,self.owner,self.count={},{},{},rig.owner,0 end
        assert(live(self,self.owner) and live(self,obj) and obj~=rig.source and obj~=rig.mesh,"Invalid visual")
        assert(not obj.GetOwner or obj:GetOwner()==rig.owner,"Foreign visual owner")
        bind(self,obj)
    end
    assert(validRig(self,rig) and live(self,obj) and obj~=rig.source and obj~=rig.mesh,"Expired visual")
    scaleMag(self,result.hideMag==true)
    setTop(self,math.min(1,math.max(0,result.slide or 0)))
    draw(self,rig,"drop",result.drop,show,model,self.auto)
    draw(self,rig,"spare",result.spare,show,model,self.auto)
    draw(self,rig,"spent",result.spent,show,model)
    if result.trail or self.trailing then
        for i=1,3 do draw(self,rig,i,result.trail and result.trail[i],show,model) end
    end
    self.trailing=result.trail~=nil
    if model or self.pool.portHint or self.pool.slideHint then
        hints(self,rig,model and result,show,model)
    end
end
-- Alternate inventory models are owned by the game. Do not bind or edit
-- their bones, only draw a pooled transient token on our own VR rig.
function Visual:inventory(rig,id,pose,row,model)
    if not validRig(self,rig) then self:reset();return false end
    if self.owner~=rig.owner or self.obj then
        self:reset()
        if self.owner~=rig.owner then self.pool,self.cache,self.variants,self.owner,self.count={},{},{},rig.owner,0 end
    end
    if self.error then return false end
    if id:sub(1,5)~="drop_" then
        if self.token and self.token~=id then
            pcall(draw,self,rig,self.token,nil,false)
            pcall(draw,self,rig,"drop_"..self.token,nil,false)
        end
        self.token=id
        hints(self,rig,row,true,model)
    end
    local ok,err=pcall(draw,self,rig,id,pose,true,model,row)
    if not ok then self:reset();self.error=tostring(err) end
    return ok
end
-- Losing an optional guide material must not abort the gesture or hide
-- the inventory token. A reset or a new temporary owner allows a retry.
function Visual:shotgun(rig,alt,model)
    return self:inventory(rig,"shell",alt and alt.shell,alt,model)
end
function Visual:portable(rig,alt,model)
    if not (alt and alt.profile and alt.profile.token) then self:reset();return false end
    return self:inventory(rig,alt.profile.token,alt.spare,alt,model)
end
function Visual:update(rig,obj,result,show,model)
    if not (rig and obj and result) then self:reset();return true end
    if self.error and self.owner==rig.owner then return false,self.error end
    local ok,err=pcall(frame,self,rig,obj,result,show==true,model)
    if not ok then
        self:reset()
        self.error=tostring(err)
    end
    return ok,self.error
end
return Visual
