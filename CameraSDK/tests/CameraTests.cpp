#include <camera_sdk/Camera.hpp>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <limits>
#include <thread>

using namespace camerasdk;
using namespace std::chrono_literals;
using Clock=std::chrono::steady_clock;
namespace fs=std::filesystem;
extern "C" int check_abi(void);

#define REQUIRE(t) do { if (!(t)) throw std::runtime_error(std::string(#t)+" at line "+std::to_string(__LINE__)); } while (0)
template<class Fn> void expect(VscStatus wanted,Fn fn) {
    try { fn(); }
    catch(const CameraError& e) {
        if (e.code()==wanted && *e.what()) return;
        throw;
    }
    throw std::runtime_error("Expected CameraError "+std::to_string(wanted));
}

void offline() {
    REQUIRE(check_abi()==0);
    expect(VSC_INVALID_ARGUMENT,[]{CameraManager::discover(0ms);});
    expect(VSC_INVALID_ARGUMENT,[]{CameraManager::open("not-an-ip");});
    expect(VSC_INVALID_ARGUMENT,[]{CameraManager::open("127.255.255.255");});
    expect(VSC_INVALID_ARGUMENT,[]{CameraManager::discover(600001ms);});
    VscFrame f{};
    f.width=f.height=2;
    const uint8_t bayer[]={213,70,70,14};
    f.strideBytes=2; f.size=4; f.data=bayer; f.pixelFormat=0x01080009;
    auto rgb=toRgb8(f);
    REQUIRE(rgb.size()==12);
    for (auto i=0;i<12;i+=3) REQUIRE(rgb[i]==213 && rgb[i+1]==70 && rgb[i+2]==14);
    REQUIRE(vsc_copy_rgb8(&f,rgb.data(),11)==VSC_BUFFER_TOO_SMALL);
    f.pixelFormat=0x01100005;
    const uint8_t mono[]={0,0,15,255,8,0,0,16};
    f.strideBytes=4; f.size=8; f.data=mono; f.bigEndian=1;
    rgb=toRgb8(f);
    REQUIRE(rgb[0]==0 && rgb[3]==255 && rgb[6]==128 && rgb[9]==1);
    f.bigEndian=0;
    expect(VSC_BAD_FRAME,[&]{toRgb8(f);});
    const uint8_t little[]={0,0,255,15,0,8,16,0};
    f.data=little;
    REQUIRE(toRgb8(f)==rgb);
    const uint8_t padded[]={1,2,3,4,5,6,0,0,7,8,9,10,11,12,0,0};
    f.pixelFormat=0x02180014; f.strideBytes=8; f.size=16; f.data=padded;
    rgb=toRgb8(f);
    for (uint8_t i=0;i<12;++i) REQUIRE(rgb[i]==i+1);
    f.size=15;
    expect(VSC_BAD_FRAME,[&]{toRgb8(f);});
    f.pixelFormat=0xdead;
    expect(VSC_UNSUPPORTED,[&]{toRgb8(f);});
    f.width=UINT32_MAX;
    expect(VSC_BAD_FRAME,[&]{toRgb8(f);});
    std::cout<<"PASS offline  C ABI, errors, dimensions, Bayer, Mono12, endian, row padding\n";
}

void marker(const fs::path& name) {
    std::ofstream file(name);
    REQUIRE(file.good());
}

void record(const fs::path& folder,const VscFrame& f,const std::string& fmt) {
    auto rgb=toRgb8(f);
    std::ofstream(folder/"received.raw",std::ios::binary).write(reinterpret_cast<const char*>(f.data),f.size);
    std::ofstream(folder/"rgb.bin",std::ios::binary).write(reinterpret_cast<const char*>(rgb.data()),rgb.size());
    std::ofstream(folder/"received.raw.time")<<f.deviceTimeNs;
    std::ofstream(folder/"frame.json")<<"{\"width\":"<<f.width<<",\"height\":"<<f.height
        <<",\"x\":"<<f.x<<",\"y\":"<<f.y<<",\"pfnc\":"<<f.pixelFormat<<",\"pixel_format\":\""<<fmt
        <<"\",\"payload\":"<<f.size<<",\"byte_order\":\""<<(f.bigEndian?"big":"little")<<"\"}";
}

