#include "Internal.hpp"

using namespace sdk;
namespace {
thread_local char lastError[1024]{};

template<class Function> VscStatus protect(Function run) noexcept {
    lastError[0]=0;
    try { run(); return VSC_OK; }
    catch(const Failure& e) {
        strncpy_s(lastError,e.what(),_TRUNCATE);
        return e.code;
    } catch(const std::exception& e) {
        strncpy_s(lastError,e.what(),_TRUNCATE);
    } catch(...) { strcpy_s(lastError,"Unexpected camera error"); }
    return VSC_INTERNAL_ERROR;
}
template<class Function> VscStatus operation(VscCamera* h,Function run) {
    return protect([&]{
        require(h,VSC_INVALID_ARGUMENT,"Null camera");
        std::unique_lock lock(h->operation,std::try_to_lock);
        require(lock.owns_lock() && !h->cancelling,VSC_BUSY,"Camera operation already in progress");
        try { run(); }
        catch (const Failure& e) {
            if (e.code==VSC_DISCONNECTED) h->state=VSC_STATE_LOST;
            throw;
        }
    });
}
VscStatus readImage(VscCamera* h,uint32_t ms,const VscFrame** out,bool trigger) {
    if (out) *out=nullptr;
    return operation(h,[&]{
        require(out,VSC_INVALID_ARGUMENT,"Missing frame output pointer");
        *out=h->grab(trigger,ms);
    });
}
VscStatus interrupt(VscCamera* h,bool close) {
    return protect([&]{
        require(h,VSC_INVALID_ARGUMENT,"Null camera");
        std::lock_guard serial(h->shutdown);
        h->cancelling=true;
        struct Reset {VscCamera* p; ~Reset(){p->cancelling=false;}} reset{h};
        std::lock_guard guard(h->operation);
        if (close) h->release();
        else {
            h->ensureConnected();
            h->stop(true);
        }
    });
}
}

extern "C" {
uint32_t vsc_abi_version() {return VSC_ABI_VERSION;}
const char* vsc_version() {return "1.0.0";}
const char* vsc_last_error() {return lastError;}

VscStatus vsc_discover(const char* address,uint32_t ms,VscDeviceInfo* devices,uint32_t capacity,uint32_t* count) {
    if (count) *count=0;
    return protect([&]{
        require(count && (!capacity || devices),VSC_INVALID_ARGUMENT,"Invalid device list buffer");
        auto found=discover(address,ms);
        *count=uint32_t(found.size());
        require(capacity>=found.size(),VSC_BUFFER_TOO_SMALL,"Increase device list capacity");
        if (!found.empty()) std::copy(found.begin(),found.end(),devices);
    });
}
VscStatus vsc_open(const char* address,const char* serial,VscCamera** out) {
    if (out) *out=nullptr;
    return protect([&]{
        require(out && address && *address,VSC_INVALID_ARGUMENT,"Address and output handle required");
        auto devices=discover(address,400);
        require(!devices.empty(),VSC_NOT_FOUND,"No GVCP response from this address");
        auto& id=devices.front();
        require(!serial || !*serial || !std::strcmp(serial,id.serial),VSC_IDENTITY_MISMATCH,
                "Address belongs to a different device serial");
        auto handle=std::make_unique<VscCamera>();
        handle->openDevice(id);
        *out=handle.release();
    });
}
VscStatus vsc_device_info(VscCamera* h,VscDeviceInfo* out) {
    return operation(h,[&]{require(out,VSC_INVALID_ARGUMENT,"Missing device info"); *out=h->info;});
}
VscStatus vsc_state(VscCamera* h,VscState* out) {
    return protect([&]{
        require(h && out,VSC_INVALID_ARGUMENT,"Missing camera or state");
        *out=h->state.load();
    });
}
VscStatus vsc_capabilities(VscCamera* h,VscCapabilities* out) {
    return operation(h,[&]{
        require(out,VSC_INVALID_ARGUMENT,"Missing capabilities");
        h->ensureConnected();
        *out=capabilities(h->cam.get());
    });
}
VscStatus vsc_parameters(VscCamera* h,VscParameters* out) {
    return operation(h,[&]{
        require(out,VSC_INVALID_ARGUMENT,"Missing parameters");
        h->ensureConnected();
        *out=parameters(h->cam.get());
    });
}
VscStatus vsc_set_parameters(VscCamera* h,const VscParameters* requested,VscParameters* actual) {
    return operation(h,[&]{
        require(requested && actual,VSC_INVALID_ARGUMENT,"Missing parameter input or output");
        h->set(*requested);
        *actual=h->saved;
    });
}
VscStatus vsc_capture_one(VscCamera* h,uint32_t ms,const VscFrame** out) {return readImage(h,ms,out,true);}
VscStatus vsc_read_frame(VscCamera* h,uint32_t ms,const VscFrame** out) {return readImage(h,ms,out,false);}
VscStatus vsc_start_stream(VscCamera* h) {return operation(h,[&]{h->start(false);});}
VscStatus vsc_stop_stream(VscCamera* h) {return interrupt(h,false);}
VscStatus vsc_copy_rgb8(const VscFrame* frame,uint8_t* out,uint64_t size) {
    return protect([&]{
        require(frame && out,VSC_INVALID_ARGUMENT,"Image and destination required");
        toRgb8(*frame,out,size);
    });
}
VscStatus vsc_stats(VscCamera* h,VscStats* out) {
    return operation(h,[&]{require(out,VSC_INVALID_ARGUMENT,"Missing statistics"); *out=h->statistics();});
}
VscStatus vsc_reconnect(VscCamera* h,uint32_t ms) {return operation(h,[&]{h->reconnect(ms);});}
VscStatus vsc_close(VscCamera* h) {return interrupt(h,true);}
void vsc_destroy(VscCamera* h) {
    if (h) { vsc_close(h); delete h; }
}
}
