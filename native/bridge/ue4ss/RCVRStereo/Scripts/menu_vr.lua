-- Main menu and pause use separate widget trees. Add one hit-test-invisible
-- child to the active tree, leaving stock focus and navigation untouched.
local M={}
local m,nextSearch,intranet
local lastSession,lastPage
local white={R=.28,G=1,B=.41,A=1}
local teal={R=.21,G=1,B=.33,A=1}
local dark={R=.001,G=.006,B=.004,A=.98}
local line={R=.041,G=.26,B=.099,A=.95}
local names={"Положение кистей","Размах рук","Наклон кистей","Поворот ладоней",
    "Перезарядка","Освещение","Центр обзора","Сброс калибровки"}
local messages={"Калибровка применена","Режим сохранён","Свет изменён до выхода из VR",
    "Центр установлен","Повторите A для сброса","Отменено","Повторите замер","Изменение не сохранено"}
local function valid(o) return o and o:IsValid() end
local function visible(o) return valid(o) and o:IsVisible() and o:GetRenderOpacity()>.04 end
local function displayed(o)
    for i=1,5 do
        if not visible(o) then return false end
        if o:IsInViewport() then return true end
        local parent=o:GetParent()
        if not visible(parent) then return false end
        local tree=parent:GetOuter()
        if not valid(tree) then return false end
        o=tree:GetOuter()
    end
    return false
end
local function active(o,pause)
    if not displayed(o) then return false end
    if pause then return visible(o.WB_ScrolledList) and o:GetIsEnabled() end
    return visible(o.WB_MainMenuButtonOptions) or visible(o.VerticalBox_MenuItems)
end
-- Inventory, skills, map, objectives and upgrades share WB_Intranet.
-- Only its visible instance may handle page requests. The two event names
-- are identical in the cooked WB_TabPanel assets shipped with both games.
local pageEvent={
    [-1]="BndEvt__Button_TopLeft_K2Node_ComponentBoundEvent_496_OnButtonClickedEvent__DelegateSignature",
    [1]="BndEvt__Button_TopRight_K2Node_ComponentBoundEvent_510_OnButtonClickedEvent__DelegateSignature",
}
local function intranetActive(w)
    if not displayed(w) or not w:GetIsEnabled() then return false end
    local owner=w:GetOwningPlayer()
    return valid(owner) and owner:IsLocalPlayerController()
end
local function changePage(w,dir)
    local panel=w.WB_TabPanel
    if not visible(panel) or not panel:GetIsEnabled() or
        panel:GetClass():GetFName():ToString()~="WB_TabPanel_C" then return false end
    local button=dir==1 and panel.Button_TopRight or panel.Button_TopLeft
    if valid(button) and not button:GetIsEnabled() then return false end
    local click=panel[pageEvent[dir]]
    if not click then return false end
    click(panel)
    return true
end
local function tabs(d)
    if d.tab and d.tab~=0 and pageEvent[d.tab] and d.token and d.serial and
        (lastSession~=d.token or d.serial>lastPage) then
        -- Consume a blocked request too. A popup disappearing must not
        -- replay a held trigger on the newly revealed page.
        lastSession,lastPage=d.token,d.serial
        local ok,sent=pcall(changePage,intranet,d.tab)
        print("[RCVR2] TAB "..(d.tab>0 and "next" or "previous").." "..(ok and sent and "clicked" or "blocked").."\n")
    end
    return "tabs"
end
local function locate()
    for _,w in ipairs(FindAllOf("WB_Intranet_C") or {}) do
        local ok,enabled=pcall(intranetActive,w)
        if ok and enabled then intranet=w;return end
    end
    for i,c in ipairs({"WB_InGameMenu_C","WB_MainMenu_C"}) do
        for _,w in ipairs(FindAllOf(c) or {}) do
            if active(w,i==1) then return w,i==1 end
        end
    end
end
local function create(class,parent)
    local obj=m.lib:SpawnObject(class,parent)
    assert(valid(obj),"UMG spawn")
    obj:SetVisibility(3)
    return obj
