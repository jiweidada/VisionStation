#include "StationController.h"
#include "BatchWorker.h"
#include "communication/PlcClient.h"
#include "database/DatabaseQueue.h"
#include "database/StationDatabase.h"
#include <utility>

void StationController::startWorker(vision::BatchRequest request)
{
    const auto recipe = request.recipe;
    const auto reference = QString::fromStdWString(request.reference.wstring());
    worker_ = new BatchWorker(std::move(request), this);
    // 工作线程只发送快照，运行记录和 PLC 操作都留在控制器线程。
    connect(worker_, &BatchWorker::batchStarted, this, [this, recipe, reference](const QString &dir, int total) {
        run_.resultDir = dir;
        run_.total = total;
        if (restoring_) {
            if (!interrupted_)
                resumePrepared();
            return;
        }
        database_ = std::make_unique<station::DatabaseQueue>(this);
        const QString name = recipe.product == vision::Product::Round ? "tray_pockets" :
                             QString::fromUtf8(vision::spec(recipe.product).key) + "_line";
        const station::BatchStart start{databasePath_, run_.runKey, dir, reference, name, recipe, total,
                                        plc_ ? plc_->batchId() : 0,versionId_};
        persist([start,stopped=stoppedByUser_](station::StationDatabase &db) {
            db.begin(start);
            if (stopped) db.trace("STOP_REQUESTED","操作员在准备期间请求停止");
        }, [this, total] {
            emit batchStarted(total);
            if (worker_)
                worker_->committed();
            // 标定、开批或 batchStarted 信号处理期间可能已请求停止。
            if (run_.online && run_.state == State::Running)
                plc_->start();
        });
    });
    connect(worker_, &BatchWorker::stepChanged, this, &StationController::stepChanged);
    connect(worker_, &BatchWorker::previewReady, this, &StationController::previewReady);
    connect(worker_, &BatchWorker::taskDone, this, [this](const vision::TaskRecord &task) {
        const int sequence = int(run_.tasks.size()) + 1;
        persist([sequence, task](station::StationDatabase &db) { db.save(sequence, task); },
                [this, task] { acceptTask(task); });
    });
    connect(worker_, &BatchWorker::batchDone, this, [this](const QString &dir, bool stopped) {
        run_.resultDir = dir;
        if (stopped)
            run_.state = State::Stopping;
    });
    connect(worker_, &BatchWorker::batchFailed, this, [this](const QString &error) {
        if (restoring_) {
            suspend(error);
            return;
        }
        addError(error);
        if (!database_)
            logAction("START","准备检测","FAILED",{{"说明",error}},{},"PREPARE_FAILED",run_.runKey);
        if (run_.online && plc_->busy())
            plc_->stop();
    });
    connect(worker_, &QThread::finished, this, [this] {
        report_ = worker_->takeReport();
        worker_->deleteLater();
        worker_ = nullptr;
        finishIfReady();
    });
    worker_->start();
}

void StationController::acceptTask(const vision::TaskRecord &task, bool replay)
{
    // 这里只处理已经提交的整盘。标注图保存失败不改变检测结论。
    run_.tasks.push_back(task);
    if (task.verdict == vision::Verdict::Ok)
        ++run_.ok;
    else if (task.verdict == vision::Verdict::Ng)
        ++run_.ng;
    else
        ++run_.failed;
    if (task.save == vision::StepState::Failed)
        ++run_.saveErrors;
    emit taskDone(task);
    if (replay)
        return;
    if (worker_)
        worker_->committed();
    if (run_.online)
        submitVerdict(int(run_.tasks.size()), task.verdict);
}
