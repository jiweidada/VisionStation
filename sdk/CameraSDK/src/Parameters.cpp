#include "Internal.hpp"
#include <limits>

namespace sdk {
void ArvError::check(const char* op) const {
    if (!value) return;
    VscStatus status=VSC_IO_ERROR;
    if (value->domain==ARV_DEVICE_ERROR) {
        switch (value->code) {
        case ARV_DEVICE_ERROR_NOT_CONNECTED:
        case ARV_DEVICE_ERROR_NOT_FOUND:
        case ARV_DEVICE_ERROR_TIMEOUT:
        case ARV_DEVICE_ERROR_NOT_CONTROLLER: status=VSC_DISCONNECTED; break;
        case ARV_DEVICE_ERROR_PROTOCOL_ERROR_ACCESS_DENIED:
        case ARV_DEVICE_ERROR_PROTOCOL_ERROR_BUSY: status=VSC_BUSY; break;
        case ARV_DEVICE_ERROR_INVALID_PARAMETER:
        case ARV_DEVICE_ERROR_PROTOCOL_ERROR_INVALID_PARAMETER: status=VSC_OUT_OF_RANGE; break;
        case ARV_DEVICE_ERROR_FEATURE_NOT_FOUND:
        case ARV_DEVICE_ERROR_PROTOCOL_ERROR_NOT_IMPLEMENTED: status=VSC_UNSUPPORTED; break;
        default: break;
        }
    }
    throw Failure(status,std::string(op)+": "+value->message);
}

namespace {
bool knownGain(ArvCamera* cam) {
    auto* feature=arv_device_get_feature(arv_camera_get_device(cam),"Gain");
    if (!feature || !ARV_IS_GC_FLOAT(feature)) return false;
    const char* unit=arv_gc_float_get_unit(ARV_GC_FLOAT(feature));
    return unit && _stricmp(unit,"dB")==0;
}
VscRange gainBounds(ArvCamera* cam) {
    VscRange r{};
    ARV_CALL(arv_camera_get_float_bounds,cam,"Gain",&r.min,&r.max);
    auto* device=arv_camera_get_device(cam);
    if (arv_device_get_feature(device,"GainUnitsPerDb")) {
        auto scale=ARV_GET(arv_camera_get_integer,cam,"GainUnitsPerDb");
        if (scale>0) r.increment=1.0/double(scale);
    }
    return r;
}
void checkRange(double value,const VscRange& bounds,const char* name) {
    if (!std::isfinite(value) || value<bounds.min-1e-8 || value>bounds.max+1e-8)
        throw Failure(VSC_OUT_OF_RANGE,std::string(name)+" outside ["+
                      std::to_string(bounds.min)+", "+std::to_string(bounds.max)+"]");
    if (bounds.increment>0) {
        const double steps=(value-bounds.min)/bounds.increment;
        if (std::abs(std::round(steps)-steps)>1e-6)
            throw Failure(VSC_OUT_OF_RANGE,std::string(name)+" violates the device step");
    }
}
uint32_t step(gint64 n) { return n>0 && n<=INT32_MAX ? uint32_t(n) : 1; }
}

VscCapabilities capabilities(ArvCamera* cam) {
    VscCapabilities c{};
    gint width{},height{};
    ARV_CALL(arv_camera_get_sensor_size,cam,&width,&height);
    require(width>0 && height>0,VSC_UNSUPPORTED,"Device did not report sensor geometry");
    c.sensorWidth=width; c.sensorHeight=height;
    c.widthStep=step(ARV_GET(arv_camera_get_width_increment,cam));
    c.heightStep=step(ARV_GET(arv_camera_get_height_increment,cam));
    c.xStep=step(ARV_GET(arv_camera_get_x_offset_increment,cam));
    c.yStep=step(ARV_GET(arv_camera_get_y_offset_increment,cam));
    ARV_CALL(arv_camera_get_exposure_time_bounds,cam,&c.exposureUs.min,&c.exposureUs.max);
    c.exposureUs.increment=arv_device_get_feature(arv_camera_get_device(cam),"ExposureReg")?1:0;
    ARV_CALL(arv_camera_get_frame_rate_bounds,cam,&c.fps.min,&c.fps.max);
    c.gainInDb=knownGain(cam);
    if (c.gainInDb) c.gainDb=gainBounds(cam);
    c.softwareTrigger=ARV_GET(arv_camera_is_software_trigger_supported,cam);
    guint n=0, labels=0;
    std::unique_ptr<gint64[],decltype(&g_free)> codes(
        ARV_GET(arv_camera_dup_available_pixel_formats,cam,&n),g_free);
    std::unique_ptr<const char*[],decltype(&g_free)> names(
        ARV_GET(arv_camera_dup_available_pixel_formats_as_strings,cam,&labels),g_free);
    require(n && n<=VSC_FORMAT_LIMIT && n==labels && names && codes,VSC_UNSUPPORTED,
            "Invalid or oversized pixel format list");
    c.formatCount=n;
    for (guint i=0;i<n;++i) {
        c.formats[i].code=static_cast<uint32_t>(codes[i]);
        require(names[i] && strlen(names[i])<sizeof c.formats[i].name,VSC_UNSUPPORTED,"Invalid pixel format name");
        strcpy_s(c.formats[i].name,names[i]);
    }
    return c;
}

VscParameters parameters(ArvCamera* cam) {
    VscParameters p{};
    gint x=0,y=0,w=0,h=0;
    ARV_CALL(arv_camera_get_region,cam,&x,&y,&w,&h);
    require(x>=0 && y>=0 && w>0 && h>0,VSC_IO_ERROR,"Invalid device region");
    p.x=x; p.y=y; p.width=w; p.height=h;
    p.pixelFormat=ARV_GET(arv_camera_get_pixel_format,cam);
    p.exposureUs=ARV_GET(arv_camera_get_exposure_time,cam);
    p.fps=ARV_GET(arv_camera_get_frame_rate,cam);
    p.gainDb=knownGain(cam)?ARV_GET(arv_camera_get_float,cam,"Gain"):std::numeric_limits<double>::quiet_NaN();
    return p;
}

VscParameters configure(ArvCamera* cam,const VscParameters& p) {
    auto c=capabilities(cam);
    require(std::any_of(c.formats,c.formats+c.formatCount,[&](auto& f){return f.code==p.pixelFormat;}),
            VSC_UNSUPPORTED,"Requested pixel format is not available");
    require(p.width && p.height && p.width<=c.sensorWidth && p.height<=c.sensorHeight &&
            p.x<=c.sensorWidth-p.width && p.y<=c.sensorHeight-p.height &&
            !(p.width%c.widthStep || p.height%c.heightStep || p.x%c.xStep || p.y%c.yStep),
            VSC_OUT_OF_RANGE,"ROI exceeds sensor or violates alignment");
    checkRange(p.exposureUs,c.exposureUs,"Exposure (us)");
    auto current=parameters(cam);
    // A reciprocal frame-period register can round an endpoint slightly above its declared rate.
    if (p.fps!=current.fps) checkRange(p.fps,c.fps,"Frame rate");
    if (!c.gainInDb) require(std::isnan(p.gainDb),VSC_UNSUPPORTED,"Gain unit is unknown");
    if (current.pixelFormat!=p.pixelFormat) {
        // Some devices lower their maximum gain at higher bit depths.
        if (c.gainInDb && current.gainDb!=c.gainDb.min)
            ARV_CALL(arv_camera_set_float,cam,"Gain",c.gainDb.min);
        ARV_CALL(arv_camera_set_pixel_format,cam,p.pixelFormat);
        if (c.gainInDb) c.gainDb=gainBounds(cam);
    }
    if (c.gainInDb) checkRange(p.gainDb,c.gainDb,"Gain (dB)");
    if (current.width!=p.width || current.height!=p.height || current.x!=p.x || current.y!=p.y)
        ARV_CALL(arv_camera_set_region,cam,int(p.x),int(p.y),int(p.width),int(p.height));
    if (current.exposureUs!=p.exposureUs) ARV_CALL(arv_camera_set_exposure_time,cam,p.exposureUs);
    if (c.gainInDb && (current.pixelFormat!=p.pixelFormat || current.gainDb!=p.gainDb))
        ARV_CALL(arv_camera_set_float,cam,"Gain",p.gainDb);
    if (current.fps!=p.fps) ARV_CALL(arv_camera_set_frame_rate,cam,p.fps);
    auto actual=parameters(cam);
    require(actual.width==p.width && actual.height==p.height && actual.x==p.x && actual.y==p.y &&
            actual.pixelFormat==p.pixelFormat && std::abs(actual.exposureUs-p.exposureUs)<1e-5 &&
            (!c.gainInDb || std::abs(actual.gainDb-p.gainDb)<1e-5) &&
            std::abs(actual.fps-p.fps)<=std::max(0.0001,p.fps*p.fps/999000.),
            VSC_IO_ERROR,"Camera did not apply requested parameters");
    return actual;
}
}