end
local function layout(slot,x,y,r,b)
    slot:SetLayout({Anchors={Minimum={X=x,Y=y},Maximum={X=r,Y=b}},
        Offsets={Left=0,Top=0,Right=0,Bottom=0},Alignment={X=0,Y=0}})
end
local function add(parent,class,x,y,r,b,color)
    local obj=create(class,parent)
    if color then obj:SetBrushColor(color) end
    layout(parent:AddChildToCanvas(obj),x,y,r,b)
    return obj
end
local function label(parent,x,y,r,b,color,align)
    local box=add(parent,m.scale,x,y,r,b)
    box:SetStretch(2)
    local text=create(m.text,box)
    text:SetJustification(1)
    text:SetColorAndOpacity({SpecifiedColor=color,ColorUseRule=0})
    local slot=box:AddChild(text)
    if align and slot.SetHorizontalAlignment then slot:SetHorizontalAlignment(align) end
    return {text=text}
end
local function set(t,s)
    if t.last~=s then t.text:SetText(FText(s));t.last=s end
end
local function frame(parent,c,x,y)
    add(parent,m.border,0,0,1,y,c)
    add(parent,m.border,0,1-y,1,1,c)
    add(parent,m.border,0,y,x,1-y,c)
    add(parent,m.border,1-x,y,1,1-y,c)
end
function M.paused() return m and m.pause end
local function mount(root,pause)
    m={root=root,pause=pause,tree=root.WidgetTree,items={},
        lib=StaticFindObject("/Script/Engine.Default__GameplayStatics")}
    for k,c in pairs({canvas="CanvasPanel",border="Border",scale="ScaleBox",text="TextBlock"}) do
        m[k]=StaticFindObject("/Script/UMG."..c)
        assert(valid(m[k]),c)
    end
    local host=m.tree.RootWidget
    for _=1,12 do
        local name=host:GetClass():GetFName():ToString()
        if name=="CanvasPanel" or name=="Overlay" then
            m.layer=create(m.canvas,m.tree)
            if name=="CanvasPanel" then
                local slot=host:AddChildToCanvas(m.layer)
                layout(slot,0,0,1,1)
                slot:SetZOrder(995)
            else
                local slot=host:AddChildToOverlay(m.layer)
                slot:SetHorizontalAlignment(0)
                slot:SetVerticalAlignment(0)
            end
            break
        end
        assert(host:GetChildrenCount()==1,"unexpected menu tree")
        host=host:GetChildAt(0)
    end
    assert(m.layer,"no menu host")
    m.badge=pause and add(m.layer,m.canvas,.318,.647,.680,.693)
        or add(m.layer,m.canvas,.065,.709,.419,.769)
    add(m.badge,m.border,0,0,1,1,{R=.002,G=.012,B=.009,A=.67})
    frame(m.badge,line,.003,.035)
    set(label(m.badge,.861,.19,.968,.81,teal),"Y")
    set(label(m.badge,.033,.20,.82,.80,white,1),"НАСТРОЙКИ VR")
    print("[RCVR2] VR UMG "..(pause and "pause" or "main").." attached\n")
end
local function page()
    local pane=add(m.layer,m.canvas,0,0,1,1)
    m.pane=pane
    add(pane,m.border,0,0,1,1,{R=.002,G=.006,B=.016,A=.74})
    local p=add(pane,m.canvas,.236,.114,.764,.886)
    add(p,m.border,0,0,1,1,dark)
    add(p,m.border,0,0,1,.005,teal)
    set(label(p,.05,.031,.75,.095,white,1),"НАСТРОЙКИ VR")
    add(p,m.border,.048,.12,.952,.123,line)
    m.rows=add(p,m.canvas,0,.144,1,.802)
    for i,name in ipairs(names) do
        local y=(i-1)/8
        local bar=add(m.rows,m.canvas,.035,y,.965,y+.116)
        add(bar,m.border,0,0,1,1,{R=.004,G=.047,B=.018,A=.98})
        frame(bar,teal,.004,.046)
        set(label(bar,.008,.22,.036,.78,teal),">")
        local title=label(m.rows,.079,y+.018,.568,y+.099,white,1)
        set(title,name)
        m.items[i]={bar=bar,text=label(m.rows,.572,y+.019,.938,y+.098,teal,2)}
    end
    m.info=label(p,.055,.82,.945,.868,teal,1)
    add(p,m.border,.048,.89,.952,.893,line)
    m.footer=label(p,.055,.916,.945,.963,white,1)
    frame(p,teal,.002,.002)
    m.guide=add(p,m.canvas,0,.14,1,.806)
    m.first=label(m.guide,.058,.165,.942,.293,teal)
    m.second=label(m.guide,.052,.39,.948,.476,white)
    m.third=label(m.guide,.052,.506,.948,.592,white)
    m.progress={}
    for i=1,10 do
        local x=.1+.08*(i-1)
        m.progress[i]=add(m.guide,m.border,x,.746,x+.07,.787,teal)
    end
