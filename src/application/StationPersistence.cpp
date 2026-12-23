#include "StationController.h"
#include "BatchWorker.h"
#include "communication/PlcClient.h"
#include "database/DatabaseQueue.h"
#include "database/StationDatabase.h"
#include "database/Journal.h"
#include <QFile>
#include <QDebug>

void StationController::persist(station::Write write, std::function<void()> success)
{
    if (storageFailed_)
        return;
    ++pendingWrites_;
    database_->submit(std::move(write), [this, success=std::move(success)](const QString &error) {
        // 尚有写入时不允许收尾或启动另一批。回调触发的停止信号也遵守此规则。
        if (!storageFailed_) {
            if (!error.isEmpty())
                databaseFailed(error);
            else if (success)
                success();
        }
        --pendingWrites_;
        finishIfReady();
    });
}

void StationController::databaseFailed(const QString &error)
{
    storageFailed_ = true;
    run_.state = State::Stopping;
    const auto message = "数据库写入失败，已停止推进，请核对工位和数据库。" + error;
    addError(message);
    emit progress(message);
    if (worker_) worker_->suspend();
    if (plc_)
        plc_->stopAfterStorageFailure();
    // 失败后不再向同一连接补写“完成”。保留最后一次提交，供人工核对。
    const auto record = QString("%1  %2  %3  %4\n").arg(station::timestamp(), run_.runKey,
                                                         databasePath_, message);
    qWarning().noquote() << record;
    station::Journal::emergency(databasePath_, run_.runKey, message);
    emit journalChanged();
    if (run_.resultDir.isEmpty())
        return;
    QFile log(run_.resultDir + "/database-error.log");
    if (log.open(QIODevice::WriteOnly | QIODevice::Append))
        log.write(record.toUtf8());
}
