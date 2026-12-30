// The menu uses raw controllers, not the scaled, pose-corrected avatar.
void testWristMenu(){
    XR::Input in{};
    in.uiActive=15;in.stickLive[0]=true;in.armsActive=true;
    WristMenu m;Calibration cal{-30,4};unsigned policy=1;Anchor anchor{};
    XrTime t=1000000000;
    auto step=[&](unsigned face=0,bool hover=false){
        in.uiFace=face;
        return m.step(in,t+=14000000,hover,cal,policy,anchor);
    };
    auto pose=[&](double x,double y,double z){
        for(int i=0;i<2;++i)
            in.raw[i]={toXR({{x,i?y:-y,z},detail::spin({0,1,0},detail::radians(-40))}),true};
        in.frame=track({toXR({{0,0,160},{0,0,0,1}}),true},in.raw[0],in.raw[1],{0,0,160});
    };
    const auto pause=ui::parse("8 MONO VRP\n",8u),main=ui::parse("8 MONO VR\n",8u);
    EXPECT(pause.paused&&main.embedded&&!main.paused);
    EXPECT(WristPanel::hit({550,570},{0,0,1536,864},pause)&&!WristPanel::hit({550,570},{0,0,1536,864},main));
    EXPECT(WristPanel::hit({140,636},{0,0,1536,864},main)&&!WristPanel::hit({140,636},{0,0,1536,864},pause));
    pose(50,19,130);
    EXPECT(!step(8)&&!step()&&step(8)&&m.open);
    EXPECT(step()&&step(1)&&m.measure==0);
    for(int i=0;i<25;i++)step();
    in.armsActive=false;step();
    EXPECT(!m.count&&cal.pitchDeg==-30);
    in.armsActive=true;
    for(int i=0;i<62;i++)step();
    EXPECT(m.measure<0&&cal.pitchDeg==-40&&cal.rollDeg==0);
    auto down=[&](){in.sticks[0]={0,-1};step();step();in.sticks[0]={};step();};
    down();step(1);step();EXPECT(m.measure==1&&!m.count);
    pose(-6,82,140);
    for(int i=0;i<62;i++)step();
    EXPECT(m.measure<0&&m.fit.left>58&&m.fit.left<60&&m.fit.left==m.fit.right);
    down();down();step(1);step();EXPECT(cal.rollDeg==2);
    down();EXPECT(m.row==WristMenu::Reload&&!m.simple);
    for(float side:{1.f,-1.f}){
        in.sticks[0]={side,0};step();step();in.sticks[0]={};step();
        EXPECT(!m.simple&&m.note.empty());
    }
    step(1);step(1);step();EXPECT(m.simple);
    in.sticks[0]={-1,0};step();in.sticks[0]={};step();EXPECT(m.simple);
    step(1);step(1);step();EXPECT(!m.simple);
    down();step(1);step();EXPECT(policy==2);
    down();step(1);step();EXPECT(anchor.valid);
    WristPanel::Art a;
    EXPECT(a.pixels);
    a.paint(m,cal,policy);
    if(_wgetenv(L"RCVR_QA_PANEL")){
        constexpr int w=WristPanel::W,h=WristPanel::H;
        std::vector<uint32_t> v(a.pixels,a.pixels+w*h);
        for(auto& c:v)c=(c&0xff00)|((c&255)<<16)|((c>>16)&255)|0xff000000;
        tests::bmp(L".qa/native16/menu.bmp",v,w,h);
    }
    down();step(1);step();EXPECT(m.confirm);
    step(2);step();EXPECT(!m.confirm&&m.open&&m.fit.left>0);
    step(1);step();step(1);step();EXPECT(!m.confirm&&m.fit.left==0&&cal.rollDeg==0);
    step(2);EXPECT(!m.open);
    EXPECT(!step()&&step(1,true)&&m.open);
    t+=300000000;EXPECT(!step()&&!m.open);
    std::puts("PASS wrist menu: guard, pitch, span, outage, controls, reset, paint");
}
