#include "selftest.hpp"
#include "session.hpp"
#include "preview.hpp"

namespace host {
int run(int argc,wchar_t** argv){
    SetProcessDPIAware();
    std::wstring mode=argc>1?argv[1]:L"";
    if(mode==L"--selftest"&&(argc==2||argc==3)){
        tests::run(argc==3?argv[2]:nullptr);return 0;
    }
    if(mode==L"--preview"&&argc==5){
        if(!gameFile(argv[3],argv[4])||GetFileAttributesW(argv[4])==INVALID_FILE_ATTRIBUTES)
            fail("Invalid game path");
        Stop stop(argv[2]);
        if(!stop.requested())preview(stop.handle,argv[4]);
        return 0;
    }
    Calibration calibration;
    if(((mode==L"--room"&&argc==5)||(mode==L"--stereo"&&argc>=8))&&
       wristOption(argv[argc-1],calibration))--argc;
    const bool probe=mode==L"--probe"&&argc==3,room=mode==L"--room"&&argc==4;
    const bool lite=argc==8&&std::wstring(argv[7])==L"lite";
    const bool gameStereo=mode==L"--stereo"&&(argc==6||argc==7||lite);
    unsigned resolution=1536;
    if(gameStereo&&argc>=7){
        const std::wstring q=argv[6];
        if(q==L"0")resolution=0;
        else if(q==L"100")resolution=100;
        else if(q==L"110")resolution=110;
        else if(q==L"125")resolution=125;
        else if(q==L"1280")resolution=1280;
        else if(q==L"1792")resolution=1792;
        else if(q==L"2048")resolution=2048;
        else if(q==L"2560")resolution=2560;
        else if(q!=L"1536")fail("Invalid eye resolution");
    }
    const bool theater=(mode==L"--theater"&&argc==6)||gameStereo;
    if(!probe&&!room&&!theater)fail("Use RCVR.exe");
    if(theater&&(!gameFile(argv[4],argv[5])||GetFileAttributesW(argv[5])==INVALID_FILE_ATTRIBUTES))
        fail("Invalid game path");
    std::unique_ptr<Stop> stop;
    if(!probe){
        stop=std::make_unique<Stop>(argv[3]);
        if(stop->requested())return 0;
        report("WAITING");
    }
    XR x;
    bool available=x.open(argv[2]);
    if(probe){
        report(available?"HMD AVAILABLE":"HMD OFFLINE");
        return 0;
    }
    if(!available&&gameStereo){
        report("WAITING HMD");
        const auto until=Clock::now()+std::chrono::seconds(60);
        while(!available&&Clock::now()<until){
            if(WaitForSingleObject(stop->handle,500)!=WAIT_TIMEOUT)return 0;
            available=x.findHeadset();
        }
    }
    if(!available)fail("Headset not connected");
    if(stop->requested())return 0;
    x.start();
    std::printf("WRIST PITCH %.0f\n",calibration.pitchDeg);
    session(x,*stop,theater?argv[5]:L"",gameStereo,true,true,resolution,lite?2u:1u,true,false,true,calibration,true);
    return 0;
}
}
int wmain(int argc,wchar_t** argv){
    try{return host::run(argc,argv);}
    catch(const std::exception& e){std::printf("ERROR %s\n",e.what());}
    catch(...){host::report("ERROR unknown");}
    return 1;
}
