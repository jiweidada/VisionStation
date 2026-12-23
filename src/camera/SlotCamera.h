#pragma once

#include "communication/PlcProtocol.h"
#include <QImage>
#include <QJsonObject>
#include <QThreadPool>
#include <functional>
#include <map>
#include <memory>
#include <vector>

namespace camerasdk { class ICamera; }

// 一批一次连接。SDK、图像编码和原图核验都在同一个后台线程执行。
class SlotCamera final : public QObject {
public:
    struct Result {
        QString error, code;
        quint64 stamp = 0;
        QJsonObject evidence;
        QImage preview;
    };
    explicit SlotCamera(QObject *parent, const std::vector<QJsonObject> &history);
    ~SlotCamera() override;
    void run(plc::CameraTask task, QString batchFolder, std::function<void(Result)> done);

private:
    Result execute(const plc::CameraTask &task, const QString &batchFolder);
    quint64 verify(const plc::CameraTask &task, const QString &folder, int count) const;
    void open(vision::Product product);

    std::unique_ptr<camerasdk::ICamera> device_;
    std::map<std::pair<int,int>,QJsonObject> records_;
    QThreadPool pool_;
    int lastSequence_ = 0, lastSlot_ = 0;
    quint64 lastStamp_ = 0;
};
