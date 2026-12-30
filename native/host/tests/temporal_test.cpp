// Standalone software D3D11 test. No physical adapter, game or XR runtime.
#include "../selftest.hpp"

namespace {
using namespace host;
using namespace host::tests;

struct TestPair {
    static constexpr UINT w=129,h=48; // odd split catches leakage at the seam
    static constexpr DXGI_FORMAT srgb=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    Graphics& g;
    DXGI_FORMAT fmt;
    Com<ID3D11Texture2D> input,output;
    D3D11_VIEWPORT crop{0,0,float(w),float(h),0,1};
    Surface target;
    explicit TestPair(Graphics& g,DXGI_FORMAT fmt):g(g),fmt(fmt){
        D3D11_TEXTURE2D_DESC d{};
        d.Width=w;d.Height=h;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
        d.Format=fmt;d.Usage=D3D11_USAGE_DEFAULT;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        hr(g.device->CreateTexture2D(&d,nullptr,input.put()),"input");
        output=texture(g,w,h,srgb);
        target.init(g,output.p,srgb,false);
    }
    uint32_t rgb(unsigned r,unsigned green,unsigned b)const{
        if(fmt==DXGI_FORMAT_R10G10B10A2_UNORM){
            const auto code=[](unsigned x){return (x*1023+127)/255;};
            return 0xc0000000u|(code(b)<<20)|(code(green)<<10)|code(r);
        }
        if(fmt==DXGI_FORMAT_R8G8B8A8_UNORM)std::swap(r,b);
        return 0xff000000u|(r<<16)|(green<<8)|b;
    }
    uint32_t gray(unsigned v)const{return rgb(v,v,v);}
    Pixels pass(Blit& pipeline,const Pixels& data,bool stereo=true,const Aperture* mask=nullptr){
        g.context->UpdateSubresource(input.p,0,nullptr,data.data(),w*4,0);
        pipeline.copy(g,input.p,output.p,target,srgb,nullptr,stereo?&crop:nullptr,mask);
        return read(g,output.p);
    }
    // Optional read-only replay of top-down 32-bit images from our QA host.
    // These are already filtered crops, not raw eye buffers. Compare the
    // same input with both shader versions; don't infer VR frame times.
    void replay(const char* left,const char* right){
        int width=0,height=0;
        const auto load=[&](const char* path){
            std::unique_ptr<FILE,decltype(&std::fclose)> f(std::fopen(path,"rb"),std::fclose);
            BITMAPFILEHEADER a{};BITMAPINFOHEADER b{};
            expect(f&&std::fread(&a,sizeof(a),1,f.get())&&std::fread(&b,sizeof(b),1,f.get())
                &&a.bfType==0x4d42&&a.bfOffBits==sizeof(a)+sizeof(b)&&b.biBitCount==32&&!b.biCompression
                &&b.biWidth>128&&b.biWidth<=4096&&b.biHeight<-96&&b.biHeight>=-4096,"unexpected QA bitmap");
            if(width)expect(width==b.biWidth&&height==-b.biHeight,"mismatched QA pair");
            width=b.biWidth;height=-b.biHeight;
            Pixels pixels(width*height);
            expect(std::fread(pixels.data(),4,pixels.size(),f.get())==pixels.size(),"short QA bitmap");
            return pixels;
        };
        const Pixels frames[]={load(left),load(right)};
        const auto luma=[](uint32_t p){return .2126*((p>>16)&255)+.7152*((p>>8)&255)+.0722*(p&255);};
        Blit pipeline;
        Pixels source(w*h);
        double before[2]{},after[2]{};
        unsigned count[2]{};
        for(int y=40;y+int(h)<height;y+=160)for(int x=32;x+65<width;x+=128){
            for(unsigned k=0;k<2;k++)for(unsigned row=0;row<h;row++)
                std::copy_n(&frames[k][(row+y)*width+x],64+k,&source[row*w+64*k]);
            pipeline.resetHistory();
            const auto result=pass(pipeline,source);
            for(unsigned k=0;k<2;k++)for(unsigned j=2;j<h-2;j++)for(unsigned i=2;i<62;i++){
                const int p=int(j*w+i+k*64);
                for(int d:{1,int(w)}){
                    const int t=d==1?w:1;
                    const auto diff=[&](int at){return luma(source[at+d])-luma(source[at-d]);};
                    const auto delta=diff(p);
                    if(std::abs(delta)<12||std::abs(delta)>52||delta*diff(p-t)<60||delta*diff(p+t)<60)continue;
                    before[k]+=std::abs(delta);
                    after[k]+=std::abs(luma(result[p+d])-luma(result[p-d]));
                    ++count[k];
                }
            }
        }
        for(unsigned k=0;k<2;k++)if(count[k])std::printf("QA eye=%u gradients=%u input=%.3f output=%.3f\n",
            k,count[k],before[k]/count[k],after[k]/count[k]);
    }
    // Optional --family-raw <pair>.rcvrraw. Never use a window image or
    // compare different poses. Replay the packed texels in their GPU format.
    struct Colour {
        float r,g,b;
        static Colour decode(uint32_t p,DXGI_FORMAT format){
            if(format==DXGI_FORMAT_R10G10B10A2_UNORM){
                constexpr float scale=255.f/1023.f;
                return {(p&1023)*scale,((p>>10)&1023)*scale,((p>>20)&1023)*scale};
            }
            const float lo=float(p&255),mid=float((p>>8)&255),hi=float((p>>16)&255);
            return format==DXGI_FORMAT_R8G8B8A8_UNORM?Colour{lo,mid,hi}:Colour{hi,mid,lo};
        }
        float y()const{return .2126f*r+.7152f*g+.0722f*b;}
        bool green()const{return g>=108.f&&g-std::max(r,b)>=28.f;}
        bool clipped()const{return std::max({r,g,b})>=254.5f;}
    };
    static void quality(const Pixels& source,const Pixels& result,DXGI_FORMAT format,
                        UINT stride,const uint32_t* rect,unsigned eye,int level){
        // All masks come from the source. Never let a change in the filter
        // change which pixels or contours are counted. The green mask is a
        // colour proxy, so it can also include green objects in the scene.
        const int width=int(rect[2]),height=int(rect[3]);
        struct Sample {float in,out;};
        std::vector<Sample> luma(size_t(width)*height);
        unsigned green=0,lost=0,newGreen=0,clipped=0,afterClip=0,newClip=0,bright=0,afterBright=0,newBright=0;
        double greenDelta=0,greenPeak=0;
        for(int y=0;y<height;++y){
            const size_t row=size_t(y+rect[1])*stride+rect[0];
            for(int x=0;x<width;++x){
                const auto a=Colour::decode(source[row+x],format);
                const auto b=Colour::decode(result[row+x],srgb);
                const auto ya=a.y(),yb=b.y();
                luma[y*width+x]={ya,yb};
                clipped+=a.clipped();afterClip+=b.clipped();
                newClip+=!a.clipped()&&b.clipped();
                bright+=ya>=250;afterBright+=yb>=250;newBright+=ya<250&&yb>=250;
                if(a.green()){
                    ++green;lost+=!b.green();
                    const double dr=std::abs(a.r-b.r),dg=std::abs(a.g-b.g),db=std::abs(a.b-b.b);
                    greenDelta+=(dr+dg+db)/3;
                    greenPeak=std::max({greenPeak,dr,dg,db});
                }else newGreen+=b.green();
            }
        }
        unsigned slopes=0,flats=0,halos=0;
        double contrastIn=0,contrastOut=0,noiseIn=0,noiseOut=0;
        for(int y=1;y+1<height;++y)for(int x=1;x+1<width;++x){
            const auto* p=&luma[y*width+x];
            // Same slope direction on the two parallel neighbouring lines,
            // at least half the central response, 8..32 SDR codes across it.
            for(int d:{1,width}){
                const int t=d==1?width:1;
                const auto a=p[d].in-p[-d].in;
                if(std::abs(a)<8||std::abs(a)>32||
                    a*(p[d-t].in-p[-d-t].in)<.5f*a*a||a*(p[d+t].in-p[-d+t].in)<.5f*a*a)continue;
                ++slopes;
                contrastIn+=std::abs(a);
                contrastOut+=std::abs(p[d].out-p[-d].out);
            }
            float lo=p->in,hi=p->in;
            for(int j:{-width,0,width})for(int i=-1;i<=1;++i){
                lo=std::min(lo,p[j+i].in);hi=std::max(hi,p[j+i].in);
            }
            halos+=p->out>hi+1.5f;
            if(lo<12||hi>240||hi-lo>4.f)continue;
            // Spatial high-pass RMS on near-flat, non-clipped 3x3 patches.
            // A single pair cannot establish temporal shimmer or VR latency.
            const double a=p->in-.25*(p[-1].in+p[1].in+p[-width].in+p[width].in);
            const double b=p->out-.25*(p[-1].out+p[1].out+p[-width].out+p[width].out);
            noiseIn+=a*a;noiseOut+=b*b;++flats;
        }
        std::printf("RAW eye=%c detail=%d pixels=%d edge_n=%u",eye?'R':'L',level,width*height,slopes);
        if(slopes)std::printf(" edge_in=%.5f edge_out=%.5f edge_gain_pct=%.4f",
            contrastIn/slopes,contrastOut/slopes,100*(contrastOut/contrastIn-1));
        std::printf(" flat_n=%u",flats);
        if(flats)std::printf(" flat_rms_in=%.5f flat_rms_out=%.5f",std::sqrt(noiseIn/flats),std::sqrt(noiseOut/flats));
        std::printf(" bright_in=%u bright_out=%u bright_new=%u clip_in=%u clip_out=%u clip_new=%u halo=%u",
            bright,afterBright,newBright,clipped,afterClip,newClip,halos);
        std::printf(" green_proxy_n=%u green_lost=%u green_new=%u",green,lost,newGreen);
        if(green)std::printf(" green_rgb_mae=%.5f green_peak=%.5f",greenDelta/green,greenPeak);
        std::puts("");std::fflush(stdout);
    }
    void replay(const char* rawPath){
        // RCVRAW01: 20 little-endian uint32s, tightly packed top-down rows.
        // Limit dimensions and validate both eye rectangles before allocating.
        std::array<uint32_t,20> header{};
        std::unique_ptr<FILE,decltype(&std::fclose)> f(std::fopen(rawPath,"rb"),std::fclose);
        expect(f&&std::fread(header.data(),sizeof(header),1,f.get())==1&&
            header[0]==0x52564352&&header[1]==0x31305741&&header[18]==sizeof(header),"invalid raw Family header");
        const UINT width=header[2],height=header[3];
        const auto format=DXGI_FORMAT(header[4]);
        expect(width>=256&&width<=8192&&!(width%2)&&height>=96&&height<=8192&&
               uint64_t(width)*height<=24ull*1024*1024,"unsupported raw Family size");
        expect(format==DXGI_FORMAT_R8G8B8A8_UNORM||format==DXGI_FORMAT_B8G8R8A8_UNORM||
               format==DXGI_FORMAT_R10G10B10A2_UNORM,"unsupported raw Family format");
        const auto vp=header.data()+6;
        expect(vp[0]<width&&vp[1]<height&&vp[2]<=width-vp[0]&&vp[3]<=height-vp[1],"bad raw Family viewport");
        for(unsigned i=0;i<2;++i){
            const auto* r=header.data()+10+4*i;
            expect(r[0]>=i*(width/2)&&r[0]<(i+1)*(width/2)&&r[1]<height&&
                   r[2]>=64&&r[3]>=64&&r[2]<=(i+1)*(width/2)-r[0]&&r[3]<=height-r[1]&&
                   r[0]>=vp[0]&&r[1]>=vp[1]&&r[0]+r[2]<=vp[0]+vp[2]&&r[1]+r[3]<=vp[1]+vp[3],
                   "invalid raw Family eye crop");
        }
        Pixels source(size_t(width)*height);
        expect(std::fread(source.data(),4,source.size(),f.get())==source.size()&&
            std::fgetc(f.get())==EOF&&!std::ferror(f.get()),"wrong raw Family byte count");
        std::printf("QA RAW WARP %ux%u format=%u sequence=%u pair=%u history=reset units=SDR255\n",
                    width,height,unsigned(format),header[5],header[19]);
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width=width;desc.Height=height;desc.Format=format;
        desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;
        desc.Usage=D3D11_USAGE_IMMUTABLE;desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA init{source.data(),width*4};
        Com<ID3D11Texture2D> packed;
        hr(g.device->CreateTexture2D(&desc,&init,packed.put()),"raw WARP input");
        auto out=texture(g,width,height,srgb);
        Surface surface;surface.init(g,out.p,srgb,false);
        const D3D11_VIEWPORT viewport{float(vp[0]),float(vp[1]),float(vp[2]),float(vp[3]),0,1};
        for(int level=0;level<=2;++level){
            Blit pipeline;
            pipeline.detailLevel=level;
            pipeline.neural=pipeline.temporalEnabled=pipeline.familyDetail=true;
            pipeline.copy(g,packed.p,out.p,surface,srgb,&desc,&viewport);
            const auto result=read(g,out.p);
            std::printf("QA RAW pass detail=%d temporal=%d bounds=%d\n",level,int(pipeline.history.valid),
                        int(bool(pipeline.familyBounds)));
            for(unsigned eye=0;eye<2;++eye)
                quality(source,result,format,width,header.data()+10+4*eye,eye,level);
        }
    }
    int familyContrast(Blit& prior,Blit& current){
        int before=0,after=0;
        Pixels input(w*h);
        const Aperture unmasked{};
        for(int level:{32,96,156})for(int rise:{8,12,16,24,36,48}){
            for(unsigned i=0;i<w*h;++i){
                int x=int(i%w);
                if(x>=64)x=127-x;
                input[i]=gray(level+(x<31?0:x==31?rise/4:x==32?rise-rise/4:rise));
            }
            prior.resetHistory(); current.resetHistory();
            auto a=pass(prior,input),b=pass(current,input);
            // A zero aperture forces the general shader without masking
            // either eye. Its odd-width seam must match the cached bounds.
            expect(current.familyBounds&&current.familyPass.ps,"missing Family bounds shader");
            current.resetHistory();
            expect(b==pass(current,input,true,&unmasked),"Family bounds changed pixels");
            before+=int(a[32]&255)-int(a[31]&255);
            after+=int(b[32]&255)-int(b[31]&255);
            for(int x=27;x<=36;++x){
                const int y=int(b[x]&255);
                expect(y>=level&&y<=level+rise&&y>=int(b[x-1]&255),"family ringing");
                expect(b[x]==b[127-x],"family contrast disparity");
            }
        }
        std::printf("FAMILY contrast DXGI=%u old=%d new=%d\n",unsigned(fmt),before,after);
        if(current.detailLevel==0)return after;
        expect(after>before,"no soft edge recovery");
        // Combined response across 18 blurred transitions (0.9.11: 312/313).
        expect(after>=314,"lost faint family detail");
        return after;
    }
    void clarity(Blit& pipeline){
        Pixels source(w*h);
        for(int height:{24,36,64}){
            const int low=80,high=low+height,skirt=height/6;
            for(unsigned j=0;j<h;j++)for(unsigned i=0;i<w;i++){
                int x=int(i<64?i:127-i);
                source[j*w+i]=gray(x<31?low:x==31?low+skirt:x==32?high-skirt:high);
            }
            pipeline.resetHistory();
            const auto result=pass(pipeline,source);
            const int edge=int(result[32]&255)-int(result[31]&255);
            std::printf("DXGI=%u temporal=%u soft edge contrast input=%d output=%d\n",
                unsigned(fmt),unsigned(pipeline.temporalEnabled),height-2*skirt,edge);
            expect(edge>=height-skirt-1,"soft contour lost contrast");
            for(unsigned i=25;i<40;i++){
                const int shade=result[i]&255;
                expect(shade>=low&&shade<=high,"overshoot on soft edge");
                expect(shade>=int(result[i-1]&255),"nonmonotone rim on soft edge");
                expect(result[i]==result[127-i],"unequal stereo sharpening");
            }
        }
        double shimmer=0;
        uint32_t seed=20111;
        Pixels old;
        pipeline.resetHistory();
        for(unsigned n=0;n<24;n++){
            for(unsigned i=0;i<source.size();i++){
                seed=1664525u*seed+1013904223u;
                const int x=i%w;
                source[i]=gray((x<31?80:x==31?86:x==32?110:116)+int((seed>>16)%5)-2);
            }
            if(pipeline.familyDetail)
                for(unsigned j=0;j<h;++j)for(unsigned i=0;i<64;++i)
                    source[j*w+127-i]=source[j*w+i];
            auto result=pass(pipeline,source);
            if(n)for(unsigned j=0;j<h;j++)for(unsigned i=31;i<=32;i++){
                const int delta=int(result[j*w+i]&255)-int(old[j*w+i]&255);
                shimmer+=delta*delta;
                if(pipeline.familyDetail)
                    expect(std::abs(int(result[j*w+i]&255)-int(result[j*w+127-i]&255))<=1,
                           "unequal stereo response to the same noisy edge");
            }
            old=std::move(result);
        }
        const auto rms=std::sqrt(shimmer/(2*23*h));
        std::printf("DXGI=%u temporal=%u noisy contour RMS=%.3f\n",unsigned(fmt),
            unsigned(pipeline.temporalEnabled),rms);
        expect(rms<(pipeline.temporalEnabled?1.4:2.0),"soft edge shimmer");
        if(pipeline.familyDetail&&pipeline.temporalEnabled)
            expect(rms<1.30,"unstable family edge");
        pipeline.resetHistory();
        if(pipeline.temporalEnabled){
            // A one-pixel pan moves a soft, weak edge past a nearly
            // identical flat wall. Watch for old brightness on the wall.
            Blit cut;
            int peak=0;
            for(int n=0;n<12;n++){
                for(unsigned i=0;i<source.size();i++){
                    const int x=int(i%w)-n;
                    source[i]=gray(x<31?80:x==31?84:x==32?100:104);
                }
                cut.resetHistory();
                auto moving=pass(pipeline,source),reference=pass(cut,source);
                for(unsigned i=0;i<w;i++)
                    peak=std::max(peak,std::abs(int(moving[i]&255)-int(reference[i]&255)));
            }
            std::printf("DXGI=%u moving soft edge peak lag=%d\n",unsigned(fmt),peak);
            expect(peak<=1,"trail on moving soft edge");
            pipeline.resetHistory();
        }
    }
    // Measure against pixel coverage, not just a lower contrast gradient.
    // Both eyes see mirrored staircases with opposite foreground colours.
    void edges(Blit& pipeline){
        constexpr int low=18,high=238,ss=16;
        Pixels source(w*h);
        for(int slope:{1,2,3}){
            for(UINT y=0;y<h;y++)for(UINT x=0;x<w;x++){
                const bool right=x>=w/2;
                const int dx=right?96-int(x):int(x)-32;
                const int line=dx+slope*(int(y)-24);
                source[y*w+x]=gray((line>0)!=right?high:low);
            }
            pipeline.resetHistory();
            const auto result=pass(pipeline,source);
            expect(result==pass(pipeline,source),"staircase changed on static frame");
            double raw=0,filtered=0;
            unsigned count=0;
            for(UINT base:{0u,64u})for(int y=2;y<46;y++)for(int x=2;x<62;x++){
                const int line=(base?32-x:x-32)+slope*(y-24);
                if(std::abs(line)>3)continue;
                int inside=0;
                for(int i=0;i<ss;i++)for(int j=0;j<ss;j++){
                    const int distance=2*ss*line+(2*i+1-ss)+slope*(2*j+1-ss)-ss;
                    inside+=distance>0?2:distance==0; // split exact boundary samples
                }
                constexpr int total=2*ss*ss;
                if(base)inside=total-inside;
                const double ref=low+double(high-low)*inside/total;
                const double before=((line>0)!=(base!=0)?high:low)-ref;
                const double after=int(result[w*y+base+x]&255)-ref;
                if(!inside||inside==total)expect(std::abs(after)<=1,"AA spread past edge");
                else {raw+=before*before;filtered+=after*after;++count;}
            }
            std::printf("DXGI=%u temporal=%u slope=1:%d coverage RMS raw=%.2f filtered=%.2f\n",
                unsigned(fmt),unsigned(pipeline.temporalEnabled),slope,std::sqrt(raw/count),std::sqrt(filtered/count));
            expect(count>10&&filtered<.36*raw,"insufficient staircase reduction");
            if(slope==2)expect(filtered<.01*raw,"shallow stair still shows hard pixel corners");
        }
        const auto shape=[](UINT x,UINT y){
            // A straight border, 1px diagonal wires and small white text.
            const bool stroke=x==y/2+8||(y<16&&x==y+36);
            const bool glyph=y>=25&&y<=34&&
                (x==39||(x>39&&x<=44&&y==34)||x==48||x==54||(x>48&&x<54&&y==29));
            return x<4||stroke||glyph;
        };
        for(UINT y=0;y<h;y++)for(UINT x=0;x<w;x++)
            source[y*w+x]=x>=64?(x>y+74?rgb(0,255,0):gray(low)):gray(shape(x,y)?high:low);
        pipeline.resetHistory();
        const auto crisp=pass(pipeline,source);
        for(UINT y=1;y<h-1;y++)for(UINT x=1;x<w-1;x++){
            const auto pixel=crisp[y*w+x];
            if(x>=64&&x>y+74)expect(pixel==0xff00ff00u,"green HUD edge changed");
            else {
                const bool bright=x<64&&shape(x,y);
                expect(std::abs(int(pixel&255)-(bright?high:low))<=1,"thin stroke, corner or axis blurred");
            }
        }
        pipeline.resetHistory();
    }
    void diagonalWire(Blit& pipeline){
        // A faint one-pixel cable across a uniform wall. The two eyes see
        // opposite slopes. Both bright rails and dark grooves must survive.
        Pixels source(w*h);
        for(int polarity:{-1,1}){
            for(unsigned y=0;y<h;y++)for(unsigned x=0;x<w;x++){
                const int dx=x<64?int(x):127-int(x);
                source[y*w+x]=gray(114+(dx==int(y)+7?polarity*10:0));
            }
            pipeline.resetHistory();
            auto result=pass(pipeline,source);
            for(unsigned n=0;n<4;n++)result=pass(pipeline,source);
            const int i=24*w+31;
            const int contrast=polarity*(int(result[i]&255)-114);
            std::printf("DXGI=%u wire polarity=%d input=10 output=%d\n",unsigned(fmt),polarity,contrast);
            expect(contrast>=9&&contrast<=11,"contrast lost on diagonal cable");
            expect(result[i]==result[24*w+96],"asymmetric diagonal cable");
            expect(std::abs(int(result[i+1]&255)-114)<=1,"bright or dark rim around cable");
            pipeline.resetHistory();
        }
    }
    void faintDetail(Blit& pipeline){
        // A faint diagonal cable over a wall. TAA jitter and quantisation
        // vary its samples by one code. A brittle "exact line" detector
        // makes the cable pop in and out even on a stationary headset.
        Pixels source(w*h),old;
        uint32_t seed=23117;
        for(int signal:{10,14}){
            double delta=0,contrast=0;
            unsigned samples=0;
            pipeline.resetHistory();
            for(unsigned frame=0;frame<25;frame++){
                for(unsigned y=0;y<h;y++)for(unsigned x=0;x<64;x++){
                    seed=1664525u*seed+1013904223u;
                    const int noise=int((seed>>16)%3)-1;
                    const int active=x==y+7?signal:0;
                    source[y*w+x]=source[y*w+127-x]=gray(114+noise+active);
                }
                auto result=pass(pipeline,source);
                if(frame)for(unsigned j=2;j<h-2;j++){
                    const unsigned i=j*w+j+7;
                    const int d=int(result[i]&255)-int(old[i]&255);
                    delta+=d*d;
                    contrast+=int(result[i]&255)-.5*((result[i-1]&255)+(result[i+1]&255));
                    expect(result[i]==result[j*w+120-j],"different response to mirrored cables");
                    ++samples;
                }
                old=std::move(result);
            }
            const double rms=std::sqrt(delta/samples),mean=contrast/samples;
            std::printf("DXGI=%u cable signal=%d mean=%.3f jitter=%.3f\n",unsigned(fmt),signal,mean,rms);
            expect(mean>=signal*.85&&mean<=signal*1.05,"weak cable lost or exaggerated");
            expect(rms<1.35,"wire flicker during a one-code perturbation");
        }
        pipeline.resetHistory();
    }
    void test(){
        constexpr unsigned stride=800;
        uint32_t line[stride]{};
        for(unsigned tag:{0xb2u,0xd6u})for(unsigned age:{0u,1u,255u,589u,65535u}){
            const unsigned id=137,word=(tag<<16)|(id<<8)|(255-id);
            const int base=int(id)+(tag==0xd6u?marker::rawTag:0);
            const auto code=[&](unsigned rb){
                for(int j=0;j<24;++j){
                    const unsigned bit=1u<<(23-j);
                    const auto on=(rb&bit)?255:0;
                    std::fill_n(line+marker::col(stride,j)-1,3,rgb(on,(word&bit)?255:0,on));
                }
                return marker::read(line,stride,fmt==DXGI_FORMAT_R10G10B10A2_UNORM?12:8);
            };
            const auto payload=age|(((age^(age>>8)^0x5a)&255)<<16);
            expect(code(word)==base,"legacy marker");
            expect(code(payload)==base+marker::cinemaTag+int(age<<10),"wrong cinema reference");
            expect(code(payload^4)==base,"damaged reference must disable only the mask");
        }
        Blit pipeline,control;
        Blit ring;
        Pixels grey(w*h,gray(128));
        ViewHistory poses{};
        Rig rig{};rig.head.valid=true;rig.predictedNs=100;
        rig.eyes[0].valid=rig.eyes[1].valid=true;
        rig.eyes[0].y=-3.3;rig.eyes[1].y=3.3;
        XrView eyes[2]{};
        for(auto& e:eyes)e.fov={-.85f,.81f,.86f,-.89f};
        const XrRect2Di rect[]={{{0,0},{64,48}},{{64,0},{65,48}}};
        poses.save(150,rig,eyes);
        Aperture frame{};ApertureOrigin anchor{};
        expect(!anchor.resolve(poses,poses.entries[150],1,rect,frame),"unknown cinema origin");
        expect(anchor.resolve(poses,poses.entries[150],0,rect,frame),"cinema origin");
        auto normal=pass(pipeline,grey);
        expect(pass(pipeline,grey,true,&frame)==normal,"opening clipped the original frame");
        for(auto& e:rig.eyes)e.yaw=66;
        rig.predictedNs=180;poses.save(407,rig,eyes);
        expect(anchor.resolve(poses,poses.entries[151],257,rect,frame),"lost anchor after byte wrap");
        const auto turn=pass(control,grey,true,&frame);
        for(UINT base:{0u,64u}){
            expect(turn[24*w+base+10]==normal[24*w+base+10],"wrong visible edge");
            expect((turn[24*w+base+54]&0xffffff)==0,"missing black surround");
        }
        for(auto& e:rig.eyes)e.yaw=180;
        rig.predictedNs=200;poses.save(151,rig,eyes);
        expect(anchor.resolve(poses,poses.entries[151],1,rect,frame),"lost cinema reference");
        auto rear=pass(pipeline,grey,true,&frame);
        for(auto pixel:rear)expect((pixel&0xffffff)==0,"light behind external camera");
        expect(pass(pipeline,grey)==normal,"mask leaked into action");
        pipeline.dropSources();
        Com<ID3D11Texture2D> buffers[rcvr::direct::ringSize];
        D3D11_TEXTURE2D_DESC desc{};
        input->GetDesc(&desc);
        for(auto& tex:buffers)hr(g.device->CreateTexture2D(&desc,nullptr,tex.put()),"ring input");
        for(unsigned pass=0;pass<4;++pass)for(auto& tex:buffers){
            g.context->UpdateSubresource(tex.p,0,nullptr,grey.data(),w*4,0);
            ring.copy(g,tex.p,output.p,target,srgb,nullptr,&crop);
        }
        expect(ring.next==rcvr::direct::ringSize,"SRV churn on Direct slots");
        ring.dropSources();
        for(auto& item:ring.direct)expect(!item.source&&!item.view,"inactive ring still bound");
        control.temporalEnabled=false;
        faintDetail(pipeline);
        diagonalWire(pipeline);
        Blit learned;learned.neural=true;
        diagonalWire(learned);
        Blit family;family.familyDetail=family.neural=true;
        const int standard=familyContrast(learned,family);
        Blit soft,sharp;
        soft.familyDetail=soft.neural=sharp.familyDetail=sharp.neural=true;
        soft.detailLevel=0;sharp.detailLevel=2;
        expect(familyContrast(learned,soft)<standard,"soft level ignored");
        expect(familyContrast(learned,sharp)>standard,"detail level ignored");
        edges(sharp);
        diagonalWire(sharp);
        clarity(sharp);
        diagonalWire(family);
        edges(family);
        clarity(family);
        edges(pipeline);
        edges(control);
        clarity(pipeline);
        clarity(control);
        Pixels source(w*h);
        uint32_t seed=20111;
        double spatial=0,stabilized=0;
        Pixels last,reference;
        for(unsigned frame=0;frame<32;++frame){
            for(unsigned i=0;i<source.size();i++){
                seed=1664525u*seed+1013904223u;
                source[i]=gray(123+((seed>>16)%11));
            }
            auto a=pass(control,source),b=pass(pipeline,source);
            expect(!control.history.valid&&!control.history.width,"spatial allocated history");
            expect(pipeline.history.valid&&pipeline.history.width==w,"no luma history");
            if(frame)for(unsigned i=0;i<source.size();i++){
                const int da=int(a[i]&255)-int(reference[i]&255);
                const int db=int(b[i]&255)-int(last[i]&255);
                spatial+=da*da;stabilized+=db*db;
            }
            last=std::move(b);reference=std::move(a);
        }
        auto rms=[](double sum){return std::sqrt(sum/(w*h*31));};
        std::printf("DXGI=%u flat temporal RMS old=%.3f new=%.3f\n",unsigned(fmt),rms(spatial),rms(stabilized));
        expect(stabilized<.30*spatial,"insufficient noise reduction");

        // A 1px low-contrast line must remain sharper than the old filter.
        // The opposite eye is solid red up to the exact split.
        for(unsigned i=0;i<w*h;i++){
            unsigned x=i%w;
            source[i]=x>=w/2?rgb(255,0,0):x==16?gray(145):x==32?rgb(0,255,0):gray(128);
        }
        auto old=pass(control,source);
        auto current=pass(pipeline,source);
        expect((current[16]&255)>=(old[16]&255)+3,"rail blurred");
        for(UINT y=0;y<h;y++){
            expect(current[y*w+32]==0xff00ff00u,"reticle changed");
            expect(current[y*w+w/2]==0xffff0000u,"right seam");
            expect(current[y*w+w/2-1]==0xff808080u,"left seam");
        }
        // Same contrast and sign, but only the continuous line should
        // survive. Do not sharpen an isolated noisy point like lettering.
        Pixels print(w*h,gray(128));
        for(unsigned row=0;row<h;row++)print[w*row+14]=gray(145);
        print[w*20+33]=gray(145);
        pipeline.resetHistory();
        auto glyphs=pass(pipeline,print);
        expect((glyphs[w*20+14]&255)>=(glyphs[w*20+33]&255)+6,"fine text lost");
        expect((glyphs[w*20+14]&255)>=144,"thin stem softened");
        // Moving gun, a flash and green high-contrast elements against a wall.
        // Read old silhouettes by comparing each pixel to a cut on every frame.
        Blit freshlyReset;
        for(int frame=0;frame<14;++frame){
            for(unsigned i=0;i<w*h;i++){
                int x=int(i%w)-2-frame*4;
                source[i]=x==0?rgb(0,255,10):x==8?gray(222):
                    x>2&&x<8?gray(frame==4?255:24):gray(128);
            }
            freshlyReset.resetHistory();
            expect(pass(pipeline,source)==pass(freshlyReset,source),"trail after moving edge");
        }
        // Confirm invalidation with a small delta that *would* be blended.
        Pixels grain(w*h);
        for(unsigned i=0;i<grain.size();i++)grain[i]=gray(130+((i%3)*3));
        Pixels flat(w*h,gray(131));
        freshlyReset.resetHistory();
        const auto first=pass(freshlyReset,grain);
        pass(pipeline,flat);
        expect(pass(pipeline,grain)!=first,"no response to prior luma");
        pass(pipeline,flat);
        pipeline.resetHistory();
        expect(pass(pipeline,grain)==first,"history survived cut");
        pass(pipeline,flat);
        crop.TopLeftX=1.f;crop.Width=float(w-1);
        auto recropped=pass(pipeline,grain);
        for(UINT i=0;i<w*h;i++)if(i%w)expect(recropped[i]==first[i],"stale crop");
        crop.TopLeftX=0;crop.Width=float(w);
        pipeline.dropSources();
        expect(!pipeline.history.valid&&!pipeline.history.width,"retained inactive history");
        expect(pass(pipeline,grain)==first,"history survived source switch");
        pass(pipeline,flat,false);
        expect(!pipeline.history.valid&&!pipeline.history.width,"menu retained history");
        expect(pass(pipeline,grain)==first,"history survived menu");
    }
};
void motionGeometry(){
    // Asymmetric Quest-like fields and disjoint, non-centred 2K crops.
    XrCompositionLayerProjectionView prev[2]{};
    XrView cur[2]{};
    XrRect2Di rect[2]={{{18,57},{2090,2191}},{{2118,57},{2090,2191}}};
    StereoMotion motion;
    constexpr float yaw=.020f;
    for(int i=0;i<2;++i){
        prev[i].pose.orientation.w=1;
        prev[i].subImage.imageRect=rect[i];
        cur[i].pose.orientation={0,std::sin(yaw/2),0,std::cos(yaw/2)};
        cur[i].fov=prev[i].fov=i?XrFovf{-.81f,.72f,.71f,-.78f}:XrFovf{-.72f,.81f,.71f,-.78f};
    }
    expect(motion.align(prev,cur,rect)==1,"combat yaw disabled prediction");
    for(int i=0;i<2;++i){
        const auto f=cur[i].fov;
        double fx=rect[i].extent.width/(std::tan(f.angleRight)-std::tan(f.angleLeft));
        double fy=rect[i].extent.height/(std::tan(f.angleUp)-std::tan(f.angleDown));
        double x=rect[i].offset.x-.5-fx*std::tan(f.angleLeft);
        double y=rect[i].offset.y-.5+fy*std::tan(f.angleUp);
        auto value=[&](int row){
            const auto v=motion.cameras[i].rows[row];return x*v[0]+y*v[1]+v[2];
        };
        expect(std::abs(value(0)/value(2)-x+fx*std::tan(yaw))<.002,"wrong yaw ray");
        expect(std::abs(value(1)/value(2)-y)<.002,"yaw disturbed optical centre height");
    }
    cur[1].pose.position.x=.036f;
    expect(!motion.align(prev,cur,rect),"accepted large translation");
    cur[1].pose.position.x=0;cur[1].pose.orientation={0,std::sin(.03f),0,std::cos(.03f)};
    expect(!motion.align(prev,cur,rect),"accepted rapid yaw");
    cur[1].pose.orientation=cur[0].pose.orientation;cur[1].fov={};
    expect(!motion.align(prev,cur,rect),"accepted malformed right eye");
}
void motionTest(Graphics& g){
    constexpr int w=258,h=96; // odd eye width, partial motion tiles
    Com<ID3D11Texture2D> input;
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width=w;desc.Height=h;desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;
    desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    hr(g.device->CreateTexture2D(&desc,nullptr,input.put()),"motion sample");
    auto output=texture(g,w,h,TestPair::srgb);
    Surface target;target.init(g,output.p,TestPair::srgb,false);
    Blit pipeline;pipeline.motion.enabled=true;
    D3D11_VIEWPORT vp{0,0,float(w),float(h),0,1};
    Pixels pix(w*h);
    auto frame=[&](int n,int pan=0,int flash=-1){
        for(int y=0;y<h;y++)for(int x=0;x<w;x++){
            int u=x+(pan&&y<h/2?0:(x<w/2?-n:n))-pan;
            unsigned v=32+((u*53+y*33+(u*y*3))&159);
            if(flash>=0)v=32+(x%24)*7+flash;
            pix[y*w+x]=0xff000000u|v*0x010101u;
            if(x==w/2-1)pix[y*w+x]=0xffff0000u;
            if(x==w/2)pix[y*w+x]=0xff0000ffu;
            if(y==48&&(x==60||x==196))pix[y*w+x]=0xff00ff00u;
        }
        g.context->UpdateSubresource(input.p,0,nullptr,pix.data(),w*4,0);
        pipeline.copy(g,input.p,output.p,target,TestPair::srgb,nullptr,&vp);
    };
    pipeline.neural=true;
    pipeline.prepareStereo(g,w,h);
    auto* prepared=pipeline.temporalPass.ps.p;
    auto* flow=pipeline.motion.params.p;
    expect(prepared&&flow&&!pipeline.motion.ready&&!pipeline.motion.width,
           "prepare shaders without frame history");
    pipeline.prepareStereo(g,w,h);
    frame(0);expect(!pipeline.motion.ready,"single motion frame");
    expect(prepared==pipeline.temporalPass.ps.p&&flow==pipeline.motion.params.p,
           "first stereo pair reused prepared shaders");
    frame(2);expect(pipeline.motion.ready,"missing pair for generation");
    auto raw=read(g,output.p);
    pipeline.motion.draw(g,target,.5f);
    auto synth=read(g,output.p);
    int changed[2]{};
    for(int y=0;y<h;y++)for(int x=0;x<w;x++){
        int i=y*w+x;
        if(std::abs(int(synth[i]&255)-int(raw[i]&255))>4)++changed[x>=w/2];
        if(x==w/2-1||x==w/2||(y==48&&(x==60||x==196)))
            expect(synth[i]==raw[i],"generated frame leaked across eyes or moved HUD");
    }
    std::printf("MOTION WARP changed=%d/%d\n",changed[0],changed[1]);
    expect(changed[0]>100&&changed[1]>100&&!pipeline.motion.ready,"both motion fields");
    expect(pipeline.motion.projected,"missing predicted state");
    expect(!pipeline.motion.forecast(1,.51f)&&pipeline.motion.forecast(1,1.3f)==.9f,"second forecast guard");
    pipeline.motion.draw(g,target,.90f);
    const auto second=read(g,output.p);
    expect(!pipeline.motion.forecast(1,1.4f)&&second!=synth,"second sample missing or recursion");
    for(int y=0;y<h;y++)for(int x:{w/2-1,w/2})
        expect(second[y*w+x]==raw[y*w+x],"second sample crossed stereo boundary");
    pipeline.motion.draw(g,target,0.f);
    auto restored=read(g,output.p);
    expect(!pipeline.motion.projected&&!pipeline.motion.ready,"reused a predicted pair");
    for(unsigned i=0;i<raw.size();++i)
        expect(std::abs(int(restored[i]&255)-int(raw[i]&255))<=1,"failed to restore a real frame");
    // A turn produces ~4 px of background motion. Below the horizon the
    // objects also move 2 px in opposite directions. Only this residual
    // should survive. XR handles the common rotation.
    XrCompositionLayerProjectionView prev[2]{};
    XrView cur[2]{};
    XrRect2Di rect[2]={{{0,0},{w/2,h}},{{w/2,0},{w/2,h}}};
    const float half=.5f*std::atan(4.f/256);
    for(int i=0;i<2;++i){
        prev[i].pose.orientation.w=1;
        prev[i].subImage.imageRect=rect[i];
        cur[i].pose.orientation={0,std::sin(half),0,std::cos(half)};
        const float ax=std::atan(w*.25f/256),ay=std::atan(h*.5f/256);
        cur[i].fov=prev[i].fov={-ax,ax,ay,-ay};
    }
    pipeline.resetHistory();frame(0);frame(2,4);
    expect(pipeline.motion.align(prev,cur,rect)==1,"pan confidence");
    raw=read(g,output.p);
    pipeline.motion.draw(g,target,.5f);synth=read(g,output.p);
    int warped[2]{},moving[2]{},correct[2]{},forward[2]{},reverse[2]{};
    for(int y=0;y<h;y++)for(int x=0;x<w;x++){
        int i=y*w+x,e=x>=w/2;
        if(x==w/2-1||x==w/2||(y==48&&(x==60||x==196)))
            expect(synth[i]==raw[i],"pan moved seam or HUD");
        if(std::abs(int(synth[i]&255)-int(raw[i]&255))<=4)continue;
        if(y<32)++warped[e];
        if(y>64&&x%(w/2)>1&&x%(w/2)<w/2-2){
            ++moving[e];
            int dir=e?1:-1;
            forward[e]+=std::abs(int(synth[i]&255)-int(raw[i+dir]&255));
            reverse[e]+=std::abs(int(synth[i]&255)-int(raw[i-dir]&255));
            if(std::abs(int(synth[i]&255)-int(raw[i+dir]&255))<
               std::abs(int(synth[i]&255)-int(raw[i-dir]&255)))++correct[e];
        }
    }
    std::printf("MOTION WARP pan background=%d/%d residual=%d/%d direction=%d/%d\n",
        warped[0],warped[1],moving[0],moving[1],correct[0],correct[1]);
    std::printf("MOTION WARP error forward=%d/%d reverse=%d/%d\n",forward[0],forward[1],reverse[0],reverse[1]);
    for(int i=0;i<2;++i){
        expect(warped[i]<32,"double head rotation");
        expect(moving[i]>100&&correct[i]*2>moving[i]&&forward[i]<reverse[i],"lost moving object during pan");
    }
    pipeline.motion.pause();
    expect(!pipeline.motion.ready&&pipeline.motion.projected,"pause cannot restore real image");
    pipeline.motion.draw(g,target,0.f);
    frame(4);expect(!pipeline.motion.ready,"motion across pause");
    // A +42 pulse matches the neighbouring patch six pixels away on
    // this slope, yet none of the scene has physically moved.
    pipeline.resetHistory();frame(0,0,0);frame(0,0,42);
    raw=read(g,output.p);
    pipeline.motion.draw(g,target,.5f);synth=read(g,output.p);
    int flashed=0;
    for(unsigned i=0;i<raw.size();++i)
        if(std::abs(int(raw[i]&255)-int(synth[i]&255))>4)++flashed;
    std::printf("MOTION WARP flash displaced=%d\n",flashed);
    expect(flashed==0,"predicted a brightness pulse as motion");
    pipeline.resetHistory();frame(4);expect(!pipeline.motion.ready,"motion across cut");
    pipeline.dropSources();expect(!pipeline.motion.width,"motion leak");
}
}

