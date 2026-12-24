#pragma once
#include <camera_sdk/Camera.hpp>
#include <QObject>
#include <QImage>

namespace viewer {
using namespace camerasdk;
using Devices=std::vector<DeviceInfo>;
enum class Op { Search, Open, Close, Preview, Read, Stop, Trigger, Apply, Refresh, Check, Recover };
enum class Mode { Offline, Idle, Streaming, Lost };

struct Command {
    Op op;
    DeviceInfo device{};
    CameraParameters parameters{};
    QString address;
    bool resume=false;
    explicit Command(Op op):op(op) {}
};

struct Frame {
    CameraFrame raw;
    QImage rgb;
    CameraParameters settings{};
    QString format;
    bool trigger=false;
};

struct Reply {
    Op op=Op::Search;
    Mode mode=Mode::Offline;
    VscStatus status=VSC_OK;
    QString detail;
    Devices devices;
    DeviceInfo device{};
    CameraCapabilities caps{};
    CameraParameters settings{};
    CameraStats stats{};
    Frame frame;
};

QString pixelName(const CameraCapabilities &caps, uint32_t code);
QString describe(VscStatus status);

// This is the only object touching the hardware session. All operations run serially
// on its own thread. A new preview read is scheduled only after the UI consumes a frame.
class CameraWorker final: public QObject {
    Q_OBJECT
public:
    void execute(const Command &job);
signals:
    void completed(const viewer::Reply &reply);
private:
    void update();
    void process(const Command &job, Reply &out);
    std::unique_ptr<ICamera> camera;
    CameraCapabilities caps{};
    CameraParameters actual{};
    DeviceInfo identity{};
};
}
Q_DECLARE_METATYPE(viewer::Reply)
