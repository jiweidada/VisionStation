#include "StationController.h"
#include "BatchWorker.h"
#include "communication/PlcClient.h"
#include "communication/PlcProtocol.h"
#include "database/DatabaseQueue.h"
#include "database/StationDatabase.h"
#include "database/Journal.h"
#include "database/Connection.h"
#include <QUuid>
#include <utility>

StationController::StationController(QString outputRoot, QObject *parent, QString databasePath)
    : QObject(parent), outputRoot_(std::move(outputRoot)),
      databasePath_(databasePath.isEmpty()
          ? station::connection::production()
          : std::move(databasePath))
{
    auditPool_.setMaxThreadCount(1);
}

StationController::~StationController()
{
    auditPool_.waitForDone();
    // 窗口退出时，工作线程可能还在等待下一盘，必须先唤醒再等待它写完明细。
    if (worker_) {
        worker_->suspend();
        worker_->wait();
    }
}

bool StationController::start(const QString &folder, const QString &reference,
                              const vision::Recipe &recipe, int onlineTrays, qint64 versionId)
{
    if (running() || onlineTrays < 0 || onlineTrays > maxTrays())
        return false;

    reset();
    versionId_ = versionId;
    run_.state = State::Running;
    run_.online = onlineTrays > 0;
    run_.databasePath = databasePath_;
    run_.runKey = QUuid::createUuid().toString(QUuid::WithoutBraces);
    if (run_.online)
        run_.captureFolder = prepareOnline(onlineTrays, recipe.product);

    const auto &input = run_.online ? run_.captureFolder : folder;
    startWorker({input.toStdWString(), reference.toStdWString(), outputRoot_.toStdWString(),
                 static_cast<std::size_t>(onlineTrays), recipe});
    return true;
}

void StationController::logAction(const QString &action, const QString &target, const QString &result,
                                  const QJsonObject &details, const QString &alarmCode,
                                  const QString &errorCode, const QString &runKey)
{
    auditPool_.start([=, file=databasePath_] {
        try {
            station::Journal::record(file,action,target,result,details,alarmCode,errorCode,runKey);
        } catch (const std::exception &e) {
            station::Journal::emergency(file,runKey,action + " " + target + " " + result + " " +
                details.value("说明").toString() + " · " + QString::fromUtf8(e.what()));
        }
        QMetaObject::invokeMethod(this, &StationController::journalChanged, Qt::QueuedConnection);
    });
}

void StationController::stop()
{
    if (run_.state != State::Running || finalizing_)
        return;
    run_.state = State::Stopping;
    stoppedByUser_ = true;
    if (restoring_ && (!plc_ || !plc_->busy())) {
        logAction("CANCEL_RECOVERY","任务恢复","REQUESTED",{}, {},{},run_.runKey);
        if (worker_)
            suspend("已取消本次核对，原批次仍待处理。");
        return;
    }
    if (database_)
        persist([](station::StationDatabase &db) { db.trace("STOP_REQUESTED", "操作员请求停止"); });
    if (plc_ && plc_->busy()) {
        // 联机时由 PLC 划定最后一盘。已夹紧的盘仍需完成检测、回传和分拣。
        plc_->stop();
    } else if (worker_) {
        worker_->requestInterruption();
        worker_->endInput();
    }
}

bool StationController::running() const
{
    return run_.state == State::Running || run_.state == State::Stopping;
}

void StationController::reset()
{
    if (running())
        return;
    run_ = {};
    versionId_ = 0;
    stoppedByUser_ = false;
    restoring_.reset();
    interrupted_ = false;
    storageFailed_ = finalizing_ = sorted_ = false;
    report_.reset();
    placements_.clear();
}

void StationController::addError(const QString &message)
{
    if (!run_.error.isEmpty())
        run_.error += "  ";
    run_.error += message;
}

void StationController::finishIfReady()
{
    // 等检测、PLC 和数据库队列都收尾，再生成 CSV 并解锁。
    if (!running() || worker_ || (plc_ && plc_->busy()) || pendingWrites_ || pendingCamera_)
        return;
    if (plc_) {
        plc_->deleteLater();
        plc_ = nullptr;
    }
    if (!report_ && !finalizing_ && run_.error.isEmpty())
        addError("未生成批次报告。");
    if (database_ && !storageFailed_ && !finalizing_) {
        finalizing_ = true;
        if (interrupted_) {
            persist([reason=run_.error](station::StationDatabase &db) { db.interrupt(reason); });
            return;
        }
        const QString status = !run_.error.isEmpty() ? "FAILED" :
                               run_.state == State::Stopping ? "STOPPED" : "COMPLETED";
        auto failure = std::make_shared<QString>();
        persist([status, error=run_.error, report=std::move(report_), stored=sorted_ ? run_.stored : -1, failure]
                (station::StationDatabase &db) {
            if (report) *failure = db.finishAndExport(status,error,*report,stored);
            else db.finish(status,error,false,stored);
        }, [this,failure] {
            if (!failure->isEmpty()) addError(*failure);
        });
        return;
    }
    database_.reset();
    report_.reset();
    restoring_.reset();
    if (interrupted_)
        run_.state = State::Interrupted;
    else if (!run_.error.isEmpty())
        run_.state = State::Failed;
    else if (run_.state == State::Stopping)
        run_.state = State::Stopped;
    else
        run_.state = State::Completed;
    emit finished();
}

int StationController::maxTrays() { return plc::MaxTrays; }
int StationController::port(vision::Product product) { return plc::port(product); }
QString StationController::captureRoot(vision::Product product) { return plc::captureRoot(product); }
