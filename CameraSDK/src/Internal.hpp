#pragma once

#include <winsock2.h>
#include <ws2tcpip.h>
#include <camera_sdk/camera.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>

// The UCRT64 build of Aravis uses a GNU visibility attribute on its C declarations.
// MSVC resolves the same x64 C exports through the generated import libraries.
#define __attribute__(x)
#include <arv.h>
#undef __attribute__
static_assert(sizeof(gsize)==8 && sizeof(gint64)==8 && sizeof(ArvPixelFormat)==4);

namespace sdk {
using Clock=std::chrono::steady_clock;
using Ms=std::chrono::milliseconds;
struct Failure : std::runtime_error {
    VscStatus code;
    Failure(VscStatus c,const std::string& reason) : std::runtime_error(reason),code(c) {}
};
inline void require(bool condition,VscStatus code,const char* reason) {
    if (!condition) throw Failure(code,reason);
}
inline void timeout(uint32_t ms) {
    require(ms>0 && ms<=600000,VSC_INVALID_ARGUMENT,"Timeout must be 1..600000 ms");
}
struct ArvError {
    GError* value=nullptr;
    ~ArvError() { g_clear_error(&value); }
    void check(const char* op) const;
};
#define ARV_CALL(fn,...) do { sdk::ArvError err_; fn(__VA_ARGS__,&err_.value); err_.check(#fn); } while(0)
#define ARV_GET(fn,...) ([&] { sdk::ArvError err_; auto v_=fn(__VA_ARGS__,&err_.value); err_.check(#fn); return v_; }())
struct Unref {
    void operator()(void* obj) const { g_object_unref(obj); }
};
template<class T> using Ref=std::unique_ptr<T,Unref>;
std::vector<VscDeviceInfo> discover(const char* address, uint32_t timeoutMs);
VscCapabilities capabilities(ArvCamera* cam);
VscParameters parameters(ArvCamera* cam);
VscParameters configure(ArvCamera* cam,const VscParameters& desired);
bool sameDevice(const VscDeviceInfo& a,const VscDeviceInfo& b);
void toRgb8(const VscFrame& frame,uint8_t* dst,uint64_t capacity);
}

// The opaque handle lives entirely on the DLL side.
struct VscCamera final {
    std::mutex operation;
    std::mutex shutdown;
    std::atomic<bool> cancelling{false};
    std::atomic<VscState> state{VSC_STATE_CLOSED};
    VscDeviceInfo info{};
    VscStats stats{};
    sdk::Ref<ArvCamera> cam;
    sdk::Ref<ArvStream> stream;
    VscParameters saved{};
    uint64_t session=0, previousId=0, previousTime=0;
    uint32_t payload=0, bigEndian=0;
    bool hasSettings=false;
    void openDevice(const VscDeviceInfo& id);
    void ensureConnected() const;
    void stop(bool strict);
    void release();
    void reconnect(uint32_t ms);
    void start(bool trigger);
    void set(const VscParameters& p);
    const VscFrame* grab(bool trigger,uint32_t timeoutMs);
    VscStats statistics() const;
};
