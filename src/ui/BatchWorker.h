#pragma once

#include "batch/BatchManager.h"
#include <QImage>
#include <QThread>
#include <condition_variable>
#include <mutex>

Q_DECLARE_METATYPE(vision::TaskRecord)

// 每次启动创建一个工人线程，在线程里串行处理整批图片。
// 这里只把 C++ 批次回调转成 Qt 信号。下一盘是否继续由 runBatch 决定。
class BatchWorker : public QThread {
    Q_OBJECT
public:
    explicit BatchWorker(vision::BatchRequest request, QObject *parent);
    void imageReady(int sequence);
    void endInput();
signals:
    // 标定成功后发出总数，窗口据此设置进度条的最大值。
    void batchStarted(int total);
    // 一盘会触发多次步骤变化。仅 taskDone 计入已完成盘数。
    void stepChanged(vision::TaskRecord task);
    // 标注图刚生成就能预览，此时文件可能还没保存。
    void previewReady(QString name, QImage marked);
    // 只有收到这一条，界面才增加一行明细和一次进度。
    void taskDone(vision::TaskRecord task);
    // 明细表已经写入磁盘。stopped 用来区分全部完成和用户主动停止。
    void batchDone(QString directory, bool stopped);
    // 无法标定或无法写整批报告等批次级异常，区别于单盘读取或检测失败。
    void batchFailed(QString message);
private:
    void run() override;
    vision::BatchRequest request_;
    std::mutex lock_;
    std::condition_variable changed_;
    std::size_t available_ = 0;
    bool ended_ = false;
};
