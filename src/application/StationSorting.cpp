#include "StationController.h"
#include "BatchWorker.h"
#include "camera/SlotCamera.h"
#include "communication/PlcClient.h"
#include "database/StationDatabase.h"
#include <QDir>

QString StationController::prepareOnline(int count, vision::Product product)
{
    plc_ = new PlcClient(this);
    connectRecovery();
    auto *camera = new SlotCamera(plc_, restoring_ ? restoring_->cameraEvents : std::vector<QJsonObject>{});
    connect(plc_, &PlcClient::cameraRequested, this, [this,camera,recheck=bool(restoring_)](plc::CameraTask task) mutable {
        ++pendingCamera_;
        const bool verifyRecovery = recheck && task.op != plc::CameraOp::Open;
        if (verifyRecovery) recheck = false;
        camera->run(task, run_.captureFolder, [this,task,verifyRecovery](SlotCamera::Result result) {
            if (plc_->busy() && !storageFailed_) {
                if (verifyRecovery && result.error.isEmpty()) {
                    persist([](station::StationDatabase &db) {
                        for (const auto *code : {"CAMERA_TIMEOUT","CAMERA_SDK","CAMERA_EVIDENCE","CAMERA_UNCERTAIN"})
                            db.recovered(code, "已核对原图并恢复逐槽采集");
                    }, [this] { emit journalChanged(); });
                }
                if (!result.error.isEmpty() || task.op != plc::CameraOp::Shoot) {
                    plc_->cameraDone(result.stamp, result.error, result.code);
                } else {
                    // 未交接前还没有 trays 行，盘序与实物盘号保存在事件中。
                    persist([data=result.evidence](station::StationDatabase &db) {
                        db.event(0, "SLOT_SAVED", data);
                    }, [this,task,result] {
                        emit slotCaptured(task.sequence, task.slot, result.evidence["frameId"].toString(), result.preview);
                        plc_->cameraDone(result.stamp);
                    });
                }
            }
            --pendingCamera_;
            finishIfReady();
        });
    });
    connect(plc_, &PlcClient::incident, this, [this](const QString &code,const QString &message,int sequence) {
        persist([=](station::StationDatabase &db) {
            db.alarm(code.startsWith("CAMERA_") ? "CAMERA" : "PLC",code,message,sequence);
        },
                [this] { emit journalChanged(); });
    });
    connect(plc_, &PlcClient::communicationRestored, this, [this] {
        persist([](station::StationDatabase &db) { db.recovered("LINK_LOST","已重新读取开批前工位状态"); },
                [this] { emit journalChanged(); });
    });
    connect(plc_, &PlcClient::baseline, this, [this, product](int remaining, int stored) {
        const QJsonObject data{{"remaining", remaining}, {"stored", stored}, {"port", port(product)},
                               {"slotMode",plc_->slotMode()}, {"capture", QDir(run_.captureFolder).absolutePath()}};
        persist([data](station::StationDatabase &db) { db.event(0, "PLC_BASELINE", data); },
                [this] { plc_->baselineSaved(); });
    });
    connect(plc_, &PlcClient::progress, this, [this](int, int, const QString &status) {
        emit progress(status);
    });
    connect(plc_, &PlcClient::imageReady, this, [this, product](int sequence, int carrier, int remaining, int stored) {
        auto file = QString("tray_%1").arg(sequence, 3, 10, QChar('0'));
        if (product == vision::Product::Round)
            file += ".png";
        const auto input = QDir(run_.captureFolder).filePath(file);
        // 如果一次轮询同时收到上一盘回执和下一盘就绪，写入队列先提交回执。
        persist([=](station::StationDatabase &db) { db.ready(sequence, input, carrier, remaining, stored); },
                [this, sequence] { if (worker_) worker_->imageReady(sequence); });
    });
    auto observe = [this](auto signal, const QString &type) {
        connect(plc_, signal, this, [this, type](int sequence, int command) {
            persist([=](station::StationDatabase &db) { db.event(sequence, type, {{"command", command}}); });
        });
    };
    observe(&PlcClient::verdictWritten, "VERDICT_SENT");
    observe(&PlcClient::verdictAcknowledged, "WRITE_ACK");
    observe(&PlcClient::verdictEchoed, "VERDICT_ECHO");
    connect(plc_, &PlcClient::placed, this, [this](quint32 batch, int sequence, int carrier, int ngSlot) {
        // PLC 确认上一盘进给完成后才交接下一盘。按批内序号只登记当前已检盘一次。
        if (sequence > 0 && sequence <= int(placements_.size())) {
            const auto &old = placements_[sequence - 1];
            if (old.batch == batch && old.carrier == carrier && old.ngSlot == ngSlot)
                return;
        }
        if (batch != plc_->batchId() || sequence != int(placements_.size()) + 1 ||
            sequence != int(run_.tasks.size())) {
            addError("放盘回执与已检测的批次或盘序号不一致，请核对工位。");
            persist([=](station::StationDatabase &db) {
                db.event(0, "PLACEMENT_CONFLICT", {{"batch", qint64(batch)}, {"sequence", sequence},
                                                  {"carrier", carrier}, {"ng_slot", ngSlot}});
                db.alarm("PLC","PLACEMENT_CONFLICT",QString("放盘回执冲突，PLC 批号 %1，盘序 %2，实物盘 %3，暂存位 %4")
                         .arg(batch).arg(sequence).arg(carrier).arg(ngSlot));
            });
            // 自动停机不能记成操作员点击停止。
            run_.state = State::Stopping;
            plc_->stop();
            return;
        }
        const vision::TrayPlacement placement{batch, sequence, carrier, ngSlot};
        persist([placement](station::StationDatabase &db) { db.confirm(placement); },
                [=] {
                    placements_.push_back(placement);
                    emit placementConfirmed(sequence, carrier, ngSlot);
                });
    });
    connect(plc_, &PlcClient::sorted, this, [this](int stored) {
        run_.stored = stored;
        sorted_ = true;
        // 最后一条回执可能仍在排队，待所有写入完成后由数据库核对总数。
        finishIfReady();
    });
    connect(plc_, &PlcClient::failed, this, [this](const QString &message) {
        addError(message);
        if (worker_)
            worker_->endInput();
        finishIfReady();
    });
    connect(plc_, &PlcClient::stopped, this, [this] {
        run_.state = State::Stopping;
        if (worker_)
            worker_->endInput();
        finishIfReady();
    });
    return plc_->prepare(count, product);
}

void StationController::submitVerdict(int sequence, vision::Verdict verdict)
{
    if (!plc_)
        return;
    // 停止中仍需交付当前盘判定。无法判定时由 PLC 保持夹紧并报警。
    using plc::Command;
    const auto command = verdict == vision::Verdict::Ok ? Command::Ok :
                         verdict == vision::Verdict::Ng ? Command::Ng : Command::Error;
    plc_->submit(sequence, command);
}
