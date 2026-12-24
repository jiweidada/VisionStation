#include "CameraWorker.h"
#include <chrono>

namespace viewer {
using namespace std::chrono_literals;

QString pixelName(const CameraCapabilities &caps,uint32_t code) {
    for (uint32_t i=0;i<caps.formatCount;++i)
        if (caps.formats[i].code==code) return QString::fromUtf8(caps.formats[i].name);
    return QString("0x%1").arg(code,8,16,QChar('0'));
}

QString describe(VscStatus status) {
    switch(status) {
    case VSC_OK: return {};
    case VSC_INVALID_ARGUMENT: return "请检查 IPv4 地址或输入的参数";
    case VSC_NOT_FOUND: return "未找到指定相机，请检查地址和相机服务";
    case VSC_IDENTITY_MISMATCH: return "该地址的相机身份已改变，已拒绝连接。请核对序列号";
    case VSC_BUSY: return "相机正忙，请确认其他客户端已释放控制权";
    case VSC_WRONG_MODE: return "请先停止预览，再执行此操作";
    case VSC_CLOSED: return "相机已关闭";
    case VSC_UNSUPPORTED: return "当前设备或图像格式不支持此操作";
    case VSC_OUT_OF_RANGE: return "参数超出范围，请检查增益上限、取图区域和步长";
    case VSC_TIMEOUT: return "等待图像超时";
    case VSC_DISCONNECTED: return "相机连接已中断";
    case VSC_BAD_FRAME: return "收到不完整图像，已丢弃";
    case VSC_STALE_FRAME: return "帧号或时间戳异常，已丢弃";
    case VSC_CANCELLED: return "操作已取消";
    case VSC_BUFFER_TOO_SMALL: return "接收缓冲区不足";
    case VSC_IO_ERROR: return "相机通信或参数回读失败";
    default: return "相机操作失败";
    }
}

void CameraWorker::update() {
    caps=camera->capabilities();
    actual=camera->parameters();
}

void CameraWorker::process(const Command &job,Reply &out) {
    switch(job.op) {
    case Op::Search:
        out.devices=CameraManager::discover(400ms,job.address.toStdString());
        return;
    case Op::Open: {
        auto device=job.device;
        if (!job.address.isEmpty()) {
            auto list=CameraManager::discover(450ms,job.address.toStdString());
            if (list.empty()) throw CameraError(VSC_NOT_FOUND,"No response from IP address");
            device=list.front();
        }
        auto next=CameraManager::open(device);
        auto info=next->deviceInfo();
        auto features=next->capabilities();
        auto parameters=next->parameters();
        identity=info;
        caps=features;
        actual=parameters;
        camera=std::move(next);
        return;
    }
    case Op::Close:
        if (camera) {
            out.stats=camera->stats();
            camera->close();
            camera.reset();
        }
        identity={}; caps={}; actual={};
        return;
    default: break;
    }
    if (!camera) throw CameraError(VSC_CLOSED,"No open session");
    switch(job.op) {
    case Op::Preview: camera->startStream(); break;
    case Op::Stop: camera->stopStream(); break;
    case Op::Trigger:
    case Op::Read: {
        auto &f=out.frame;
        f.trigger=job.op==Op::Trigger;
        auto raw=f.trigger?camera->captureOne(2500ms):camera->readFrame(1600ms);
        auto rgb=toRgb8(*raw);
        // Hold the converted storage for as long as the last implicitly shared QImage.
        auto* bytes=new std::vector<uint8_t>(std::move(rgb));
        f.rgb=QImage(static_cast<const uchar*>(bytes->data()),int(raw->width),int(raw->height),
                     int(raw->width*3),QImage::Format_RGB888,[](void* p){
                         delete static_cast<std::vector<uint8_t>*>(p);
                     },bytes);
        if (f.rgb.isNull()) throw CameraError(VSC_BAD_FRAME,"Cannot create RGB image");
        f.format=pixelName(caps,raw->pixelFormat);
        f.raw=std::move(raw);
        f.settings=actual;
        break;
    }
    case Op::Refresh: update(); break;
    case Op::Apply: {
        const bool resume=camera->state()==VSC_STATE_STREAMING;
        if (resume) camera->stopStream();
        try {
            actual=camera->setParameters(job.parameters);
            update();
        } catch (const CameraError &) {
            if (camera->state()!=VSC_STATE_LOST) {
                update(); // SDK restores the old settings after a rejected write.
                if (resume) camera->startStream();
            }
            throw;
        }
        if (resume) camera->startStream();
        break;
    }
    case Op::Check:
        // The SDK's cached state alone does not prove the idle device is still answering.
        (void)camera->parameters();
        break;
    case Op::Recover:
        camera->reconnect(750ms);
        update();
        if (job.resume) camera->startStream();
        break;
    default: break;
    }
}

void CameraWorker::execute(const Command &job) {
    Reply out;
    out.op=job.op;
    try {
        process(job,out);
    } catch (const CameraError& ex) {
        out.status=ex.code();
        out.detail=QString::fromUtf8(ex.what());
    } catch (const std::exception& ex) {
        out.status=VSC_INTERNAL_ERROR;
        out.detail=QString::fromUtf8(ex.what());
    }
    if (camera) {
        auto s=camera->state();
        if (job.op==Op::Read && out.status!=VSC_OK && out.status!=VSC_TIMEOUT &&
            s==VSC_STATE_STREAMING) {
            try { camera->stopStream(); } catch (const CameraError&) {}
            s=camera->state();
        }
        out.mode=s==VSC_STATE_LOST?Mode::Lost:s==VSC_STATE_STREAMING?Mode::Streaming:Mode::Idle;
        out.device=identity;
        out.settings=actual;
        out.caps=caps;
        out.stats=camera->stats();
    }
    emit completed(out);
}
}
