#include "SlotCamera.h"
#include <camera_sdk/Camera.hpp>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QSaveFile>

namespace {
constexpr quint32 rgb8 = 0x02180014;
QString serial(vision::Product product) { return QString("VS-LINE-%1").arg(int(product)); }
QString slotFile(int slot) { return QString("slot_%1.png").arg(slot, 2, 10, QChar('0')); }

void check(bool ok, const QString &message)
{
    if (!ok) throw std::runtime_error(message.toUtf8().constData());
}

QString digest(const QString &file)
{
    QFile source(file);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    check(source.open(QIODevice::ReadOnly) && hash.addData(&source), "无法读取原图 " + file);
    return QString::fromLatin1(hash.result().toHex());
}
}

SlotCamera::SlotCamera(QObject *parent, const std::vector<QJsonObject> &history) : QObject(parent)
{
    pool_.setMaxThreadCount(1);
    pool_.setExpiryTimeout(-1);
    for (const auto &entry : history)
        records_[{entry["sequence"].toInt(), entry["slot"].toInt()}] = entry;
}

SlotCamera::~SlotCamera()
{
    pool_.waitForDone();
}

void SlotCamera::run(plc::CameraTask task, QString folder, std::function<void(Result)> done)
{
    pool_.start([this, task, folder, done=std::move(done)] {
        Result result;
        try {
            result = execute(task, folder);
        } catch (const camerasdk::CameraError &e) {
            result.code = e.code() == VSC_TIMEOUT ? "CAMERA_TIMEOUT" : "CAMERA_SDK";
            result.error = e.code() == VSC_TIMEOUT ? QString("相机取帧超时，已禁止自动重拍") :
                           QString("相机通信或帧校验失败。") + QString::fromUtf8(e.what());
        } catch (const std::exception &e) {
            result.code = "CAMERA_EVIDENCE";
            result.error = QString::fromUtf8(e.what());
        }
        if (!result.error.isEmpty()) device_.reset();
        QMetaObject::invokeMethod(this, [done,result] { done(result); }, Qt::QueuedConnection);
    });
}

void SlotCamera::open(vision::Product product)
{
    const auto &spec = vision::spec(product);
    const auto address = qEnvironmentVariable("VISION_LINE_CAMERA_IP", QString("127.0.0.1%1").arg(int(product)));
    device_ = camerasdk::CameraManager::open(address.toStdString(), serial(product).toStdString());
    const auto id = device_->deviceInfo();
    const auto caps = device_->capabilities();
    check(QString::fromLatin1(id.vendor) == "VisionStation" &&
          QString::fromLatin1(id.model) == "VS-LINE-" + QString::fromLatin1(spec.key) &&
          caps.softwareTrigger && caps.sensorWidth == unsigned(spec.width) &&
          caps.sensorHeight == unsigned(spec.height), "相机身份、传感器尺寸或软件触发能力不符");
    auto p = device_->parameters();
    p.x = p.y = 0;
    p.width = spec.width;
    p.height = spec.height;
    p.pixelFormat = rgb8;
    p.exposureUs = 10000;
    p.gainDb = 0;
    const auto actual = device_->setParameters(p);
    check(!actual.x && !actual.y && actual.width == p.width && actual.height == p.height &&
          actual.pixelFormat == rgb8 && actual.exposureUs == p.exposureUs && actual.gainDb == 0,
          "无法恢复全幅 RGB8 采集参数");
}

// 以已提交的数据库事件为准。即使上位机在改名之后、交接之前退出，也可重新核对。
quint64 SlotCamera::verify(const plc::CameraTask &task, const QString &folder, int count) const
{
    quint64 previous = 0;
    for (int i = 1; i <= count; ++i) {
        const auto found = records_.find({task.sequence,i});
        const QString error = QString("第 %1 盘第 %2 槽原图或拍照记录不一致").arg(task.sequence).arg(i);
        check(found != records_.end(), error);
        const auto &e = found->second;
        const auto time = e["deviceTimeNs"].toString().toULongLong();
        check(e["batch"].toInteger() == task.batch && e["carrier"].toInt() == task.carrier &&
              e["product"].toInt() == int(task.product) && e["serial"].toString() == serial(task.product) &&
              time > previous && e["sha256"].toString() == digest(QDir(folder).filePath(slotFile(i))), error);
        previous = time;
    }
    return previous;
}