end
function M.clear()
    local old=m
    m,nextSearch,intranet=nil,nil,nil
    if old and valid(old.layer) then old.layer:RemoveFromParent() end
end
function M.show(d)
    if intranet then
        local ok,enabled=pcall(intranetActive,intranet)
        if ok and enabled then return tabs(d) end
        M.clear()
    end
    -- A late page packet cannot be interpreted as settings input, nor
    -- can it be forwarded to a newly opened instance of the inventory.
    if d.tab~=nil then return false end
    if m and (not active(m.root,m.pause) or not valid(m.layer) or not valid(m.layer:GetParent())) then M.clear() end
    if not m then
        local now=os.clock()
        if nextSearch and now<nextSearch then return false end
        nextSearch=now+.34
        local root,pause=locate()
        if intranet then
            print("[RCVR2] VR UMG intranet attached\n")
            return "tabs"
        end
        if not root then return false end
        mount(root,pause)
    end
    local bits=d.bits
    if m.bits==bits and m.pitch==d.pitch and m.roll==d.roll and m.l==d.l and m.r==d.r then return true end
    m.bits,m.pitch,m.roll,m.l,m.r=bits,d.pitch,d.roll,d.l,d.r
    local open=bits&1~=0
    if m.open~=open then
        if open and not m.pane then page() end
        m.badge:SetVisibility(open and 1 or 3)
        if m.pane then m.pane:SetVisibility(open and 3 or 1) end
        m.open=open
        print("[RCVR2] VR UMG "..(open and "settings" or "entry").."\n")
    end
    if not open then return true end
    local mode=(bits>>4)&3
    m.rows:SetVisibility(mode==0 and 3 or 1)
    m.guide:SetVisibility(mode==0 and 1 or 3)
    if mode~=0 then
        set(m.first,names[mode] or "")
        set(m.second,mode==1 and "Вытяните руки вперёд на уровне груди" or "Вытяните руки в стороны на уровне плеч")
        set(m.third,mode==1 and "Ладони друг к другу, большие пальцы вверх" or "Смотрите прямо, держите руки ровно")
        for i,v in ipairs(m.progress) do v:SetBrushColor(i<=((bits>>6)&15) and teal or line) end
        set(m.info,"Удерживайте позу около секунды")
        set(m.footer,"B   Отменить")
    else
        local values={"Калибровать",d.l>0 and ("Л %.0f   П %.0f см"):format(d.l,d.r) or "Замерить",
            ("%.0f°"):format(d.pitch),("%.0f°"):format(d.roll),bits&1024~=0 and "По кнопке B" or "Вручную",
            bits&2048~=0 and "Облегчённое" or "С Lumen","Установить",bits&4096~=0 and "Подтвердить" or "По умолчанию"}
        for i,v in ipairs(m.items) do
            v.bar:SetVisibility(i==1+((bits>>1)&7) and 3 or 1)
            set(v.text,values[i])
        end
        local hint=((bits>>1)&7)==4 and "A   Сменить режим перезарядки"
            or "Стик вверх и вниз для выбора, в стороны для изменения"
        set(m.info,messages[bits>>13] or hint)
        set(m.footer,"A   Выбрать                    B   Назад")
    end
    return true
end
return M