bool same(const VscParameters& a,const VscParameters& b) {
    return a.x==b.x && a.y==b.y && a.width==b.width && a.height==b.height &&
        a.pixelFormat==b.pixelFormat && a.gainDb==b.gainDb && a.exposureUs==b.exposureUs &&
        std::abs(a.fps-b.fps)<0.0001;
}

void profile(const std::string& ip,const std::string& serial,int count) {
    auto found=CameraManager::discover();
    REQUIRE(std::count_if(found.begin(),found.end(),[&](auto& d){
        return serial==d.serial && ip==d.address;
    })==1);
    expect(VSC_IDENTITY_MISMATCH,[&]{CameraManager::open(ip,"Wrong-serial");});
    auto copies=std::count_if(found.begin(),found.end(),[&](auto& d){return serial==d.serial;});
    if (copies>1) {
        expect(VSC_IDENTITY_MISMATCH,[&]{CameraManager::openBySerial(serial);});
        std::cout<<"PASS duplicate serial refused, using explicit IP and serial"<<std::endl;
    }
    auto cam=copies>1?CameraManager::open(ip,serial):CameraManager::openBySerial(serial);
    REQUIRE(cam->state()==VSC_STATE_IDLE && serial==cam->deviceInfo().serial);
    const auto caps=cam->capabilities();
    const auto initial=cam->parameters();
    REQUIRE(caps.formatCount && caps.softwareTrigger && caps.gainInDb && initial.gainDb==0);
    std::cout<<cam->deviceInfo().model<<" gain="<<caps.gainDb.max<<" step="<<caps.gainDb.increment
             <<" exp="<<caps.exposureUs.min<<".."<<caps.exposureUs.max
             <<" fps="<<initial.fps<<" formats="<<caps.formatCount<<std::endl;
    expect(VSC_WRONG_MODE,[&]{cam->readFrame();});
    expect(VSC_INVALID_ARGUMENT,[&]{cam->captureOne(-1ms);});
    auto reject=[&](VscStatus reason,const VscParameters& request) {
        auto old=cam->parameters();
        expect(reason,[&]{cam->setParameters(request);});
        REQUIRE(same(old,cam->parameters()));
    };
    auto p=initial;
    p.gainDb=20;
    if (caps.gainDb.max<20) reject(VSC_OUT_OF_RANGE,p);
    else REQUIRE(cam->setParameters(p).gainDb==20);
    std::cout<<"gain20="<<(caps.gainDb.max<20?"rejected":"accepted")<<std::endl;
    p=initial; p.gainDb=0.05; reject(VSC_OUT_OF_RANGE,p);
    p=initial; p.exposureUs=caps.exposureUs.max+1; reject(VSC_OUT_OF_RANGE,p);
    p=initial; p.fps=std::numeric_limits<double>::quiet_NaN(); reject(VSC_OUT_OF_RANGE,p);
    p=initial; p.x=caps.sensorWidth; reject(VSC_OUT_OF_RANGE,p);
    p=initial; p.pixelFormat=0; reject(VSC_UNSUPPORTED,p);
    p=initial; p.x=96; p.y=64; p.width=320; p.height=240; p.exposureUs=2500;
    p.gainDb=caps.gainDb.increment; p.fps=4;
    REQUIRE(same(cam->setParameters(p),p));
    auto roi=cam->captureOne();
    REQUIRE(roi->width==320 && roi->height==240 && roi->x==96 && roi->y==64);
    REQUIRE(same(cam->setParameters(initial),initial));
    uint64_t last=roi->deviceTimeNs;
    CameraFrame keep;
    std::vector<uint8_t> copy;
    for (uint32_t i=0;i<caps.formatCount;++i) {
        auto fmt=caps.formats[i];
        fs::path folder(fmt.name);
        REQUIRE(fs::create_directory(folder));
        p=initial; p.pixelFormat=fmt.code;
        REQUIRE(same(cam->setParameters(p),p));
        auto now=cam->capabilities();
        std::cout<<fmt.name<<" gainMax="<<now.gainDb.max<<std::endl;
        if (now.gainDb.max<caps.gainDb.max) {
            auto high=initial; high.gainDb=caps.gainDb.max;
            REQUIRE(same(cam->setParameters(high),high));
            high.pixelFormat=p.pixelFormat;
            reject(VSC_OUT_OF_RANGE,high);
            REQUIRE(same(cam->setParameters(p),p));
        }
        std::ofstream shots(folder/"shot.csv");
        shots<<"frame,simulation_ns\n";
        marker("save-next");
        for (int j=0;j<(i==0?count:1);++j) {
            auto f=cam->captureOne(3s);
            REQUIRE(serial==f->serial && f->deviceTimeNs>last && f->frameId && f->pixelFormat==fmt.code);
            REQUIRE(f->size==uint64_t(f->height)*f->strideBytes);
            last=f->deviceTimeNs;
            shots<<f->frameId<<','<<last<<'\n';
            if (!j) record(folder,*f,fmt.name);
            if (!keep) {
                keep=f;
                copy.assign(f->data,f->data+f->size);
                std::this_thread::sleep_for(300ms);
            }
        }
        REQUIRE(cam->state()==VSC_STATE_ARMED);
    }
    cam->setParameters(initial);
    cam->startStream();
    REQUIRE(cam->state()==VSC_STATE_STREAMING);
    expect(VSC_WRONG_MODE,[&]{cam->captureOne();});
    expect(VSC_WRONG_MODE,[&]{cam->setParameters(initial);});
    for (int i=0;i<10;++i) {
        auto f=cam->readFrame();
        REQUIRE(f->deviceTimeNs>last && f->sessionId==keep->sessionId);
        last=f->deviceTimeNs;
    }
    cam->stopStream();
    REQUIRE(cam->captureOne()->deviceTimeNs>last);
    cam->stopStream();
    auto stats=cam->stats();
    REQUIRE(stats.triggers==count+caps.formatCount+1 && stats.delivered==stats.triggers+10);
    REQUIRE(!stats.badFrames && !stats.timeouts && !stats.staleFrames &&
            !stats.missingPackets && !stats.streamFailures && !stats.underruns);
    cam->close();
    cam->close();
    REQUIRE(cam->state()==VSC_STATE_CLOSED);
    expect(VSC_CLOSED,[&]{cam->captureOne();});
    cam.reset();
    REQUIRE(std::equal(copy.begin(),copy.end(),keep->data));
    std::cout<<"PASS profile triggers="<<stats.triggers<<" preview=10 retained="<<copy.size()<<std::endl;
}

