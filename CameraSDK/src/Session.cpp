#include "Internal.hpp"
#include <thread>

using namespace sdk;
namespace {
std::atomic<uint64_t> nextSession{1};
constexpr guint64 sliceUs=15000;
struct OwnedFrame : VscFrame {
    std::vector<uint8_t> pixels;
    OwnedFrame() : VscFrame{} {}
};
bool matches(const char* value,const char* expected) {
    return value && std::strcmp(value,expected)==0;
}
}

void VscCamera::openDevice(const VscDeviceInfo& id) {
    Ref<ArvCamera> fresh(ARV_GET(arv_camera_new,id.address));
    require(fresh && arv_camera_is_gv_device(fresh.get()),VSC_UNSUPPORTED,"Expected a GigE Vision device");
    auto* c=fresh.get();
    auto* device=ARV_GV_DEVICE(arv_camera_get_device(c));
    require(arv_gv_device_is_controller(device),VSC_BUSY,"The device already has a controller");
    require(matches(ARV_GET(arv_camera_get_device_serial_number,c),id.serial) &&
            matches(ARV_GET(arv_camera_get_model_name,c),id.model) &&
            matches(ARV_GET(arv_camera_get_vendor_name,c),id.vendor),
            VSC_IDENTITY_MISMATCH,"Device identity changed during open");
    ARV_CALL(arv_camera_stop_acquisition,c);
    auto actual=hasSettings ? configure(c,saved) : parameters(c);
    cam=std::move(fresh);
    info=id;
    saved=actual;
    hasSettings=true;
    session=nextSession.fetch_add(1);
    previousId=previousTime=0;
    state=VSC_STATE_IDLE;
}

void VscCamera::ensureConnected() const {
    require(state!=VSC_STATE_CLOSED,VSC_CLOSED,"Camera is closed");
    require(state!=VSC_STATE_LOST && cam &&
            arv_gv_device_is_controller(ARV_GV_DEVICE(arv_camera_get_device(cam.get()))),
            VSC_DISCONNECTED,"Camera control lost. Reconnect before continuing");
}

VscStats VscCamera::statistics() const {
    VscStats total=stats;
    if (stream) {
        guint64 complete=0,failures=0,underruns=0,resent=0,missing=0;
        arv_stream_get_statistics(stream.get(),&complete,&failures,&underruns);
        arv_gv_stream_get_statistics(ARV_GV_STREAM(stream.get()),&resent,&missing);
        total.streamFailures+=failures;
        total.underruns+=underruns;
        total.missingPackets+=missing;
    }
    return total;
}

void VscCamera::stop(bool strict) {
    if (!stream) return;
    ArvError error;
    if (cam && state!=VSC_STATE_LOST)
        arv_camera_stop_acquisition(cam.get(),&error.value);
    stats=statistics();
    stream.reset();
    if (state!=VSC_STATE_LOST) state=error.value?VSC_STATE_LOST:VSC_STATE_IDLE;
    if (strict && error.value) throw Failure(VSC_DISCONNECTED,"Acquisition stop was not acknowledged");
}

void VscCamera::release() {
    stop(false);
    cam.reset();
    state=VSC_STATE_CLOSED;
}

void VscCamera::reconnect(uint32_t ms) {
    timeout(ms);
    require(state!=VSC_STATE_CLOSED,VSC_CLOSED,"Cannot reconnect a closed handle");
    const auto until=Clock::now()+Ms(ms);
    stop(false);
    cam.reset();
    state=VSC_STATE_LOST;
    // Re-read identity before requesting control. A replacement at the same IP is not a retry.
    while (Clock::now()<until) {
        require(!cancelling,VSC_CANCELLED,"Reconnect interrupted");
        auto remaining=std::chrono::duration_cast<Ms>(until-Clock::now()).count();
        auto devices=discover(info.address,static_cast<uint32_t>(std::clamp<int64_t>(remaining,1,120)));
        if (!devices.empty()) {
            require(sameDevice(devices[0],info),VSC_IDENTITY_MISMATCH,
                    "Address now belongs to a different serial, model or vendor");
            try {
                openDevice(devices[0]);
                ++stats.reconnects;
                return;
            } catch (const Failure& e) {
                if (e.code!=VSC_BUSY && e.code!=VSC_DISCONNECTED && e.code!=VSC_NOT_FOUND) throw;
            }
        }
        std::this_thread::sleep_until(std::min(until,Clock::now()+Ms(80)));
    }
    throw Failure(VSC_DISCONNECTED,"Reconnect deadline reached. No trigger was replayed");
}

