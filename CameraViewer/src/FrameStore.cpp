#include "FrameStore.h"
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QUuid>
#include <cmath>

namespace viewer {
SaveResult saveFrame(const Frame &f,const QString &root) {
    if (!f.raw || f.rgb.isNull() || root.isEmpty()) return {{},"没有可保存的图像"};
    QDir parent(root);
    if (!parent.mkpath(".")) return {{},"无法创建保存目录，请更换目录"};
    QTemporaryDir temp(parent.filePath(".capture-XXXXXX"));
    if (!temp.isValid()) return {{},"无法写入保存目录，请检查权限"};
    const auto &raw=*f.raw;
    const auto &p=f.settings;
    const auto now=QDateTime::currentDateTime();
    QString name=now.toString("yyyyMMdd-HHmmss-zzz")+QString("_%1_%2").arg(raw.frameId)
                  .arg(QUuid::createUuid().toString(QUuid::Id128).left(6));
    // The raw payload and metadata always come from the displayed frame, even if
    // camera parameters change while the PNG is being encoded.
    QJsonObject meta{
        {"serial",QString::fromUtf8(raw.serial)}, {"savedAt",now.toString(Qt::ISODateWithMs)},
        {"source",f.trigger?"trigger":"preview"}, {"pixelFormat",f.format},
        {"pfnc",qint64(raw.pixelFormat)}, {"width",int(raw.width)}, {"height",int(raw.height)},
        {"x",int(raw.x)}, {"y",int(raw.y)}, {"strideBytes",int(raw.strideBytes)},
        {"byteOrder",raw.bigEndian?"big":"little"}, {"payloadBytes",qint64(raw.size)},
        {"sessionId",QString::number(raw.sessionId)}, {"frameId",QString::number(raw.frameId)},
        {"deviceTimeNs",QString::number(raw.deviceTimeNs)}, {"exposureUs",p.exposureUs},
        {"fps",p.fps}, {"gainDb",std::isfinite(p.gainDb)?QJsonValue(p.gainDb):QJsonValue(QJsonValue::Null)}
    };
    auto write=[&](const QString &file,const QByteArray &bytes){
        QFile out(temp.filePath(file));
        return out.open(QIODevice::WriteOnly) && out.write(bytes)==bytes.size() && out.flush();
    };
    if (!f.rgb.save(temp.filePath("image.png"),"PNG") ||
        !write("image.raw",QByteArray::fromRawData(reinterpret_cast<const char*>(raw.data),qsizetype(raw.size))) ||
        !write("frame.json",QJsonDocument(meta).toJson()))
        return {{},"保存失败，请检查磁盘空间和目录权限"};
    const QString dest=parent.absoluteFilePath(name);
    if (!QDir().rename(temp.path(),dest)) return {{},"无法完成图像目录写入"};
    temp.setAutoRemove(false);
    return {dest,{}};
}
}