void faults(const std::string& ip) {
    auto cam=CameraManager::open(ip);
    auto first=cam->captureOne();
    expect(VSC_BUSY,[&]{CameraManager::open(ip);});
    REQUIRE(cam->captureOne()->deviceTimeNs>first->deviceTimeNs);
    std::cout<<"PASS exclusive control"<<std::endl;
    marker("hold-sensor");
    expect(VSC_TIMEOUT,[&]{cam->captureOne(140ms);});
    REQUIRE(cam->stats().triggers==3 && cam->stats().timeouts==1 && cam->state()==VSC_STATE_IDLE);
    fs::remove("hold-sensor");
    std::this_thread::sleep_for(150ms);
    auto after=cam->captureOne();
    REQUIRE(after->frameId==first->frameId+2 && after->deviceTimeNs>first->deviceTimeNs);
    std::ofstream("recovered.time")<<after->deviceTimeNs;
    std::cout<<"PASS blocked exposure timed out; explicit next trigger "<<after->frameId<<std::endl;
    marker("hold-sensor");
    cam->startStream();
    expect(VSC_TIMEOUT,[&]{cam->readFrame(130ms);});
    REQUIRE(cam->state()==VSC_STATE_STREAMING);
    auto reader=std::async(std::launch::async,[&]{
        expect(VSC_CANCELLED,[&]{cam->readFrame(5s);});
    });
    std::this_thread::sleep_for(100ms);
    expect(VSC_BUSY,[&]{cam->captureOne();});
    const auto start=Clock::now();
    cam->close();
    reader.get();
    REQUIRE(Clock::now()-start<2s && cam->state()==VSC_STATE_CLOSED);
    REQUIRE(cam->stats().triggers==4 && cam->stats().delivered==3 && cam->stats().timeouts==2);
    fs::remove("hold-sensor");
    std::cout<<"PASS concurrent trigger refused and close interrupted read"<<std::endl;
}