void VscCamera::set(const VscParameters& requested) {
    ensureConnected();
    require(state!=VSC_STATE_STREAMING,VSC_WRONG_MODE,"Stop preview before changing parameters");
    stop(true);
    auto* c=cam.get();
    auto before=parameters(c);
    try {
        saved=configure(c,requested);
    } catch (...) {
        // Changing the format or region can require multiple writes. Never leave a
        // partially applied configuration available for a subsequent capture.
        try { saved=configure(c,before); }
        catch (...) {
            state=VSC_STATE_LOST;
            throw Failure(VSC_DISCONNECTED,"Could not restore previous configuration. Reconnect required");
        }
        throw;
    }
}

void VscCamera::start(bool trigger) {
    ensureConnected();
    if (state==VSC_STATE_STREAMING)
        throw Failure(VSC_WRONG_MODE,trigger?"Stop preview before captureOne":"Preview already running");
    if (trigger && state==VSC_STATE_ARMED) return;
    stop(true);
    auto* c=cam.get();
    ARV_CALL(arv_camera_set_acquisition_mode,c,ARV_ACQUISITION_MODE_CONTINUOUS);
    if (trigger) {
        require(ARV_GET(arv_camera_is_software_trigger_supported,c),VSC_UNSUPPORTED,"No software trigger");
        ARV_CALL(arv_camera_set_trigger,c,"Software");
    } else {
        ARV_CALL(arv_camera_clear_triggers,c);
    }
    saved=parameters(c);
    payload=ARV_GET(arv_camera_get_payload,c);
    require(payload>0 && payload<=64u*1024*1024,VSC_UNSUPPORTED,"Unexpected image payload");
    bigEndian=0;
    if (arv_device_get_feature(arv_camera_get_device(c),"GevSCPSBigEndian"))
        bigEndian=ARV_GET(arv_camera_get_boolean,c,"GevSCPSBigEndian");
    arv_camera_gv_set_packet_size_adjustment(c,ARV_GV_PACKET_SIZE_ADJUSTMENT_NEVER);
    if (std::strncmp(info.address,"127.",4)==0) ARV_CALL(arv_camera_gv_set_packet_size,c,8192);
    stream.reset(ARV_GET(arv_camera_create_stream,c,nullptr,nullptr));
    require(stream!=nullptr,VSC_IO_ERROR,"Cannot create GVSP receive stream");
    try {
        g_object_set(stream.get(),"socket-buffer",ARV_GV_STREAM_SOCKET_BUFFER_FIXED,
                     "socket-buffer-size",16*1024*1024,"frame-retention",500000u,
                     "packet-resend",ARV_GV_STREAM_PACKET_RESEND_NEVER,nullptr);
        for (int i=0;i<4;++i) {
            auto* b=arv_buffer_new_allocate(payload);
            require(b!=nullptr,VSC_IO_ERROR,"Cannot allocate receive buffers");
            arv_stream_push_buffer(stream.get(),b);
        }
        ARV_CALL(arv_camera_start_acquisition,c);
        state=trigger?VSC_STATE_ARMED:VSC_STATE_STREAMING;
    } catch (...) { stop(false); throw; }
}