int main(int argc,char** argv){
    try {
        SetEnvironmentVariableW(L"RCVR_DETAIL_LEVEL",L"20");
        expect(Blit::preference()==1,"malformed detail");
        SetEnvironmentVariableW(L"RCVR_DETAIL_LEVEL",L"2");
        expect(Blit::preference()==2,"high detail");
        SetEnvironmentVariableW(L"RCVR_DETAIL_LEVEL",L"0");
        expect(Blit::preference()==0,"low detail");
        SetEnvironmentVariableW(L"RCVR_DETAIL_LEVEL",nullptr);
        host::Graphics g;g.create(nullptr);
        if(argc>1&&!std::strcmp(argv[1],"--family-raw")){
            if(argc!=3)return 2;
            TestPair(g,DXGI_FORMAT_B8G8R8A8_UNORM).replay(argv[2]);
            return 0;
        }
        if(argc==3)TestPair(g,DXGI_FORMAT_B8G8R8A8_UNORM).replay(argv[1],argv[2]);
        for(auto f:{DXGI_FORMAT_B8G8R8A8_UNORM,DXGI_FORMAT_R8G8B8A8_UNORM,DXGI_FORMAT_R10G10B10A2_UNORM}){
            TestPair(g,f).test();
        }
        motionGeometry();motionTest(g);
        LumaHistory hist;
        D3D11_TEXTURE2D_DESC d{};
        d.Width=8192;d.Height=8192;d.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
        expect(!hist.prepare(g,d,{}),"unbounded allocations");
        expect(!hist.prepare(g,d,{}),"oversized retry");
        std::puts("PASS WARP: stereo aperture, marker, temporal luma, seam, staircase, text, edge, flash, reticle, crop, cut, menu, memory cap");
        return 0;
    }catch(const std::exception& e){std::printf("FAIL %s\n",e.what());return 1;}
}