void awaitMarker(const char* path) {
    auto end=Clock::now()+60s;
    while (!fs::exists(path)) {
        REQUIRE(Clock::now()<end);
        std::this_thread::sleep_for(30ms);
    }
}

void recover(const std::string& ip) {
    auto cam=CameraManager::open(ip);
    auto id=cam->deviceInfo();
    auto p=cam->parameters();
    p.width=640; p.height=480; p.x=40; p.y=24; p.exposureUs=3200; p.gainDb=3;
    cam->setParameters(p);
    cam->startStream();
    auto first=cam->readFrame();
    marker("ready");
    awaitMarker("unplugged");
    expect(VSC_DISCONNECTED,[&]{
        // A few completed frames may already be queued at the time of removal.
        for (int i=0;i<6;++i) cam->readFrame(400ms);
    });
    REQUIRE(cam->state()==VSC_STATE_LOST);
    expect(VSC_DISCONNECTED,[&]{cam->captureOne();});
    expect(VSC_DISCONNECTED,[&]{cam->reconnect(500ms);});
    REQUIRE(cam->stats().triggers==0);
    std::cout<<"PASS device gone, no trigger replay"<<std::endl;
    marker("lost");
    awaitMarker("changed");
    expect(VSC_IDENTITY_MISMATCH,[&]{cam->reconnect(2s);});
    REQUIRE(cam->state()==VSC_STATE_LOST);
    std::cout<<"PASS address reuse rejected"<<std::endl;
    marker("rejected");
    awaitMarker("restoring");
    auto next=cam->readFrameWithRecovery(3s,50s);
    REQUIRE(cam->state()==VSC_STATE_STREAMING && next->sessionId!=first->sessionId &&
            std::strcmp(next->serial,id.serial)==0 && same(p,cam->parameters()));
    REQUIRE(next->width==640 && next->height==480 && next->x==40 && next->y==24);
    REQUIRE(cam->stats().reconnects==1 && cam->stats().triggers==0);
    cam->stopStream();
    REQUIRE(cam->captureOne()->deviceTimeNs>next->deviceTimeNs);
    cam->close();
    REQUIRE(cam->stats().triggers==1);
    std::cout<<"PASS restarted camera recovered, session "<<first->sessionId<<" -> "<<next->sessionId<<std::endl;
}

int main(int argc,char** argv) try {
    const std::string mode=argc>1?argv[1]:"offline";
    if (mode=="offline") offline();
    else if (mode=="faults" && argc==3) faults(argv[2]);
    else if (mode=="recover" && argc==3) recover(argv[2]);
    else if (mode=="profile" && argc==5) profile(argv[2],argv[3],std::stoi(argv[4]));
    else throw std::runtime_error("Invalid test arguments");
    return 0;
} catch (const CameraError& e) {
    std::cerr<<"Camera error "<<e.code()<<"  "<<e.what()<<std::endl;
    return 1;
} catch (const std::exception& e) {
    std::cerr<<e.what()<<std::endl;
    return 1;
}
