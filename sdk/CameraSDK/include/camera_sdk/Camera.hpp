#pragma once

#include "camera.h"
#include <algorithm>
#include <chrono>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace camerasdk {
using DeviceInfo=VscDeviceInfo;
using CameraParameters=VscParameters;
using CameraCapabilities=VscCapabilities;
using CameraStats=VscStats;
using CameraFrame=std::shared_ptr<const VscFrame>;
using Milliseconds=std::chrono::milliseconds;

class CameraError : public std::runtime_error {
    VscStatus status_;
public:
    CameraError(VscStatus status, const char* text) : std::runtime_error(text),status_(status) {}
    VscStatus code() const noexcept { return status_; }
};

namespace detail {
inline void check(VscStatus code) {
    if (code!=VSC_OK) throw CameraError(code,vsc_last_error());
}
inline uint32_t milliseconds(Milliseconds value) {
    if (value.count()<1 || value.count()>600000)
        throw CameraError(VSC_INVALID_ARGUMENT,"Timeout must be 1..600000 ms");
    return static_cast<uint32_t>(value.count());
}
inline void checkAbi() {
    if (vsc_abi_version()!=VSC_ABI_VERSION)
        throw CameraError(VSC_UNSUPPORTED,"CameraSDK header and DLL ABI mismatch");
}
}

class ICamera {
public:
    virtual ~ICamera()=default;
    virtual DeviceInfo deviceInfo() const=0;
    virtual VscState state() const=0;
    virtual CameraCapabilities capabilities() const=0;
    virtual CameraParameters parameters() const=0;
    virtual CameraParameters setParameters(const CameraParameters &settings)=0;
    virtual CameraFrame captureOne(Milliseconds timeout=Milliseconds(2500))=0;
    virtual void startStream()=0;
    virtual CameraFrame readFrame(Milliseconds timeout=Milliseconds(2000))=0;
    virtual void stopStream()=0;
    virtual CameraStats stats() const=0;
    virtual void reconnect(Milliseconds timeout=Milliseconds(5000))=0;
    virtual void close()=0;

    // Opt-in recovery is only for preview. Never replay a production trigger.
    CameraFrame readFrameWithRecovery(Milliseconds timeout, Milliseconds reconnectBudget) {
        try { return readFrame(timeout); }
        catch (const CameraError& e) { if (e.code()!=VSC_DISCONNECTED) throw; }
        reconnect(reconnectBudget);
        startStream();
        return readFrame(timeout);
    }
};

namespace detail {
class Camera final : public ICamera {
    VscCamera *handle_=nullptr;
    template<class T> T query(VscStatus (*fn)(VscCamera*,T*)) const {
        T result{};
        check(fn(handle_,&result));
        return result;
    }
    CameraFrame read(Milliseconds ms, VscStatus (*fn)(VscCamera*,uint32_t,const VscFrame**)) {
        const VscFrame* frame=nullptr;
        check(fn(handle_,milliseconds(ms),&frame));
        return CameraFrame(frame,vsc_release_frame);
    }
public:
    Camera(const std::string &address,const std::string &serial) {
        checkAbi();
        check(vsc_open(address.c_str(),serial.c_str(),&handle_));
    }
    ~Camera() override { vsc_destroy(handle_); }
    Camera(const Camera&)=delete;
    Camera& operator=(const Camera&)=delete;
    DeviceInfo deviceInfo() const override { return query(vsc_device_info); }
    VscState state() const override { return query(vsc_state); }
    CameraCapabilities capabilities() const override { return query(vsc_capabilities); }
    CameraParameters parameters() const override { return query(vsc_parameters); }
    CameraParameters setParameters(const CameraParameters &requested) override {
        CameraParameters actual{};
        check(vsc_set_parameters(handle_,&requested,&actual));
        return actual;
    }
    CameraFrame captureOne(Milliseconds ms) override { return read(ms,vsc_capture_one); }
    void startStream() override { check(vsc_start_stream(handle_)); }
    CameraFrame readFrame(Milliseconds ms) override { return read(ms,vsc_read_frame); }
    void stopStream() override { check(vsc_stop_stream(handle_)); }
    CameraStats stats() const override { return query(vsc_stats); }
    void reconnect(Milliseconds ms) override { check(vsc_reconnect(handle_,milliseconds(ms))); }
    void close() override { check(vsc_close(handle_)); }
};
}

inline std::vector<uint8_t> toRgb8(const VscFrame &frame) {
    if (!frame.height || !frame.width || uint64_t(frame.width)*frame.height>64u*1024*1024)
        throw CameraError(VSC_BAD_FRAME,"Invalid image dimensions");
    std::vector<uint8_t> out(size_t(frame.width)*frame.height*3);
    detail::check(vsc_copy_rgb8(&frame,out.data(),out.size()));
    return out;
}

struct CameraManager {
    static std::vector<DeviceInfo> discover(Milliseconds timeout=Milliseconds(400),
                                           const std::string& address={}) {
        detail::checkAbi();
        std::vector<DeviceInfo> devices(16);
        uint32_t count=0;
        for (;;) {
            auto rc=vsc_discover(address.c_str(),detail::milliseconds(timeout),devices.data(),
                                 static_cast<uint32_t>(devices.size()),&count);
            if (rc!=VSC_BUFFER_TOO_SMALL) {
                detail::check(rc);
                devices.resize(count);
                return devices;
            }
            devices.resize(count);
        }
    }
    static std::unique_ptr<ICamera> open(const std::string &address,const std::string &serial={}) {
        return std::make_unique<detail::Camera>(address,serial);
    }
    static std::unique_ptr<ICamera> open(const DeviceInfo &id) {
        auto camera=open(id.address,id.serial);
        const auto actual=camera->deviceInfo();
        if (std::string(actual.vendor)!=id.vendor || std::string(actual.model)!=id.model)
            throw CameraError(VSC_IDENTITY_MISMATCH,"Model or vendor changed after discovery");
        return camera;
    }
    static std::unique_ptr<ICamera> openBySerial(const std::string &serial) {
        auto devices=discover();
        auto match=[&](const DeviceInfo& d){ return serial==d.serial; };
        auto it=std::find_if(devices.begin(),devices.end(),match);
        if (it==devices.end()) throw CameraError(VSC_NOT_FOUND,"No device with this serial");
        if (std::count_if(devices.begin(),devices.end(),match)!=1)
            throw CameraError(VSC_IDENTITY_MISMATCH,"Serial is not unique");
        return open(*it);
    }
};
}
