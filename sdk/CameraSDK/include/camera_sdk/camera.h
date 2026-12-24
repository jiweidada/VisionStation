#ifndef VISIONSTATION_CAMERA_SDK_H
#define VISIONSTATION_CAMERA_SDK_H

#include <stdint.h>

#if defined(_WIN32)
# if defined(VSC_BUILD)
#  define VSC_API __declspec(dllexport)
# else
#  define VSC_API __declspec(dllimport)
# endif
#else
# define VSC_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define VSC_ABI_VERSION 1
#define VSC_FORMAT_LIMIT 32

typedef enum VscStatus {
    VSC_OK=0, VSC_INVALID_ARGUMENT, VSC_NOT_FOUND, VSC_IDENTITY_MISMATCH,
    VSC_BUSY, VSC_CLOSED, VSC_WRONG_MODE, VSC_UNSUPPORTED, VSC_OUT_OF_RANGE,
    VSC_TIMEOUT, VSC_DISCONNECTED, VSC_BAD_FRAME, VSC_STALE_FRAME,
    VSC_CANCELLED, VSC_BUFFER_TOO_SMALL, VSC_IO_ERROR, VSC_INTERNAL_ERROR
} VscStatus;

typedef enum VscState {
    VSC_STATE_CLOSED, VSC_STATE_IDLE, VSC_STATE_ARMED, VSC_STATE_STREAMING, VSC_STATE_LOST
} VscState;

typedef struct VscDeviceInfo {
    char address[16], vendor[33], model[33], serial[17];
} VscDeviceInfo;

typedef struct VscRange {
    double min, max, increment; /* 0 increment means unspecified */
} VscRange;

typedef struct VscPixelFormat {
    uint32_t code;
    char name[48];
} VscPixelFormat;

typedef struct VscCapabilities {
    uint32_t sensorWidth, sensorHeight;
    uint32_t widthStep, heightStep, xStep, yStep;
    VscRange exposureUs, gainDb, fps;
    uint32_t gainInDb, softwareTrigger, formatCount;
    VscPixelFormat formats[VSC_FORMAT_LIMIT];
} VscCapabilities;

typedef struct VscParameters {
    uint32_t x, y, width, height, pixelFormat;
    double exposureUs, gainDb, fps;
} VscParameters;

typedef struct VscFrame {
    uint64_t sessionId, frameId, deviceTimeNs;
    uint32_t width, height, x, y, pixelFormat, strideBytes, bigEndian;
    char serial[17];
    uint64_t size;
    const uint8_t *data;
} VscFrame;

typedef struct VscStats {
    uint64_t delivered, triggers, timeouts, badFrames, staleFrames, reconnects;
    uint64_t streamFailures, underruns, missingPackets;
} VscStats;

typedef struct VscCamera VscCamera;

VSC_API uint32_t vsc_abi_version(void);
VSC_API const char *vsc_version(void);
/* UTF-8 detail belongs to the calling thread. Read after a non-success return. */
VSC_API const char *vsc_last_error(void);
/* NULL address = local loopback broadcast. A supplied IPv4 address = directed discovery. */
VSC_API VscStatus vsc_discover(const char *address, uint32_t timeoutMs, VscDeviceInfo *devices,
                              uint32_t capacity, uint32_t *count);
VSC_API VscStatus vsc_open(const char *address, const char *expectedSerial, VscCamera **out);
VSC_API VscStatus vsc_device_info(VscCamera *camera, VscDeviceInfo *info);
VSC_API VscStatus vsc_state(VscCamera *camera, VscState *state);
VSC_API VscStatus vsc_capabilities(VscCamera *camera, VscCapabilities *out);
VSC_API VscStatus vsc_parameters(VscCamera *camera, VscParameters *out);
VSC_API VscStatus vsc_set_parameters(VscCamera *camera, const VscParameters *requested, VscParameters *actual);
VSC_API VscStatus vsc_capture_one(VscCamera *camera, uint32_t timeoutMs, const VscFrame **out);
VSC_API VscStatus vsc_start_stream(VscCamera *camera);
VSC_API VscStatus vsc_read_frame(VscCamera *camera, uint32_t timeoutMs, const VscFrame **out);
VSC_API VscStatus vsc_stop_stream(VscCamera *camera);
/* A frame owns its bytes independently of the receive queue and camera lifetime. */
VSC_API void vsc_release_frame(const VscFrame *frame);
VSC_API VscStatus vsc_copy_rgb8(const VscFrame *frame, uint8_t *out, uint64_t capacity);
VSC_API VscStatus vsc_stats(VscCamera *camera, VscStats *out);
VSC_API VscStatus vsc_reconnect(VscCamera *camera, uint32_t timeoutMs);
/* Close may interrupt a blocking read. Destroy only after all caller threads have joined. */
VSC_API VscStatus vsc_close(VscCamera *camera);
VSC_API void vsc_destroy(VscCamera *camera);

#ifdef __cplusplus
}
#endif
#endif
