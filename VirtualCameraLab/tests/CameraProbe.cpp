// Independent acceptance client. It links to Aravis only, with no Webots or simulator code.
#include <arv.h>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <numeric>
#include <stdexcept>
#include <string>
#include <thread>

namespace {
namespace fs = std::filesystem;
using namespace std::chrono_literals;
using Camera = std::unique_ptr<ArvCamera, decltype(&g_object_unref)>;
using Stream = std::unique_ptr<ArvStream, decltype(&g_object_unref)>;
using Buffer = std::unique_ptr<ArvBuffer, decltype(&g_object_unref)>;

void require(bool ok, const std::string &message) {
    if (!ok) throw std::runtime_error(message);
}
struct Error {
    GError *err = nullptr;
    ~Error() { g_clear_error(&err); }
    void check(const char *name) {
        if (err) throw std::runtime_error(std::string(name) + ": " + err->message);
    }
};
#define CALL(func, ...) do { Error e; func(__VA_ARGS__, &e.err); e.check(#func); } while (0)
#define GET(func, ...) ([&] { Error e; auto value = func(__VA_ARGS__, &e.err); e.check(#func); return value; }())

struct Receiver {
    ArvCamera *camera;
    Stream stream{nullptr, g_object_unref};
    guint size;
    gint x{},y{},w{},h{};
    ArvPixelFormat format{};
    guint64 previous = 0, lastId = 0;
    int received = 0;

