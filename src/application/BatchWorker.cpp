#include "BatchWorker.h"
#include "database/SourceEvidence.h"

BatchWorker::BatchWorker(vision::BatchRequest request, QObject *parent)
    : QThread(parent), request_(std::move(request)) {}

void BatchWorker::imageReady(int sequence)
{
    std::lock_guard<std::mutex> guard(lock_);
    available_ = static_cast<std::size_t>(sequence);
    changed_.notify_one();
}

void BatchWorker::endInput()
{
    std::lock_guard<std::mutex> guard(lock_);
    ended_ = true;
    changed_.notify_one();
}

void BatchWorker::committed()
{
    std::lock_guard<std::mutex> guard(lock_);
    committed_ = true;
    changed_.notify_one();
}

void BatchWorker::waitForCommit()
{
    std::unique_lock<std::mutex> guard(lock_);
    changed_.wait(guard, [this] { return committed_ || ended_; });
    committed_ = false;
}

void BatchWorker::run()
{
    try {
        // runBatch 同步调用这些回调。跨线程信号按值发送，界面拿到的是该时刻的状态快照。
        vision::BatchEvents events;
        events.fingerprint = station::sourceStamp;
        events.prepared = [this](const auto &directory, std::size_t total) {
            emit batchStarted(QString::fromStdWString(directory.wstring()), static_cast<int>(total));
            waitForCommit();
        };
        events.changed = [this](const auto &task) { emit stepChanged(task); };
        events.inspected = [this](const auto &file, const auto &result) {
            const auto &m = result.marked;
            const QImage view(m.pixels.data(), m.width, m.height, m.width * 3, QImage::Format_BGR888);
            // 队列信号稍后才在界面线程执行，必须拷贝像素，避免读取已释放的单图结果。
            auto name=QString::fromStdWString(file.filename().wstring());
            if (request_.recipe.product!=vision::Product::Round)
                name=QString::fromStdWString(file.parent_path().filename().wstring())+"   /   "+name;
            emit previewReady(name, view.copy());
        };
        events.completed = [this](const auto &task) {
            emit taskDone(task);
            waitForCommit();
        };
        // 离线在下一盘前检查中断。联机停止仍须完成当前盘并等 PLC 回执。
        events.stopRequested = [this] { return isInterruptionRequested(); };
        events.deferExport = [] { return true; };
        // 等待只发生在工作线程。主线程继续轮询 PLC、显示进度和处理停止请求。
        events.awaitImage = [this](std::size_t sequence) {
            std::unique_lock<std::mutex> guard(lock_);
            changed_.wait(guard, [&] { return ended_ || available_ == sequence; });
            return !ended_;
        };
        auto report = vision::runBatch(request_, events);
        if (!suspend_) {
            report_ = std::make_shared<vision::BatchReport>(std::move(report));
            emit batchDone(QString::fromStdWString(report_->directory.wstring()), report_->stopped);
        }
    } catch (const std::exception &e) {
        emit batchFailed(QString::fromUtf8(e.what()));
    }
}