const VscFrame* VscCamera::grab(bool trigger,uint32_t timeoutMs) {
    timeout(timeoutMs);
    ensureConnected();
    if (trigger) start(true);
    else require(state==VSC_STATE_STREAMING,VSC_WRONG_MODE,"Call startStream before readFrame");
    try {
        require(!cancelling,VSC_CANCELLED,"Acquisition cancelled");
        const auto until=Clock::now()+Ms(timeoutMs);
        if (trigger) {
            Ref<ArvBuffer> stale(arv_stream_try_pop_buffer(stream.get()));
            require(!stale,VSC_STALE_FRAME,"Unexpected image before software trigger");
            ARV_CALL(arv_camera_software_trigger,cam.get());
            ++stats.triggers;
        }
        Ref<ArvBuffer> buffer;
        for (;;) {
            require(!cancelling,VSC_CANCELLED,"Acquisition cancelled");
            ensureConnected();
            auto left=std::chrono::duration_cast<std::chrono::microseconds>(until-Clock::now()).count();
            if (left<=0) {
                ++stats.timeouts;
                auto found=discover(info.address,80);
                if (found.empty() || !sameDevice(found.front(),info)) {
                    state=VSC_STATE_LOST;
                    throw Failure(VSC_DISCONNECTED,"No response from the original camera");
                }
                throw Failure(VSC_TIMEOUT,trigger?"Trigger timed out. No automatic retry":"Preview timed out");
            }
            buffer.reset(arv_stream_timeout_pop_buffer(stream.get(),std::min(sliceUs,guint64(left))));
            if (buffer) break;
        }
        auto* b=buffer.get();
        require(!cancelling,VSC_CANCELLED,"Acquisition cancelled");
        require(arv_buffer_get_status(b)==ARV_BUFFER_STATUS_SUCCESS &&
                arv_buffer_get_payload_type(b)==ARV_BUFFER_PAYLOAD_TYPE_IMAGE,VSC_BAD_FRAME,"Incomplete GVSP image");
        uint64_t id=arv_buffer_get_frame_id(b),stamp=arv_buffer_get_timestamp(b);
        require(stamp && stamp>previousTime && id && previousId!=id,VSC_STALE_FRAME,
                "Duplicate, missing or stale frame identity");
        size_t n=0;
        auto* data=static_cast<const uint8_t*>(arv_buffer_get_image_data(b,&n));
        auto pixel=arv_buffer_get_image_pixel_format(b);
        gint xPad=0,yPad=0;
        arv_buffer_get_image_padding(b,&xPad,&yPad);
        require(data && n==payload && pixel==saved.pixelFormat && xPad>=0 && yPad>=0 &&
                arv_buffer_get_image_width(b)==int(saved.width) && arv_buffer_get_image_height(b)==int(saved.height) &&
                arv_buffer_get_image_x(b)==int(saved.x) && arv_buffer_get_image_y(b)==int(saved.y),
                VSC_BAD_FRAME,"Image does not match the configured format or region");
        const uint64_t stride=(uint64_t(saved.width)*ARV_PIXEL_FORMAT_BIT_PER_PIXEL(pixel)+7)/8+xPad;
        require(stride && stride*saved.height+uint64_t(yPad)==n,VSC_BAD_FRAME,"Inconsistent row stride or payload");
        auto frame=std::make_unique<OwnedFrame>();
        frame->pixels.assign(data,data+n);
        frame->data=frame->pixels.data();
        frame->size=n;
        frame->frameId=id; frame->deviceTimeNs=stamp; frame->sessionId=session;
        frame->x=saved.x; frame->y=saved.y; frame->width=saved.width; frame->height=saved.height;
        frame->pixelFormat=pixel; frame->strideBytes=uint32_t(stride); frame->bigEndian=bigEndian;
        strcpy_s(frame->serial,info.serial);
        arv_stream_push_buffer(stream.get(),buffer.release());
        previousTime=stamp;
        previousId=id;
        ++stats.delivered;
        return frame.release();
    } catch (const Failure& e) {
        if (e.code==VSC_DISCONNECTED) state=VSC_STATE_LOST;
        if (e.code==VSC_BAD_FRAME) ++stats.badFrames;
        if (e.code==VSC_STALE_FRAME) ++stats.staleFrames;
        // Retire the entire receive queue after an uncertain trigger. No late packet
        // or preview buffer can become the response for the next capture.
        if (trigger || e.code!=VSC_TIMEOUT) stop(false);
        throw;
    } catch (...) { stop(false); throw; }
}

extern "C" void vsc_release_frame(const VscFrame* frame) {
    delete static_cast<const OwnedFrame*>(frame);
}