    explicit Receiver(ArvCamera *cam) : camera(cam), size(GET(arv_camera_get_payload,cam)) {
        CALL(arv_camera_get_region,cam,&x,&y,&w,&h);
        format=GET(arv_camera_get_pixel_format,cam);
        require(w>0 && h>0 && w<=4096 && h<=4096 && size>0 && size<=4096*4096*3 &&
                size==guint64(w)*h*ARV_PIXEL_FORMAT_BIT_PER_PIXEL(format)/8, "bad payload");
        arv_camera_gv_set_packet_size_adjustment(cam, ARV_GV_PACKET_SIZE_ADJUSTMENT_NEVER);
        CALL(arv_camera_gv_set_packet_size,cam,8192);
        stream.reset(GET(arv_camera_create_stream,cam,nullptr,nullptr));
        require(stream != nullptr, "could not create GVSP stream");
        g_object_set(stream.get(), "socket-buffer", ARV_GV_STREAM_SOCKET_BUFFER_FIXED,
                     "socket-buffer-size", 16 * 1024 * 1024, "frame-retention", 500000u,
                     "packet-resend", ARV_GV_STREAM_PACKET_RESEND_NEVER, nullptr);
        for (int i=0; i<4; ++i) arv_stream_push_buffer(stream.get(),arv_buffer_new_allocate(size));
    }
    void quiet(guint64 us) {
        Buffer frame(arv_stream_timeout_pop_buffer(stream.get(),us),g_object_unref);
        require(!frame, "unexpected frame without trigger or after cancel");
    }
    double next(const char *file=nullptr, bool checkBrightness=true) {
        Buffer frame(arv_stream_timeout_pop_buffer(stream.get(),2500000),g_object_unref);
        require(frame != nullptr, "no frame before timeout, received="+std::to_string(received));
        auto *b = frame.get();
        require(arv_buffer_get_status(b)==ARV_BUFFER_STATUS_SUCCESS,"incomplete frame");
        auto stamp = arv_buffer_get_timestamp(b);
        auto id = arv_buffer_get_frame_id(b);
        require(stamp>previous && id && (!lastId || id==lastId%65535+1), "stale or missing frame");
        previous=stamp;
        lastId=id;
        require(arv_buffer_get_image_width(b)==w && arv_buffer_get_image_height(b)==h &&
                arv_buffer_get_image_x(b)==x && arv_buffer_get_image_y(b)==y &&
                arv_buffer_get_image_pixel_format(b)==format,
                "unexpected image geometry or format");
        size_t n=0;
        const auto *p=static_cast<const guint8 *>(arv_buffer_get_image_data(b,&n));
        require(p && n==size, "payload mismatch");
        double mean=std::accumulate(p,p+n,guint64(0))/double(n);
        if (checkBrightness) require(mean>0 && mean<255,"empty frame or saturated image");
        if (file) {
            std::ofstream out(file,std::ios::binary);
            out.write(reinterpret_cast<const char *>(p),n);
            out.close();
            require(out.good(),"cannot write captured image");
            std::ofstream(std::string(file)+".time") << stamp << '\n';
        }
        ++received;
        arv_stream_push_buffer(stream.get(),frame.release());
        return mean;
    }
    void stats() {
        guint64 complete{},failed{},underrun{},resent{},missing{};
        arv_stream_get_statistics(stream.get(),&complete,&failed,&underrun);
        arv_gv_stream_get_statistics(ARV_GV_STREAM(stream.get()),&resent,&missing);
        std::cout<<"received="<<received<<" complete="<<complete<<" failures="<<failed
                 <<" underruns="<<underrun<<" missing_packets="<<missing<<std::endl;
        require(!failed && !underrun && !missing && complete==guint64(received),"stream errors");
    }
};

void configure(ArvCamera *cam) {
    CALL(arv_camera_stop_acquisition,cam);
    CALL(arv_camera_set_pixel_format,cam,ARV_PIXEL_FORMAT_RGB_8_PACKED);
    CALL(arv_camera_set_region,cam,0,0,1280,800);
    CALL(arv_camera_set_acquisition_mode,cam,ARV_ACQUISITION_MODE_CONTINUOUS);
    CALL(arv_camera_set_frame_rate,cam,5.0);
    CALL(arv_camera_set_exposure_time,cam,10000);
    CALL(arv_camera_set_gain,cam,0.);
    require(GET(arv_camera_get_frame_rate,cam)==5., "wrong frame rate");
}

void exercise(ArvCamera *cam, int count) {
    configure(cam);
    CALL(arv_camera_set_trigger,cam,"Software");
    require(GET(arv_camera_is_software_trigger_supported,cam),"software trigger unavailable");
    Receiver rx(cam);
    CALL(arv_camera_start_acquisition,cam);
    rx.quiet(400000);
    std::ofstream("save-next").close();
    std::ofstream trace("trigger.csv");
    trace<<"index,frame,simulation_ns\n";
    double reference=0.;
    for (int i=1; i<=count; ++i) {
        CALL(arv_camera_software_trigger,cam);
        const auto mean = rx.next(i==1?"received.rgb":nullptr);
        if (i==1) reference=mean;
        trace<<i<<','<<rx.lastId<<','<<rx.previous<<'\n';
    }
    rx.quiet(300000);
    std::cout<<count<<" individual software triggers passed"<<std::endl;
    CALL(arv_camera_set_exposure_time,cam,2500);
    require(GET(arv_camera_get_exposure_time,cam)==2500, "exposure readback");
    CALL(arv_camera_software_trigger,cam);
    const auto dark=rx.next("low-exposure.rgb");
    CALL(arv_camera_set_gain,cam,6.);
    require(GET(arv_camera_get_gain,cam)==6., "gain readback");
    CALL(arv_camera_software_trigger,cam);
    const auto bright=rx.next("gain-6.rgb");
    std::cout<<"mean at 10000us="<<reference<<", 2500us="<<dark<<", 2500us+6dB="<<bright<<std::endl;
    require(dark<reference*.95 && bright>dark*1.05,"no measurable exposure/gain change");

    std::ofstream("hold-sensor").close();
    CALL(arv_camera_software_trigger,cam);
    rx.quiet(1400000);
    fs::remove("hold-sensor");
    rx.quiet(300000);
    CALL(arv_camera_set_gain,cam,0.);
    CALL(arv_camera_set_exposure_time,cam,10000);
    CALL(arv_camera_software_trigger,cam);
    rx.next();
    std::cout<<"stalled sensor: no placeholder, no late image, next trigger passed"<<std::endl;
    CALL(arv_camera_stop_acquisition,cam);
    CALL(arv_camera_clear_triggers,cam);
    CALL(arv_camera_set_frame_rate,cam,3.);
    require(std::abs(GET(arv_camera_get_frame_rate,cam)-3.)<0.01, "frame rate readback");
    CALL(arv_camera_start_acquisition,cam);
    for (int i=0; i<6; ++i) rx.next();
    CALL(arv_camera_stop_acquisition,cam);
    rx.quiet(400000);
    CALL(arv_camera_set_trigger,cam,"Software");
    CALL(arv_camera_start_acquisition,cam);
    rx.quiet(400000);
    CALL(arv_camera_software_trigger,cam);
    rx.next();
    CALL(arv_camera_stop_acquisition,cam);
    rx.stats();
    std::cout<<"preview -> stop -> software trigger passed"<<std::endl;
}

void region(ArvCamera *cam) {
    configure(cam);
    CALL(arv_camera_set_pixel_format,cam,ARV_PIXEL_FORMAT_MONO_8);
    CALL(arv_camera_set_region,cam,96,64,320,240);
    CALL(arv_camera_set_acquisition_mode,cam,ARV_ACQUISITION_MODE_SINGLE_FRAME);
    CALL(arv_camera_clear_triggers,cam);
    Receiver rx(cam);
    require(rx.w==320 && rx.h==240 && rx.x==96 && rx.y==64 && rx.format==ARV_PIXEL_FORMAT_MONO_8,
            "wrong test ROI");
    std::ofstream("save-next").close();
    CALL(arv_camera_start_acquisition,cam);
    rx.next("region.mono",true);
    rx.quiet(500000);
    CALL(arv_camera_stop_acquisition,cam);
    rx.stats();
    std::cout<<"Mono8 ROI (96,64) 320x240 SingleFrame passed"<<std::endl;
}

Camera connectDevice(const char *ip) {
    Camera camera(GET(arv_camera_new,ip),g_object_unref);
    require(camera != nullptr, "open camera failed");
    auto *cam=camera.get();
    require(arv_gv_device_is_controller(ARV_GV_DEVICE(arv_camera_get_device(cam))), "not controller");
    const auto *model=GET(arv_camera_get_model_name,cam);
    const auto *serial=GET(arv_camera_get_device_serial_number,cam);
    const auto *vendor=GET(arv_camera_get_vendor_name,cam);
    require(vendor && std::string(vendor)=="VisionStation" && model &&
            std::string(model).find("VS-")==0 && serial, "identity mismatch");
    std::cout<<"opened "<<model<<" serial="<<serial<<std::endl;
    return camera;
}

// Read all capabilities from the connected device, independently of the profile catalogue.
void snapshot(ArvCamera *cam, int exposure, double gain, const std::string &format, int count) {
    require(count>0 && count<=10000, "invalid count");
    auto integer=[&](const char *key) { return int(GET(arv_camera_get_integer,cam,key)); };
    const int scale=integer("GainUnitsPerDb");
    const double raw=gain*scale;
    require(std::isfinite(raw) && raw>=0 && std::abs(raw-std::round(raw))<1e-6,
            "invalid gain step");
    double minUs{},maxUs{};
    CALL(arv_camera_get_exposure_time_bounds,cam,&minUs,&maxUs);
    require(exposure>=minUs && exposure<=maxUs,"exposure out of range");
    CALL(arv_camera_stop_acquisition,cam);
    const auto current=GET(arv_camera_get_pixel_format,cam);
    ArvPixelFormat selected=integer("DefaultPixelFormat");
    if (format!="auto") {
        guint n=0;
        std::unique_ptr<const char *[],decltype(&g_free)> names(
            GET(arv_camera_dup_available_pixel_formats_as_strings,cam,&n),g_free);
        bool available=false;
        for (guint i=0; i<n; ++i) if (format==names[i]) available=true;
        require(available,"unsupported pixel format: "+format);
        selected=0;
    }
    // A 12-bit mode can lower the gain ceiling. Reset before changing format,
    // restoring the old settings if the requested exposure/gain is inadmissible.
    const int oldGain=integer("GainRaw");
    try {
        if (selected!=current) {
            CALL(arv_camera_set_integer,cam,"GainRaw",0);
            if (selected) CALL(arv_camera_set_pixel_format,cam,selected);
            else CALL(arv_camera_set_pixel_format_from_string,cam,format.c_str());
        }
        double lo{},hi{};
        CALL(arv_camera_get_float_bounds,cam,"Gain",&lo,&hi);
        require(gain>=lo && gain<=hi,"gain out of range, maximum "+std::to_string(hi)+" dB");
        CALL(arv_camera_set_float,cam,"Gain",gain);
        require(integer("GainRaw")==int(std::round(raw)) &&
                std::abs(GET(arv_camera_get_float,cam,"Gain")-gain)<1e-6,"gain readback failed");
    } catch (...) {
        arv_camera_set_integer(cam,"GainRaw",0,nullptr);
        arv_camera_set_pixel_format(cam,current,nullptr);
        arv_camera_set_integer(cam,"GainRaw",oldGain,nullptr);
        throw;
    }
    CALL(arv_camera_set_region,cam,integer("DefaultOffsetX"),integer("DefaultOffsetY"),
         integer("DefaultWidth"),integer("DefaultHeight"));
    CALL(arv_camera_set_acquisition_mode,cam,ARV_ACQUISITION_MODE_CONTINUOUS);
    CALL(arv_camera_set_trigger,cam,"Software");
    CALL(arv_camera_set_exposure_time,cam,exposure);
    require(GET(arv_camera_get_exposure_time,cam)==exposure,"exposure readback failed");
    Receiver rx(cam);
    const std::string pixel=GET(arv_camera_get_pixel_format_as_string,cam);
    const bool bigEndian=GET(arv_camera_get_boolean,cam,"GevSCPSBigEndian");
    require(format=="auto" ? rx.format==selected : pixel==format,"format readback failed");
    std::ofstream trace("shot.csv");
    trace<<"index,frame,simulation_ns\n";
    CALL(arv_camera_start_acquisition,cam);
    if (count>1) rx.quiet(250000);
    for (int i=1; i<=count; ++i) {
        CALL(arv_camera_software_trigger,cam);
        rx.next(i==1?"received.raw":nullptr,false);
        trace<<i<<','<<rx.lastId<<','<<rx.previous<<'\n';
    }
    if (count>1) rx.quiet(250000);
    CALL(arv_camera_stop_acquisition,cam);
    rx.stats();
    std::ofstream meta("frame.json");
    meta<<"{\"width\":"<<rx.w<<",\"height\":"<<rx.h<<",\"x\":"<<rx.x<<",\"y\":"<<rx.y
        <<",\"pixel_format\":\""<<pixel<<"\",\"pfnc\":"<<rx.format
        <<",\"byte_order\":\""<<(bigEndian?"big":"little")<<"\""
        <<",\"payload\":"<<rx.size<<",\"exposure_us\":"<<exposure<<",\"gain_db\":"<<gain<<"}\n";
    meta.close();
    require(meta.good(),"cannot save frame metadata");
    std::cout<<rx.w<<"x"<<rx.h<<" "<<pixel<<" frame="<<rx.lastId<<" simulation_ns="<<rx.previous
             <<" exposure_us="<<exposure<<" gain_db="<<gain<<std::endl;
}
}

int main(int argc,char **argv) {
    try {
        if (argc>=5 && std::string(argv[1])=="--shot") {
            snapshot(connectDevice(argv[2]).get(),std::stoi(argv[3]),std::stod(argv[4]),
                     argc>5 ? argv[5] : "auto",argc>6 ? std::stoi(argv[6]) : 1);
            return 0;
        }
        const char *ip = argc>1 ? argv[1] : "127.0.0.1";
        const int count = argc>2 ? std::stoi(argv[2]) : 100;
        require(count>0 && count<=10000,"invalid trigger count");
        exercise(connectDevice(ip).get(),count);
        region(connectDevice(ip).get());
        configure(connectDevice(ip).get());
        std::cout<<"PASS"<<std::endl;
    } catch (const std::exception &e) {
        std::cerr<<"FAIL "<<e.what()<<std::endl;
        return 1;
    }
}
