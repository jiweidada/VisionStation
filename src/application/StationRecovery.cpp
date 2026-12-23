#include "StationController.h"
#include "BatchWorker.h"
#include "communication/PlcClient.h"
#include "database/DatabaseQueue.h"
#include "database/StationDatabase.h"
#include "database/Journal.h"
#include <QDir>

void StationController::checkUnfinished()
{
    if (lookup_)
        return;
    lookup_ = std::make_unique<station::DatabaseQueue>(this);
    auto list = std::make_shared<std::vector<station::RecoveryInfo>>();
    auto offline = std::make_shared<int>(0);
    lookup_->submit([list, offline, file=databasePath_](station::StationDatabase &db) {
        *offline = station::StationDatabase::recoverOffline(file);
        *list = db.pending(file);
    }, [this, list, offline](const QString &error) {
        lookup_.reset();
        if (error.isEmpty())
            unfinished_ = std::move(*list);
        else
            station::Journal::emergency(databasePath_,{},error);
        emit recoveryListChanged(error);
        if (*offline) {
            emit offlineInterrupted(*offline);
            emit journalChanged();
        }
    });
}

bool StationController::abandon(const QString &key)
{
    if (running() || lookup_ || key.isEmpty())
        return false;
    lookup_ = std::make_unique<station::DatabaseQueue>(this);
    lookup_->submit([key, file=databasePath_](station::StationDatabase &db) {
        db.abandon(file, key);
    }, [this](const QString &error) {
        lookup_.reset();
        if (error.isEmpty())
            checkUnfinished();
        else
            emit recoveryListChanged(error);
    });
    return true;
}

bool StationController::resume(const QString &key)
{
    if (running() || key.isEmpty() || lookup_)
        return false;
    reset();
    run_.state = State::Running;
    run_.online = true;
    run_.runKey = key;
    run_.databasePath = databasePath_;
    restoring_ = std::make_shared<station::RecoveryRecord>();
    database_ = std::make_unique<station::DatabaseQueue>(this);
    database_->submit([data=restoring_, file=databasePath_, key](station::StationDatabase &db) {
        *data = db.restore(file, key);
    }, [this](const QString &error) {
        if (!error.isEmpty()) {
            // 未取得原批次或无法验证配方时，不允许改写它的状态或报告。
            database_.reset();
            logAction("RESUME_REQUESTED","任务恢复","FAILED",{{"说明",error}},{},"RECOVERY_FAILED",run_.runKey);
            suspend(error);
            return;
        }
        const auto &data = *restoring_;
        const auto product = data.info.product;
        run_.total = data.info.planned;
        run_.captureFolder = data.capture;
        run_.resultDir = data.directory;
        const auto folder = QDir(captureRoot(product)).absoluteFilePath(
            QString("batch_%1").arg(data.info.plcBatch));
        if (port(product) != data.port || QDir::cleanPath(folder) != QDir::cleanPath(data.capture)) {
            suspend("端口或采集目录已改变，未连接设备。");
            return;
        }
        if (run_.state == State::Stopping) {
            suspend("本次核对已取消。");
            return;
        }
        prepareOnline(run_.total, product);
        startWorker({data.capture.toStdWString(), data.reference.toStdWString(), outputRoot_.toStdWString(),
                     size_t(run_.total), data.recipe, data.directory.toStdWString(), data.tasks});
    });
    return true;
}

void StationController::resumePrepared()
{
    const auto &data = *restoring_;
    plc::Checkpoint point;
    point.batch = data.info.plcBatch;
    point.target = run_.total;
    point.product = data.recipe.product;
    point.slotMode = data.slotMode;
    point.sequence = int(data.tasks.size());
    point.remaining = data.remaining;
    point.stored = data.stored;
    point.carrier = data.carrier;
    point.readyRecorded = data.pending;
    point.stopRequested = data.stopping;
    point.outstanding = !data.pending && point.sequence > int(data.placements.size());
    if (point.outstanding) {
        const auto verdict = data.tasks.back().verdict;
        point.decision = verdict == vision::Verdict::Ok ? plc::Command::Ok :
                         verdict == vision::Verdict::Ng ? plc::Command::Ng : plc::Command::Error;
        point.acknowledged = data.acknowledged;
        point.echoed = data.echoed;
    }
    emit batchStarted(run_.total);
    for (const auto &task : data.tasks)
        acceptTask(task, true);
    placements_ = data.placements;
    for (const auto &p : placements_)
        emit placementConfirmed(p.sequence, p.carrier, p.ngSlot);
    if (!interrupted_)
        plc_->resume(point);
}

void StationController::suspend(const QString &reason)
{
    interrupted_ = true;
    run_.state = State::Stopping;
    addError(reason);
    if (worker_)
        worker_->suspend();
    emit recoveryStatus(reason);
    finishIfReady();
}

void StationController::connectRecovery()
{
    connect(plc_, &PlcClient::reconnecting, this, [this](int attempt, const QString &reason) {
        const auto message = QString("%1，正在重连 %2 / 3。保留当前批次。").arg(reason).arg(attempt);
        emit recoveryStatus(message);
        persist([message](station::StationDatabase &db) { db.trace("LINK_LOST", message); },
                [this] { emit journalChanged(); });
    });
    connect(plc_, &PlcClient::interrupted, this, &StationController::suspend);
    connect(plc_, &PlcClient::recoveryChecked, this, [this](quint64 generation, const QString &reason) {
        persist([reason](station::StationDatabase &db) { db.trace("RECONCILED", reason); },
                [this, generation] { plc_->recoverySaved(generation); });
    });
    connect(plc_, &PlcClient::reconciled, this, [this](const QString &reason) {
        persist([reason](station::StationDatabase &db) {
            db.recovered("LINK_LOST",reason);
            db.recovered("STATE_CONFLICT",reason);
        }, [this] { emit journalChanged(); });
        emit recoveryStatus(reason);
        if (restoring_) {
            restoring_.reset();
            if (worker_ && !interrupted_)
                worker_->committed();
        }
    });
}