SlotCamera::Result SlotCamera::execute(const plc::CameraTask &task, const QString &folder)
{
    QDir root(folder);
    const auto &spec = vision::spec(task.product);
    const auto tray = QString("tray_%1").arg(task.sequence, 3, 10, QChar('0'));
    const auto stage = tray + ".collecting";
    const bool published = root.exists(tray);
    if (task.op == plc::CameraOp::Open) {
        if (task.sequence) {
            // 恢复必须先核对前面所有已确认槽，核对通过才能撤销未确认的旧曝光。
            check(root.exists() && !published, "原采集目录丢失或本盘已发布");
            const auto later = records_.upper_bound({task.sequence,task.slot});
            check(later == records_.end(), "工位槽号落后于已有拍照记录");
            lastStamp_ = verify(task, root.filePath(stage), task.slot - 1);
            lastSequence_ = task.sequence;
            lastSlot_ = task.slot - 1;
        }
        open(task.product);
        if (!task.sequence)
            check(!root.exists() && QDir().mkpath(root.absolutePath()), "批次目录已存在或无法创建");
        return {};
    }
    if (task.op == plc::CameraOp::Publish) {
        check(published != root.exists(stage), "整盘目录缺失或与暂存目录冲突");
        QDir source(root.filePath(published ? tray : stage));
        check(source.entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot).size() == spec.capacity,
              "整盘原图数量不符");
        verify(task, source.absolutePath(), spec.capacity);
        check(published || root.rename(stage,tray), "无法发布完整载盘目录");
        return {};
    }

    check(device_ && !published && task.slot >= 1 && task.slot <= spec.capacity, "相机或采集目录状态无效");
    if (task.slot == 1 && !root.exists(stage))
        check(root.mkdir(stage), "无法创建逐槽暂存目录");
    QDir staging(root.filePath(stage));
    check(staging.exists(), "暂存目录丢失");
    check((task.sequence == lastSequence_ && task.slot == lastSlot_ + 1) ||
          (task.sequence == lastSequence_ + 1 && task.slot == 1 && (!lastSequence_ || lastSlot_ == spec.capacity)),
          "槽号跳变或重复，未发出触发");
    const auto frame = device_->captureOne();
    check(frame && frame->data && frame->deviceTimeNs > lastStamp_ && frame->frameId &&
          frame->width == unsigned(spec.width) && frame->height == unsigned(spec.height) &&
          frame->pixelFormat == rgb8 && frame->strideBytes == frame->width*3 && !frame->x && !frame->y &&
          frame->size == quint64(frame->strideBytes)*frame->height &&
          QString::fromLatin1(frame->serial) == serial(task.product), "相机返回旧帧或图像格式不符");
    const QImage image(frame->data, spec.width, spec.height, frame->strideBytes, QImage::Format_RGB888);
    const auto path = staging.filePath(slotFile(task.slot));
    // 操作员恢复时至多替换 PLC 尚未确认的当前槽。先前各槽必须保留。
    QSaveFile file(path);
    check(file.open(QIODevice::WriteOnly) && image.save(&file, "PNG", 85) && file.commit(),
          "原图保存失败 " + path);
    Result result;
    result.preview = image.copy(); // VscFrame 的缓冲区会在返回前释放。
    result.stamp = frame->deviceTimeNs;
    result.evidence = {{"batch", qint64(task.batch)}, {"sequence",task.sequence}, {"carrier",task.carrier},
        {"slot",task.slot}, {"product",int(task.product)}, {"serial",serial(task.product)},
        {"sessionId",QString::number(frame->sessionId)}, {"frameId",QString::number(frame->frameId)},
        {"deviceTimeNs",QString::number(frame->deviceTimeNs)}, {"sha256",digest(path)},
        {"width",spec.width}, {"height",spec.height}, {"exposureUs",10000}, {"gainDb",0}, {"format","RGB8"}};
    records_[{task.sequence,task.slot}] = result.evidence;
    lastSequence_ = task.sequence;
    lastSlot_ = task.slot;
    lastStamp_ = result.stamp;
    return result;
}
