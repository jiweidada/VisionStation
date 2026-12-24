#include <camera_sdk/Camera.hpp>
#include <fstream>
#include <iostream>

using namespace camerasdk;
using namespace std::chrono_literals;

// Plain 24-bit BMP, so this consumer needs no additional image library.
void saveBmp(const VscFrame& frame,const char* file) {
    const auto rgb=toRgb8(frame);
    const auto w=frame.width,h=frame.height,stride=(w*3+3)&~3u;
    std::ofstream out;
    out.exceptions(std::ios::failbit|std::ios::badbit);
    out.open(file,std::ios::binary);
    auto write=[&](uint32_t value,int bytes=4) {
        while (bytes-->0) { out.put(static_cast<char>(value & 0xff)); value>>=8; }
    };
    out.write("BM",2);
    write(54+stride*h); write(0); write(54);
    write(40); write(w); write(h); write(1,2); write(24,2); write(0);
    write(stride*h); write(0); write(0); write(0); write(0);
    std::vector<char> row(stride);
    for (auto y=h;y>0;--y) {
        const auto* src=rgb.data()+size_t(y-1)*w*3;
        for (uint32_t x=0;x<w*3;x+=3) {
            row[x]=char(src[x+2]); row[x+1]=char(src[x+1]); row[x+2]=char(src[x]);
        }
        out.write(row.data(),stride);
    }
    out.close();
}

int main(int argc,char** argv) try {
    const std::string cmd=argc>1?argv[1]:"list";
    if (cmd!="list" && cmd!="shot" && cmd!="preview") {
        std::cerr<<"CameraSample list [ip] | shot <ip> [out.bmp] | preview <ip> [seconds]\n";
        return 2;
    }
    auto devices=CameraManager::discover(400ms,argc>2?argv[2]:"");
    for (const auto& device:devices)
        std::cout<<device.address<<"  "<<device.vendor<<"  "<<device.model<<"  "<<device.serial<<'\n';
    if (devices.empty()) {
        std::cerr<<"No camera found. Start the virtual camera first.\n";
        return 1;
    }
    if (cmd=="list") return 0;
    if (devices.size()!=1) throw std::runtime_error("More than one camera. Supply its IP address.");
    auto camera=CameraManager::open(devices.front());
    auto caps=camera->capabilities();
    auto p=camera->parameters();
    std::cout<<p.width<<'x'<<p.height<<"  "<<p.exposureUs<<" us  "<<p.fps<<" FPS  ";
    if (caps.gainInDb) std::cout<<p.gainDb<<" dB ["<<caps.gainDb.min<<", "<<caps.gainDb.max<<"]  ";
    for (uint32_t i=0;i<caps.formatCount;++i) std::cout<<caps.formats[i].name<<' ';
    std::cout<<std::endl;
    if (cmd=="shot") {
        auto f=camera->captureOne(3s);
        camera->close();
        auto path=argc>3?argv[3]:"capture.bmp";
        saveBmp(*f,path);
        std::cout<<"frame="<<f->frameId<<" timestamp_ns="<<f->deviceTimeNs<<" file="<<path<<'\n';
        return 0;
    }
    int seconds=argc>3?std::stoi(argv[3]):10;
    if (seconds<1 || seconds>86400) throw std::invalid_argument("Expected 1..86400 seconds");
    using Clock=std::chrono::steady_clock;
    camera->startStream();
    const auto start=Clock::now();
    auto update=start+10s;
    while (Clock::now()-start<std::chrono::seconds(seconds)) {
        auto frame=camera->readFrame(2500ms);
        if (Clock::now()>=update) {
            std::cout<<"frame="<<frame->frameId<<" timestamp_ns="<<frame->deviceTimeNs
                     <<" delivered="<<camera->stats().delivered<<std::endl;
            update+=10s;
        }
    }
    auto elapsed=std::chrono::duration<double>(Clock::now()-start).count();
    camera->stopStream();
    auto s=camera->stats();
    camera->close();
    std::cout<<"seconds="<<elapsed<<" frames="<<s.delivered<<" fps="<<s.delivered/elapsed
             <<" failed="<<s.streamFailures<<" missing="<<s.missingPackets<<" underruns="<<s.underruns
             <<" bad="<<s.badFrames<<" stale="<<s.staleFrames<<" timeouts="<<s.timeouts<<std::endl;
    return s.delivered>0 && !(s.streamFailures || s.missingPackets || s.underruns ||
           s.badFrames || s.staleFrames || s.timeouts) ? 0:1;
} catch (const CameraError& e) {
    std::cerr<<"Camera error "<<e.code()<<"  "<<e.what()<<'\n';
    return 1;
} catch (const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    return 1;
}
